/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, firmware station events to net80211 nodes
 * (T46; docs/hostap-net80211.md, sections 2.1 and 2.2;
 * docs/hostap-firmware.md, section 4).
 *
 * hostap_input() and hostap_recv_mgmt() never run: the firmware answers
 * authentication and association requests itself and reports each
 * station with an event.  ASSOC_IND or REASSOC_IND makes the node
 * (cywfmApJoin(), cywfm_apjoin.c); DEAUTH_IND, DISASSOC_IND, DEAUTH and
 * DISASSOC remove it (cywfmApLeave()), only while a BSS runs: on its
 * way out of RUN net80211 removes every node itself, and the stop
 * clears cywfmApUp before that, so a leave event of the stop cannot
 * remove a node twice.  A BSS the firmware reports down (SET_SSID
 * failed, DFS_AP_STOP) moves the vap to INIT; a SET_SSID that fails
 * while the start still sends its steps is handed to the start
 * (cywfm_aptry.c).  LINK down is logged only, its meaning here is
 * unverified.  Every event is logged with status, reason,
 * authentication type, interface and BSS index and data length, for
 * the board session that settles the [U] marks of the specification.
 *
 * Context: the event task (cywfm_events.c), no com lock held on entry;
 * the vap is held with cywfmWlVapHoldAp(), so lock order stays cywfmWlSx
 * before the com lock.  A leave and a join hold the com lock (it
 * recurses) from their BSS check to the node change; nothing there
 * sleeps (ieee80211_node_join() and ieee80211_node_leave() allocate
 * with M_NOWAIT, the ic_send_mgmt hook takes a leaf mutex), and
 * cywfmApKickNow(), which sleeps, runs with the lock dropped.
 *
 * hw.cywfm.ap_evcheck picks which event fields mean a successful
 * (re)association (CYWFM_WL_AP_EVCHK_*, default status 0).  Compiled,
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

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlap.h"
#include "cywfm_ap.h"

SYSCTL_DECL(_hw_cywfm);
static int cywfmApEvCheck = CYWFM_WL_AP_EVCHK_STATUS;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_evcheck, CTLFLAG_RWTUN, &cywfmApEvCheck,
    0, "Access point: a join needs 1: status 0, 2: reason 0, 3: both, "
    "0: neither");
static u_int	cywfmApLeaves;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_leaves, CTLFLAG_RD, &cywfmApLeaves, 0,
    "Access point: stations removed after a leave event");

/* cywfmInit(): the counter of a new load. */
void
cywfmApStaReset(void)
{

	cywfmApLeaves = 0;
}

/* A BSS runs: vap in RUN and the firmware's BSS up.  Vap held. */
bool
cywfmApBssRuns(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	bool run, up;

	IEEE80211_LOCK(ic);
	run = vap->iv_state == IEEE80211_S_RUN;
	IEEE80211_UNLOCK(ic);
	(void)cywfmApGen(&up);
	return (run && up);
}

/*
 * A station gone (design 2.2); nothing when net80211 removed it.  The
 * com lock is held from the check to the leave: a stop clears cywfmApUp
 * with the lock dropped and net80211 reclaims the nodes with it held,
 * so a leave either ends before that or sees no BSS (T46b).
 */
static void
cywfmApLeave(struct ieee80211vap *vap, const struct cywfmEvent *ev)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct ieee80211_node *ni;

	IEEE80211_LOCK(ic);
	if (!cywfmApBssRuns(vap)) {	/* the com lock recurses */
		IEEE80211_UNLOCK(ic);
		printf("cywfm: ap: station left (%s, reason %u): no BSS "
		    "running, nothing removed\n", cywfmEventName(ev->type),
		    ev->reason);
		return;
	}
	ni = ieee80211_find_vap_node(&ic->ic_sta, vap, ev->addr);
	if (ni == NULL) {
		IEEE80211_UNLOCK(ic);
		printf("cywfm: ap: station left (%s, reason %u): no node\n",
		    cywfmEventName(ev->type), ev->reason);
		return;
	}
	if (ni != vap->iv_bss) {
		ieee80211_node_leave(ni);
		cywfmApLeaves++;
		printf("cywfm: ap: station left (%s, reason %u): %u stations\n",
		    cywfmEventName(ev->type), ev->reason, vap->iv_sta_assoc);
	}
	ieee80211_free_node(ni);
	IEEE80211_UNLOCK(ic);
}

/* The firmware says the BSS is down: the vap to INIT (design 1.4). */
static void
cywfmApBssDown(struct ieee80211vap *vap, const struct cywfmEvent *ev)
{
	bool up;

	if (ev->type == CYWFM_E_LINK)
		return;		/* LINK: meaning unverified, logged only */
	(void)cywfmApGen(&up);
	/*
	 * No BSS yet: a failed SET_SSID, a radar stop or a channel move
	 * during a start's steps belongs to that start (T53 review).
	 */
	if (!up && ((ev->type != CYWFM_E_SET_SSID &&
	    ev->type != CYWFM_E_DFS_AP_STOP &&
	    ev->type != CYWFM_E_CSA_COMPLETE_IND) ||
	    !cywfmApSsidFailNote(cywfmEventName(ev->type))))
		return;
	cywfmApDfsDown(vap->iv_ic->ic_softc, vap,
	    cywfmEventName(ev->type));
	printf("cywfm: ap: the firmware reports the BSS down (%s): %s to "
	    "INIT\n", cywfmEventName(ev->type), if_name(vap->iv_ifp));
	ieee80211_new_state(vap, IEEE80211_S_INIT, -1);
}

/*
 * T54: an access point on the second interface takes only the events of
 * its own bsscfg (cywfm_evhandlers.c routes by bsscfg); one of another
 * bsscfg is logged and dropped.  Alone it takes every event, as before.
 */
static bool
cywfmApEventOurs(struct cywfmSoftc *sc, struct ieee80211vap *vap,
    const struct cywfmEvent *ev)
{
	bool ours;

	mtx_lock(&sc->txMtx);
	ours = cywfmIfSlotLocked(sc, vap) != CYWFM_IF_SECOND ||
	    cywfmWlIfMapByBss(&sc->ifMap, ev->bssIdx) == CYWFM_IF_SECOND;
	mtx_unlock(&sc->txMtx);
	if (!ours)
		printf("cywfm: ap: event %s of bsscfg %u is not the access "
		    "point's: dropped\n", cywfmEventName(ev->type), ev->bssIdx);
	return (ours);
}

/* From the event dispatch of a hostap vap: one line, then the action. */
void
cywfmApEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e)
{
	const struct cywfmEvent *ev = &e->ev;
	struct ieee80211vap *vap;
	enum cywfmWlApEv kind;

	kind = cywfmWlApEventKind(ev->type, ev->status, ev->reason, ev->flags,
	    (unsigned)cywfmApEvCheck);
	printf("cywfm: ap: event %s: status %u (%s), reason %u, auth type %u, "
	    "flags 0x%x, ifIdx %u, bssIdx %u, data %u bytes, address %6D\n",
	    cywfmEventName(ev->type), ev->status,
	    cywfmEventStatusName(ev->status), ev->reason, ev->authType,
	    ev->flags, ev->ifIdx, ev->bssIdx, ev->dataLen, ev->addr, ":");
	vap = cywfmWlVapHoldAp(sc);
	if (vap == NULL || vap->iv_opmode != IEEE80211_M_HOSTAP ||
	    !cywfmApEventOurs(sc, vap, ev))
		goto out;
	switch (kind) {
	case CYWFM_WL_AP_EV_JOIN:
	case CYWFM_WL_AP_EV_REJOIN:
		cywfmApJoin(vap, e, kind == CYWFM_WL_AP_EV_REJOIN);
		break;
	case CYWFM_WL_AP_EV_LEAVE:
		cywfmApLeave(vap, ev);
		break;
	case CYWFM_WL_AP_EV_BSS_DOWN:
		cywfmApBssDown(vap, ev);
		break;
	case CYWFM_WL_AP_EV_IGNORE:
		if (ev->type == CYWFM_E_ASSOC_IND ||
		    ev->type == CYWFM_E_REASSOC_IND)
			printf("cywfm: ap: join not taken: fields fail "
			    "hw.cywfm.ap_evcheck=%d\n", cywfmApEvCheck);
		break;
	default:
		break;		/* authentication, BSS up, DFS resume: the line */
	}
out:
	cywfmWlVapRelease(sc);
}
