/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: what the firmware permits for wide channels (T53;
 * docs/hostap-wide-dfs.md, sections 2, 3 and 5).
 *
 * hw.cywfm.ap_wide (loader tunable, default 0) switches the whole
 * feature: with 0 nothing below reads from the firmware, the com gets
 * no HT or VHT capability and the channel table stays the 0.18.1 one.
 * With 1, cywfmWideRead() runs at attach and after each country change
 * (from cywfmWlChannels(), before the table is rebuilt): GET_VERSION
 * (the chanspec layout), "nmode", "vhtmode", "bw_cap" for 5 GHz
 * ("mimo_bw_cap" when it is not answered), "rxchain", the "chanspecs"
 * list and "per_chan_info" of each 5 GHz channel, all logged in two
 * lines for the board session.  The capabilities follow from the first
 * read (cywfmWlWideCapsOf()) and stay for the life of the com, as
 * ieee80211_ifattach() takes them once; later reads refresh the list.
 *
 * Context: cywfmWideRead() sleeps (control commands): attach or the
 * country task.  The list is replaced under cywfmWideMtx, which the
 * readers (table filter, BSS snapshot) take for a copy; it nests inside
 * the com lock and takes no other lock.  Compiled, never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wide.h"

#define	CYWFM_WIDE_MCS_1SS	0xfffe	/* MCS 0-9 on one stream, no other */

SYSCTL_DECL(_hw_cywfm);
static int cywfmWideTun;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_wide, CTLFLAG_RDTUN, &cywfmWideTun, 0,
    "Access point: 1: offer 40 and 80 MHz channels (loader tunable)");
static char cywfmWideCounts[96] = "not read";
SYSCTL_STRING(_hw_cywfm, OID_AUTO, chanspecs, CTLFLAG_RD, cywfmWideCounts,
    0, "Chanspecs the firmware listed at the last read, per width");

static struct mtx cywfmWideMtx;
MTX_SYSINIT(cywfmwide, &cywfmWideMtx, "cywfm wide", MTX_DEF);
static struct cywfmWlWide cywfmWideList;	/* cywfmWideMtx */
static struct cywfmWlWideCaps cywfmWideOffer;	/* from the first read */
static bool	cywfmWideOfferSet;

/* cywfmInit(): nothing read from the firmware yet.  Not under a vap. */
void
cywfmWideReset(void)
{

	mtx_lock(&cywfmWideMtx);
	memset(&cywfmWideList, 0, sizeof(cywfmWideList));
	strlcpy(cywfmWideCounts, "not read", sizeof(cywfmWideCounts));
	mtx_unlock(&cywfmWideMtx);
	memset(&cywfmWideOffer, 0, sizeof(cywfmWideOffer));
	cywfmWideOfferSet = false;
}

/* The feature is on (hw.cywfm.ap_wide 1).  Any context. */
bool
cywfmWideOn(void)
{

	return (cywfmWideTun == 1);
}

/* A 32-bit variable, with 4 input bytes when in is not NULL; -1: none. */
static int64_t
cywfmWideInt(struct cywfmSoftc *sc, const char *name, const uint32_t *in)
{
	uint8_t req[4], ans[4];
	size_t len;

	if (in != NULL)
		le32enc(req, *in);
	if (cywfmVarGetIn(sc, name, in != NULL ? req : NULL, in != NULL ?
	    sizeof(req) : 0, ans, sizeof(ans), &len) != 0 || len < sizeof(ans))
		return (-1);
	return ((int64_t)le32dec(ans));
}

/* The values of wide 2 into *fw. */
static void
cywfmWideReadFw(struct cywfmSoftc *sc, struct cywfmWlWideFw *fw)
{
	uint32_t band5 = CYWFM_WL_BWCAP_BAND_5G;
	uint8_t buf[4];
	size_t len;

	fw->layout = cywfmCmdGet(sc, CYWFM_BCDC_CMD_GET_VERSION, NULL, 0, buf,
	    sizeof(buf), &len) == 0 && len >= sizeof(buf) ?
	    (int64_t)le32dec(buf) : -1;
	fw->nmode = cywfmWideInt(sc, "nmode", NULL);
	fw->vhtmode = cywfmWideInt(sc, "vhtmode", NULL);
	fw->bwCap5 = fw->dualband ? cywfmWideInt(sc, "bw_cap", &band5) : -1;
	fw->mimoBwCap = fw->bwCap5 < 0 ? cywfmWideInt(sc, "mimo_bw_cap",
	    NULL) : -1;
	fw->rxchain = cywfmWideInt(sc, "rxchain", NULL);
}

/* The "chanspecs" list (filter all zero: every chanspec) into *w. */
static enum cywfmWlResult
cywfmWideReadList(struct cywfmSoftc *sc, struct cywfmWlWide *w)
{
	uint8_t filter[4] = { 0 };
	enum cywfmWlResult res;
	uint8_t *buf;
	size_t len;

	buf = malloc(CYWFM_WL_CHANSPECS_LEN, M_TEMP, M_WAITOK | M_ZERO);
	if (cywfmVarGetIn(sc, "chanspecs", filter, sizeof(filter), buf,
	    CYWFM_WL_CHANSPECS_LEN, &len) != 0)
		len = 0;
	res = cywfmWlChanspecs(buf, len, w);
	free(buf, M_TEMP);
	return (res);
}

/*
 * "per_chan_info" of 5 GHz channel chan into the marks of *w (radar,
 * not for an access point); sleeps.  Attach, and each start (T53 DFS,
 * cywfm_apdfs.c).  The answer is returned, -1 when there is none.
 */
int64_t
cywfmWideInfoRead(struct cywfmSoftc *sc, struct cywfmWlWide *w,
    unsigned chan)
{
	uint32_t cs;
	int64_t info;

	cs = cywfmWlChanspec(chan, CYWFM_WL_BAND_5G);
	info = cywfmWideInt(sc, "per_chan_info", &cs);
	(void)cywfmWlWideInfo(w, chan, info);
	return (info);
}

/* "per_chan_info" of each 5 GHz channel: the marks of the list. */
static void
cywfmWideReadInfo(struct cywfmSoftc *sc, struct cywfmWlWide *w,
    const uint8_t *ch5g, size_t n5g)
{
	size_t i;

	for (i = 0; i < n5g; i++)
		(void)cywfmWideInfoRead(sc, w, ch5g[i]);
}

/*
 * Read what the firmware permits (wide 2) and keep it; sleeps.  ch5g:
 * the n5g 5 GHz channels of GET_VALID_CHANNELS.  Nothing with ap_wide 0.
 */
void
cywfmWideRead(struct cywfmSoftc *sc, const uint8_t *ch5g, size_t n5g)
{
	struct cywfmWlWideFw fw;
	struct cywfmWlWide *w;
	enum cywfmWlResult res;

	if (!cywfmWideOn())
		return;
	w = malloc(sizeof(*w), M_TEMP, M_WAITOK | M_ZERO);
	fw.dualband = n5g > 0;
	cywfmWideReadFw(sc, &fw);
	res = cywfmWideReadList(sc, w);
	cywfmWideReadInfo(sc, w, ch5g, n5g);
	if (!cywfmWideOfferSet) {
		cywfmWlWideCapsOf(&fw, &cywfmWideOffer);
		cywfmWideOfferSet = true;
	}
	mtx_lock(&cywfmWideMtx);
	cywfmWideList = *w;
	snprintf(cywfmWideCounts, sizeof(cywfmWideCounts), "20 MHz %u, 40 "
	    "MHz %u, 80 MHz %u, skipped %u; 5 GHz radar %u, no AP %u", w->n20,
	    w->n40, w->n80, w->nOther, w->nRadar, w->nNoAp);
	mtx_unlock(&cywfmWideMtx);
	printf("cywfm: wide: layout %jd, nmode %jd, vhtmode %jd, bw_cap 5 GHz "
	    "%jd, mimo_bw_cap %jd, rxchain %jd (-1: not answered)\n",
	    (intmax_t)fw.layout, (intmax_t)fw.nmode, (intmax_t)fw.vhtmode,
	    (intmax_t)fw.bwCap5, (intmax_t)fw.mimoBwCap,
	    (intmax_t)fw.rxchain);
	printf("cywfm: wide: chanspecs %s: %s; offered: HT %s, 40 MHz %s, "
	    "VHT 80 MHz %s\n", cywfmWlResultName(res), cywfmWideCounts,
	    cywfmWideOffer.ht ? "yes" : "no", cywfmWideOffer.ht40 ? "yes" :
	    "no", cywfmWideOffer.vht ? "yes" : "no");
	free(w, M_TEMP);
}

/* What the first read offers; all false with ap_wide 0. */
void
cywfmWideCapsGet(struct cywfmWlWideCaps *caps)
{

	memset(caps, 0, sizeof(*caps));
	if (cywfmWideOn() && cywfmWideOfferSet)
		*caps = cywfmWideOffer;
}

/*
 * HT and VHT capabilities of the com before ieee80211_ifattach() (wide
 * 3): no A-MPDU or A-MSDU bits (the firmware aggregates), one stream,
 * short guard interval, VHT MCS 0-9 on one stream.
 */
void
cywfmWideCaps(struct ieee80211com *ic)
{
	struct cywfmWlWideCaps c;

	cywfmWideCapsGet(&c);
	if (!c.ht)
		return;
	ic->ic_htcaps = IEEE80211_HTC_HT | IEEE80211_HTCAP_SHORTGI20;
	if (c.ht40)
		ic->ic_htcaps |= IEEE80211_HTCAP_CHWIDTH40 |
		    IEEE80211_HTCAP_SHORTGI40;
	ic->ic_txstream = 1;
	ic->ic_rxstream = 1;
	if (c.vht) {
		ic->ic_flags_ext |= IEEE80211_FEXT_VHT;
		ic->ic_vht_cap.vht_cap_info = IEEE80211_VHTCAP_SHORT_GI_80;
		ic->ic_vht_cap.supp_mcs.rx_mcs_map = CYWFM_WIDE_MCS_1SS;
		ic->ic_vht_cap.supp_mcs.tx_mcs_map = CYWFM_WIDE_MCS_1SS;
	}
	printf("cywfm: wide: com capabilities: htcaps 0x%08x, one stream, "
	    "VHT %s\n", ic->ic_htcaps, c.vht ? "80 MHz" : "off");
}

/* A copy of the list; false (out untouched) with ap_wide 0. */
bool
cywfmWideCopy(struct cywfmWlWide *out)
{

	if (!cywfmWideOn())
		return (false);
	mtx_lock(&cywfmWideMtx);
	*out = cywfmWideList;
	mtx_unlock(&cywfmWideMtx);
	return (true);
}
