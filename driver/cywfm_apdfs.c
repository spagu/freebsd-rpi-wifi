/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point on a radar (DFS) channel, following the firmware
 * (docs/hostap-dfs.md).
 *
 * The firmware owns the channel availability check (CAC), radar
 * detection, the non-occupancy list and any channel move; net80211 is
 * not told about DFS (no IEEE80211_C_DFS, no CAC state, no
 * IEEE80211_CHAN_DFS flag).  The driver only follows:
 *
 * - cywfmApDfsPrepare() (cywfm_apdfsprep.c, so is Down), before the plan
 *   of every start: the firmware's marks; a radar start closes the gate.  A
 *   hostap vap's gate opens after its start only when that start was
 *   not a radar one (cywfmApDfsGateFree(), cywfm_wlstate.c);
 * - cywfmApDfsBegin(), after a radar start: state CAC, the poll task
 *   reads "dfs_status" at once and then once a second
 *   (cywfmWlDfsStep()); the gate opens when the firmware reports the
 *   channel in service.  Only the firmware's answer that it does not
 *   know the variable counts as "no status"; a timeout, another error or
 *   a short answer keeps the gate closed until a later read or the limit;
 * - a stop: the poll task (status left service, CSA, out of channel,
 *   the CAC limit hw.cywfm.ap_cac_max) or the event task (DFS_AP_STOP,
 *   CSA_COMPLETE_IND and every other BSS-down event, cywfmApDfsDown())
 *   closes the gate first, synchronously, then moves the vap to INIT;
 *   the BSS stop follows from net80211's state change (cywfm_ap.c).
 *   DFS_AP_RESUME is logged only: no automatic restart.  "stopped" stays
 *   in hw.cywfm.ap_dfs_state until the next start.
 *
 * Context: Prepare, Begin and End in net80211's task, com lock not
 * held; the poll on taskqueue_thread; Down in the event task.  The
 * state is an atomic.  The poll keeps the BSS generation it read at its
 * top and acts, under the com lock, only while that generation is up
 * and by a compare-and-set from the state it loaded; Down changes the
 * state under the com lock too; End cancels and drains the poll.  Multi-vap:
 * also beside a station, on the access point's interface.  Compiled,
 * never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <sys/time.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_ap.h"
#include "cywfm_wlif.h"

SYSCTL_DECL(_hw_cywfm);
static int	cywfmApCacMax = 660;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_cac_max, CTLFLAG_RWTUN, &cywfmApCacMax,
    0, "Access point: s a radar start may wait for service, 0: no limit");
u_int		cywfmApDfsStops;	/* also cywfm_apdfsprep.c */
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_dfs_stops, CTLFLAG_RD, &cywfmApDfsStops,
    0, "Access point: BSS stops on a radar channel (reason in the log)");

u_int		cywfmApDfsSt;		/* enum cywfmWlDfsState, atomic */
static u_int	cywfmApDfsGen;		/* BSS generation of the radar start */
static u_int	cywfmApDfsFirstGen;	/* generation read once already */
static uint16_t	cywfmApDfsCs;		/* its chanspec */
static sbintime_t cywfmApDfsT0;
static int	cywfmApDfsLast;		/* last firmware state logged */
static struct timeout_task cywfmApDfsTask;

static int
cywfmApDfsStateSysctl(SYSCTL_HANDLER_ARGS)
{
	char name[16];

	strlcpy(name, cywfmWlDfsStateName(atomic_load_acq_int(&cywfmApDfsSt)),
	    sizeof(name));
	return (sysctl_handle_string(oidp, name, sizeof(name), req));
}
SYSCTL_PROC(_hw_cywfm, OID_AUTO, ap_dfs_state, CTLTYPE_STRING | CTLFLAG_RD |
    CTLFLAG_MPSAFE, NULL, 0, cywfmApDfsStateSysctl, "A",
    "Access point on a radar channel: none, cac, service, stopped");

/* The state while the poll runs; false once stopped or none. */
static bool
cywfmApDfsActive(void)
{
	u_int st = atomic_load_acq_int(&cywfmApDfsSt);

	return (st == CYWFM_WL_DFSST_CAC || st == CYWFM_WL_DFSST_SERVICE);
}

/* After a radar start took: CAC, and the first poll at once. */
void
cywfmApDfsBegin(struct cywfmSoftc *sc __unused, u_int gen, uint16_t cs)
{

	cywfmApDfsCs = cs;
	cywfmApDfsT0 = sbinuptime();
	cywfmApDfsLast = CYWFM_WL_DFS_UNREAD - 1;
	atomic_store_rel_int(&cywfmApDfsGen, gen);
	atomic_store_rel_int(&cywfmApDfsSt, CYWFM_WL_DFSST_CAC);
	printf("cywfm: ap: DFS: chanspec 0x%04x is a radar channel: the data "
	    "gate stays closed until the firmware reports it in service\n",
	    cs);
	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmApDfsTask, 0);
}

/*
 * From the BSS stop (cywfm_ap.c), no lock held: the poll ends and has
 * ended on return; a stopped state stays for the sysctl.
 */
void
cywfmApDfsEnd(void)
{

	if (atomic_cmpset_int(&cywfmApDfsSt, CYWFM_WL_DFSST_CAC,
	    CYWFM_WL_DFSST_NONE) == 0)
		(void)atomic_cmpset_int(&cywfmApDfsSt, CYWFM_WL_DFSST_SERVICE,
		    CYWFM_WL_DFSST_NONE);
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmApDfsTask,
	    NULL);
	taskqueue_drain_timeout(taskqueue_thread, &cywfmApDfsTask);
}

/*
 * Com lock held: the poll's open or stop for generation gen, the state
 * from -> to by compare-and-set.  False, nothing changed, when that BSS
 * is gone or replaced, the vap (for an open) not in RUN yet, or End or
 * Down changed the state first.
 */
static bool
cywfmApDfsAct(struct cywfmSoftc *sc, struct ieee80211vap *vap, u_int gen,
    u_int from, enum cywfmWlDfsState to, enum cywfmWlDfsAct act)
{
	bool up;

	IEEE80211_LOCK_ASSERT(vap->iv_ic);
	if (cywfmApGen(&up) != gen || !up || (act == CYWFM_WL_DFSACT_OPEN &&
	    vap->iv_state != IEEE80211_S_RUN) ||
	    atomic_cmpset_int(&cywfmApDfsSt, from, to) == 0)
		return (false);
	cywfmIfSetRunning(sc, vap, act == CYWFM_WL_DFSACT_OPEN, false);
	if (act == CYWFM_WL_DFSACT_STOP)
		(void)ieee80211_new_state_locked(vap, IEEE80211_S_INIT, -1);
	return (true);
}

/* The log of an open or stop that took; may sleep, no com lock. */
static void
cywfmApDfsSay(struct cywfmSoftc *sc, struct ieee80211vap *vap,
    enum cywfmWlDfsAct act, int fw, u_int el)
{

	if (act == CYWFM_WL_DFSACT_OPEN) {
		printf("cywfm: ap: DFS: the firmware reports the channel in "
		    "service after %u s: data gate open\n", el);
		return;
	}
	cywfmApDfsStops++;
	printf("cywfm: ap: DFS: dfs_status state %d after %u s (limit %d s): "
	    "BSS stopped, %s to INIT; no automatic restart\n", fw, el,
	    cywfmApCacMax, if_name(vap->iv_ifp));
	cywfmWideApCheck(sc, cywfmApLocIf(), cywfmApDfsCs);
}

/*
 * The firmware's state (cywfmWlDfsFwState()): EOPNOTSUPP is only the
 * firmware's "unsupported" (BCDC status -23, cywfm_bcdc.c).
 */
static int
cywfmApDfsRead(struct cywfmSoftc *sc)
{
	uint8_t buf[CYWFM_WL_DFS_STATUS_LEN];
	size_t len = 0;
	int error;

	error = cywfmVarGetIf(sc, cywfmApLocIf(), CYWFM_WLIF_PLAIN,
	    "dfs_status", NULL, 0, buf, sizeof(buf), &len);
	return (cywfmWlDfsFwState(error == 0, error == EOPNOTSUPP, buf, len));
}

/* The poll task: one status read, one step (docs/hostap-dfs.md). */
static void
cywfmApDfsPoll(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct ieee80211vap *vap;
	enum cywfmWlDfsState st;
	enum cywfmWlDfsAct act;
	u_int el, gen, from;
	bool up, first, took = false;
	int fw;

	gen = atomic_load_acq_int(&cywfmApDfsGen);
	from = atomic_load_acq_int(&cywfmApDfsSt);
	if ((from != CYWFM_WL_DFSST_CAC && from != CYWFM_WL_DFSST_SERVICE) ||
	    cywfmApGen(&up) != gen || !up)
		return;
	fw = cywfmApDfsRead(sc);
	el = (u_int)((sbinuptime() - cywfmApDfsT0) / SBT_1S);
	first = atomic_swap_int(&cywfmApDfsFirstGen, gen) != gen;
	st = (enum cywfmWlDfsState)from;
	act = cywfmWlDfsStep(&st, fw, first, el,
	    cywfmApCacMax > 0 ? (unsigned)cywfmApCacMax : 0);
	if (fw != cywfmApDfsLast)
		printf("cywfm: ap: DFS: dfs_status state %d%s at %u s\n", fw,
		    fw == CYWFM_WL_DFS_NONE ? " (unsupported by the firmware)" :
		    fw == CYWFM_WL_DFS_UNREAD ? " (not read)" : "", el);
	cywfmApDfsLast = fw;
	vap = cywfmWlVapHoldAp(sc);
	if (vap == NULL || vap->iv_opmode != IEEE80211_M_HOSTAP) {
		cywfmWlVapRelease(sc);
		return;
	}
	if (act != CYWFM_WL_DFSACT_KEEP) {
		IEEE80211_LOCK(vap->iv_ic);
		took = cywfmApDfsAct(sc, vap, gen, from, st, act);
		IEEE80211_UNLOCK(vap->iv_ic);
		if (took)
			cywfmApDfsSay(sc, vap, act, fw, el);
	}
	cywfmWlVapRelease(sc);
	/* A declined open stays in CAC and is tried again (wide review). */
	if (!(took && act == CYWFM_WL_DFSACT_STOP) && cywfmApDfsActive())
		taskqueue_enqueue_timeout(taskqueue_thread, &cywfmApDfsTask,
		    hz);
}

/* From cywfmApAttach(). */
void
cywfmApDfsAttach(struct cywfmSoftc *sc)
{

	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmApDfsTask, 0, cywfmApDfsPoll,
	    sc);
	atomic_store_rel_int(&cywfmApDfsSt, CYWFM_WL_DFSST_NONE);
	atomic_store_rel_int(&cywfmApDfsFirstGen, 0);
}

/* From cywfmApDetach(): every vap has gone. */
void
cywfmApDfsDetach(void)
{

	atomic_store_rel_int(&cywfmApDfsSt, CYWFM_WL_DFSST_NONE);
	taskqueue_drain_timeout(taskqueue_thread, &cywfmApDfsTask);
}
