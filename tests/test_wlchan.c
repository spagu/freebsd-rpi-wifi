/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlchan.c (T53): the chanspec encoder
 * and decoder, the "chanspecs" list with crafted answers, the
 * per-channel marks and the offer of wide channels.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_wlchan.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
putLe32(uint8_t *p, uint32_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

/* The examples of docs/hostap-wide-dfs.md, section 1. */
static void
testEncode(void)
{
	enum cywfmWlBand g = CYWFM_WL_BAND_2G, a = CYWFM_WL_BAND_5G;

	CHECK(cywfmWlChanspecBw(36, 36, a, 20) == 0xd024);
	CHECK(cywfmWlChanspecBw(36, 38, a, 40) == 0xd826);
	CHECK(cywfmWlChanspecBw(40, 38, a, 40) == 0xd926);
	CHECK(cywfmWlChanspecBw(36, 42, a, 80) == 0xe02a);
	CHECK(cywfmWlChanspecBw(48, 42, a, 80) == 0xe32a);
	CHECK(cywfmWlChanspecBw(149, 155, a, 80) == 0xe09b);
	CHECK(cywfmWlChanspecBw(1, 3, g, 40) == 0x1803);
	CHECK(cywfmWlChanspecBw(6, 6, g, 20) == 0x1006);
	/* Refused: no width code, 80 at 2.4 GHz, unknown band. */
	CHECK(cywfmWlChanspecBw(36, 50, a, 160) == 0);
	CHECK(cywfmWlChanspecBw(36, 36, a, 0) == 0);
	CHECK(cywfmWlChanspecBw(1, 7, g, 80) == 0);
	CHECK(cywfmWlChanspecBw(36, 36, (enum cywfmWlBand)7, 20) == 0);
	/* Refused: channel 0, centre too high or too low, ctl outside. */
	CHECK(cywfmWlChanspecBw(0, 0, a, 20) == 0);
	CHECK(cywfmWlChanspecBw(256, 256, a, 20) == 0);
	CHECK(cywfmWlChanspecBw(1, 2, g, 40) == 0);
	CHECK(cywfmWlChanspecBw(36, 38, a, 20) == 0);
	CHECK(cywfmWlChanspecBw(34, 38, a, 40) == 0);
	CHECK(cywfmWlChanspecBw(37, 38, a, 40) == 0);
	CHECK(cywfmWlChanspecBw(44, 38, a, 40) == 0);
}

static void
testDecode(void)
{
	unsigned chan = 0;
	enum cywfmWlBand band = CYWFM_WL_BAND_5G;

	/* Channel 6, 20 MHz, 2.4 GHz. */
	CHECK(cywfmWlChanspecChan(0x1006, &chan, &band) == CYWFM_WL_OK);
	CHECK(chan == 6 && band == CYWFM_WL_BAND_2G);
	/* Channel 149, 20 MHz, 5 GHz. */
	CHECK(cywfmWlChanspecChan(0xd095, &chan, &band) == CYWFM_WL_OK);
	CHECK(chan == 149 && band == CYWFM_WL_BAND_5G);
	/* Round trip with the encoder of the join. */
	CHECK(cywfmWlChanspecChan(0xc000 | 0x1000 | 36, &chan, &band) ==
	    CYWFM_WL_OK && chan == 36 && band == CYWFM_WL_BAND_5G);
	/*
	 * Wider channels carry the centre channel; the primary channel
	 * follows from the sideband.  80 MHz around 42 (36-48), seen on the
	 * machine with the primary channel 36: sideband 0.
	 */
	CHECK(cywfmWlChanspecChan(0xe02a, &chan, &band) == CYWFM_WL_OK &&
	    chan == 36 && band == CYWFM_WL_BAND_5G);
	/* 80 MHz around 42, sideband 3: primary 48. */
	CHECK(cywfmWlChanspecChan(0xe32a, &chan, &band) == CYWFM_WL_OK &&
	    chan == 48);
	/* 40 MHz around 38, sidebands 0 and 1: primaries 36 and 40. */
	CHECK(cywfmWlChanspecChan(0xd826, &chan, &band) == CYWFM_WL_OK &&
	    chan == 36);
	CHECK(cywfmWlChanspecChan(0xd926, &chan, &band) == CYWFM_WL_OK &&
	    chan == 40);
	/* 40 MHz at 2.4 GHz around 3, sideband 1: primary 5. */
	CHECK(cywfmWlChanspecChan(0x1903, &chan, &band) == CYWFM_WL_OK &&
	    chan == 5 && band == CYWFM_WL_BAND_2G);
	/* 160 MHz around 50 (36-64), sideband 7: primary 64. */
	CHECK(cywfmWlChanspecChan(0xef32, &chan, &band) == CYWFM_WL_OK &&
	    chan == 64);
	/* Control channel above 255, 2.4 GHz at 80 and 160 MHz: refused. */
	CHECK(cywfmWlChanspecChan(0xefff, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0xe3ff, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0x200a, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0x2a32, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0x2832, &chan, &band) == CYWFM_WL_BAD_CHAN);
	/* Sideband beyond the width, or below channel 1. */
	CHECK(cywfmWlChanspecChan(0xd226, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0xd802, &chan, &band) == CYWFM_WL_BAD_CHAN);
	/* 80+80 MHz and widths without a code. */
	CHECK(cywfmWlChanspecChan(0xf02a, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0xc82a, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0xc02a, &chan, &band) == CYWFM_WL_BAD_CHAN);
	/* No channel, or a band that does not exist. */
	CHECK(cywfmWlChanspecChan(0x1000, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0x5006, &chan, &band) == CYWFM_WL_BAD_CHAN);
	CHECK(cywfmWlChanspecChan(0x9006, &chan, &band) == CYWFM_WL_BAD_CHAN);
}

/* Decode gives the centre and width too; round trip with the encoder. */
static void
testDecodeWide(void)
{
	enum cywfmWlBand band = CYWFM_WL_BAND_2G;
	unsigned ctl = 0, centre = 0, width = 0;

	CHECK(cywfmWlChanspecDecode(0xe32a, &ctl, &centre, &width, &band) ==
	    CYWFM_WL_OK && ctl == 48 && centre == 42 && width == 80 &&
	    band == CYWFM_WL_BAND_5G);
	CHECK(cywfmWlChanspecBw(ctl, centre, band, width) == 0xe32a);
}

/* A crafted "chanspecs" answer of n words. */
static size_t
answer(uint8_t *buf, uint32_t count, const uint32_t *words, size_t n)
{
	size_t i;

	putLe32(buf, count);
	for (i = 0; i < n; i++)
		putLe32(buf + 4 + 4 * i, words[i]);
	return (4 + 4 * n);
}

static void
testList(void)
{
	static const uint32_t words[] = {
		0x1001, 0x1803,		/* 2.4 GHz 20 and 40: counted only */
		0xd024, 0xd826, 0xd926,	/* 36, 36/40 at 40 MHz */
		0xe02a, 0xe32a,		/* 36 and 48 at 80 MHz */
		0xf02a,			/* 80+80: skipped */
		0xe82a,			/* 160 around 42: skipped */
		0x1000,			/* channel 0: skipped */
		0xe3ff,			/* control 261: skipped */
		0x0001d09b		/* upper bits ignored: 155 at 20 */
	};
	uint8_t buf[4 + 4 * 16];
	struct cywfmWlWide w;
	size_t len;

	len = answer(buf, 12, words, 12);
	CHECK(cywfmWlChanspecs(buf, len, &w) == CYWFM_WL_OK);
	CHECK(w.n20 == 3 && w.n40 == 3 && w.n80 == 2 && w.nOther == 4);
	CHECK(w.bits[36] == (CYWFM_WL_WIDE_40U | CYWFM_WL_WIDE_80));
	CHECK(w.bits[40] == CYWFM_WL_WIDE_40D);
	CHECK(w.bits[48] == CYWFM_WL_WIDE_80 && w.centre80[48] == 42);
	CHECK(w.bits[1] == 0);
	CHECK(cywfmWlWideHas(&w, 36, 38, 40));
	CHECK(cywfmWlWideHas(&w, 40, 38, 40));
	CHECK(!cywfmWlWideHas(&w, 40, 42, 40));
	CHECK(!cywfmWlWideHas(&w, 36, 34, 40));
	CHECK(cywfmWlWideHas(&w, 36, 42, 80));
	CHECK(!cywfmWlWideHas(&w, 36, 46, 80));
	CHECK(!cywfmWlWideHas(&w, 44, 42, 80));
	CHECK(cywfmWlWideHas(&w, 44, 44, 20));
	CHECK(!cywfmWlWideHas(&w, 44, 46, 20));
	CHECK(!cywfmWlWideHas(&w, 36, 50, 160));
	CHECK(!cywfmWlWideHas(&w, 300, 302, 40));
	/* Short, count beyond the answer, odd length; all clear w. */
	CHECK(cywfmWlChanspecs(buf, 3, &w) == CYWFM_WL_SHORT);
	CHECK(w.bits[36] == 0 && w.n20 == 0);
	len = answer(buf, 13, words, 12);
	CHECK(cywfmWlChanspecs(buf, len, &w) == CYWFM_WL_BAD_LEN);
	len = answer(buf, 2, words, 2);
	CHECK(cywfmWlChanspecs(buf, len - 1, &w) == CYWFM_WL_BAD_LEN);
	CHECK(cywfmWlChanspecs(buf, len + 3, &w) == CYWFM_WL_OK &&
	    w.n20 == 1 && w.n40 == 1);
	len = answer(buf, 0, words, 0);
	CHECK(cywfmWlChanspecs(buf, len, &w) == CYWFM_WL_OK && w.n20 == 0);
}

static void
testInfo(void)
{
	struct cywfmWlWide w;

	memset(&w, 0, sizeof(w));
	w.bits[52] = CYWFM_WL_WIDE_40U;
	/* Valid, 5 GHz: nothing. */
	CHECK(!cywfmWlWideInfo(&w, 36, 0x07));
	CHECK(w.bits[36] == 0 && w.nNoAp == 0 && w.nRadar == 0);
	/* Radar, and radar with passive: the firmware's DFS, allowed. */
	CHECK(!cywfmWlWideInfo(&w, 52, 0x0f));
	CHECK(w.bits[52] == (CYWFM_WL_WIDE_40U | CYWFM_WL_WIDE_RADAR));
	CHECK(!cywfmWlWideInfo(&w, 52, 0x2f) && w.nRadar == 1);
	/* Inactive after radar, passive alone: not for an access point. */
	CHECK(cywfmWlWideInfo(&w, 100, 0x1f) && w.nNoAp == 1 &&
	    w.nRadar == 2);
	CHECK(cywfmWlWideInfo(&w, 149, 0x27) && w.nNoAp == 2);
	/* A new answer replaces the marks. */
	CHECK(!cywfmWlWideInfo(&w, 100, 0x0f) && w.nNoAp == 1 &&
	    w.nRadar == 2);
	CHECK(!cywfmWlWideInfo(&w, 52, 0x07) && w.nRadar == 1 &&
	    w.bits[52] == CYWFM_WL_WIDE_40U);
	/* Not answered: radar assumed for 52-144 only. */
	CHECK(!cywfmWlWideInfo(&w, 56, -1) &&
	    w.bits[56] == CYWFM_WL_WIDE_RADAR);
	CHECK(!cywfmWlWideInfo(&w, 144, -1) && w.nRadar == 3);
	CHECK(!cywfmWlWideInfo(&w, 48, -1) && w.bits[48] == 0);
	CHECK(!cywfmWlWideInfo(&w, 149, -1) && w.bits[149] == 0 &&
	    w.nNoAp == 0);
	CHECK(!cywfmWlWideInfo(&w, 256, 0x08) && w.nRadar == 3);
}

static void
testCaps(void)
{
	struct cywfmWlWideFw fw = { 2, 1, 1, 0x7, -1, 1, true };
	struct cywfmWlWideCaps c;

	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht && c.ht40 && c.vht);
	fw.bwCap5 = 0x3;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht && c.ht40 && !c.vht);
	fw.bwCap5 = 0x7;
	fw.vhtmode = -1;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht40 && !c.vht);
	/* Without bw_cap: mimo_bw_cap 1 or 2 give 40, never 80. */
	fw.vhtmode = 1;
	fw.bwCap5 = -1;
	fw.mimoBwCap = 2;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht40 && !c.vht);
	fw.mimoBwCap = 1;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht40);
	fw.mimoBwCap = 0;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht && !c.ht40);
	/* Layout 1, single band, no nmode: nothing wide. */
	fw.bwCap5 = 0x7;
	fw.layout = 1;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht && !c.ht40 && !c.vht);
	fw.layout = 2;
	fw.dualband = false;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(c.ht && !c.ht40);
	fw.nmode = 0;
	cywfmWlWideCapsOf(&fw, &c);
	CHECK(!c.ht && !c.ht40 && !c.vht);
}

/*
 * Channel tables after a country change: entries of 4 bytes, the first
 * 2 the identity (as flags, frequency and number of a net80211 entry),
 * all bits of both bytes counting.
 */
static void
testTable(void)
{
	static const uint8_t all[] = { 0xff, 0xff };
	static const uint8_t cur[] = { 1, 6, 9, 9, 1, 11, 9, 9 };
	static const uint8_t same[] = { 1, 6, 9, 9, 1, 11, 9, 9 };
	static const uint8_t power[] = { 1, 6, 8, 9, 1, 11, 9, 7 };
	static const uint8_t moved[] = { 1, 11, 9, 9, 1, 6, 9, 9 };
	static const uint8_t grown[] = { 1, 6, 9, 9, 1, 11, 9, 9, 1, 13, 9, 9 };
	static const uint8_t flag[] = { 0x81, 6, 9, 9, 1, 11, 9, 9 };
	static const uint8_t low[] = { 0x7f, 0xff };

	CHECK(cywfmWlChanTableCmp(cur, 2, same, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_SAME);
	CHECK(cywfmWlChanTableCmp(cur, 0, same, 0, 4, all, 2) ==
	    CYWFM_WL_CHT_SAME);
	CHECK(cywfmWlChanTableCmp(cur, 2, power, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_VALUES);
	CHECK(cywfmWlChanTableCmp(cur, 2, moved, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_LAYOUT);
	/* Entries added or removed after the kept ones: nothing moves. */
	CHECK(cywfmWlChanTableCmp(cur, 2, same, 1, 4, all, 2) ==
	    CYWFM_WL_CHT_TAIL);
	CHECK(cywfmWlChanTableCmp(cur, 1, same, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_TAIL);
	CHECK(cywfmWlChanTableCmp(cur, 2, grown, 3, 4, all, 2) ==
	    CYWFM_WL_CHT_TAIL);
	CHECK(cywfmWlChanTableCmp(grown, 3, cur, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_TAIL);
	CHECK(cywfmWlChanTableCmp(cur, 0, grown, 3, 4, all, 2) ==
	    CYWFM_WL_CHT_TAIL);
	/* An entry before the end that changes: everything after moves. */
	CHECK(cywfmWlChanTableCmp(moved, 2, grown, 3, 4, all, 2) ==
	    CYWFM_WL_CHT_LAYOUT);
	/* Only the identity counts for the layout. */
	CHECK(cywfmWlChanTableCmp(cur, 2, moved, 2, 4, all, 0) ==
	    CYWFM_WL_CHT_VALUES);
	/* Bits outside the mask are values (DFS, passive), not identity. */
	CHECK(cywfmWlChanTableCmp(cur, 2, flag, 2, 4, all, 2) ==
	    CYWFM_WL_CHT_LAYOUT);
	CHECK(cywfmWlChanTableCmp(cur, 2, flag, 2, 4, low, 2) ==
	    CYWFM_WL_CHT_VALUES);
	CHECK(strcmp(cywfmWlChanTableName(CYWFM_WL_CHT_SAME),
	    "unchanged") == 0);
	CHECK(strcmp(cywfmWlChanTableName(CYWFM_WL_CHT_VALUES),
	    "same channels, new values") == 0);
	CHECK(strcmp(cywfmWlChanTableName(CYWFM_WL_CHT_TAIL),
	    "channels added or removed after the kept ones") == 0);
	CHECK(strcmp(cywfmWlChanTableName(CYWFM_WL_CHT_LAYOUT),
	    "channels added, removed or moved") == 0);
	CHECK(strcmp(cywfmWlChanTableName((enum cywfmWlChanTable)7),
	    "?") == 0);
}

/*
 * The country flow of a create on the Pi 4 (pi4-mon4-run.txt): entries
 * shaped like net80211's (flags, frequency, number, power), the tables
 * ifconfig(8) computes from regdomain.xml against the firmware's lists.
 */
#define	T_B	0x000a0u	/* CCK, 2 GHz */
#define	T_G	0x00480u	/* dynamic CCK-OFDM, 2 GHz */
#define	T_A	0x00140u	/* OFDM, 5 GHz */
#define	T_PASSIVE 0x00200u
#define	T_DFS	0x80000u
#define	T_IDENT	(T_B | T_G | T_A)	/* as ALLTURBO: not passive, DFS */

struct tChan {
	uint32_t	flags;
	uint16_t	freq;
	uint8_t		ieee;
	int8_t		power;
};

static const uint8_t t5US[] = { 36, 40, 44, 48, 52, 56, 60, 64, 100, 104,
    108, 112, 116, 120, 124, 128, 132, 136, 140, 144, 149, 153, 157, 161,
    165 };

static size_t
tAdd(struct tChan *t, size_t n, uint32_t flags, unsigned ieee, int8_t power)
{

	t[n].flags = flags;
	t[n].freq = (uint16_t)(flags & T_A ? 5000 + 5 * ieee :
	    2407 + 5 * ieee);
	t[n].ieee = (uint8_t)ieee;
	t[n].power = power;
	return (n + 1);
}

/* 2.4 GHz channels 1 to n2 (B and G), then the 5 GHz ones to max. */
static size_t
tTable(struct tChan *t, unsigned n2, unsigned max5, bool lower5, bool dfs,
    int8_t power)
{
	uint32_t extra;
	size_t i, n = 0;

	for (i = 1; i <= n2; i++) {
		n = tAdd(t, n, T_B, (unsigned)i, power);
		n = tAdd(t, n, T_G, (unsigned)i, power);
	}
	for (i = 0; i < sizeof(t5US) && t5US[i] <= max5; i++) {
		if (!lower5 && t5US[i] < 149)
			continue;
		extra = dfs && t5US[i] >= 52 && t5US[i] <= 144 ?
		    T_PASSIVE | T_DFS : 0;
		n = tAdd(t, n, T_A | extra, t5US[i], power);
	}
	return (n);
}

static void
testTableCountry(void)
{
	struct tChan fw[64], ifc[64], mask;
	size_t nFw, nIfc;

	memset(fw, 0, sizeof(fw));
	memset(ifc, 0, sizeof(ifc));
	memset(&mask, 0, sizeof(mask));
	mask.flags = T_IDENT;
	mask.freq = UINT16_MAX;
	mask.ieee = UINT8_MAX;
	/* Firmware US (11 + 25 = 47 entries). */
	nFw = tTable(fw, 11, 165, true, false, 0);
	CHECK(nFw == 47);
	/* Equal to the installed table: nothing to write. */
	memcpy(ifc, fw, sizeof(fw));
	CHECK(cywfmWlChanTableCmp(ifc, nFw, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_SAME);
	/* Same channels, regdomain.xml's power and DFS marks: values. */
	nIfc = tTable(ifc, 11, 165, true, true, 20);
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_VALUES);
	/* The same marks taken for identity would claim a move. */
	mask.flags = UINT32_MAX;
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_LAYOUT);
	mask.flags = T_IDENT;
	/* ifconfig's default US (fcc: 36-48, 149-165) against 47: moves. */
	nIfc = tTable(ifc, 11, 48, true, false, 20);
	nIfc = tTable(ifc + nIfc, 0, 165, false, false, 20) + nIfc;
	CHECK(nIfc == 31);
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_LAYOUT);
	/* GB from the US lists (11 + 24) against the firmware's GB (13 +
	 * 19): channels 12 and 13 come in the middle, 149-165 go. */
	nIfc = tTable(ifc, 11, 165, true, true, 20);
	nIfc -= 1;		/* etsi: no 144 */
	memmove(&ifc[nIfc - 5], &ifc[nIfc - 4], sizeof(*ifc) * 5);
	nFw = tTable(fw, 13, 140, true, false, 0);
	CHECK(nIfc == 46 && nFw == 45);
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_LAYOUT);
	/* A second create in the same load: GB from the GB lists. */
	nIfc = tTable(ifc, 13, 140, true, true, 20);
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_VALUES);
	/* After that write the same event again: nothing to write. */
	memcpy(ifc, fw, sizeof(fw));
	CHECK(cywfmWlChanTableCmp(ifc, nFw, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_SAME);
	/* A country with the top 5 GHz channels only added: in place. */
	nIfc = tTable(ifc, 13, 140, true, false, 0);
	nFw = tTable(fw, 13, 165, true, false, 0);
	CHECK(cywfmWlChanTableCmp(ifc, nIfc, fw, nFw, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_TAIL);
	CHECK(cywfmWlChanTableCmp(fw, nFw, ifc, nIfc, sizeof(*fw),
	    (const uint8_t *)&mask, offsetof(struct tChan, power)) ==
	    CYWFM_WL_CHT_TAIL);
}

int
main(void)
{

	testEncode();
	testDecode();
	testDecodeWide();
	testList();
	testInfo();
	testCaps();
	testTable();
	testTableCountry();
	if (failures != 0) {
		printf("test_wlchan: %d failures\n", failures);
		return (1);
	}
	printf("test_wlchan: ok\n");
	return (0);
}
