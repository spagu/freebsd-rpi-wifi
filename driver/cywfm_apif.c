/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: where the access point lives (docs/multi-vap.md sections
 * 2.1 and 3.3).
 *
 * The BSS in hand runs either on the primary interface (slot 0,
 * firmware interface 0, bsscfg 0: the access point alone, as before
 * multi-vap) or on the second one (slot 1, the indexes of its IF event).
 * cywfm_ap.c records it at each start and stop (cywfmApLocSet()); the
 * station join rules, the follow check and the station commands read it
 * (cywfmApLocGet()).
 *
 * A start on the second interface (multi-vap step 5) takes the station's
 * channel at 20 MHz, read from the firmware (chanspec of bsscfg 0; one
 * radio, one channel, docs/multi-vap.md 1.5): cywfmApIfChannel().  On a
 * radar channel the DFS code of a single access point follows the
 * firmware as before (cywfm_apdfs.c).  Its stop is the plan of
 * cywfmWlApConfigStopSecond(): the empty SET_SSID, mpc 1 only with
 * hw.cywfm.ap2_mpc_stop (Linux sends it; with a station on bsscfg 0
 * its effect is unverified), no DOWN.
 *
 * Also the name of a start's security for the log, and the checks of a
 * new hostap vap: on the primary interface only the chip's own
 * address (design 1.2 of docs/hostap-net80211.md); the second
 * vap takes the address the firmware confirmed (cywfm_iface.c).
 *
 * Locking: the location is under cywfmApLocMtx, a leaf lock; any
 * context that may take one.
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

#include "cywfm_var.h"
#include "cywfm_ap.h"
#include "cywfm_wlchan.h"
#include "cywfm_wlif.h"

SYSCTL_DECL(_hw_cywfm);
static int	cywfmAp2MpcStop = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap2_mpc_stop, CTLFLAG_RWTUN,
    &cywfmAp2MpcStop, 0, "Second interface: 1: mpc 1 at the access point's "
    "stop (Linux); 0: mpc stays 0 from the start");

static struct mtx cywfmApLocMtx;
static struct cywfmApLoc cywfmApLocNow;

static const char *const cywfmApSecNames[] = {
	[CYWFM_WL_SEC_OPEN] = "open",
	[CYWFM_WL_SEC_WPA] = "WPA-PSK",
	[CYWFM_WL_SEC_WPA2] = "WPA2-PSK",
	[CYWFM_WL_SEC_WEP] = "WEP",
};

/* The security of a copied BSS by name, for the log. */
const char *
cywfmApSecName(const struct cywfmWlApBss *b)
{
	enum cywfmWlSec s = cywfmWlSecOf(b->privacy, b->wpa1, b->wpa2);

	/* Both elements; without the WPA one it runs as WPA2. */
	if (s == CYWFM_WL_SEC_WPA2 && b->wpa1 && b->wpaIe != NULL)
		return ("WPA/WPA2-PSK");
	return (cywfmApSecNames[s]);
}

/*
 * In cywfmApSnapshot(), com lock held: whether a station vap is in RUN
 * (A7 of the multi-vap review).  Without one, a start on the second interface
 * takes the channel of its BSS node instead of ic_bsschan, which a
 * station join that did not reach RUN may have moved: the channel the
 * access point had before that join stopped it.
 */
void
cywfmApIfSnap(struct ieee80211vap *vap, struct cywfmApBssStart *st)
{
	const struct ieee80211_channel *c = vap->iv_bss->ni_chan;
	struct ieee80211vap *vp;

	IEEE80211_LOCK_ASSERT(vap->iv_ic);
	st->staRun = false;
	TAILQ_FOREACH(vp, &vap->iv_ic->ic_vaps, iv_next)
		if (vp->iv_opmode == IEEE80211_M_STA &&
		    vp->iv_state == IEEE80211_S_RUN)
			st->staRun = true;
	if (st->slot != CYWFM_IF_SECOND || st->staRun ||
	    c == IEEE80211_CHAN_ANYC)
		return;
	st->bss.ch.ctl = c->ic_ieee;
	st->bss.ch.band = IEEE80211_IS_CHAN_5GHZ(c) ? CYWFM_WL_BAND_5G :
	    CYWFM_WL_BAND_2G;
}

/*
 * A start on the second interface: its channel becomes the station's
 * control channel at 20 MHz (chanspec of bsscfg 0, interface 0) while a
 * station is in RUN; otherwise, or when that is not readable, the
 * snapshot's channel (cywfmApIfSnap()) at 20 MHz.  Logged with both
 * chanspecs.  net80211's task, com lock not held, may sleep.
 */
void
cywfmApIfChannel(struct cywfmSoftc *sc, struct cywfmApBssStart *st)
{
	struct cywfmWlApChan *ch = &st->bss.ch;
	enum cywfmWlBand band;
	uint32_t sta = 0, ap = 0;
	unsigned ctl, was = ch->ctl;
	bool ok;

	ok = st->staRun && cywfmVarGetIntIf(sc, 0, CYWFM_WLIF_PLAIN,
	    "chanspec", &sta) == 0 && cywfmWlChanspecChan(sta & 0xffff, &ctl,
	    &band) == CYWFM_WL_OK;
	(void)cywfmVarGetIntIf(sc, st->ifIdx, CYWFM_WLIF_PLAIN, "chanspec",
	    &ap);
	if (ok) {
		ch->ctl = ch->centre = ctl;
		ch->band = band;
	} else
		ch->centre = ch->ctl;
	ch->width = 20;
	printf("cywfm: ap: second interface: chanspec 0x%04x on bsscfg 0 "
	    "(station), 0x%04x on bsscfg %d before the start; channel %u at "
	    "20 MHz (%s, net80211 channel %u)\n", sta & 0xffff, ap & 0xffff,
	    st->bssCfg, ch->ctl, ok ? "the station's" : !st->staRun ?
	    "station not in RUN: the access point's own" :
	    "station chanspec not read: net80211's", was);
}

/*
 * The stop plan of the start in hand; true when it was the primary's
 * (DOWN and UP sent: the next station join sets infra again).
 */
bool
cywfmApIfStopPlan(struct cywfmApBssStart *st)
{

	if (st->slot == CYWFM_IF_SECOND) {
		(void)cywfmWlApConfigStopSecond(&st->saved, cywfmAp2MpcStop != 0,
		    &st->plan);
		return (false);
	}
	(void)cywfmWlApConfigStop(&st->saved, &st->plan);
	return (true);
}

/* The BSS in hand started (loc->up) or stopped; net80211's task. */
void
cywfmApLocSet(const struct cywfmApLoc *loc)
{

	mtx_lock(&cywfmApLocMtx);
	cywfmApLocNow = *loc;
	mtx_unlock(&cywfmApLocMtx);
}

/* Where the BSS in hand runs, or ran last (up false). */
void
cywfmApLocGet(struct cywfmApLoc *loc)
{

	mtx_lock(&cywfmApLocMtx);
	*loc = cywfmApLocNow;
	mtx_unlock(&cywfmApLocMtx);
}

/* The firmware interface of the BSS in hand: 0 alone, else its own. */
uint8_t
cywfmApLocIf(void)
{
	struct cywfmApLoc loc;

	cywfmApLocGet(&loc);
	return (loc.ifIdx);
}

/* A station join stopped the BSS in hand: the follow task restores it. */
void
cywfmApLocJoinStop(void)
{

	mtx_lock(&cywfmApLocMtx);
	cywfmApLocNow.joinStop = true;
	mtx_unlock(&cywfmApLocMtx);
}

/* Only the up flag goes; slot, indexes and channel stay for the log. */
void
cywfmApLocDown(void)
{

	mtx_lock(&cywfmApLocMtx);
	cywfmApLocNow.up = false;
	mtx_unlock(&cywfmApLocMtx);
}

/*
 * May a hostap vap be made with these clone flags and this address on
 * the primary interface (design 1.2)?  The firmware's BSSID there is
 * the chip's own address.
 */
bool
cywfmApVapCheck(struct ieee80211com *ic, int flags, const uint8_t *mac)
{

	if ((flags & (IEEE80211_CLONE_BSSID | IEEE80211_CLONE_MACADDR)) != 0 ||
	    !IEEE80211_ADDR_EQ(mac, ic->ic_macaddr)) {
		printf("cywfm: hostap: only on the chip's own address (no "
		    "bssid or wlanaddr option)\n");
		return (false);
	}
	return (true);
}

/* After ieee80211_vap_setup(): net80211 does not age stations (1.2). */
void
cywfmApVapSetup(struct ieee80211vap *vap)
{

	vap->iv_flags_ext &= ~IEEE80211_FEXT_INACT;
}

/* From cywfmApAttach(). */
void
cywfmApLocAttach(void)
{

	mtx_init(&cywfmApLocMtx, "cywfm ap where", NULL, MTX_DEF);
	memset(&cywfmApLocNow, 0, sizeof(cywfmApLocNow));
}

/* From cywfmApDetach(): every vap has gone. */
void
cywfmApLocDetach(void)
{

	mtx_destroy(&cywfmApLocMtx);
}
