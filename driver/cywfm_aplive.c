/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, requests on a running BSS the firmware
 * takes live (docs/hostap-net80211.md 1.2 and 1.4; the decision is
 * cywfmWlApLive(), host tests tests/test_wlaplive.c).
 *
 * `ifconfig wlan0 hidessid` sets IEEE80211_F_HIDESSID and answers
 * ERESTART (net80211 ieee80211_ioctl.c, ieee80211_ioctl_set80211(),
 * IEEE80211_IOC_HIDESSID); ieee80211_ioctl_set80211() hands that to
 * iv_reset while the interface is up and running, and the default,
 * ENETRESET, runs ieee80211_init(): the BSS stops and starts again and
 * the station is gone for about 10 s (measured on the Zero 2 W,
 * 2026-11-30, 0.21.20-t73).  With hw.cywfm.ap_hide_live set,
 * cywfmApReset() answers 0 for that request on a vap in RUN whose BSS
 * runs, and a task sends closednet for it.  Every other request, state
 * or a switch that is off gets what the default iv_reset returned.
 *
 * Call context, read in the 15.1 sources (sys/net80211/
 * ieee80211_ioctl.c 3565-3580, ieee80211_ioctl() 3665-3669): a process
 * thread in ifioctl(), no com lock held (ieee80211_init() takes it
 * itself), only the vap's com reference of ieee80211_com_vincref().  It
 * could sleep, but the BSS commands (cywfm_ap.c) run in net80211's task
 * with cywfmAp, the copy of the start, owned by it; so the method only
 * decides and queues a task on that same queue (ieee80211_runtask()),
 * which therefore never runs between the steps of a start or a stop.
 * The task holds the vap with cywfmWlVapHoldAp() (cywfmWlSx shared),
 * takes the com lock only to read the state and the flag, drops it, and
 * sends with no lock: the order cywfmWlSx, com lock, as cywfm_aptry.c.
 * It reads F_HIDESSID when it runs, so quick toggles send the last one.
 * A task that finds the vap or the BSS gone does nothing: the next start
 * takes the flag from the vap (cywfmApSnapshot()).
 *
 * If the firmware refuses the variable the task logs it and counts
 * ap_hide_live_failed; the flag stays set in net80211 and the firmware
 * keeps the old setting until the BSS next starts (any ENETRESET: an SSID
 * or channel change, interface down and up, hostapd restarted), when the
 * start sends closednet from the flag.  The next hidessid request tries
 * the live path again.
 * [U] Whether the firmware applies closednet to a BSS that is up: see
 * cywfm_wlaplive.h.  Compiled, never run on a board.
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
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_ioctl.h>

#include "cywfm_var.h"
#include "cywfm_wlaplive.h"
#include "cywfm_wlif.h"
#include "cywfm_wlvap.h"

SYSCTL_DECL(_hw_cywfm);
static u_int	cywfmApHideLive;	/* hw.cywfm.ap_hide_live */
static u_int	cywfmApHideSent, cywfmApHideFails;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_hide_live, CTLFLAG_RWTUN,
    &cywfmApHideLive, 0, "Access point: 1 sends closednet live for "
    "hidessid on a running BSS (no restart), 0 restarts it (net80211)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_hide_live_sent, CTLFLAG_RD,
    &cywfmApHideSent, 0, "Access point: closednet sent live, taken");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_hide_live_failed, CTLFLAG_RD,
    &cywfmApHideFails, 0, "Access point: closednet sent live, refused");

static struct task cywfmApLiveTask;

/*
 * The state the decision needs, com lock taken here: the vap in RUN with
 * no change queued, the flag.
 */
static void
cywfmApLiveRead(struct ieee80211vap *vap, struct cywfmWlApLiveIn *in)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct cywfmApLoc loc;

	IEEE80211_LOCK(ic);
	in->vapRun = vap->iv_state == IEEE80211_S_RUN &&
	    vap->iv_nstate_n == 0;
	in->hidden = (vap->iv_flags & IEEE80211_F_HIDESSID) != 0;
	IEEE80211_UNLOCK(ic);
	cywfmApLocGet(&loc);
	in->bssUp = loc.up;
}

/* The task: send what cywfmWlApLive() says, net80211's task thread. */
static void
cywfmApLiveRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct cywfmWlApLiveIn in = { .req = CYWFM_WL_RESET_HIDESSID,
	    .enabled = true };
	struct cywfmWlApStep step;
	struct cywfmApLoc loc;
	struct ieee80211vap *vap;
	int error;

	vap = cywfmWlVapHoldAp(sc);
	if (vap == NULL || vap->iv_opmode != IEEE80211_M_HOSTAP)
		goto out;
	cywfmApLiveRead(vap, &in);
	if (!cywfmWlApLive(&in, &step))
		goto out;	/* gone or restarting: the start sends it */
	cywfmApLocGet(&loc);
	error = cywfmVarSetIntIf(sc, loc.ifIdx, CYWFM_WLIF_PLAIN, step.name,
	    step.val);
	if (error == 0) {
		cywfmApHideSent++;
		printf("cywfm: ap: %s %u sent live (hidessid, no restart)\n",
		    step.name, step.val);
	} else {
		cywfmApHideFails++;
		printf("cywfm: ap: %s %u refused live: errno %d; the firmware "
		    "keeps the old setting until the BSS next starts\n",
		    step.name, step.val, error);
	}
out:
	cywfmWlVapRelease(sc);
}

/*
 * iv_reset of a hostap vap (ifioctl, process context, no lock held):
 * IEEE80211_IOC_HIDESSID on a running BSS is queued as a live closednet
 * and answers 0; everything else is what the default returned.
 */
static int
cywfmApReset(struct ieee80211vap *vap, u_long type)
{
	struct cywfmVap *cv = (struct cywfmVap *)vap;
	struct cywfmWlApLiveIn in = { .req = type == IEEE80211_IOC_HIDESSID ?
	    CYWFM_WL_RESET_HIDESSID : CYWFM_WL_RESET_OTHER,
	    .enabled = cywfmApHideLive != 0 };
	struct cywfmWlApStep step;

	cywfmApLiveRead(vap, &in);
	if (!cywfmWlApLive(&in, &step))
		return (cv->reset(vap, type));
	ieee80211_runtask(vap->iv_ic, &cywfmApLiveTask);
	return (0);
}

/* After ieee80211_vap_setup() of a hostap vap (cywfm_wlan.c). */
void
cywfmApLiveVap(struct ieee80211vap *vap)
{
	struct cywfmVap *cv = (struct cywfmVap *)vap;

	cv->reset = vap->iv_reset;
	vap->iv_reset = cywfmApReset;
}

/* From cywfmApAttach(): net80211's queue has not run it yet. */
void
cywfmApLiveAttach(struct cywfmSoftc *sc)
{

	TASK_INIT(&cywfmApLiveTask, 0, cywfmApLiveRun, sc);
	cywfmApHideSent = cywfmApHideFails = 0;
}
