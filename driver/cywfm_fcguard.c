/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: flow control stall guard, the kernel side (decision in
 * cywfm_fcstall.c, rules in cywfm_fcstall.h).
 *
 * The poll thread calls cywfmFcGuardPoll() once per round with no lock
 * held.  It reads the primary interface's state, port and queue length
 * under sc->txMtx, the mask it owns itself, and feeds the decision.
 * When the decision fires it logs one line, counts hw.cywfm.fc_stalls and
 * queues the recovery on the event task's queue (sc->evTq), under
 * sc->evMtx and only while sc->evOpen: unload closes that queue before
 * net80211 goes, and cywfmEvStop() drains the recovery with it.
 *
 * Recovery: the station leaves RUN for SCAN, as for a firmware link
 * down event (cywfm_assoc.c): the module sends the disassociation,
 * net80211 reports it on the routing socket and wpa_supplicant joins
 * again.  On the Pi 4 a new join released the firmware at once; reading
 * assoc_info again is not tried, because it was read in that join too
 * and in 10b it prevented the stall at the join rather than ending one.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/limits.h>
#include <sys/lock.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <sys/time.h>

#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_data.h"
#include "cywfm_fcstall.h"
#include "cywfm_var.h"

#define	CYWFM_FC_DATA_PRIO	0	/* as the data path sends */

static int		cywfmFcStallMs = CYWFM_FC_STALL_MS;
static struct cywfmFcStall cywfmFcStallState;	/* poll thread only */
static struct task	cywfmFcStallTask;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, fc_stall_ms, CTLFLAG_RWTUN, &cywfmFcStallMs,
    0, "Re-join after flow control held queued data this long, ms (0: off)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, fc_stalls, CTLFLAG_RD, &cywfmSc.fcStalls, 0,
    "Re-joins started by the flow control stall guard");

/* From the event task: the station leaves RUN, wpa_supplicant re-joins. */
static void
cywfmFcStallRecover(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct ieee80211vap *vap;

	vap = cywfmWlVapHold(sc);
	if (vap != NULL && vap->iv_opmode == IEEE80211_M_STA &&
	    vap->iv_state == IEEE80211_S_RUN) {
		printf("cywfm: link lost: flow control stall\n");
		cywfmIfNote(sc, CYWFM_IF_PRIMARY, "at the stall", 0);
		ieee80211_new_state(vap, IEEE80211_S_SCAN, 0);
	}
	cywfmWlVapRelease(sc);
}

/* From cywfmEvStart(), before the poll thread exists. */
void
cywfmFcGuardStart(struct cywfmSoftc *sc)
{

	TASK_INIT(&cywfmFcStallTask, 0, cywfmFcStallRecover, sc);
	cywfmFcStallReset(&cywfmFcStallState);
	sc->fcStalls = 0;
}

/* From cywfmEvStop(), after the queue closed and before it is freed. */
void
cywfmFcGuardDrain(struct cywfmSoftc *sc)
{

	taskqueue_drain(sc->evTq, &cywfmFcStallTask);
}

/*
 * One round of the poll thread, no lock held.  Returns 0, or the
 * milliseconds of a stall that outlived the guard's own re-join: then it
 * queues no re-join, counts no fc_stalls and logs nothing, since the
 * caller's fault line follows (docs/error-recovery.md).  It reads the
 * port state also while a re-join waits for its first frame, so that the
 * mark is taken even while the data flows.
 */
unsigned int
cywfmFcGuardPoll(struct cywfmSoftc *sc)
{
	struct cywfmFcStallIn in;
	struct cywfmIf *ifc = &sc->ifs[CYWFM_IF_PRIMARY];
	uint64_t heldMs;

	in.boundMs = cywfmFcStallMs > 0 ? (unsigned int)cywfmFcStallMs : 0;
	in.fcMask = sc->fcMask;
	in.dataBit = (uint8_t)(1u << cywfmDataPrec(CYWFM_FC_DATA_PRIO));
	in.nowMs = (uint64_t)sbttoms(getsbinuptime());
	in.staRun = false;
	in.queued = 0;
	in.portOpen = false;
	in.rxPackets = sc->dataStats.rxPackets;
	if (in.boundMs != 0 && ((in.fcMask & in.dataBit) != 0 ||
	    cywfmFcStallState.rejoined)) {
		mtx_lock(&sc->txMtx);
		in.staRun = ifc->ifRunning && ifc->vap != NULL &&
		    ifc->vap->iv_opmode == IEEE80211_M_STA;
		in.portOpen = ifc->portOpen;
		in.queued = (unsigned int)mbufq_len(&ifc->txQ);
		mtx_unlock(&sc->txMtx);
	}
	switch (cywfmFcStallStep(&cywfmFcStallState, &in)) {
	case CYWFM_FC_STALL_NONE:
		return (0);
	case CYWFM_FC_STALL_GIVE_UP:
		heldMs = cywfmFcStallHeldMs(&cywfmFcStallState, in.nowMs);
		return (heldMs > UINT_MAX ? UINT_MAX : (unsigned int)heldMs);
	case CYWFM_FC_STALL_REJOIN:
		break;
	}
	sc->fcStalls++;
	printf("cywfm: flow control stall: mask %#x for %ju ms with %u "
	    "packets queued, tx %ju rx %ju, flow stops %u starts %u; "
	    "re-joining (stall %u)\n", in.fcMask,
	    (uintmax_t)cywfmFcStallHeldMs(&cywfmFcStallState, in.nowMs),
	    in.queued, (uintmax_t)sc->dataStats.txPackets,
	    (uintmax_t)sc->dataStats.rxPackets, sc->dataStats.flowStops,
	    sc->dataStats.flowStarts, sc->fcStalls);
	mtx_lock(&sc->evMtx);
	if (sc->evOpen && sc->evTq != NULL)
		taskqueue_enqueue(sc->evTq, &cywfmFcStallTask);
	mtx_unlock(&sc->evMtx);
	return (0);
}
