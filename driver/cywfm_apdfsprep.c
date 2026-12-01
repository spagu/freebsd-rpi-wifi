/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: before the plan of every access point start, what the firmware
 * lists and marks for its 5 GHz channel (docs/hostap-dfs.md; split
 * from cywfm_apdfs.c in the wide channels review).
 *
 * - The 5 GHz channels must be the firmware's: while net80211's table
 *   holds the module's fixed fallback list (GET_VALID_CHANNELS not
 *   answered, cywfmWlChannels()), a 5 GHz start is refused with one log
 *   line.  The driver offers the firmware no channel it did not list.
 * - "per_chan_info" of each 20 MHz channel of the start is read, so the
 *   plan refuses one the firmware does not permit now (inactive after
 *   radar, passive without radar) and a radar one is known.
 * - A stopped state of the previous radar start is cleared here
 *   (hw.cywfm.ap_dfs_state shows "stopped" until the next start); after
 *   a start that was no radar one a hostap vap's gate may open
 *   (cywfmApDfsGateFree());
 * - the firmware's BSS-down events close the gate and stop the poll
 *   (cywfmApDfsDown(), event task), under the com lock as the poll.
 *
 * Context: Prepare in net80211's task, com lock not held, may sleep;
 * the state cywfmApDfsSt is cywfm_apdfs.c's, an atomic.  Compiled,
 * never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_ap.h"

/* At every start (cywfmApDfsPrepare()): no radar start, "stopped" gone. */
void
cywfmApDfsReset(void)
{

	atomic_store_rel_int(&cywfmApDfsSt, CYWFM_WL_DFSST_NONE);
}

/*
 * After a start, com lock held: the BSS runs and was no radar start, so
 * a hostap vap's gate may open (a radar start's opens on the poll).
 */
bool
cywfmApDfsGateFree(void)
{
	bool up;

	(void)cywfmApGen(&up);
	return (up && atomic_load_acq_int(&cywfmApDfsSt) ==
	    CYWFM_WL_DFSST_NONE);
}

/*
 * The firmware reports the BSS down (event task, com lock not held):
 * the gate closes before anything else, on every channel; gate and
 * state change under the com lock, as the poll's do.
 */
void
cywfmApDfsDown(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    const char *why)
{
	struct ieee80211com *ic = vap->iv_ic;
	bool stopped;
	u_int st;

	IEEE80211_LOCK(ic);
	cywfmIfSetRunning(sc, vap, false, false);
	st = atomic_load_acq_int(&cywfmApDfsSt);
	stopped = (st == CYWFM_WL_DFSST_CAC || st == CYWFM_WL_DFSST_SERVICE) &&
	    atomic_cmpset_int(&cywfmApDfsSt, st, CYWFM_WL_DFSST_STOPPED) != 0;
	IEEE80211_UNLOCK(ic);
	if (!stopped)
		return;
	cywfmApDfsStops++;
	printf("cywfm: ap: DFS: stopped by the firmware's event %s\n", why);
}

/*
 * False when the start is refused (logged); else *radar: a radar start,
 * whose data gate is then closed (cywfm_apdfs.c opens it).
 */
bool
cywfmApDfsPrepare(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    struct cywfmApBssStart *st, bool *radar)
{
	struct cywfmWlApChan *ch = &st->bss.ch;
	unsigned n, s, i;
	int64_t info;

	*radar = false;
	cywfmApDfsReset();
	if (ch->band != CYWFM_WL_BAND_5G || cywfmWlApChanspec(ch) == 0)
		return (true);
	if (!cywfmWlChan5Listed()) {
		printf("cywfm: ap: channel %u refused: the firmware's 5 GHz "
		    "channel list is unknown (fixed fallback list in use)\n",
		    ch->ctl);
		return (false);
	}
	if (ch->wide == NULL) {
		memset(&st->wide, 0, sizeof(st->wide));
		ch->wide = &st->wide;
	}
	n = ch->width / 20;
	for (i = 0, s = ch->centre - 2 * (n - 1); i < n; i++, s += 4) {
		info = cywfmWideInfoRead(sc, &st->wide, s);
		printf("cywfm: ap: channel %u: per_chan_info 0x%jx%s\n", s,
		    (uintmax_t)info, info < 0 ? " (not answered)" : "");
	}
	*radar = cywfmWlApChanRadar(ch);
	if (*radar)
		cywfmIfSetRunning(sc, vap, false, false);
	return (true);
}
