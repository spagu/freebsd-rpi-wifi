/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The chanspec encoder and decoder, the "chanspecs" list and the
 * offer of wide channels, the comparison of a country's channel table
 * with net80211's; layouts in cywfm_wlchan.h.  The only
 * chanspec encoder of the driver: cywfmWlChanspec() (cywfm_wlkey.c)
 * is the 20 MHz case of cywfmWlChanspecBw().  No kernel dependencies:
 * tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlchan.h"

#define	CYWFM_WL_MIMO_40ALL	1	/* mimo_bw_cap: 40 MHz everywhere */
#define	CYWFM_WL_MIMO_40IN5G	2	/* 20 at 2.4 GHz, 40 at 5 GHz */

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

/* 20 MHz channels in a width, and the width code; 0 for no code. */
static unsigned
cywfmWlBwSpan(unsigned width, uint16_t *code)
{

	switch (width) {
	case 20:
		*code = CYWFM_WL_CHSPEC_BW_20;
		return (1);
	case 40:
		*code = CYWFM_WL_CHSPEC_BW_40;
		return (2);
	case 80:
		*code = CYWFM_WL_CHSPEC_BW_80;
		return (4);
	default:
		return (0);
	}
}

uint16_t
cywfmWlChanspecBw(unsigned ctl, unsigned centre, enum cywfmWlBand band,
    unsigned width)
{
	unsigned n, low;
	uint16_t code = 0;

	n = cywfmWlBwSpan(width, &code);
	if (n == 0 || (band != CYWFM_WL_BAND_2G && band != CYWFM_WL_BAND_5G) ||
	    (band == CYWFM_WL_BAND_2G && n > 2))
		return (0);
	if (ctl == 0 || centre > CYWFM_WL_CHSPEC_CHAN || centre <= 2 * (n - 1))
		return (0);
	low = centre - 2 * (n - 1);
	if (ctl < low || (ctl - low) % 4 != 0 || (ctl - low) / 4 >= n)
		return (0);
	return ((uint16_t)(centre | ((ctl - low) / 4) <<
	    CYWFM_WL_CHSPEC_SB_SHIFT | code |
	    (band == CYWFM_WL_BAND_5G ? CYWFM_WL_CHSPEC_BAND_5G : 0)));
}

enum cywfmWlResult
cywfmWlChanspecDecode(uint32_t chanspec, unsigned *ctl, unsigned *centre,
    unsigned *width, enum cywfmWlBand *band)
{
	uint32_t b = chanspec & CYWFM_WL_CHSPEC_BAND;
	unsigned c = chanspec & CYWFM_WL_CHSPEC_CHAN;
	unsigned sb = (chanspec & CYWFM_WL_CHSPEC_SB) >>
	    CYWFM_WL_CHSPEC_SB_SHIFT;
	unsigned n;

	switch (chanspec & CYWFM_WL_CHSPEC_BW) {
	case CYWFM_WL_CHSPEC_BW_20:
		n = 1;
		break;
	case CYWFM_WL_CHSPEC_BW_40:
		n = 2;
		break;
	case CYWFM_WL_CHSPEC_BW_80:
		n = 4;
		break;
	case CYWFM_WL_CHSPEC_BW_160:
		n = 8;
		break;
	default:
		return (CYWFM_WL_BAD_CHAN);
	}
	if (c == 0 || sb >= n || c <= 2 * (n - 1) ||
	    (b != 0 && b != CYWFM_WL_CHSPEC_BAND_5G))
		return (CYWFM_WL_BAD_CHAN);
	/* 2.4 GHz has no 80 or 160 MHz channel (as in cywfmWlChanspecBw()). */
	if (b == 0 && n > 2)
		return (CYWFM_WL_BAD_CHAN);
	/* The control channel can pass the centre's 255 (160 MHz, sideband 7). */
	if (c - 2 * (n - 1) + 4 * sb >= CYWFM_WL_CHAN_NUM)
		return (CYWFM_WL_BAD_CHAN);
	*ctl = c - 2 * (n - 1) + 4 * sb;
	*centre = c;
	*width = 20 * n;
	*band = b == 0 ? CYWFM_WL_BAND_2G : CYWFM_WL_BAND_5G;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlChanspecChan(uint32_t chanspec, unsigned *chan,
    enum cywfmWlBand *band)
{
	unsigned centre, width;

	return (cywfmWlChanspecDecode(chanspec, chan, &centre, &width, band));
}

/* Count one chanspec of the list and keep a 5 GHz wide one. */
static void
cywfmWlWideAdd(struct cywfmWlWide *w, uint32_t chanspec)
{
	enum cywfmWlBand band;
	unsigned ctl, centre, width;

	if (cywfmWlChanspecDecode(chanspec, &ctl, &centre, &width, &band) !=
	    CYWFM_WL_OK || width > 80) {
		w->nOther++;
		return;
	}
	if (width == 20) {
		w->n20++;
		return;
	}
	if (width == 40)
		w->n40++;
	else
		w->n80++;
	if (band != CYWFM_WL_BAND_5G)
		return;		/* 2.4 GHz stays 20 MHz (wide 2) */
	if (width == 40) {
		w->bits[ctl] |= ctl < centre ? CYWFM_WL_WIDE_40U :
		    CYWFM_WL_WIDE_40D;
		return;
	}
	w->bits[ctl] |= CYWFM_WL_WIDE_80;
	w->centre80[ctl] = (uint8_t)centre;
}

enum cywfmWlResult
cywfmWlChanspecs(const uint8_t *buf, size_t len, struct cywfmWlWide *w)
{
	uint32_t count, i;

	memset(w, 0, sizeof(*w));
	if (len < 4)
		return (CYWFM_WL_SHORT);
	count = getLe32(buf);
	if (count > (len - 4) / 4)
		return (CYWFM_WL_BAD_LEN);
	for (i = 0; i < count; i++)
		cywfmWlWideAdd(w, getLe32(buf + 4 + 4 * i));
	return (CYWFM_WL_OK);
}

bool
cywfmWlWideHas(const struct cywfmWlWide *w, unsigned ctl, unsigned centre,
    unsigned width)
{

	if (ctl >= CYWFM_WL_CHAN_NUM)
		return (false);
	switch (width) {
	case 20:
		return (centre == ctl);
	case 40:
		return ((centre == ctl + 2 &&
		    (w->bits[ctl] & CYWFM_WL_WIDE_40U) != 0) ||
		    (centre + 2 == ctl &&
		    (w->bits[ctl] & CYWFM_WL_WIDE_40D) != 0));
	case 80:
		return ((w->bits[ctl] & CYWFM_WL_WIDE_80) != 0 &&
		    w->centre80[ctl] == centre);
	default:
		return (false);
	}
}

/* Count a mark that comes or goes. */
static void
cywfmWlWideCount(unsigned *n, uint8_t was, uint8_t now, uint8_t bit)
{

	if ((was & bit) == 0 && (now & bit) != 0)
		(*n)++;
	else if ((was & bit) != 0 && (now & bit) == 0)
		(*n)--;
}

bool
cywfmWlWideInfo(struct cywfmWlWide *w, unsigned chan, int64_t info)
{
	uint8_t m = 0, was;

	if (chan >= CYWFM_WL_CHAN_NUM)
		return (false);
	if (info < 0)
		m = chan >= 52 && chan <= 144 ? CYWFM_WL_WIDE_RADAR : 0;
	else {
		if ((info & CYWFM_WL_CHINFO_RADAR) != 0)
			m |= CYWFM_WL_WIDE_RADAR;
		if ((info & CYWFM_WL_CHINFO_INACTIVE) != 0 ||
		    (info & (CYWFM_WL_CHINFO_PASSIVE |
		    CYWFM_WL_CHINFO_RADAR)) == CYWFM_WL_CHINFO_PASSIVE)
			m |= CYWFM_WL_WIDE_NOAP;
	}
	was = w->bits[chan];
	cywfmWlWideCount(&w->nNoAp, was, m, CYWFM_WL_WIDE_NOAP);
	cywfmWlWideCount(&w->nRadar, was, m, CYWFM_WL_WIDE_RADAR);
	w->bits[chan] = (uint8_t)((was & ~(CYWFM_WL_WIDE_NOAP |
	    CYWFM_WL_WIDE_RADAR)) | m);
	return ((m & CYWFM_WL_WIDE_NOAP) != 0);
}

void
cywfmWlWideCapsOf(const struct cywfmWlWideFw *fw,
    struct cywfmWlWideCaps *caps)
{
	int64_t bw = fw->bwCap5;

	if (bw < 0)
		bw = fw->mimoBwCap == CYWFM_WL_MIMO_40ALL ||
		    fw->mimoBwCap == CYWFM_WL_MIMO_40IN5G ?
		    CYWFM_WL_BWCAP_20 | CYWFM_WL_BWCAP_40 : CYWFM_WL_BWCAP_20;
	caps->ht = fw->nmode == 1;
	caps->ht40 = caps->ht && fw->dualband &&
	    fw->layout == CYWFM_WL_CHSPEC_LAYOUT_AC &&
	    (bw & CYWFM_WL_BWCAP_40) != 0;
	caps->vht = caps->ht40 && fw->vhtmode == 1 &&
	    (bw & CYWFM_WL_BWCAP_80) != 0;
}

/* True when two entries have the same identity under the mask. */
static bool
cywfmWlChanSame(const uint8_t *a, const uint8_t *b, const uint8_t *keyMask,
    size_t keyLen)
{
	size_t k;

	for (k = 0; k < keyLen; k++)
		if (((a[k] ^ b[k]) & keyMask[k]) != 0)
			return (false);
	return (true);
}

enum cywfmWlChanTable
cywfmWlChanTableCmp(const void *cur, size_t curN, const void *next,
    size_t nextN, size_t size, const uint8_t *keyMask, size_t keyLen)
{
	const uint8_t *a = cur, *b = next;
	size_t i, n;

	if (curN == nextN && memcmp(a, b, curN * size) == 0)
		return (CYWFM_WL_CHT_SAME);
	n = curN < nextN ? curN : nextN;
	for (i = 0; i < n; i++)
		if (!cywfmWlChanSame(a + i * size, b + i * size, keyMask,
		    keyLen))
			return (CYWFM_WL_CHT_LAYOUT);
	return (curN == nextN ? CYWFM_WL_CHT_VALUES : CYWFM_WL_CHT_TAIL);
}

const char *
cywfmWlChanTableName(enum cywfmWlChanTable t)
{

	switch (t) {
	case CYWFM_WL_CHT_SAME:
		return ("unchanged");
	case CYWFM_WL_CHT_VALUES:
		return ("same channels, new values");
	case CYWFM_WL_CHT_TAIL:
		return ("channels added or removed after the kept ones");
	case CYWFM_WL_CHT_LAYOUT:
		return ("channels added, removed or moved");
	default:
		return ("?");
	}
}
