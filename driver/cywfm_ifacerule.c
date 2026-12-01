/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: which vaps may exist together (multi-vap step 3; docs/multi-vap.md
 * section 2.1).
 *
 * Allowed: one station or one access point alone, as before multi-vap (slot
 * 0); one station first and then one access point (slot 1, a second
 * firmware interface, cywfm_iface.c).  Refused with a message: a second
 * vap beside an access point, two stations, two access points, a third
 * vap, and the modes WDS, IBSS and mesh.  Monitor only with
 * hw.cywfm.monitor 1 or 3, and only alone: no vap beside it, none
 * added to it (cywfm_monvap.c).
 *
 * The vap of slot 1 runs its access point on the second interface's
 * bsscfg beside the station (steps 4-6: cywfm_wlstate.c, cywfm_apif.c,
 * cywfm_apfollow.c).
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

/*
 * Why a vap of opmode may not join the vaps of ic; NULL: it may, and
 * *alone tells whether it is the first.
 */
static const char *
cywfmIfaceWhyNot(struct ieee80211com *ic, int opmode, bool *alone)
{
	struct ieee80211vap *first;
	const char *why = NULL;

	IEEE80211_LOCK(ic);
	first = TAILQ_FIRST(&ic->ic_vaps);
	*alone = first == NULL;		/* the first vap: as before multi-vap */
	if (!*alone && TAILQ_NEXT(first, iv_next) != NULL)
		why = "two interfaces exist already";
	else if (!*alone && (opmode == IEEE80211_M_MONITOR ||
	    first->iv_opmode == IEEE80211_M_MONITOR))
		why = "a monitor interface must be the only one";
	else if (!*alone && first->iv_opmode != IEEE80211_M_STA)
		why = "the first interface must be the station";
	else if (!*alone && opmode != IEEE80211_M_HOSTAP)
		why = "a second station is not supported";
	IEEE80211_UNLOCK(ic);
	return (why);
}

/*
 * The slot a new vap of opmode takes, -1: refused with a message.  The
 * combinations of docs/multi-vap.md 2.1: the first vap, a station or
 * an access point, in slot 0 as before multi-vap; one access point beside a
 * station in slot 1, which is then reserved (cywfmIfaceReserve()) until
 * the interface is removed or its creation fails.
 */
int
cywfmIfaceSlotFor(struct ieee80211com *ic, int opmode)
{
	struct cywfmSoftc *sc = ic->ic_softc;
	const char *why;
	bool alone;

	if (opmode != IEEE80211_M_STA && opmode != IEEE80211_M_HOSTAP &&
	    (opmode != IEEE80211_M_MONITOR || cywfmMonVapMode() == 0)) {
		printf("cywfm: wlanmode %s not supported: sta or hostap%s\n",
		    ieee80211_opmode_name[opmode], cywfmMonVapMode() != 0 ?
		    " or monitor" : "");
		return (-1);
	}
	why = cywfmIfaceWhyNot(ic, opmode, &alone);
	if (why == NULL && alone)
		return (CYWFM_IF_PRIMARY);
	if (why == NULL && !cywfmIfaceReserve(sc))
		why = "a second interface is being created or removed";
	if (why != NULL) {
		printf("cywfm: interface refused: %s (supported: one station "
		    "or one access point, or a station and then one access "
		    "point)\n", why);
		return (-1);
	}
	return (CYWFM_IF_SECOND);
}
