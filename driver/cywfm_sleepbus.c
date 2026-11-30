/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: bus sleep (T58, docs/bus-sleep.md).  Behind the loader tunable
 * hw.cywfm.bus_sleep (default 0: the HT clock stays forced and nothing
 * here touches the chip).  With it set and a chip whose save/restore
 * engine is there (cywfm_srcap.c), the load sets the engine up just
 * before the poll thread starts, and the poll thread lets the chip
 * sleep after hw.cywfm.bus_sleep_idle_ms without work and wakes it
 * before any bus access (cywfm_sleep.c decides, this file does it).
 *
 * Everything here runs in the load thread before the poll thread exists
 * (cywfmBusSleepSetUp()) or in the poll thread, the one owner of the
 * bus, with no lock held across a bus command; the state is the poll
 * thread's.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include "cywfm_chip.h"
#include "cywfm_sleep.h"
#include "cywfm_var.h"

#define	CYWFM_KSO_OFF_TRIES	20	/* sleep: writes of the bit */
#define	CYWFM_KSO_OFF_ERRORS	5	/* failed accesses tolerated */
#define	CYWFM_KSO_OFF_US	50	/* between two of them */

static int	cywfmBusSleep;
static u_int	cywfmBusSleepIdleMs = 50;
static u_int	cywfmBusSleepCheckMs = 100;
static struct cywfmSleepSm cywfmSleep;
static u_int	cywfmSleepMark;		/* traffic counters before a round */

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, bus_sleep, CTLFLAG_RDTUN, &cywfmBusSleep, 0,
    "Let the chip sleep when the bus is idle (save/restore engine)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_sleep_idle_ms, CTLFLAG_RDTUN,
    &cywfmBusSleepIdleMs, 0, "Idle time before the chip sleeps, ms");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_sleep_check_ms, CTLFLAG_RDTUN,
    &cywfmBusSleepCheckMs, 0, "Asleep: wake the chip to look this often, ms");
SYSCTL_BOOL(_hw_cywfm, OID_AUTO, bus_asleep, CTLFLAG_RD,
    &cywfmSleep.asleep, 0, "The chip is (or may be) asleep");
SYSCTL_U32(_hw_cywfm, OID_AUTO, bus_sleeps, CTLFLAG_RD, &cywfmSleep.sleeps,
    0, "Bus sleeps");
SYSCTL_U32(_hw_cywfm, OID_AUTO, bus_wakes, CTLFLAG_RD, &cywfmSleep.wakes, 0,
    "Wakes from bus sleep");
SYSCTL_U32(_hw_cywfm, OID_AUTO, bus_wake_timeouts, CTLFLAG_RD,
    &cywfmSleep.wakeTimeouts, 0, "Wakes the chip did not answer");
SYSCTL_U32(_hw_cywfm, OID_AUTO, bus_sleep_fails, CTLFLAG_RD,
    &cywfmSleep.sleepFails, 0, "Sleeps the chip did not confirm");

static uint32_t
cywfmSleepNow(void)
{

	return ((uint32_t)sbttoms(sbinuptime()));
}

/*
 * Before the poll thread starts: with hw.cywfm.bus_sleep set and the
 * engine there and set up (cywfm_srsetup.c), sleeping is on.  Never
 * fails the load; otherwise the HT clock stays forced.
 */
void
cywfmBusSleepSetUp(struct cywfmSoftc *sc)
{
	bool on;

	on = cywfmBusSleep != 0 && cywfmSrSetUp(sc);
	if (cywfmBusSleep != 0)
		printf("cywfm: bus sleep %s, idle %u ms, check %u ms\n",
		    on ? "on" : "off", cywfmBusSleepIdleMs,
		    cywfmBusSleepCheckMs);
	cywfmSleepSmInit(&cywfmSleep, on, cywfmBusSleepIdleMs,
	    cywfmBusSleepCheckMs, cywfmSleepNow());
}

/* Frames moved so far; a round that changes it was not idle. */
static u_int
cywfmSleepTraffic(struct cywfmSoftc *sc)
{
	u_int i, n;

	n = sc->rxOther + sc->rxErrors + sc->txFrames;
	for (i = 0; i < nitems(sc->rxChan); i++)
		n += sc->rxChan[i];
	return (n);
}

/*
 * Work for the chip: the host has something for it, or the chip
 * signalled with a card interrupt (T55, hw.cywfm.card_intr; T58b).
 */
static bool
cywfmSleepWork(struct cywfmSoftc *sc)
{
	bool work;

	mtx_lock(&sc->pollMtx);
	work = sc->ctlTxLen != 0 || sc->ctlWaiting || cywfmCardIntrDue(sc);
	mtx_unlock(&sc->pollMtx);
	return (work || sc->rxMore || cywfmIfTxPending(sc));
}

/* Wake the chip; the address window is set again after a wake. */
static int
cywfmSleepWake(struct cywfmSoftc *sc, const char *why)
{
	uint8_t csr;
	int error, tries;

	error = cywfmKsoWake(sc, &csr, &tries);
	sc->bpWindowValid = false;
	/* Logged once: the first failure turns sleeping off. */
	if (cywfmSleepSmWoke(&cywfmSleep, cywfmSleepNow(), error == 0) ||
	    (error != 0 && why != NULL))
		printf("cywfm: chip did not wake from bus sleep%s, sleep CSR "
		    "%#x (error %d); bus sleep off for this load\n",
		    why != NULL ? why : "", csr, error);
	else if (cywfmDebug)
		printf("cywfm: awake after %d poll(s)\n", tries);
	return (error);
}

/*
 * Before a round: 0 to poll, EJUSTRETURN when the chip sleeps and
 * nothing is due, an errno when it did not wake (a failed poll).
 */
int
cywfmBusSleepBefore(struct cywfmSoftc *sc)
{

	if (!cywfmSleep.on && !cywfmSleep.asleep)
		return (0);
	cywfmSleepMark = cywfmSleepTraffic(sc);
	switch (cywfmSleepSmBefore(&cywfmSleep, cywfmSleepNow(),
	    cywfmSleepWork(sc))) {
	case CYWFM_SLEEP_SKIP:
		return (EJUSTRETURN);
	case CYWFM_SLEEP_WAKE:
		return (cywfmSleepWake(sc, NULL));
	default:
		return (0);
	}
}

/* Clear the keep-SDIO-on bit until the chip reads it back as 0. */
static int
cywfmSleepKsoOff(struct cywfmSoftc *sc)
{
	uint8_t csr;
	int error, errors, tries;

	csr = 0;
	error = cywfmRwDirect(sc, false, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error == 0 && cywfmSleepNeedsAlp(csr)) {
		csr = CYWFM_CLK_ALP_REQ;
		error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	}
	if (error != 0)
		return (error);
	errors = 0;
	for (tries = 0; tries < CYWFM_KSO_OFF_TRIES; tries++) {
		csr = cywfmKsoValue(false);
		error = cywfmRwDirect(sc, true, 1, CYWFM_F1_SLEEPCSR, &csr);
		csr = 0;
		if (error == 0)
			error = cywfmRwDirect(sc, false, 1, CYWFM_F1_SLEEPCSR,
			    &csr);
		if (error == 0 && cywfmKsoCleared(csr))
			return (0);
		if (error != 0 && ++errors > CYWFM_KSO_OFF_ERRORS)
			return (error);
		DELAY(CYWFM_KSO_OFF_US);
	}
	return (error != 0 ? error : ETIMEDOUT);
}

/* After a round that touched the bus: let the chip sleep if idle. */
void
cywfmBusSleepAfter(struct cywfmSoftc *sc, int pollError)
{
	bool active;
	int error;

	if (!cywfmSleep.on || cywfmSleep.asleep)
		return;
	active = pollError != 0 || cywfmSleepTraffic(sc) != cywfmSleepMark ||
	    cywfmSleepWork(sc);
	if (cywfmSleepSmAfter(&cywfmSleep, cywfmSleepNow(), active) !=
	    CYWFM_SLEEP_SLEEP)
		return;
	error = cywfmSleepKsoOff(sc);
	sc->bpWindowValid = false;
	if (cywfmSleepSmSlept(&cywfmSleep, cywfmSleepNow(), error == 0))
		printf("cywfm: chip did not confirm the bus sleep (error %d); "
		    "bus sleep off for this load\n", error);
}

/*
 * Ticks until the next round: longer while the chip sleeps.  A command,
 * a packet or a card interrupt (T55) ends the wait earlier.
 */
int
cywfmBusSleepWait(struct cywfmSoftc *sc __unused, int ticks)
{
	uint32_t ms;

	if (!cywfmSleep.on || !cywfmSleep.asleep)
		return (ticks);
	ms = cywfmSleepSmWaitMs(&cywfmSleep, cywfmSleepNow(), 0);
	return ((int)(((uint64_t)ms * hz + 999) / 1000));
}

/* The poll thread ends: the shut-down commands find the chip awake. */
void
cywfmBusSleepExit(struct cywfmSoftc *sc)
{

	if (cywfmSleep.asleep)
		(void)cywfmSleepWake(sc, " for the shut-down");
	cywfmSleep.on = false;
}
