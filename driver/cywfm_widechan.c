/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: wide channels in net80211 (T53; docs/hostap-wide-dfs.md,
 * sections 3-5).
 *
 * cywfmWideBands() and cywfmWideFilter() shape the channel table of
 * cywfmWlRadioCaps() (attach, country change, ic_getradiocaps): HT20 at
 * both bands, HT40 and VHT80 at 5 GHz as the first read offers, then
 * every 40 or 80 MHz entry whose chanspec the firmware did not list is
 * removed and every entry cywfmWlApChanOk() refuses is flagged
 * IEEE80211_CHAN_NOHOSTAP, so `ifconfig wlan0 channel` refuses it on a
 * hostap vap; station mode never looks at that flag.
 *
 * cywfmWideVapSta() keeps a station vap as in 0.18.1 (wide 4): no HT or
 * VHT flags at create, and again at every state change, since
 * IEEE80211_IOC_HTCONF and VHTCONF set them without a capability check.
 *
 * cywfmWideApChan() takes width and centre of a BSS start from
 * ic_bsschan, com lock held; cywfmWideApCheck() reads the chanspec back
 * after the start.  With hw.cywfm.ap_wide 0 every function here but the
 * last two does nothing, and those see 20 MHz channels only.  Compiled,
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

#include "cywfm_var.h"
#include "cywfm_wide.h"
#include "cywfm_wlif.h"

#define	CYWFM_WIDE_STA_HT	(IEEE80211_FHT_HT | IEEE80211_FHT_HTCOMPAT | \
	IEEE80211_FHT_USEHT40 | IEEE80211_FHT_SHORTGI20 | \
	IEEE80211_FHT_SHORTGI40 | IEEE80211_FHT_AMPDU_RX | \
	IEEE80211_FHT_AMSDU_RX)

SYSCTL_DECL(_hw_cywfm);
static u_int	cywfmWideApCs;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_chanspec, CTLFLAG_RD, &cywfmWideApCs, 0,
    "Access point: chanspec sent at the last BSS start");
static int	cywfmWideDropped = -1, cywfmWideBarred = -1;	/* last logged */

/* cywfmInit(): no BSS started, nothing logged. */
void
cywfmWideChanReset(void)
{

	cywfmWideApCs = 0;
	cywfmWideDropped = cywfmWideBarred = -1;
}

/* Band bits for one band of the table; the width flags for 5 GHz. */
int
cywfmWideBands(uint8_t *bands, bool band5)
{
	struct cywfmWlWideCaps c;
	int cbw = 0;

	cywfmWideCapsGet(&c);
	if (!c.ht)
		return (0);
	if (!band5) {
		setbit(bands, IEEE80211_MODE_11NG);
		return (0);
	}
	setbit(bands, IEEE80211_MODE_11NA);
	if (c.ht40)
		cbw |= NET80211_CBW_FLAG_HT40;
	if (c.vht) {
		setbit(bands, IEEE80211_MODE_VHT_5GHZ);
		cbw |= NET80211_CBW_FLAG_VHT80;
	}
	return (cbw);
}

/*
 * Width and centre of a net80211 channel (wide 5): the BSS start
 * (cywfmApSnapshot()), the table filter and the monitor vap's chanspec
 * (cywfmMonVapChannel()).
 */
void
cywfmWideChanOf(const struct ieee80211_channel *c, struct cywfmWlApChan *ch)
{

	ch->ctl = c->ic_ieee;
	ch->band = IEEE80211_IS_CHAN_5GHZ(c) ? CYWFM_WL_BAND_5G :
	    CYWFM_WL_BAND_2G;
	ch->width = 20;
	ch->centre = ch->ctl;
	if (IEEE80211_IS_CHAN_VHT80(c)) {
		ch->width = 80;
		ch->centre = c->ic_vht_ch_freq1;
	} else if (IEEE80211_IS_CHAN_HT40U(c)) {
		ch->width = 40;
		ch->centre = ch->ctl + 2;
	} else if (IEEE80211_IS_CHAN_HT40D(c)) {
		ch->width = 40;
		ch->centre = ch->ctl - 2;
	}
}

/*
 * Remove wide entries the firmware did not list, flag the refused ones
 * NOHOSTAP (wide 3); any context that may hold the com lock.
 */
void
cywfmWideFilter(struct ieee80211_channel *chans, int *nchans)
{
	struct cywfmWlWide w;
	struct cywfmWlApChan ch;
	int i, n = 0, dropped, barred = 0;

	if (!cywfmWideCopy(&w))
		return;
	for (i = 0; i < *nchans; i++) {
		cywfmWideChanOf(&chans[i], &ch);
		ch.dualband = true;
		ch.wide = &w;
		if (ch.width > 20 &&
		    !cywfmWlWideHas(&w, ch.ctl, ch.centre, ch.width))
			continue;
		chans[n] = chans[i];
		if (cywfmWlApChanOk(&ch) != CYWFM_WL_OK) {
			chans[n].ic_flags |= IEEE80211_CHAN_NOHOSTAP;
			barred++;
		}
		n++;
	}
	dropped = *nchans - n;
	*nchans = n;
	if (dropped != cywfmWideDropped || barred != cywfmWideBarred)
		printf("cywfm: wide: channel table %d entries, %d wide ones "
		    "not in the firmware's list removed, %d not for an access "
		    "point\n", n, dropped, barred);
	cywfmWideDropped = dropped;
	cywfmWideBarred = barred;
}

/* A station vap stays legacy (wide 4); create: after vap setup. */
void
cywfmWideVapSta(struct ieee80211vap *vap, bool create)
{

	if (vap->iv_opmode != IEEE80211_M_STA || !cywfmWideOn())
		return;
	vap->iv_flags_ht &= ~CYWFM_WIDE_STA_HT;
	vap->iv_vht_flags = 0;
	if (create) {
		vap->iv_htcaps = 0;
		vap->iv_vht_cap.vht_cap_info = 0;
		vap->iv_vhtextcaps = 0;
	}
}

/* True when the com has a 5 GHz channel: the chip is dual band. */
static bool
cywfmWideDualband(const struct ieee80211com *ic)
{
	int i;

	for (i = 0; i < ic->ic_nchans; i++)
		if (IEEE80211_IS_CHAN_5GHZ(&ic->ic_channels[i]))
			return (true);
	return (false);
}

/*
 * The channel of a BSS start from ic_bsschan, com lock held; *wide gets
 * a copy of the firmware's list and ch->wide points at it (NULL with
 * ap_wide 0).
 */
void
cywfmWideApChan(struct ieee80211com *ic, struct cywfmWlApChan *ch,
    struct cywfmWlWide *wide)
{

	IEEE80211_LOCK_ASSERT(ic);
	cywfmWideChanOf(ic->ic_bsschan, ch);
	ch->dualband = cywfmWideDualband(ic);
	ch->wide = cywfmWideCopy(wide) ? wide : NULL;
}

/*
 * After a BSS start, may sleep: keep the chanspec sent for the sysctl,
 * read the firmware's back (W7, W9) and log both.
 */
void
cywfmWideApCheck(struct cywfmSoftc *sc, uint8_t ifIdx, uint16_t sent)
{
	uint32_t now;

	cywfmWideApCs = sent;
	/* On the access point's interface (T54); interface 0 alone. */
	if (cywfmVarGetIntIf(sc, ifIdx, CYWFM_WLIF_PLAIN, "chanspec",
	    &now) != 0) {
		printf("cywfm: ap: chanspec 0x%04x sent, not read back\n",
		    sent);
		return;
	}
	now &= 0xffff;
	printf("cywfm: ap: chanspec 0x%04x sent, 0x%04x read back%s\n", sent,
	    now, now == sent ? "" : ": the firmware runs another channel or "
	    "width");
}
