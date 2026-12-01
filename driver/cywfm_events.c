/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: firmware events (iteration 7).
 *
 * The poll thread hands every event channel payload to cywfmEvInput(),
 * which decodes it (cywfm_event.c), puts it with all its data (a scan
 * result carries a whole BSS record) into a queue of CYWFM_EV_QLEN
 * entries and wakes the dispatch task.  The task runs in
 * its own thread, outside the poll path, so a handler may sleep and send
 * firmware commands later without stopping the frames it waits for.
 * The queue is under sc->evMtx, a leaf lock held only to copy an entry
 * in and to move the head; the task handles the oldest entry in place,
 * which stays counted, so the poll thread does not write into it.  A
 * full queue drops the event (hw.cywfm.ev_dropped).
 * What each event does is in cywfm_evhandlers.c.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/priority.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include "cywfm_event.h"
#include "cywfm_var.h"

#define	CYWFM_EV_DUMP_MAX	1024	/* bytes of a payload dumped */
#define	CYWFM_EV_DUMP_LINE	32
#define	CYWFM_EV_BAD_LOG	8	/* refused event frames logged */

static int	cywfmEvDump;
static u_int	cywfmEvBadLogged;	/* zero again at each cywfmInit() */

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, ev_dump, CTLFLAG_RWTUN, &cywfmEvDump, 0,
    "Dump this many more event frames in hex");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ev_frames, CTLFLAG_RD, &cywfmSc.evFrames,
    0, "Event frames received");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ev_bad, CTLFLAG_RD, &cywfmSc.evBad, 0,
    "Event frames the parser refused");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ev_dropped, CTLFLAG_RD, &cywfmSc.evDropped,
    0, "Events dropped, queue full");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ev_handled, CTLFLAG_RD, &cywfmSc.evHandled,
    0, "Events dispatched to a handler");

/* The dispatch task: take entries until the queue is empty. */
static void
cywfmEvTask(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	const struct cywfmEvQEntry *e;

	mtx_lock(&sc->evMtx);
	while (sc->evCount > 0) {
		e = &sc->evQ[sc->evHead];
		mtx_unlock(&sc->evMtx);
		cywfmEvDispatch(sc, e);
		mtx_lock(&sc->evMtx);
		sc->evHead = (sc->evHead + 1) % CYWFM_EV_QLEN;
		sc->evCount--;
	}
	mtx_unlock(&sc->evMtx);
}

static void
cywfmEvHexDump(const uint8_t *buf, size_t len)
{
	size_t off, n;

	printf("cywfm: event frame, %zu bytes:\n", len);
	len = MIN(len, CYWFM_EV_DUMP_MAX);
	for (off = 0; off < len; off += n) {
		n = MIN(len - off, CYWFM_EV_DUMP_LINE);
		printf("cywfm: ev %04zx: %*D\n", off, (int)n, buf + off, "");
	}
}

/* cywfmInit(): the log limit of a new load. */
void
cywfmEvReset(void)
{

	cywfmEvBadLogged = 0;
}

/* From the poll thread: a payload of the event channel. */
void
cywfmEvInput(struct cywfmSoftc *sc, const uint8_t *buf, size_t len)
{
	struct cywfmEvQEntry *e;
	enum cywfmEventResult res;
	struct cywfmEvent ev;

	sc->evFrames++;
	if (cywfmEvDump > 0) {
		cywfmEvDump--;
		cywfmEvHexDump(buf, len);
	}
	res = cywfmEventParse(buf, len, &ev);
	if (res != CYWFM_EVENT_OK) {
		sc->evBad++;
		if (cywfmEvBadLogged < CYWFM_EV_BAD_LOG || cywfmDebug) {
			if (cywfmEvBadLogged < CYWFM_EV_BAD_LOG)
				cywfmEvBadLogged++;
			printf("cywfm: event frame of %zu bytes refused: %s\n",
			    len, cywfmEventResultName(res));
		}
		return;
	}
	mtx_lock(&sc->evMtx);
	if (!sc->evOpen || sc->evCount == CYWFM_EV_QLEN) {
		sc->evDropped++;
		mtx_unlock(&sc->evMtx);
		return;
	}
	e = &sc->evQ[(sc->evHead + sc->evCount) % CYWFM_EV_QLEN];
	e->ev = ev;
	e->dataLen = MIN(ev.dataLen, sizeof(e->data));
	memcpy(e->data, buf + ev.dataOff, e->dataLen);
	sc->evCount++;
	taskqueue_enqueue(sc->evTq, &sc->evTask);
	mtx_unlock(&sc->evMtx);
}

/*
 * Start the dispatch task with an empty queue.  The task thread reads
 * the queue pointer through &sc->evTq when it starts, and the enqueue
 * callback reads it at every wakeup, so the pointer lives in the softc
 * and stays valid until the queue is freed; sc->evOpen says whether
 * events may be queued.
 */
int
cywfmEvStart(struct cywfmSoftc *sc)
{
	int error;

	TASK_INIT(&sc->evTask, 0, cywfmEvTask, sc);
	sc->evTq = taskqueue_create("cywfm ev", M_WAITOK,
	    taskqueue_thread_enqueue, &sc->evTq);
	error = taskqueue_start_threads(&sc->evTq, 1, PWAIT, "cywfm ev");
	if (error != 0) {
		taskqueue_free(sc->evTq);
		sc->evTq = NULL;
		printf("cywfm: no event thread (error %d)\n", error);
		return (error);
	}
	mtx_lock(&sc->evMtx);
	sc->evHead = sc->evCount = 0;
	sc->evOpen = true;
	sc->evIfOn = false;		/* until a second interface (T54) */
	mtx_unlock(&sc->evMtx);
	cywfmFcGuardStart(sc);		/* its recovery runs on this queue */
	return (0);
}

/*
 * Close the queue, run what is queued, end the task.  Unload calls this
 * before net80211 detaches and the poll thread stops: the poll thread
 * checks sc->evOpen under sc->evMtx and queues nothing more, neither an
 * event nor the stall guard's recovery (cywfm_fcguard.c).
 */
void
cywfmEvStop(struct cywfmSoftc *sc)
{

	mtx_lock(&sc->evMtx);
	sc->evOpen = false;
	mtx_unlock(&sc->evMtx);
	if (sc->evTq == NULL)
		return;
	taskqueue_drain(sc->evTq, &sc->evTask);
	cywfmFcGuardDrain(sc);
	taskqueue_free(sc->evTq);
	sc->evTq = NULL;
}
