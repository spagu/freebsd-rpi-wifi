/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, the BSS lifecycle (T46-T48;
 * docs/hostap-net80211.md, sections 1.2 and 1.4).
 *
 * A hostap vap (`ifconfig wlan0 create wlandev cywfm0 wlanmode hostap`)
 * runs the firmware's access point on BSS configuration 0; beside a
 * station, a hostap vap on the second interface runs it on that
 * interface's bsscfg (T54: cywfm_apif.c, no DOWN, the station's channel).  net80211
 * keeps the state machine: every move into RUN starts the BSS in the
 * firmware with the ordered steps of cywfmWlApConfig(), every move out
 * of RUN stops it with those of cywfmWlApConfigStop() (cywfm_apcfg.c
 * sends them).  A restart (ENETRESET: SSID, authmode, hostapd's
 * element) is a stop and a start.  Each start and each stop bumps the
 * BSS generation, so station commands queued for an older BSS are
 * dropped (cywfm_apkick.c).  Before a start, the gate of
 * cywfm_wlapgate.c (design 1.5): no start while the vap's ifnet is not
 * up and running (net80211 drops a down that arrives while our stop
 * runs with the com lock dropped, and brings the vap back to RUN), and
 * no open restart of a BSS that ran with security (hostapd clears
 * privacy and its element before it takes the interface down) until
 * the interface has been down.  Both send nothing and move the vap to
 * INIT through the give-up task.  With hw.cywfm.ap_up_retry 1 (the
 * default), every move out of RUN or into INIT queues the retry check
 * (design 1.6, T79): an interface-up net80211 dropped because the vap
 * was not in INIT is started again, after a second look
 * (cywfm_aptry.c).
 *
 * Context: cywfmApNewState() runs from iv_newstate in net80211's task
 * with the com lock held; it copies what a start needs under the lock,
 * drops the lock while the commands go out (as cywfm_assoc.c does) and
 * takes it again.  net80211's task serialises these calls, so cywfmAp
 * needs no lock of its own; other threads read only cywfmApUp and
 * cywfmApGenNo, with atomics.
 *
 * Refused before any command, with one log line: no fixed channel, a
 * channel cywfmWlApChanOk() refuses (one the firmware does not list or
 * permit for an access point), a security cywfmWlApSecurity() refuses.
 * A radar (DFS) channel is the firmware's: cywfm_apdfs.c (T53).  A failed start step
 * is logged with its number, so is a SET_SSID the firmware reports
 * failed during the steps; a task then moves the vap to INIT, so the
 * carrier stays down (cywfm_aptry.c).  After the steps the group keys
 * go out once more.  The access point events are in the mask only
 * between a start and its stop; after the stop the station join sends
 * DOWN, SET_INFRA and UP again.  Compiled, never run on a board.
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

SYSCTL_DECL(_hw_cywfm);
static u_int	cywfmApUp;		/* the BSS runs in the firmware */
static u_int	cywfmApGenNo;		/* BSS generation */
static u_int	cywfmApChan;		/* channel of the last start */
static u_int	cywfmApStarts, cywfmApFails;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_running, CTLFLAG_RD, &cywfmApUp, 0,
    "Access point: 1 while the BSS runs in the firmware");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_gen, CTLFLAG_RD, &cywfmApGenNo, 0,
    "Access point: BSS generation, one up per start and per stop");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_channel, CTLFLAG_RD, &cywfmApChan, 0,
    "Access point: channel of the last BSS start");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_bss_starts, CTLFLAG_RD, &cywfmApStarts,
    0, "Access point: BSS starts the firmware took");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_bss_failed, CTLFLAG_RD, &cywfmApFails,
    0, "Access point: BSS starts refused or failed");

/*
 * The start in hand; net80211's task only (see above).  cywfmApHeld is
 * read (cywfmApGate()) and written (cywfmApBegin(), cywfmApEnd()) only
 * from iv_newstate in net80211's task with the com lock held, never in
 * the stretch where cywfmApBegin() and cywfmApEnd() drop it; attach and
 * detach write it with no vap.  So the com lock protects it, and
 * net80211's task serialises its read-modify-writes.
 */
static struct cywfmApBssStart cywfmAp;
static bool	cywfmApStarted;		/* a start sent commands: stop due */
static bool	cywfmApHeld;		/* secured start since the last down */

/* The BSS generation; *up: the BSS runs.  Any context. */
u_int
cywfmApGen(bool *up)
{

	*up = atomic_load_acq_int(&cywfmApUp) != 0;
	return (atomic_load_acq_int(&cywfmApGenNo));
}

/*
 * Move the vap to INIT soon: its BSS did not start (design 1.4).
 * counted: add to ap_bss_failed; false for the wait for hostapd's
 * element, which is no failure (nothing was sent to the firmware).
 */
static void
cywfmApGiveUp(bool counted)
{

	if (counted)
		cywfmApFails++;
	explicit_bzero(&cywfmAp.keys, sizeof(cywfmAp.keys));
	cywfmApGiveUpQueue();
}

/*
 * Start the BSS of the copy; com lock not held, may sleep.  False when
 * the start must give up: the caller does that with the lock taken again.
 */
static bool
cywfmApStart(struct ieee80211vap *vap)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	struct cywfmWlApBss *b = &cywfmAp.bss;
	bool radar;
	int error;

	/* T54: beside a station, the station's channel at 20 MHz. */
	if (cywfmAp.slot == CYWFM_IF_SECOND)
		cywfmApIfChannel(sc, &cywfmAp);
	/* T53: the firmware's list and marks; a radar start closes the gate. */
	if (!cywfmApDfsPrepare(sc, vap, &cywfmAp, &radar) ||
	    !cywfmApPlan(&cywfmAp))	/* refusals: no command but reads */
		return (false);
	/* T61b: station offloads off before the values are read and set. */
	cywfmOffloadAp(true);
	if (!cywfmAp.savedRead || cywfmAp.savedSlot != cywfmAp.slot) {
		cywfmApSaveRead(sc, &cywfmAp);
		/* Again, for SET_REGULATORY: only once its value is known. */
		(void)cywfmApPlan(&cywfmAp);
	}
	cywfmApStarted = true;
	error = cywfmEventMask(sc, true);
	if (error != 0)
		printf("cywfm: ap: event mask not set: errno %d\n", error);
	error = cywfmApRun(sc, &cywfmAp, true);
	if (error != 0)
		return (false);
	/* An open plan has no keys step either. */
	if (cywfmWlSecOf(b->privacy, b->wpa1, b->wpa2) != CYWFM_WL_SEC_OPEN)
		cywfmKeysGroupAgain(vap, &cywfmAp.keys);
	explicit_bzero(&cywfmAp.keys, sizeof(cywfmAp.keys));
	atomic_add_int(&cywfmApGenNo, 1);
	atomic_store_rel_int(&cywfmApUp, 1);
	/* Set up first, then look: see cywfm_aptry.c. */
	if (cywfmApSsidFailClaim()) {
		atomic_store_rel_int(&cywfmApUp, 0);
		printf("cywfm: ap: BSS start failed: the firmware reported "
		    "SET_SSID failed or the BSS stopped during the steps\n");
		return (false);
	}
	cywfmApStarts++;
	cywfmApChan = b->ch.ctl;
	cywfmApLocSet(&(struct cywfmApLoc){ .slot = cywfmAp.slot,
	    .ifIdx = cywfmAp.ifIdx, .bssIdx = cywfmAp.bssCfg < 0 ? 0 :
	    (uint8_t)cywfmAp.bssCfg, .up = true, .ctl = b->ch.ctl,
	    .band = b->ch.band });
	printf("cywfm: ap: BSS started: generation %u, channel %u, %u MHz, "
	    "chanspec 0x%04x, %s, ssid length %zu, beacon %u TU, dtim %u, %zu "
	    "steps at %ju ms\n", atomic_load_acq_int(&cywfmApGenNo), b->ch.ctl,
	    b->ch.width, cywfmWlApChanspec(&b->ch), cywfmApSecName(b),
	    b->ssidLen, b->bintval, b->dtim, cywfmAp.plan.n,
	    (uintmax_t)sbttoms(sbinuptime()));
	cywfmWideApCheck(sc, cywfmAp.ifIdx, cywfmWlApChanspec(&b->ch));
	if (radar)
		cywfmApDfsBegin(sc, atomic_load_acq_int(&cywfmApGenNo),
		    cywfmWlApChanspec(&b->ch));
	if (cywfmDebug)
		printf("cywfm: ap: ssid \"%.*s\"\n", (int)b->ssidLen, b->ssid);
	return (true);
}

/* Stop the BSS, every step soft; com lock not held, may sleep. */
static void
cywfmApStop(struct cywfmSoftc *sc)
{
	bool primary;
	int error;

	cywfmApDfsEnd();		/* the poll has ended: gate closed */
	cywfmIfSlotDown(sc, cywfmAp.slot);
	cywfmApLocDown();
	atomic_store_rel_int(&cywfmApUp, 0);
	atomic_add_int(&cywfmApGenNo, 1);
	primary = cywfmApIfStopPlan(&cywfmAp);	/* T54: per interface */
	(void)cywfmApRun(sc, &cywfmAp, false);
	error = cywfmEventMask(sc, false);
	if (primary)
		cywfmAssocInfraReset();
	cywfmApStarted = false;
	cywfmOffloadAp(false);		/* T61b: values written back first */
	printf("cywfm: ap: BSS stopped: generation %u, station event mask "
	    "errno %d at %ju ms\n", atomic_load_acq_int(&cywfmApGenNo), error,
	    (uintmax_t)sbttoms(sbinuptime()));
}

/*
 * The gate before a start (cywfm_wlapgate.c, design 1.5), com lock
 * held: false, with one line and the give-up task (not counted as a
 * failure), when the vap's ifnet is not up and running, or when a BSS
 * that ran with security would come back open.
 */
static bool
cywfmApGate(struct ieee80211vap *vap, struct cywfmWlApGate *g)
{
	const struct cywfmWlApBss *b = &cywfmAp.bss;

	IEEE80211_LOCK_ASSERT(vap->iv_ic);
	g->ifUp = IFNET_IS_UP_RUNNING(vap->iv_ifp);
	g->sec = cywfmWlSecOf(b->privacy, b->wpa1, b->wpa2);
	g->held = cywfmApHeld;
	switch (cywfmWlApGateRun(g)) {
	case CYWFM_WL_APGO_START:
		return (true);
	case CYWFM_WL_APGO_DOWN:
		printf("cywfm: ap: BSS not started: %s is not up and running "
		    "(net80211 dropped its stop); the vap goes to INIT\n",
		    if_name(vap->iv_ifp));
		break;
	case CYWFM_WL_APGO_HOLD:
		printf("cywfm: ap: BSS not restarted open: it ran with "
		    "security and privacy was cleared (hostapd stopping); "
		    "ifconfig %s down and up starts it open, a new element "
		    "from hostapd starts it secured\n", if_name(vap->iv_ifp));
		break;
	}
	cywfmApGiveUp(false);
	return (false);
}

/*
 * Start the BSS of vap, com lock held (dropped while the commands go
 * out): snapshot, gate, start, give-up task on a refusal or failure.
 */
void
cywfmApBegin(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct cywfmWlApGate g;
	bool giveUp;

	IEEE80211_LOCK_ASSERT(ic);
	cywfmApTryNext();
	if (!cywfmApSnapshot(vap, &cywfmAp)) {
		cywfmApGiveUp(true);
		return;
	}
	if (!cywfmApGate(vap, &g))
		return;
	IEEE80211_UNLOCK(ic);
	giveUp = !cywfmApStart(vap);
	IEEE80211_LOCK(ic);
	/* Queued with the lock held: the task sees this transition done. */
	if (giveUp)
		cywfmApGiveUp(!cywfmAp.waitIe);
	else
		cywfmApHeld = cywfmWlApGateHeld(&g, true);
}

/*
 * Stop the BSS if a start sent commands; com lock held (dropped).  A
 * move out of RUN with the ifnet down ends the hold (design 1.5); a
 * restart keeps it.  The retry check of a dropped interface-up is
 * queued behind this transition when hw.cywfm.ap_up_retry is 1 (design
 * 1.6, cywfm_aptry.c).
 */
void
cywfmApEnd(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct cywfmWlApGate g;

	IEEE80211_LOCK_ASSERT(ic);
	cywfmApRetryQueue(ic);
	memset(&g, 0, sizeof(g));
	g.ifUp = IFNET_IS_UP_RUNNING(vap->iv_ifp);
	g.held = cywfmApHeld;
	cywfmApHeld = cywfmWlApGateHeld(&g, false);
	if (!cywfmApStarted)
		return;
	IEEE80211_UNLOCK(ic);
	cywfmApStop(ic->ic_softc);
	IEEE80211_LOCK(ic);
}

/*
 * From iv_newstate of a hostap vap on the primary interface, com lock
 * held: start the BSS on the way into RUN, stop it on the way out
 * (design 1.4).  RUN to RUN sends nothing.
 */
void
cywfmApNewState(struct ieee80211vap *vap, int nstate)
{

	if (nstate == IEEE80211_S_RUN && vap->iv_state != IEEE80211_S_RUN)
		cywfmApBegin(vap);
	else if (nstate != IEEE80211_S_RUN)
		cywfmApEnd(vap);
}

/*
 * Stop the BSS now, before a station join on another channel (T54,
 * docs/multi-vap.md 3.3 item 3); net80211's task, com lock not held.
 * The vap stays in RUN: the follow check restarts it (cywfm_apfollow.c).
 */
void
cywfmApStopNow(struct cywfmSoftc *sc)
{

	if (!cywfmApStarted)
		return;
	cywfmIfSlotDown(sc, cywfmAp.slot);
	cywfmApStop(sc);
}

/* At net80211 attach (cywfm_wlan.c). */
void
cywfmApAttach(struct cywfmSoftc *sc)
{

	cywfmApTryAttach(sc);
	cywfmApLiveAttach(sc);
	cywfmApDfsAttach(sc);
	cywfmApLocAttach();
	memset(&cywfmAp, 0, sizeof(cywfmAp));
	cywfmApStarts = cywfmApFails = 0;
	cywfmApStarted = false;
	cywfmApHeld = false;
	atomic_store_rel_int(&cywfmApUp, 0);
	cywfmApChan = 0;
}

/* After ieee80211_ifdetach(): every vap and so every BSS has gone. */
void
cywfmApDetach(struct cywfmSoftc *sc __unused)
{

	cywfmApTryDetach();
	cywfmApDfsDetach();
	cywfmApLocDetach();
	explicit_bzero(&cywfmAp, sizeof(cywfmAp));
	cywfmApHeld = false;
}
