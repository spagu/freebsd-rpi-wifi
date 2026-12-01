/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: SDIO card interrupt, the part common to both bus layers (T55,
 * docs/card-interrupt.md).
 *
 * With hw.cywfm.card_intr on the chip's in-band interrupt wakes the poll
 * thread; it does nothing else.  The poll thread stays the only one that
 * talks to the chip, and hw.cywfm.poll_ms becomes the longest sleep
 * between two rounds, the fallback when an interrupt is lost.  The
 * default, -1, takes the board profile's cardIntrOn (cywfm_board.c) and
 * only on a bus layer that takes profile defaults; 0 is off: nothing
 * here touches the chip or the controller and the poll thread behaves
 * as before; any other value is on.
 *
 * Steps:
 *   start  (cywfmPollStart(), before the thread exists, so the caller
 *          still owns the bus): CCCR interrupt enables for function 1
 *          and 2 with the master bit, read back, then the host side
 *          through the bus operation cardIntr.  The host interrupt mask
 *          of the SDIO core is already set by the firmware start
 *          (cywfm_download.c, CYWFM_SDIOD_HOSTINTS).
 *   wake   the bus layer's interrupt code masks the card interrupt at
 *          the host and calls cywfmCardIntrSignal().
 *   round  the poll thread runs its round, then cywfmCardIntrRearm()
 *          unmasks; a chip that still asks interrupts again at once.
 *   stop   (cywfmPollStop(), after the thread is gone): host side off,
 *          then the CCCR enables.
 *
 * Locks: the signal comes from the controller's interrupt thread with
 * the controller's slot lock held and takes sc->pollMtx inside it; so
 * the poll thread re-arms (which takes the slot lock) with no lock held,
 * and never holds sc->pollMtx while it takes the slot lock.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_intr.h"
#include "cywfm_var.h"

static int	cywfmCardIntrTun = CYWFM_TUNE_BOARD;
static int	cywfmCardIntrActive;
static bool	cywfmCardIntrPending;	/* under sc->pollMtx */
static bool	cywfmCardIntrWoke;	/* this round came from one; poll thread */
static u_int	cywfmCardIntrs;
static u_int	cywfmCardIntrWakes;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, card_intr, CTLFLAG_RDTUN, &cywfmCardIntrTun,
    0, "-1: board profile, 0: off, 1: the SDIO card interrupt wakes the poll "
    "thread, poll_ms is the fallback (read when polling starts)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, card_intr_active, CTLFLAG_RD,
    &cywfmCardIntrActive, 0, "Card interrupt enabled on card and host");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, card_intrs, CTLFLAG_RD, &cywfmCardIntrs, 0,
    "Card interrupts taken");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, card_intr_wakes, CTLFLAG_RD,
    &cywfmCardIntrWakes, 0, "Poll rounds started by a card interrupt");

/* CCCR interrupt enable register: the module's bits on, or all off. */
static int
cywfmCardIntrCccr(struct cywfmSoftc *sc, bool on)
{
	uint8_t val;
	int error;

	val = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_INT_ENABLE, &val);
	if (error != 0)
		return (error);
	val = cywfmIntrCccrValue(val, on);
	error = cywfmRwDirect(sc, true, 0, CYWFM_CCCR_INT_ENABLE, &val);
	if (error != 0 || !on)
		return (error);
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_INT_ENABLE, &val);
	if (error == 0 && !cywfmIntrCccrHeld(val)) {
		printf("cywfm: card interrupt: CCCR enable reads %#x\n", val);
		error = EIO;
	}
	return (error);
}

/* Before the poll thread starts: card side, then host side. */
void
cywfmCardIntrStart(struct cywfmSoftc *sc)
{
	int error;

	cywfmCardIntrPending = false;
	cywfmCardIntrWoke = false;
	cywfmCardIntrs = 0;
	cywfmCardIntrWakes = 0;
	switch (cywfmIntrDecide(cywfmBoardTune(cywfmCardIntrTun,
	    sc->bus->boardTune && sc->boardInfo->cardIntrOn),
	    sc->bus->cardIntr != NULL)) {
	case CYWFM_INTR_OFF:
		return;
	case CYWFM_INTR_NO_ROUTE:
		printf("cywfm: card interrupt: bus %s has none, polling "
		    "only\n", sc->bus->name);
		return;
	case CYWFM_INTR_ON:
		break;
	}
	error = cywfmCardIntrCccr(sc, true);
	if (error == 0)
		error = sc->bus->cardIntr(sc, true);
	if (error != 0) {
		(void)cywfmCardIntrCccr(sc, false);
		printf("cywfm: card interrupt not enabled (error %d), "
		    "polling only\n", error);
		return;
	}
	cywfmCardIntrActive = 1;
	printf("cywfm: card interrupt on, poll_ms is the fallback\n");
}

/* After the poll thread is gone: host side, then card side. */
void
cywfmCardIntrStop(struct cywfmSoftc *sc)
{

	if (!cywfmCardIntrActive)
		return;
	(void)sc->bus->cardIntr(sc, false);
	(void)cywfmCardIntrCccr(sc, false);
	cywfmCardIntrActive = 0;
	printf("cywfm: card interrupt off, %u taken, %u rounds woken\n",
	    cywfmCardIntrs, cywfmCardIntrWakes);
}

/*
 * From the bus layer's interrupt code, the card interrupt already masked
 * at the host: wake the poll thread.
 */
void
cywfmCardIntrSignal(struct cywfmSoftc *sc)
{

	mtx_lock(&sc->pollMtx);
	cywfmCardIntrPending = true;
	cywfmCardIntrs++;
	wakeup(&sc->pollStop);
	mtx_unlock(&sc->pollMtx);
}

/* Poll thread, after a round, no lock held: unmask at the host. */
void
cywfmCardIntrRearm(struct cywfmSoftc *sc)
{

	if (cywfmCardIntrActive)
		(void)sc->bus->cardIntr(sc, true);
}

/*
 * Poll thread, sc->pollMtx held: sleep up to wait ticks unless a card
 * interrupt came during the round.  Without the card interrupt this is
 * the plain sleep of the poll thread.
 */
void
cywfmCardIntrSleep(struct cywfmSoftc *sc, int wait)
{

	mtx_assert(&sc->pollMtx, MA_OWNED);
	if (cywfmIntrSleep(cywfmCardIntrPending, wait))
		(void)msleep(&sc->pollStop, &sc->pollMtx, 0, "cywfmpl", wait);
	if (cywfmCardIntrPending)
		cywfmCardIntrWakes++;
	cywfmCardIntrWoke = cywfmCardIntrPending;
	cywfmCardIntrPending = false;
}

/*
 * Poll thread, sc->pollMtx held: the chip signalled, either before the
 * thread's last wait ended (the round now due comes from a card
 * interrupt) or since then (one is pending).  Bus sleep (T58b) counts
 * this as work, so a sleeping chip is woken at once instead of at the
 * next periodic look.  Always false with hw.cywfm.card_intr 0: nothing
 * sets either flag then.
 */
bool
cywfmCardIntrDue(struct cywfmSoftc *sc)
{

	mtx_assert(&sc->pollMtx, MA_OWNED);
	return (cywfmCardIntrWoke || cywfmCardIntrPending);
}
