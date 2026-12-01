/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the iv_newstate wrapper of every vap (iteration 9b; moved out
 * of cywfm_wlan.c and extended for a station beside an access point in
 * multi-vap step 4, docs/multi-vap.md section 2.2).
 *
 * With one vap the wrapper does what it did before multi-vap
 * (cywfmWlNewStateOne()): the station hooks of cywfm_assoc.c and
 * cywfm_link.c, or the BSS lifecycle of cywfm_ap.c for a hostap vap.
 *
 * With a second interface, net80211 couples the vaps of one com
 * (ieee80211_proto.c of 15.1): a SCAN forced from a non-INIT state
 * calls markwaiting() (2603), which calls iv_newstate(INIT) of the
 * other vap directly (2432) and sets IEEE80211_FEXT_SCANWAIT on it
 * (2434); the scanning vap's RUN calls wakeupwaiting() (2671), which
 * calls iv_newstate(SCAN or RUN) of the waiting vap directly (2488).
 * The decision for each call is cywfmWlMvNewState() (cywfm_wlmvap.c,
 * host-tested), which tells the direct calls from the queued ones by
 * nstate != iv_nstate.  An absorbed call ("parked") returns 0 without
 * the parent and without any firmware command: the vap stays in its
 * state, its nodes and its firmware BSS stay.  The scanning vap's own
 * SCAN, which newstate_cb() runs right after markwaiting() (2609),
 * clears SCANWAIT of the parked vap, so wakeupwaiting() never touches
 * it.  A call that cannot be classified gets net80211's own handling.
 * The access point of the second interface starts its BSS after the
 * parent (cywfmWlNewStateAp2()).
 * Each such decision is logged with its reason.  The station entering
 * RUN queues the follow check (cywfm_apfollow.c), so does its SCAN or
 * INIT while a join has stopped the access point.
 *
 * Context: net80211's task, com lock held (newstate_cb() holds it, and
 * markwaiting()/wakeupwaiting() run inside it).  An absorbed call sends
 * nothing and keeps the lock; the hooks behind it drop and retake the
 * lock as before.  cywfmVap's parked and startDue are under the com
 * lock.  Compiled, never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_wide.h"
#include "cywfm_wlkey.h"
#include "cywfm_wlmvap.h"
#include "cywfm_wlvap.h"

/* The pure file names net80211's states by number. */
CTASSERT(CYWFM_WL_S_INIT == IEEE80211_S_INIT);
CTASSERT(CYWFM_WL_S_SCAN == IEEE80211_S_SCAN);
CTASSERT(CYWFM_WL_S_AUTH == IEEE80211_S_AUTH);
CTASSERT(CYWFM_WL_S_ASSOC == IEEE80211_S_ASSOC);
CTASSERT(CYWFM_WL_S_CAC == IEEE80211_S_CAC);
CTASSERT(CYWFM_WL_S_RUN == IEEE80211_S_RUN);
CTASSERT(CYWFM_WL_S_CSA == IEEE80211_S_CSA);
CTASSERT(CYWFM_WL_S_SLEEP == IEEE80211_S_SLEEP);

/*
 * The one-vap wrapper, as before multi-vap: an access point's BSS lifecycle,
 * or the station hooks.  Com lock held.
 */
static int
cywfmWlNewStateOne(struct ieee80211vap *vap, enum ieee80211_state nstate,
    int arg)
{
	struct cywfmVap *cv = (struct cywfmVap *)vap;
	enum ieee80211_state ostate = vap->iv_state;
	enum cywfmWlSec sec;
	int rc;

	/* A monitor vap has no firmware state of its own. */
	if (vap->iv_opmode == IEEE80211_M_MONITOR)
		return (cv->newstate(vap, nstate, arg));
	/*
	 * Access point: the port is per station (cywfm_apdata.c); the gate
	 * opens after a start that took and was no radar one (wide channels
	 * review).
	 */
	if (vap->iv_opmode == IEEE80211_M_HOSTAP) {
		if (nstate != IEEE80211_S_RUN)
			cywfmIfSetRunning(vap->iv_ic->ic_softc, vap, false,
			    false);
		cywfmApNewState(vap, nstate);
		rc = cv->newstate(vap, nstate, arg);
		if (nstate == IEEE80211_S_RUN && ostate != IEEE80211_S_RUN &&
		    cywfmApDfsGateFree())
			cywfmIfSetRunning(vap->iv_ic->ic_softc, vap, true,
			    false);
		return (rc);
	}
	cywfmWideVapSta(vap, false);	/* HTCONF may have set them */
	/* Open and static WEP have no handshake: all packets pass in RUN. */
	sec = cywfmWlSecOf((vap->iv_flags & IEEE80211_F_PRIVACY) != 0,
	    (vap->iv_flags & IEEE80211_F_WPA1) != 0,
	    (vap->iv_flags & IEEE80211_F_WPA2) != 0);
	if (ostate != IEEE80211_S_RUN || nstate != IEEE80211_S_RUN)
		cywfmIfSetRunning(vap->iv_ic->ic_softc, vap,
		    nstate == IEEE80211_S_RUN,
		    sec == CYWFM_WL_SEC_OPEN || sec == CYWFM_WL_SEC_WEP);
	cywfmAssocNewState(vap, nstate);
	cywfmLinkNewState(vap, nstate);
	cywfmOffloadNewState(vap, nstate);	/* queues its task */
	return (cv->newstate(vap, nstate, arg));
}

/* Which kind of call this is (cywfm_wlmvap.h); com lock held. */
static enum cywfmWlMvRole
cywfmWlRole(struct ieee80211vap *vap)
{
	struct ieee80211vap *vp;

	if (((struct cywfmVap *)vap)->slot == CYWFM_IF_SECOND)
		return (CYWFM_WL_MV_AP2);
	TAILQ_FOREACH(vp, &vap->iv_ic->ic_vaps, iv_next)
		if (vp != vap && ((struct cywfmVap *)vp)->slot ==
		    CYWFM_IF_SECOND)
			return (CYWFM_WL_MV_STA);
	return (CYWFM_WL_MV_ALONE);
}

/*
 * The vap's own SCAN of the normal path, right after markwaiting(): the
 * other vaps it parked lose SCANWAIT, so wakeupwaiting() leaves them as
 * they are.  Com lock held.
 */
static void
cywfmWlUnpark(struct ieee80211vap *vap)
{
	struct ieee80211vap *vp;
	struct cywfmVap *cv;

	TAILQ_FOREACH(vp, &vap->iv_ic->ic_vaps, iv_next) {
		cv = (struct cywfmVap *)vp;
		if (vp == vap || !cv->parked)
			continue;
		cv->parked = false;
		vp->iv_flags_ext &= ~IEEE80211_FEXT_SCANWAIT;
		printf("cywfm: %s: unparked (%s scans): SCANWAIT cleared, "
		    "state %s kept\n", if_name(vp->iv_ifp),
		    if_name(vap->iv_ifp), ieee80211_state_name[vp->iv_state]);
	}
}

/*
 * The access point of the second interface (step 5, docs/multi-vap.md
 * 3.3 item 5): the BSS stop before the parent, as on slot 0; the start
 * after it, because hostap INIT -> RUN only then makes the BSS node
 * (ieee80211_create_ibss(), ieee80211_hostap.c 266-273), which queues
 * the RUN -> RUN that starts the BSS (DUE, then START).  A start that
 * is not reached leaves the vap in RUN without a BSS: the next follow
 * check restarts it.  Com lock held.
 */
static int
cywfmWlNewStateAp2(struct ieee80211vap *vap, enum ieee80211_state nstate,
    int arg, unsigned act)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	struct cywfmVap *cv = (struct cywfmVap *)vap;
	int rc;

	if ((act & CYWFM_WL_MV_STOP) != 0) {
		cv->startDue = false;
		if (vap->iv_state == IEEE80211_S_RUN)
			cywfmIfSetRunning(sc, vap, false, false);
		cywfmApEnd(vap);
	}
	rc = cv->newstate(vap, nstate, arg);
	if ((act & CYWFM_WL_MV_DUE) != 0)
		cv->startDue = true;
	if ((act & CYWFM_WL_MV_START) != 0) {
		cv->startDue = false;
		if (rc == 0 && vap->iv_state == IEEE80211_S_RUN) {
			cywfmApBegin(vap);
			if (cywfmApDfsGateFree())	/* not a radar start */
				cywfmIfSetRunning(sc, vap, true, false);
		}
	}
	return (rc);
}

/*
 * The second vap still has the address the firmware confirmed at its
 * creation (step 6, docs/multi-vap.md 2.1): `ifconfig wlan1 ether`
 * reaches no driver method (if_setlladdr() in net/if.c copies it, and
 * net80211's iflladdr handler copies it into iv_myaddr while the
 * interface is down, ieee80211_freebsd.c 1124-1133), but the firmware's
 * BSSID stays the old one, so every state but INIT is refused until the
 * address is put back.  Com lock held.
 */
static bool
cywfmWlAddrKept(struct ieee80211vap *vap)
{
	const struct cywfmVap *cv = (const struct cywfmVap *)vap;

	if (IEEE80211_ADDR_EQ(if_getlladdr(vap->iv_ifp), cv->addr) &&
	    IEEE80211_ADDR_EQ(vap->iv_myaddr, cv->addr))
		return (true);
	printf("cywfm: %s: address %6D is not %6D, the one the firmware took: "
	    "a changed address is not supported (ifconfig %s ether %6D)\n",
	    if_name(vap->iv_ifp), if_getlladdr(vap->iv_ifp), ":", cv->addr, ":",
	    if_name(vap->iv_ifp), cv->addr, ":");
	return (false);
}

/* iv_newstate of every vap; com lock held, net80211's task. */
int
cywfmWlNewState(struct ieee80211vap *vap, enum ieee80211_state nstate,
    int arg)
{
	struct cywfmVap *cv = (struct cywfmVap *)vap;
	struct cywfmWlMvCall c;
	const char *why;
	unsigned act;
	int rc;

	if (cywfmDebug)
		printf("cywfm: state %s -> %s\n",
		    ieee80211_state_name[vap->iv_state],
		    ieee80211_state_name[nstate]);
	memset(&c, 0, sizeof(c));
	c.role = cywfmWlRole(vap);
	if (c.role == CYWFM_WL_MV_ALONE)
		return (cywfmWlNewStateOne(vap, nstate, arg));
	c.ostate = vap->iv_state;
	c.nstate = nstate;
	c.pending = vap->iv_nstate;
	c.absorb = cywfmApFollowAbsorb();
	c.startDue = cv->startDue;
	c.addrOk = c.role != CYWFM_WL_MV_AP2 || nstate == IEEE80211_S_INIT ||
	    cywfmWlAddrKept(vap);
	act = cywfmWlMvNewState(&c, &why);
	if ((act & CYWFM_WL_MV_LOG) != 0)
		printf("cywfm: %s: state %s -> %s (iv_nstate %s): %s\n",
		    if_name(vap->iv_ifp), ieee80211_state_name[vap->iv_state],
		    ieee80211_state_name[nstate],
		    ieee80211_state_name[vap->iv_nstate], why);
	if ((act & CYWFM_WL_MV_REFUSE) != 0)
		return (EOPNOTSUPP);
	if ((act & CYWFM_WL_MV_ABSORB) != 0) {
		cv->parked = true;
		return (0);
	}
	cv->parked = false;
	if ((act & CYWFM_WL_MV_UNPARK) != 0)
		cywfmWlUnpark(vap);
	if (c.role == CYWFM_WL_MV_AP2)
		return (cywfmWlNewStateAp2(vap, nstate, arg, act));
	rc = cywfmWlNewStateOne(vap, nstate, arg);
	if ((act & CYWFM_WL_MV_FOLLOW) != 0 && rc == 0)
		cywfmApFollowQueue(vap->iv_ic->ic_softc);
	/* A join that stopped the access point ended without RUN. */
	if ((act & CYWFM_WL_MV_LEFT) != 0 && rc == 0)
		cywfmApFollowLeft(vap->iv_ic->ic_softc);
	return (rc);
}
