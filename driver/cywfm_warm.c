/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: a chip that keeps its power between loads (Pi 5, T45).
 *
 * The chip state.  hw.cywfm.chip_state reads a set of chip registers
 * and the module's view of the frame channel and returns them as one
 * line, which also goes to the log (it is read by name only: a listing
 * of hw.cywfm skips it, so `sysctl hw.cywfm` touches no register): the
 * sleep and clock registers of
 * function 1, the bytes left of a receive frame, the SDIO core's raw
 * interrupt status, interrupt mask and both mailbox data words, the
 * wrapper state of the CPU and the 802.11 core, and the chip common
 * clock status and PMU resource state.  While the poll thread runs, it
 * is the only one that talks to the chip (lock order in cywfm_poll.c):
 * the sysctl handler asks it for the line between two rounds and waits
 * for it.  At load and at unload, where the bring-up thread owns the
 * bus, the module logs the same line itself on a chip that was not
 * power-cycled.  A register that cannot be read shows as "?".
 *
 * The reset at unload.  hw.cywfm.unload_reset picks what follows the
 * CPU halt at unload on such a chip: 0 nothing (the rule since
 * 0.17.2-t31), 1 a reset of the SDIO device core through its wrapper,
 * 2 the chip common watchdog, which resets the whole chip after a few
 * ticks of its clock.  After 1 or 2 the chip's registers are not read
 * again; the next load starts with the I/O reset and CMD5 as always.
 * On the Pi 5 that CMD5 gets no answer after either reset, and only a
 * restart of the board brings the chip back (0.20.1-t45): diagnostic
 * values, not a way to a clean reload.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_chip.h"
#include "cywfm_erom.h"
#include "cywfm_start.h"
#include "cywfm_var.h"

#define	CYWFM_CC_WATCHDOG	0x080	/* chip common watchdog counter */
#define	CYWFM_CC_CLK_CTL_ST	0x1e0	/* chip common clock status */
#define	CYWFM_CC_PMU_STATUS	0x608
#define	CYWFM_CC_RES_STATE	0x60c	/* PMU resources up */
#define	CYWFM_CC_RES_PENDING	0x610
#define	CYWFM_SDIOD_CORECTL	0x000	/* SDIO core control */
#define	CYWFM_WATCHDOG_TICKS	4	/* as brcmfmac's PCIe reset */
#define	CYWFM_WATCHDOG_WAIT_MS	100
#define	CYWFM_STATE_WAITS	10	/* waits of 1/10 s for the poll thread */

enum {
	CYWFM_UNLOAD_HALT = 0,		/* CPU halt only */
	CYWFM_UNLOAD_SDIO = 1,		/* and SDIO core reset */
	CYWFM_UNLOAD_WATCHDOG = 2,	/* and chip common watchdog */
};

static int	cywfmUnloadReset = CYWFM_UNLOAD_HALT;

static int	cywfmSysctlChipState(SYSCTL_HANDLER_ARGS);

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, unload_reset, CTLFLAG_RWTUN,
    &cywfmUnloadReset, 0,
    "After the CPU halt at unload: 0 nothing, 1 SDIO core reset, "
    "2 chip common watchdog");
SYSCTL_PROC(_hw_cywfm, OID_AUTO, chip_state,
    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE | CTLFLAG_SKIP, NULL, 0,
    cywfmSysctlChipState, "A",
    "Chip registers read now by the poll thread (logged too)");

/* Append " name=value" or " name=?" to buf. */
static void
cywfmStateAdd(char *buf, size_t len, const char *name, int error,
    uint32_t val)
{
	size_t used = strlen(buf);

	if (used >= len)
		return;
	if (error != 0)
		snprintf(buf + used, len - used, " %s=?", name);
	else
		snprintf(buf + used, len - used, " %s=%#x", name, val);
}

/* A function 1 register read with CMD52. */
static void
cywfmStateF1(struct cywfmSoftc *sc, char *buf, size_t len, const char *name,
    uint32_t addr)
{
	uint8_t val = 0;
	int error;

	error = cywfmRwDirect(sc, false, 1, addr, &val);
	cywfmStateAdd(buf, len, name, error, val);
}

/* A backplane register. */
static void
cywfmStateBp(struct cywfmSoftc *sc, char *buf, size_t len, const char *name,
    uint32_t addr)
{
	uint32_t val = 0;
	int error;

	error = cywfmBpRead32(sc, addr, &val);
	cywfmStateAdd(buf, len, name, error, val);
}

/* I/O control and reset control of a core's wrapper. */
static void
cywfmStateCore(struct cywfmSoftc *sc, char *buf, size_t len,
    const char *ioName, const char *rstName, const struct cywfmCore *core)
{
	uint32_t ioctl = 0, resetCtl = 0;
	int error;

	if (core == NULL)
		return;
	error = cywfmCoreState(sc, core, &ioctl, &resetCtl);
	cywfmStateAdd(buf, len, ioName, error, ioctl);
	cywfmStateAdd(buf, len, rstName, error, resetCtl);
}

/*
 * Read the chip state into buf.  The caller owns the bus: the poll
 * thread, or the bring-up thread while no poll thread runs.
 */
void
cywfmChipStateRead(struct cywfmSoftc *sc, char *buf, size_t len)
{
	uint32_t cc = CYWFM_CHIPCOMMON_BASE;

	buf[0] = '\0';
	cywfmStateF1(sc, buf, len, "sleepcsr", CYWFM_F1_SLEEPCSR);
	cywfmStateF1(sc, buf, len, "clkcsr", CYWFM_F1_CHIPCLKCSR);
	cywfmStateF1(sc, buf, len, "rfbc_lo", CYWFM_F1_RFRAMEBCLO);
	cywfmStateF1(sc, buf, len, "rfbc_hi", CYWFM_F1_RFRAMEBCHI);
	if (sc->sdioCore != NULL) {
		cywfmStateBp(sc, buf, len, "sd_corectl",
		    sc->sdioCore->base + CYWFM_SDIOD_CORECTL);
		cywfmStateBp(sc, buf, len, "sd_intstatus",
		    sc->sdioCore->base + CYWFM_SDIOD_INTSTATUS);
		cywfmStateBp(sc, buf, len, "sd_intmask",
		    sc->sdioCore->base + CYWFM_SDIOD_HOSTINTMASK);
		cywfmStateBp(sc, buf, len, "sd_tosbdata",
		    sc->sdioCore->base + CYWFM_SDIOD_TOSBMBOXDATA);
		cywfmStateBp(sc, buf, len, "sd_tohostdata",
		    sc->sdioCore->base + CYWFM_SDIOD_TOHOSTMBOXDATA);
	}
	cywfmStateCore(sc, buf, len, "cpu_ioctl", "cpu_reset", sc->cpuCore);
	cywfmStateCore(sc, buf, len, "d11_ioctl", "d11_reset", sc->d11Core);
	cywfmStateCore(sc, buf, len, "sd_ioctl", "sd_reset", sc->sdioCore);
	cywfmStateBp(sc, buf, len, "cc_clkst", cc + CYWFM_CC_CLK_CTL_ST);
	cywfmStateBp(sc, buf, len, "pmu_status", cc + CYWFM_CC_PMU_STATUS);
	cywfmStateBp(sc, buf, len, "res_state", cc + CYWFM_CC_RES_STATE);
	cywfmStateBp(sc, buf, len, "res_pending", cc + CYWFM_CC_RES_PENDING);
	cywfmStateAdd(buf, len, "fc_mask", 0, sc->fcMask);
	cywfmStateAdd(buf, len, "tx_seq", 0, sc->txSeq);
	cywfmStateAdd(buf, len, "tx_window", 0, sc->txWindow);
	cywfmStateAdd(buf, len, "fw_halted", 0, sc->fwHalted);
}

/* Log the chip state where the caller owns the bus. */
void
cywfmChipStateLog(struct cywfmSoftc *sc, const char *when)
{
	char buf[CYWFM_STATE_LEN];

	cywfmChipStateRead(sc, buf, sizeof(buf));
	printf("cywfm: chip state %s:%s\n", when, buf);
}

/* From the poll thread between two rounds: answer a waiting request. */
void
cywfmChipStateServe(struct cywfmSoftc *sc)
{
	char buf[CYWFM_STATE_LEN];

	mtx_assert(&sc->pollMtx, MA_OWNED);
	if (!sc->stateReq)
		return;
	sc->stateReq = false;
	mtx_unlock(&sc->pollMtx);
	cywfmChipStateRead(sc, buf, sizeof(buf));
	mtx_lock(&sc->pollMtx);
	strlcpy(sc->stateText, buf, sizeof(sc->stateText));
	sc->stateDone = true;
	wakeup(&sc->stateDone);
}

static int
cywfmSysctlChipState(SYSCTL_HANDLER_ARGS)
{
	struct cywfmSoftc *sc = &cywfmSc;
	char buf[CYWFM_STATE_LEN];
	int error, waits;

	/* Before the locks exist and from the start of the unload (T29i). */
	error = cywfmLifeEnter();
	if (error != 0)
		return (error);
	strlcpy(buf, "no poll thread", sizeof(buf));
	if (req->oldptr != NULL) {
		mtx_lock(&sc->pollMtx);
		if (sc->pollTd != NULL && !sc->pollStop) {
			sc->stateDone = false;
			sc->stateReq = true;
			wakeup(&sc->pollStop);
			for (waits = 0; !sc->stateDone && sc->pollTd != NULL &&
			    waits < CYWFM_STATE_WAITS; waits++)
				(void)msleep(&sc->stateDone, &sc->pollMtx, 0,
				    "cywfmst", MAX(1, hz / CYWFM_STATE_WAITS));
			strlcpy(buf, sc->stateDone ? sc->stateText :
			    "no answer from the poll thread", sizeof(buf));
			sc->stateReq = false;
		}
		mtx_unlock(&sc->pollMtx);
		printf("cywfm: chip state now:%s\n", buf);
	}
	cywfmLifeExit();
	return (sysctl_handle_string(oidp, buf, sizeof(buf), req));
}

/*
 * True when hw.cywfm.unload_reset is not 0: the chip is reset after the
 * halt at unload, which a warm chip does not survive (Pi 5), so the
 * recovery never restarts it (cywfm_recover.c).
 */
bool
cywfmUnloadResetSet(void)
{

	return (cywfmUnloadReset != CYWFM_UNLOAD_HALT);
}

/*
 * After the CPU halt at unload on a chip that keeps its power: log its
 * state, then reset what hw.cywfm.unload_reset asks for.  Returns true
 * after a reset: the module then forgets the functions it enabled and
 * sends the chip nothing more but the bus width.
 */
bool
cywfmChipUnloadReset(struct cywfmSoftc *sc)
{
	int error;

	cywfmChipStateLog(sc, "after the halt at unload");
	switch (cywfmUnloadReset) {
	case CYWFM_UNLOAD_SDIO:
		if (sc->sdioCore == NULL)
			return (false);
		error = cywfmCoreReset(sc, sc->sdioCore, 0, 0, 0);
		printf("cywfm: SDIO core reset at unload: error %d\n", error);
		break;
	case CYWFM_UNLOAD_WATCHDOG:
		error = cywfmBpWrite32(sc, CYWFM_CHIPCOMMON_BASE +
		    CYWFM_CC_WATCHDOG, CYWFM_WATCHDOG_TICKS);
		printf("cywfm: chip common watchdog at unload: error %d\n",
		    error);
		cywfmDelayMs(CYWFM_WATCHDOG_WAIT_MS);
		break;
	default:
		return (false);
	}
	/* The functions and the clock request went with the reset. */
	sc->bpWindowValid = false;
	sc->func2Enabled = false;
	sc->alpForced = false;
	sc->func1Enabled = false;
	return (true);
}
