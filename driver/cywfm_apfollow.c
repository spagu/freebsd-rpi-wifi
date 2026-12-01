/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the access point of the second interface follows the station
 * (multi-vap step 4; docs/multi-vap.md sections 1.5 and 3.3 items 3-4).
 *
 * One radio, one channel: the access point runs on the station's.  What
 * the firmware does to a running access point when the station joins on
 * another channel is unverified (probe B7), so the driver does not
 * leave it to the firmware:
 *
 * - join rules (cywfmApJoinRules(), from the station join in
 *   cywfm_assoc.c): while a second interface exists, no DOWN, SET_INFRA
 *   or UP (they act on the whole radio), PM 0 and roam_off 1 (a sleeping
 *   or roaming station radio would leave the access point's clients);
 *   a join on a channel other than the running BSS's stops that BSS
 *   first, inline (cywfmApStopNow());
 * - the follow check (a task queued when the station reaches RUN): the
 *   chanspec of both bsscfgs is read and logged; if the access point vap
 *   is in RUN and its BSS is stopped or on another channel, the access
 *   point goes INIT and then SCAN, which net80211 turns into RUN on the
 *   station's channel (ieee80211_proto.c 2801-2812 of 15.1: another vap
 *   runs, a hostap vap goes RUN; hostap INIT -> RUN creates the BSS on
 *   ic_curchan, ieee80211_hostap.c 266-273).  Its clients associate
 *   again: there is no channel switch announcement;
 * - a join that stopped the BSS and ends without RUN (the station goes
 *   to SCAN or INIT) queues the same task, which restarts the BSS on its
 *   own channel with a RUN -> RUN (INIT and SCAN would wait for the
 *   scanning station, ieee80211_proto.c 2788-2799).  With ap2_follow 0 a
 *   join does not stop the BSS, so nothing leaves it dark.
 *
 * Live tunables, so that the owner's board run can try the variants the
 * design leaves open: hw.cywfm.ap2_absorb (the park absorption of
 * cywfm_wlstate.c), ap2_follow, ap2_stop_on_move, ap2_sta_override.
 * Every decision is logged with its reason.
 *
 * Context and locking: the join rules run in net80211's task with the
 * com lock not held (cywfmAssocNewState() dropped it); the follow task
 * on taskqueue_thread holds both vaps with cywfmWlVapsHold() (cywfmWlSx
 * shared), sends its reads with no other lock, then takes the com lock
 * for the check and the state changes: the order cywfmWlSx, com lock.
 * Compiled, never run on a board.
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

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_wlchan.h"
#include "cywfm_wlif.h"
#include "cywfm_wlvap.h"

SYSCTL_DECL(_hw_cywfm);
static int	cywfmAp2Absorb = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap2_absorb, CTLFLAG_RWTUN, &cywfmAp2Absorb,
    0, "Second interface: 1: absorb net80211's parking of a vap when the "
    "other scans; 0: stock net80211 (the access point restarts)");
static int	cywfmAp2Follow = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap2_follow, CTLFLAG_RWTUN, &cywfmAp2Follow,
    0, "Second interface: 1: restart the access point on the station's "
    "channel after a station join (on its own after a failed one); 0: "
    "leave it, and a join does not stop it");
static int	cywfmAp2StopOnMove = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap2_stop_on_move, CTLFLAG_RWTUN,
    &cywfmAp2StopOnMove, 0, "Second interface: 1: stop the access point "
    "before a station join on another channel; 0: leave it to the firmware");
static int	cywfmAp2StaOverride = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap2_sta_override, CTLFLAG_RWTUN,
    &cywfmAp2StaOverride, 0, "Second interface: 1: station joins send PM 0 "
    "and roam_off 1 whatever hw.cywfm.pm and roam_off say");
static u_int	cywfmAp2Follows, cywfmAp2Restores;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap2_follows, CTLFLAG_RD, &cywfmAp2Follows,
    0, "Second interface: access point restarts on the station's channel");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap2_restores, CTLFLAG_RD, &cywfmAp2Restores,
    0, "Second interface: access point restarts on its own channel after "
    "a station join that did not reach RUN");

static struct task cywfmApFollowTask;

/* hw.cywfm.ap2_absorb; the iv_newstate wrapper, any context. */
bool
cywfmApFollowAbsorb(void)
{

	return (cywfmAp2Absorb != 0);
}

/* The station reached RUN; com lock held, only queues. */
void
cywfmApFollowQueue(struct cywfmSoftc *sc __unused)
{

	taskqueue_enqueue(taskqueue_thread, &cywfmApFollowTask);
}

/*
 * The station went to SCAN or INIT (its join, if any, ended without
 * RUN); com lock held: the follow task only when a join stopped the
 * access point's BSS (A2 of the multi-vap review).
 */
void
cywfmApFollowLeft(struct cywfmSoftc *sc)
{
	struct cywfmApLoc loc;

	cywfmApLocGet(&loc);
	if (loc.joinStop && !loc.up)
		cywfmApFollowQueue(sc);
}

/* The chanspec of firmware interface ifIdx, plain name; 0: not read. */
static uint16_t
cywfmApChanspecOf(struct cywfmSoftc *sc, uint8_t ifIdx)
{
	uint32_t v;

	if (cywfmVarGetIntIf(sc, ifIdx, CYWFM_WLIF_PLAIN, "chanspec", &v) != 0)
		return (0);
	return ((uint16_t)v);
}

/*
 * The settings of a station join, in from cywfm_assoc.c (pm, roamOff,
 * joinDown, infraSet, joinCtl, joinBand), the rest filled in here;
 * stops the access point's BSS when the rules say so.  net80211's
 * task, com lock not held, may sleep.
 */
void
cywfmApJoinRules(struct cywfmSoftc *sc, struct cywfmWlMvJoinIn *in,
    struct cywfmWlMvJoinOut *out)
{
	struct cywfmApLoc loc;
	const char *why;

	mtx_lock(&sc->txMtx);
	in->ap = sc->ifs[CYWFM_IF_SECOND].vap != NULL;
	mtx_unlock(&sc->txMtx);
	cywfmApLocGet(&loc);
	in->apUp = loc.up && loc.slot == CYWFM_IF_SECOND;
	in->apCtl = loc.ctl;
	in->apBand = loc.band;
	in->override = cywfmAp2StaOverride != 0;
	in->stopOnMove = cywfmAp2StopOnMove != 0;
	in->follow = cywfmAp2Follow != 0;	/* else nothing restarts it */
	cywfmWlMvJoin(in, out, &why);
	if (!in->ap)
		return;
	printf("cywfm: join beside the access point: channel %u, access "
	    "point channel %u (%s): no DOWN/UP, PM %u, roam_off %u: %s\n",
	    in->joinCtl, in->apCtl, in->apUp ? "running" : "not running",
	    out->pm, out->roamOff, why);
	if (out->stopAp) {
		cywfmApStopNow(sc);
		cywfmApLocJoinStop();	/* the follow task restarts it */
	}
}

/*
 * What the decision needs of both vaps, com lock held (A3 of the multi-vap
 * review): a transition queued on either vap or a start due on the
 * access point means a later transition decides, an interface the user
 * took down is not restarted.
 */
static void
cywfmApFollowState(struct cywfmWlMvFollowIn *in,
    const struct ieee80211vap *sta, const struct ieee80211vap *ap)
{

	IEEE80211_LOCK_ASSERT(ap->iv_ic);
	in->apRun = ap->iv_state == IEEE80211_S_RUN;
	in->apIfUp = (if_getdrvflags(ap->iv_ifp) & IFF_DRV_RUNNING) != 0;
	in->pending = ap->iv_nstate_n != 0 || sta->iv_nstate_n != 0 ||
	    ((const struct cywfmVap *)ap)->startDue;
	in->staRun = sta->iv_state == IEEE80211_S_RUN;
	in->staJoining = sta->iv_state == IEEE80211_S_AUTH ||
	    sta->iv_state == IEEE80211_S_ASSOC;
}

/*
 * The follow task: chanspecs read, then (com lock held) the decision of
 * cywfmWlMvFollow() and what it queues: MOVE, the access point to INIT
 * and SCAN, which net80211 turns into RUN on the station's channel;
 * RESTORE (the station's join ended without RUN), RUN to RUN with the
 * start due, which starts the BSS again on its node's channel
 * (cywfmApIfSnap()).  Queued at the station's RUN and, while a join has
 * stopped the BSS, at its SCAN or INIT.
 */
static void
cywfmApFollowRun(void *arg, int pending __unused)
{
	struct ieee80211vap *v[CYWFM_IF_MAX], *sta, *ap;
	struct cywfmSoftc *sc = arg;
	struct cywfmWlMvFollowIn in;
	enum cywfmWlMvFollowAct act;
	struct ieee80211com *ic;
	struct cywfmApLoc loc;
	uint16_t staCs, apCs = 0;
	const char *why;

	cywfmWlVapsHold(sc, v);
	sta = v[CYWFM_IF_PRIMARY];
	ap = v[CYWFM_IF_SECOND];
	if (sta == NULL || ap == NULL)
		goto out;
	ic = ap->iv_ic;
	memset(&in, 0, sizeof(in));
	cywfmApLocGet(&loc);
	staCs = cywfmApChanspecOf(sc, 0);
	in.staOk = staCs != 0 && cywfmWlChanspecChan(staCs, &in.staCtl,
	    &in.staBand) == CYWFM_WL_OK;
	in.apUp = loc.up && loc.slot == CYWFM_IF_SECOND;
	in.joinStop = loc.joinStop && loc.slot == CYWFM_IF_SECOND;
	if (in.apUp)
		apCs = cywfmApChanspecOf(sc, loc.ifIdx);
	in.apCtl = loc.ctl;
	in.apBand = loc.band;
	in.follow = cywfmAp2Follow != 0;
	IEEE80211_LOCK(ic);
	cywfmApFollowState(&in, sta, ap);
	act = cywfmWlMvFollow(&in, &why);
	printf("cywfm: follow check: station %s, chanspec 0x%04x (bsscfg 0, "
	    "channel %u), access point 0x%04x (bsscfg %u, channel %u): %s\n",
	    ieee80211_state_name[sta->iv_state], staCs, in.staCtl, apCs,
	    loc.bssIdx, in.apCtl, why);
	if (act == CYWFM_WL_MV_F_MOVE) {
		cywfmAp2Follows++;
		(void)ieee80211_new_state_locked(ap, IEEE80211_S_INIT, -1);
		(void)ieee80211_new_state_locked(ap, IEEE80211_S_SCAN, -1);
	} else if (act == CYWFM_WL_MV_F_RESTORE) {
		cywfmAp2Restores++;
		((struct cywfmVap *)ap)->startDue = true;
		(void)ieee80211_new_state_locked(ap, IEEE80211_S_RUN, 0);
	}
	IEEE80211_UNLOCK(ic);
out:
	cywfmWlVapRelease(sc);
}

/* At net80211 attach (cywfm_wlan.c). */
void
cywfmApFollowAttach(struct cywfmSoftc *sc)
{

	TASK_INIT(&cywfmApFollowTask, 0, cywfmApFollowRun, sc);
	cywfmAp2Follows = cywfmAp2Restores = 0;
}

/* After ieee80211_ifdetach(): every vap has gone. */
void
cywfmApFollowDetach(void)
{

	taskqueue_drain(taskqueue_thread, &cywfmApFollowTask);
}
