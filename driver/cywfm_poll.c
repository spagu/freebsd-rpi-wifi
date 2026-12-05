/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the poll thread (iteration 5).
 *
 * Stock FreeBSD delivers no SDIO card interrupt, and a card interrupt
 * would arrive on the line shared with the SD card (docs/hardware.md,
 * Finding 4).  A kernel thread therefore reads the interrupt status of
 * the chip's SDIO device core every hw.cywfm.poll_ms, acknowledges what
 * it found, reads the mailbox when the firmware left a word there,
 * drains the frames waiting on function 2, sends the control slot
 * (cywfm_frame.c) and then the queued data packets (cywfm_datapath.c);
 * it does not sleep while packets wait and the chip takes them, and
 * sleeps only hw.cywfm.poll_tx_ms while they wait for a credit (not
 * while the firmware's flow control holds them: then hw.cywfm.poll_ms).
 * After each round the flow control stall guard looks at the mask
 * (cywfm_fcguard.c).  The
 * thread runs only with the interrupt status filter installed
 * (cywfm_irqfix.c) on boards that need it: the card guard covers short
 * commands at load and unload, not a driver that keeps talking.
 *
 * Lock order.  A thread takes locks only in this order, and never holds
 * 2 and 3 together:
 *
 *   1. bus access   owned, not locked: the poll thread is the only one
 *                   that talks to the chip while it exists; load starts
 *                   it after the last bring-up command and unload stops
 *                   it, and waits for it, before the first shut-down
 *                   command.
 *   2. sc->pollMtx  stop flag, thread pointer, the control channel
 *                   (slot, request in flight, answer; cywfm_ctl.c);
 *                   held only to copy in or out, never across a bus
 *                   command.
 *   3. sc->reqMtx   the request in flight, inside cywfmCommand().
 *
 * Receive dispatch runs in the poll thread with no lock held; it takes
 * sc->pollMtx only to hand a control answer to the waiting caller, and
 * sc->evMtx, a leaf lock never held with another, only to queue an event
 * (cywfm_events.c).  The card interrupt (cywfm_cardintr.c) takes sc->pollMtx
 * inside the controller's slot lock, so the poll thread takes the slot lock
 * only with no lock held.  sc->txMtx (cywfm_ifnet.c) is a leaf lock too: the
 * poll thread takes it to move a packet out of the transmit queue, also with
 * sc->pollMtx held, and nothing is taken under it. cywfmRecMtx
 * (cywfm_recover.c) is a leaf lock as well: it guards the recovery state
 * (armed, noted, running, cancel, restarts, the fault text), it is never held
 * together with another lock and never across a thread start, cywfmStop(),
 * cywfmStart() or a notification, and it lives as long as the module image,
 * like cywfmLifeSx.  The poll thread takes it only inside
 * cywfmRecoverRequest(), with no other lock held, after the last round and
 * before it clears sc->pollTd. cywfmWlIoMtx (cywfm_wlan.c) is a leaf lock too:
 * it guards the ioctl gate of the vaps (cywfm_wlgate.c), which counts the
 * ioctls inside the wrapper of cywfm_keys.c.  The wrapper takes it, with no
 * driver lock held, only to enter and to leave (it can be called under a
 * kernel sx, e.g. if_addmulti); cywfmWlVapDelete() takes it, with no driver
 * lock held (cywfmWlSx is released before), to close the gate and to wait for
 * the calls inside.  That wait runs under ifnet_detach_sxlock held exclusive
 * (net/if_clone.c), so nothing inside the gate may take ifnet_detach_sxlock,
 * and an unbounded wait blocks every if_detach and vmove in the system
 * meanwhile.  It is never held with another driver lock, and its only sleep
 * is msleep() on itself.  The poll thread never takes it.  It lives as long
 * as the module image (MTX_SYSINIT), like cywfmLifeSx.  cywfmSaeMtx
 * (cywfm_sae.c) is a leaf lock too: it guards the state machine, the copy of
 * the join, the record ring, the sequence number and the in-flight flag of
 * external SAE (cywfm_wlsae.h).  It is never held with another driver lock
 * and never across a firmware command, copyin(), copyout(), malloc() or
 * rt_ieee80211msg(); its only sleep is msleep() on itself while the leave of
 * a join waits for a command in flight.  The event task, the ioctl wrapper
 * (inside the vap gate, with no driver lock held), net80211's task (the
 * arming at a join and the leave), cywfmSaeReset() and cywfmSaeStop() take
 * it; the poll thread never does.  It lives as long as the module image
 * (MTX_SYSINIT), like cywfmWlIoMtx.
 * Above all of them, the sysctl handlers hold the
 * lifetime gate (cywfmLifeSx in cywfm.c) shared, so that these locks exist
 * while they use them; this thread never takes the gate.
 *
 * Firmware commands come from other threads (load, sysctl) through
 * cywfmCtlCall(), which fills the control slot and wakes this thread.
 * When the thread ends, for a stop or after failed polls, it wakes the
 * callers; they return ENXIO.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/kthread.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include "cywfm_chip.h"
#include "cywfm_fault.h"
#include "cywfm_glom.h"
#include "cywfm_recover.h"
#include "cywfm_sdpcm.h"
#include "cywfm_var.h"

#define	CYWFM_POLL_MS_MAX	1000
#define	CYWFM_MBOX_LOG		8	/* mailbox words logged */
#define	CYWFM_TX_WINDOW_INIT	1	/* one credit until the chip says */

static u_int	cywfmMboxLogged;	/* zero again at each load, cywfmPollReset() */
static int	cywfmPollMs = 10;
static int	cywfmPollTxMs = 1;
static int	cywfmPolling;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, poll_ms, CTLFLAG_RWTUN, &cywfmPollMs, 0,
    "Interval of the poll thread, ms (1-1000)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, poll_tx_ms, CTLFLAG_RWTUN, &cywfmPollTxMs,
    0, "Interval while packets wait for a credit, ms (0: poll_ms)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, tx_waits, CTLFLAG_RD, &cywfmSc.txWaits, 0,
    "Polls that ended with packets waiting for a credit");
SYSCTL_INT(_hw_cywfm, OID_AUTO, polling, CTLFLAG_RD, &cywfmPolling, 0,
    "Poll thread running");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, polls, CTLFLAG_RD, &cywfmSc.polls, 0,
    "Polls done");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, poll_us, CTLFLAG_RD, &cywfmSc.pollUs, 0,
    "Duration of the last poll, us");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_rtt_us, CTLFLAG_RD, &cywfmSc.ctlRttUs,
    0, "Last control frame sent until the next one received, us");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_control, CTLFLAG_RD,
    &cywfmSc.rxChan[CYWFM_SDPCM_CHAN_CONTROL], 0, "Control frames received");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_event, CTLFLAG_RD,
    &cywfmSc.rxChan[CYWFM_SDPCM_CHAN_EVENT], 0, "Event frames received");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_data, CTLFLAG_RD,
    &cywfmSc.rxChan[CYWFM_SDPCM_CHAN_DATA], 0, "Data frames received");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_glom, CTLFLAG_RD,
    &cywfmSc.rxChan[CYWFM_SDPCM_CHAN_GLOM], 0,
    "Frames on the aggregate channel (dropped unless glom_rx is 1)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_other, CTLFLAG_RD, &cywfmSc.rxOther, 0,
    "Frames on other channels");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_errors, CTLFLAG_RD, &cywfmSc.rxErrors,
    0, "Frames refused or not read");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_bad_seq, CTLFLAG_RD, &cywfmSc.rxBadSeq,
    0, "Frames with an unexpected sequence number");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_seq_early, CTLFLAG_RD,
    &cywfmSc.rxSeqEarly, 0, "Frames that came ahead of their turn");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_seq_lost, CTLFLAG_RD,
    &cywfmSc.rxSeqLost, 0, "Sequence numbers never received, summed");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_seq_back, CTLFLAG_RD,
    &cywfmSc.rxSeqBack, 0, "Frames with a sequence number seen before");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_seq_shared, CTLFLAG_RD,
    &cywfmSc.rxSeqShared, 0,
    "Frames sharing the number of an early frame on another channel");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_seq_overflow, CTLFLAG_RD,
    &cywfmSc.rxSeqOverflow, 0,
    "Control frames ahead of their turn with no room to hold them");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, tx_frames, CTLFLAG_RD, &cywfmSc.txFrames,
    0, "Frames sent");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, mailbox, CTLFLAG_RD, &cywfmSc.mailbox, 0,
    "Last mailbox word from the firmware");

/* cywfmInit(): the log budget of a new load. */
void
cywfmPollReset(void)
{

	cywfmMboxLogged = 0;
}

/* Read the firmware's mailbox word and acknowledge it. */
static int
cywfmMailbox(struct cywfmSoftc *sc)
{
	uint32_t base = sc->sdioCore->base, data;
	uint8_t fcMask;
	int error;

	error = cywfmBpRead32(sc, base + CYWFM_SDIOD_TOHOSTMBOXDATA, &data);
	if (error == 0)
		error = cywfmBpWrite32(sc, base + CYWFM_SDIOD_TOSBMBOX,
		    CYWFM_SMB_INT_ACK);
	if (error != 0)
		return (error);
	sc->mailbox = data;
	if (cywfmMboxLogged < CYWFM_MBOX_LOG || cywfmDebug) {
		if (cywfmMboxLogged < CYWFM_MBOX_LOG)
			cywfmMboxLogged++;
		printf("cywfm: mailbox %#x\n", data);
	}
	if (cywfmDataMboxFc(data, &fcMask))
		cywfmFlowSet(sc, fcMask);
	if ((data & CYWFM_HMB_DATA_FWHALT) != 0 && !sc->fwHalted) {
		sc->fwHalted = true;
		printf("cywfm: the firmware reports a halt (trap)\n");
	}
	return (0);
}

/* One round: status, mailbox, frames, control slot, data. */
static int
cywfmPollOnce(struct cywfmSoftc *sc)
{
	uint32_t base = sc->sdioCore->base, status;
	int error, rxError, txError;
	bool more;

	error = cywfmBpRead32(sc, base + CYWFM_SDIOD_INTSTATUS, &status);
	if (error != 0)
		return (error);
	status &= CYWFM_SDIOD_HOSTINTS;
	if (status != 0) {
		/* Write 1 to clear, before acting, so nothing new is lost. */
		error = cywfmBpWrite32(sc, base + CYWFM_SDIOD_INTSTATUS,
		    status);
		if (error != 0)
			return (error);
		if (cywfmDebug)
			printf("cywfm: interrupt status %#x\n", status);
	}
	if ((status & CYWFM_SDIOD_INT_HOST) != 0) {
		error = cywfmMailbox(sc);
		if (error != 0)
			return (error);
	}
	/* A bus error in the frames fails the round, after the sends. */
	rxError = 0;
	if ((status & CYWFM_SDIOD_INT_FRAME) != 0 || sc->rxMore) {
		rxError = cywfmRxDrain(sc, &more);
		sc->rxMore = more;
	}
	txError = cywfmTxControl(sc);
	if (txError != 0)
		return (txError);
	txError = cywfmTxData(sc);
	return (txError != 0 ? txError : rxError);
}

/* Frames taken from the chip, all channels: rx_control to rx_other. */
static u_int
cywfmPollFramesTaken(const struct cywfmSoftc *sc)
{
	u_int n, taken;

	taken = sc->rxOther;
	for (n = 0; n < nitems(sc->rxChan); n++)
		taken += sc->rxChan[n];
	return (taken);
}

/* ms as ticks, rounded up; ms is kept within lo and the largest interval. */
static int
cywfmPollTicks(int ms, int lo)
{

	ms = MIN(MAX(ms, lo), CYWFM_POLL_MS_MAX);
	return ((ms * hz + 999) / 1000);
}

static void
cywfmPollThread(void *arg)
{
	struct cywfmSoftc *sc = arg;
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	struct cywfmTrapRec trapRec;
	const struct cywfmTrapRec *tr;
	enum cywfmFaultClass fault;
	sbintime_t start;
	unsigned int fcStallMs;
	int detail, error, wait;

	cywfmFaultReset(&sm);
	fault = CYWFM_FAULT_NONE;
	detail = 0;
	in.inject = CYWFM_FAULT_NONE;
	mtx_lock(&sc->pollMtx);
	while (!sc->pollStop) {
		mtx_unlock(&sc->pollMtx);
		start = sbinuptime();
		/* Bus sleep: wake first, or leave a sleeping chip be. */
		error = cywfmBusSleepBefore(sc);
		if (error == 0) {
			error = cywfmPollOnce(sc);
			cywfmBusSleepAfter(sc, error);
		} else if (error == EJUSTRETURN)
			error = 0;
		sc->pollUs = (u_int)sbttous(sbinuptime() - start);
		sc->polls++;
		cywfmCardIntrRearm(sc);		/* no lock held */
		fcStallMs = cywfmFcGuardPoll(sc);	/* no lock held */
		in.pollError = error;
		in.stuck = cywfmRequestStuck(sc);
		in.framesTaken = cywfmPollFramesTaken(sc);
		in.framesRefused = sc->rxErrors;
		in.fcStallMs = fcStallMs;
		in.inject = cywfmRecoverInjected();
		mtx_lock(&sc->pollMtx);
		cywfmChipStateServe(sc);
		in.fwHalted = sc->fwHalted;
		in.ctlTimeouts = sc->ctlTimeouts;
		mtx_unlock(&sc->pollMtx);
		/* The decision is arithmetic on this thread's own state. */
		fault = cywfmFaultStep(&sm, &in, &detail);
		/* A real trap: the mailbox word is the only detail so far. */
		if (fault == CYWFM_FAULT_TRAP && in.inject != fault)
			detail = (int)sc->mailbox;
		mtx_lock(&sc->pollMtx);
		if (fault != CYWFM_FAULT_NONE) {
			/* Callers get ENXIO now, not after the record read. */
			sc->pollEnding = true;
			wakeup(&sc->ctlDone);
			wakeup(&sc->ctlBusy);
			break;
		}
		wait = cywfmTxWait(sc, cywfmPollTicks(cywfmPollMs, 1),
		    cywfmPollTicks(cywfmPollTxMs, 0));
		wait = cywfmBusSleepWait(sc, wait);
		if (!sc->pollStop)
			cywfmCardIntrSleep(sc, wait);
	}
	mtx_unlock(&sc->pollMtx);
	cywfmBusSleepExit(sc);		/* awake for the shut-down */
	if (fault != CYWFM_FAULT_NONE) {
		/*
		 * No lock held, sc->pollTd still set: cywfmStop() waits for
		 * this thread, so nothing below runs after the module could
		 * be unloaded.  The trap record only for a real trap, and
		 * not when a request is already stuck in the controller.
		 */
		tr = NULL;
		if (fault == CYWFM_FAULT_TRAP && in.inject != fault &&
		    !cywfmRequestStuck(sc)) {
			(void)cywfmTrapRead(sc, &trapRec);
			if (trapRec.trap || trapRec.assert)
				tr = &trapRec;
		}
		/* A read that left a request in the controller: stuck. */
		if (cywfmRequestStuck(sc)) {
			fault = CYWFM_FAULT_STUCK;
			detail = 0;
			tr = NULL;
		}
		cywfmRecoverRequest(sc, fault, detail, tr);
	}
	mtx_lock(&sc->pollMtx);
	cywfmPolling = 0;
	sc->pollTd = NULL;
	wakeup(&sc->pollTd);
	wakeup(&sc->ctlDone);		/* callers of cywfmCtlCall() */
	wakeup(&sc->ctlBusy);
	mtx_unlock(&sc->pollMtx);
	kthread_exit();
}

/* Start the poll thread with an empty control slot. */
int
cywfmPollStart(struct cywfmSoftc *sc)
{
	int error;

	/* The bus layer says why not, if not. */
	if (!sc->bus->pollAllowed(sc))
		return (EOPNOTSUPP);
	cywfmBusSleepSetUp(sc);		/* nothing without bus_sleep */
	sc->txSeq = 0;
	sc->txWaits = 0;
	sc->txWindow = CYWFM_TX_WINDOW_INIT;
	sc->fcMask = 0;
	memset(&sc->rxSeq, 0, sizeof(sc->rxSeq));
	memset(&sc->rxSeqRing, 0, sizeof(sc->rxSeqRing));
	sc->rxGlomSubs = 0;
	sc->rxMore = false;
	cywfmGlomRxStart();
	mtx_lock(&sc->pollMtx);
	sc->ctlTxLen = 0;
	sc->pollStop = false;
	sc->pollEnding = false;
	cywfmPolling = 1;
	mtx_unlock(&sc->pollMtx);
	cywfmCardIntrStart(sc);		/* the bus is still the caller's */
	error = kthread_add(cywfmPollThread, sc, NULL, &sc->pollTd, 0, 0,
	    "cywfm poll");
	if (error != 0) {
		sc->pollTd = NULL;
		cywfmPolling = 0;
		cywfmCardIntrStop(sc);
		printf("cywfm: no poll thread (error %d)\n", error);
		return (error);
	}
	printf("cywfm: polling every %d ms\n", cywfmPollMs);
	return (0);
}

/*
 * Stop the poll thread and wait until it and every caller of
 * cywfmCtlCall() are gone.
 */
void
cywfmPollStop(struct cywfmSoftc *sc)
{
	bool ran;

	mtx_lock(&sc->pollMtx);
	ran = sc->pollTd != NULL;
	sc->pollStop = true;
	wakeup(&sc->pollStop);
	wakeup(&sc->ctlDone);
	wakeup(&sc->ctlBusy);
	while (sc->pollTd != NULL)
		(void)msleep(&sc->pollTd, &sc->pollMtx, 0, "cywfmps", 0);
	while (sc->ctlBusy)
		(void)msleep(&sc->ctlBusy, &sc->pollMtx, 0, "cywfmpc", 0);
	mtx_unlock(&sc->pollMtx);
	cywfmCardIntrStop(sc);		/* the thread is gone */
	/*
	 * After its wakeup the thread still runs the few instructions up
	 * to kthread_exit() in this module; give them a tick before the
	 * module can go.
	 */
	if (ran)
		pause("cywfmpx", 1);
	cywfmGlomRxStop();
}
