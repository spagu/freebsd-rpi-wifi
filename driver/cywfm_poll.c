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
 * sc->evMtx, a leaf lock never held with another, only to queue an
 * event (cywfm_events.c).  The card interrupt (cywfm_cardintr.c) takes
 * sc->pollMtx inside the controller's slot lock, so the poll thread
 * takes the slot lock only with no lock held.  sc->txMtx (cywfm_ifnet.c) is a leaf lock
 * too: the poll thread takes it to move a packet out of the transmit
 * queue, also with sc->pollMtx held, and nothing is taken under it.
 * Above all of them, the sysctl handlers hold the lifetime gate
 * (cywfmLifeSx in cywfm.c, T29i) shared, so that these locks exist while
 * they use them; this thread never takes the gate.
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
#include "cywfm_glom.h"
#include "cywfm_sdpcm.h"
#include "cywfm_var.h"

#define	CYWFM_POLL_MAX_ERRORS	10	/* failed polls in a row */
#define	CYWFM_POLL_MS_MAX	1000
#define	CYWFM_MBOX_LOG		8	/* mailbox words logged */
#define	CYWFM_TX_WINDOW_INIT	1	/* one credit until the chip says */

static u_int	cywfmMboxLogged;	/* zero again at each load */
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
SYSCTL_UINT(_hw_cywfm, OID_AUTO, tx_frames, CTLFLAG_RD, &cywfmSc.txFrames,
    0, "Frames sent");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, mailbox, CTLFLAG_RD, &cywfmSc.mailbox, 0,
    "Last mailbox word from the firmware");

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
	int error;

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
	if ((status & CYWFM_SDIOD_INT_FRAME) != 0 || sc->rxMore)
		sc->rxMore = cywfmRxDrain(sc);
	error = cywfmTxControl(sc);
	if (error != 0)
		return (error);
	return (cywfmTxData(sc));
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
	sbintime_t start;
	int error, errors, wait;

	errors = 0;
	mtx_lock(&sc->pollMtx);
	while (!sc->pollStop) {
		mtx_unlock(&sc->pollMtx);
		start = sbinuptime();
		/* Bus sleep (T58): wake first, or leave a sleeping chip be. */
		error = cywfmBusSleepBefore(sc);
		if (error == 0) {
			error = cywfmPollOnce(sc);
			cywfmBusSleepAfter(sc, error);
		} else if (error == EJUSTRETURN)
			error = 0;
		if (error != 0)
			errors++;
		else
			errors = 0;
		sc->pollUs = (u_int)sbttous(sbinuptime() - start);
		sc->polls++;
		cywfmCardIntrRearm(sc);		/* no lock held, T55 */
		cywfmFcGuardPoll(sc);		/* no lock held */
		if (cywfmRequestStuck(sc))
			errors = CYWFM_POLL_MAX_ERRORS;
		mtx_lock(&sc->pollMtx);
		cywfmChipStateServe(sc);
		if (errors == CYWFM_POLL_MAX_ERRORS) {
			printf("cywfm: polling stopped after %d failed polls\n",
			    errors);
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
	cywfmBusSleepSetUp(sc);		/* T58; nothing without bus_sleep */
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
	cywfmCardIntrStop(sc);		/* the thread is gone, T55 */
	/*
	 * After its wakeup the thread still runs the few instructions up
	 * to kthread_exit() in this module; give them a tick before the
	 * module can go.
	 */
	if (ran)
		pause("cywfmpx", 1);
	cywfmGlomRxStop();
}
