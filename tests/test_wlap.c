/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlap.c and driver/cywfm_wlapsta.c:
 * the element walk of an association request (crafted and malformed
 * blobs), the channel rule, the port rules, the event classification,
 * and the station commands (authorise, association list, sta_info).
 * The settings of a BSS start and stop are in test_wlapcfg.c.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlap.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t sta[CYWFM_WL_ADDR_LEN] = {
	0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee
};

/* An association request as a phone sends it, offsets in comments. */
static const uint8_t assocReq[] = {
	0, 3, 'T', '4', '6',				/* 0 SSID */
	1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24,	/* 5 */
	50, 4, 0x30, 0x48, 0x60, 0x6c,			/* 15 xrates */
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	    1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0,		/* 21 RSN */
	45, 26, 0x2c, 0x01, 0x17, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,		/* 43 HT cap */
	221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0,		/* 71 WME */
	221, 5, 0x00, 0x50, 0xf2, 4, 0x10,		/* 80 WPS: ignored */
	221, 4, 0x00, 0x10, 0x18, 2,			/* 87 other vendor */
	127, 1, 0x04,					/* 93 ext caps */
	221, 6, 0x00, 0x50, 0xf2, 1, 1, 0		/* 96 WPA */
};

static void
testIes(void)
{
	struct cywfmWlApIes ies;

	CHECK(cywfmWlApIes(assocReq, sizeof(assocReq), &ies) == CYWFM_WL_OK);
	CHECK(ies.rates.off == 5 && ies.rates.len == 10);
	CHECK(ies.xrates.off == 15 && ies.xrates.len == 6);
	CHECK(ies.rsn.off == 21 && ies.rsn.len == 22);
	CHECK(ies.htcap.off == 43 && ies.htcap.len == 28);
	CHECK(ies.wme.off == 71 && ies.wme.len == 9);
	CHECK(ies.wpa.off == 96 && ies.wpa.len == 8);
	CHECK(cywfmWlApIes(assocReq, 0, &ies) == CYWFM_WL_OK);
	CHECK(ies.rates.len == 0 && ies.rsn.len == 0 && ies.wme.len == 0);
}

/* One malformed blob of n bytes must be refused. */
static void
bad(const uint8_t *ie, size_t n)
{
	struct cywfmWlApIes ies;

	CHECK(cywfmWlApIes(ie, n, &ies) == CYWFM_WL_BAD_IE);
}

static void
testIesBad(void)
{
	static const uint8_t lone[] = { 0, 1, 'x', 7 };
	static const uint8_t past[] = { 0, 5, 'a', 'b' };
	static const uint8_t rates0[] = { 1, 0 };
	static const uint8_t rates16[18] = { 1, 16 };
	static const uint8_t xrates0[] = { 50, 0 };
	static const uint8_t rsn1[] = { 48, 1, 1 };
	static const uint8_t ht25[27] = { 45, 25 };
	static const uint8_t vendor3[] = { 221, 3, 0x00, 0x50, 0xf2 };
	static const uint8_t twoRsn[] = { 48, 2, 1, 0, 48, 2, 1, 0 };
	static const uint8_t twoWme[] = { 221, 4, 0x00, 0x50, 0xf2, 2,
	    221, 4, 0x00, 0x50, 0xf2, 2 };
	static const uint8_t rates15[17] = { 1, 15, 0x82 };
	struct cywfmWlApIes ies;

	bad(lone, sizeof(lone));
	bad(past, sizeof(past));
	bad(rates0, sizeof(rates0));
	bad(rates16, sizeof(rates16));
	bad(xrates0, sizeof(xrates0));
	bad(rsn1, sizeof(rsn1));
	bad(ht25, sizeof(ht25));
	bad(vendor3, sizeof(vendor3));
	bad(twoRsn, sizeof(twoRsn));
	bad(twoWme, sizeof(twoWme));
	CHECK(cywfmWlApIes(rates15, sizeof(rates15), &ies) == CYWFM_WL_OK);
	CHECK(ies.rates.len == 17);
}

/* A start's channel for the rule; wide NULL. */
static int
chanOk(unsigned ctl, unsigned centre, unsigned width, enum cywfmWlBand band,
    bool dualband, const struct cywfmWlWide *wide)
{
	struct cywfmWlApChan ch = { ctl, centre, width, band, dualband, wide };

	return (cywfmWlApChanOk(&ch));
}

#define	CH20(c, b, d)	chanOk((c), (c), 20, (b), (d), NULL)

static void
testChan(void)
{
	enum cywfmWlBand g = CYWFM_WL_BAND_2G, a = CYWFM_WL_BAND_5G;

	CHECK(CH20(1, g, false) == CYWFM_WL_OK);
	CHECK(CH20(6, g, true) == CYWFM_WL_OK);
	CHECK(CH20(14, g, false) == CYWFM_WL_OK);
	CHECK(CH20(0, g, true) == CYWFM_WL_BAD_CHAN);
	CHECK(CH20(15, g, true) == CYWFM_WL_BAD_CHAN);
	CHECK(CH20(36, g, true) == CYWFM_WL_BAD_CHAN);
	CHECK(CH20(36, a, true) == CYWFM_WL_OK);
	CHECK(CH20(48, a, true) == CYWFM_WL_OK);
	CHECK(CH20(149, a, true) == CYWFM_WL_OK);
	CHECK(CH20(165, a, true) == CYWFM_WL_OK);
	CHECK(CH20(177, a, true) == CYWFM_WL_OK);
	CHECK(CH20(36, a, false) == CYWFM_WL_BAD_CHAN);
	/* DFS channels: the firmware's list and marks decide (T53). */
	CHECK(CH20(52, a, true) == CYWFM_WL_OK);
	CHECK(CH20(100, a, true) == CYWFM_WL_OK);
	CHECK(CH20(144, a, true) == CYWFM_WL_OK);
	CHECK(CH20(32, a, true) == CYWFM_WL_OK);
	/* No range rule of the driver's: the firmware's list decides. */
	CHECK(CH20(38, a, true) == CYWFM_WL_OK);
	CHECK(CH20(146, a, true) == CYWFM_WL_OK);
	CHECK(CH20(181, a, true) == CYWFM_WL_OK);
	CHECK(CH20(255, a, true) == CYWFM_WL_OK);
	CHECK(CH20(36, (enum cywfmWlBand)7, true) == CYWFM_WL_BAD_CHAN);
	/* 20 MHz with a centre that is not the channel. */
	CHECK(chanOk(36, 38, 20, a, true, NULL) == CYWFM_WL_BAD_CHAN);
}

/* T53: 40 and 80 MHz only when the firmware listed them. */
static void
testChanWide(void)
{
	enum cywfmWlBand g = CYWFM_WL_BAND_2G, a = CYWFM_WL_BAND_5G;
	struct cywfmWlWide w;
	struct cywfmWlApChan ch = { 36, 42, 80, CYWFM_WL_BAND_5G, true, NULL };

	memset(&w, 0, sizeof(w));
	w.bits[36] = CYWFM_WL_WIDE_40U | CYWFM_WL_WIDE_80;
	w.bits[40] = CYWFM_WL_WIDE_40D;
	w.bits[48] = CYWFM_WL_WIDE_80;
	w.centre80[36] = w.centre80[48] = 42;
	w.bits[56] = CYWFM_WL_WIDE_40D;		/* DFS: the firmware's */
	w.bits[149] = CYWFM_WL_WIDE_80;
	w.centre80[149] = 155;
	w.bits[153] = CYWFM_WL_WIDE_40U;
	CHECK(chanOk(36, 38, 40, a, true, &w) == CYWFM_WL_OK);
	CHECK(chanOk(40, 38, 40, a, true, &w) == CYWFM_WL_OK);
	CHECK(chanOk(36, 42, 80, a, true, &w) == CYWFM_WL_OK);
	CHECK(chanOk(48, 42, 80, a, true, &w) == CYWFM_WL_OK);
	CHECK(chanOk(149, 155, 80, a, true, &w) == CYWFM_WL_OK);
	CHECK(cywfmWlApChanspec(&ch) == 0xe02a);
	/* Not listed, no list, no 5 GHz. */
	CHECK(chanOk(44, 46, 40, a, true, &w) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(40, 42, 80, a, true, &w) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(36, 38, 40, a, true, NULL) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(36, 38, 40, a, false, &w) == CYWFM_WL_BAD_CHAN);
	/* 153 above: 157 inside, but 40 MHz pairs are 149/153. */
	CHECK(chanOk(153, 155, 40, a, true, &w) == CYWFM_WL_OK);
	/* A radar pair the firmware listed: admitted, and radar once marked. */
	CHECK(chanOk(56, 54, 40, a, true, &w) == CYWFM_WL_OK);
	ch.ctl = 56;
	ch.centre = 54;
	ch.width = 40;
	ch.wide = &w;
	CHECK(!cywfmWlApChanRadar(&ch));
	w.bits[52] |= CYWFM_WL_WIDE_RADAR;
	CHECK(cywfmWlApChanRadar(&ch));
	ch.width = 20;
	CHECK(!cywfmWlApChanRadar(&ch));	/* no chanspec */
	ch.wide = NULL;
	ch.width = 40;
	CHECK(!cywfmWlApChanRadar(&ch));
	ch.wide = &w;
	ch.band = CYWFM_WL_BAND_2G;
	CHECK(!cywfmWlApChanRadar(&ch));
	/* Geometry: control channel outside the width, 160 MHz. */
	CHECK(chanOk(44, 38, 40, a, true, &w) == CYWFM_WL_BAD_CHAN);
	CHECK(chanOk(36, 50, 160, a, true, &w) == CYWFM_WL_BAD_CHAN);
	/* Listed by the firmware above 177: admitted (no range rule). */
	w.bits[177] = CYWFM_WL_WIDE_40U;
	CHECK(chanOk(177, 179, 40, a, true, &w) == CYWFM_WL_OK);
	/* Memory safety only: a sub-channel past the table (259). */
	w.bits[255] = CYWFM_WL_WIDE_80 | CYWFM_WL_WIDE_RADAR;
	w.centre80[255] = 253;
	CHECK(chanOk(255, 253, 80, a, true, &w) == CYWFM_WL_BAD_CHAN);
	ch.ctl = 255;
	ch.centre = 253;
	ch.width = 80;
	ch.band = CYWFM_WL_BAND_5G;
	CHECK(cywfmWlApChanRadar(&ch));
	w.bits[255] = CYWFM_WL_WIDE_80;
	CHECK(!cywfmWlApChanRadar(&ch));
	/* 2.4 GHz stays 20 MHz; 80 there has no chanspec at all. */
	CHECK(chanOk(1, 3, 40, g, true, &w) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(1, 7, 80, g, true, &w) == CYWFM_WL_BAD_CHAN);
	/* Firmware marks (docs/hostap-dfs.md): one sub-channel is enough. */
	w.bits[44] = CYWFM_WL_WIDE_NOAP;
	CHECK(chanOk(36, 42, 80, a, true, &w) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(36, 38, 40, a, true, &w) == CYWFM_WL_OK);
	CHECK(chanOk(44, 44, 20, a, true, &w) == CYWFM_WL_UNSUPPORTED);
	CHECK(chanOk(44, 44, 20, a, true, NULL) == CYWFM_WL_OK);
}

static void
testPass(void)
{

	CHECK(cywfmWlApRxPass(true, false));
	CHECK(cywfmWlApRxPass(false, true));
	CHECK(!cywfmWlApRxPass(false, false));
	CHECK(cywfmWlApTxPass(true, false, false));
	CHECK(cywfmWlApTxPass(false, true, false));
	CHECK(cywfmWlApTxPass(false, false, true));
	CHECK(!cywfmWlApTxPass(false, false, false));
	CHECK(cywfmWlApAuthAtJoin(false, false));
	CHECK(!cywfmWlApAuthAtJoin(true, false));
	CHECK(!cywfmWlApAuthAtJoin(false, true));
}

static enum cywfmWlApEv
kind(uint32_t code, uint32_t status, uint32_t reason, uint16_t flags)
{

	return (cywfmWlApEventKind(code, status, reason, flags,
	    CYWFM_WL_AP_EVCHK_STATUS));
}

static void
testEvents(void)
{
	unsigned both = CYWFM_WL_AP_EVCHK_STATUS | CYWFM_WL_AP_EVCHK_REASON;

	CHECK(kind(8, 0, 0, 0) == CYWFM_WL_AP_EV_JOIN);
	CHECK(kind(8, 0, 3, 0) == CYWFM_WL_AP_EV_JOIN);
	CHECK(kind(8, 1, 0, 0) == CYWFM_WL_AP_EV_IGNORE);
	CHECK(kind(10, 0, 0, 0) == CYWFM_WL_AP_EV_REJOIN);
	CHECK(kind(10, 2, 0, 0) == CYWFM_WL_AP_EV_IGNORE);
	CHECK(cywfmWlApEventKind(8, 0, 3, 0, both) == CYWFM_WL_AP_EV_IGNORE);
	CHECK(cywfmWlApEventKind(8, 0, 0, 0, both) == CYWFM_WL_AP_EV_JOIN);
	CHECK(cywfmWlApEventKind(8, 1, 0, 0, CYWFM_WL_AP_EVCHK_REASON) ==
	    CYWFM_WL_AP_EV_JOIN);
	CHECK(cywfmWlApEventKind(10, 5, 5, 0, 0) == CYWFM_WL_AP_EV_REJOIN);
	CHECK(kind(5, 0, 1, 0) == CYWFM_WL_AP_EV_LEAVE);
	CHECK(kind(6, 0, 3, 0) == CYWFM_WL_AP_EV_LEAVE);
	CHECK(kind(11, 0, 8, 0) == CYWFM_WL_AP_EV_LEAVE);
	CHECK(kind(12, 1, 8, 0) == CYWFM_WL_AP_EV_LEAVE);
	CHECK(kind(4, 0, 0, 0) == CYWFM_WL_AP_EV_AUTH);
	CHECK(kind(64, 0, 0, 0) == CYWFM_WL_AP_EV_BSS_UP);
	CHECK(kind(0, 0, 0, 0) == CYWFM_WL_AP_EV_BSS_UP);
	CHECK(kind(0, 1, 0, 0) == CYWFM_WL_AP_EV_BSS_DOWN);
	CHECK(kind(16, 0, 0, 0x0001) == CYWFM_WL_AP_EV_BSS_UP);
	CHECK(kind(16, 0, 4, 0) == CYWFM_WL_AP_EV_BSS_DOWN);
	CHECK(kind(65, 0, 0, 0) == CYWFM_WL_AP_EV_BSS_DOWN);
	CHECK(kind(80, 0, 0, 0) == CYWFM_WL_AP_EV_BSS_DOWN);
	/* MIC error: not the access point code's since T62b (cywfm_mic.c). */
	CHECK(kind(17, 0, 0, 0) == CYWFM_WL_AP_EV_IGNORE);
	CHECK(kind(66, 0, 0, 0) == CYWFM_WL_AP_EV_LOG);
	CHECK(kind(69, 0, 0, 0) == CYWFM_WL_AP_EV_IGNORE);
	CHECK(kind(7, 0, 0, 0) == CYWFM_WL_AP_EV_IGNORE);
}

static void
testScb(void)
{
	uint8_t buf[16];
	size_t len = 0, msg = 0;

	CHECK(cywfmWlApScbAddr(buf, 6, sta, &len) == CYWFM_WL_OK);
	CHECK(len == 6 && memcmp(buf, sta, 6) == 0);
	CHECK(cywfmWlApScbAddr(buf, 5, sta, &len) == CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlApAssocListReq(buf, 4, 80, &len, &msg) == CYWFM_WL_OK);
	CHECK(len == 4 && msg == 484 && cywfmBcdcGetLe32(buf) == 80);
	CHECK(cywfmWlApAssocListReq(buf, 4, 1, &len, &msg) == CYWFM_WL_OK);
	CHECK(msg == 10);
	CHECK(cywfmWlApAssocListReq(buf, 4, 0, &len, &msg) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlApAssocListReq(buf, 4, 81, &len, &msg) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlApAssocListReq(buf, 3, 8, &len, &msg) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlApStaInfoReq(buf, sizeof(buf), sta, &len) == CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_AP_STAINFO_REQ && len == 15);
	CHECK(memcmp(buf, "sta_info", 9) == 0 && memcmp(buf + 9, sta, 6) == 0);
	CHECK(cywfmWlApStaInfoReq(buf, 14, sta, &len) == CYWFM_WL_NO_ROOM);
}

static void
testAssocList(void)
{
	uint8_t ans[CYWFM_WL_AP_ASSOC_LEN(81)], addrs[2 * 6];
	size_t count = 9;

	memset(ans, 0, sizeof(ans));
	cywfmBcdcPutLe32(ans, 2);
	memcpy(ans + 4, sta, 6);
	ans[10] = 0x02;
	CHECK(cywfmWlApAssocList(ans, 16, addrs, 2, &count) == CYWFM_WL_OK);
	CHECK(count == 2 && memcmp(addrs, sta, 6) == 0 && addrs[6] == 0x02);
	CHECK(cywfmWlApAssocList(ans, 15, addrs, 2, &count) ==
	    CYWFM_WL_BAD_LEN && count == 0);
	CHECK(cywfmWlApAssocList(ans, 16, addrs, 1, &count) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlApAssocList(ans, 3, addrs, 2, &count) == CYWFM_WL_SHORT);
	cywfmBcdcPutLe32(ans, 0);
	CHECK(cywfmWlApAssocList(ans, 4, NULL, 0, &count) == CYWFM_WL_OK);
	CHECK(count == 0);
	cywfmBcdcPutLe32(ans, 81);
	CHECK(cywfmWlApAssocList(ans, sizeof(ans), addrs, 2, &count) ==
	    CYWFM_WL_BAD_LEN);
}

/* A sta_info answer of version ver and length field len. */
static void
staInfo(uint8_t *buf, uint16_t ver, uint16_t len, uint32_t nRates)
{
	uint32_t i;

	memset(buf, 0, 200);
	buf[0] = (uint8_t)ver;
	buf[2] = (uint8_t)len;
	buf[4] = 0x31;
	cywfmBcdcPutLe32(buf + 8, CYWFM_WL_STA_ASSOC | CYWFM_WL_STA_AUTHO);
	cywfmBcdcPutLe32(buf + 12, 7);
	memcpy(buf + 16, sta, 6);
	cywfmBcdcPutLe32(buf + 24, nRates);
	for (i = 0; i < 16; i++)
		buf[28 + i] = (uint8_t)(0x82 + i);
	cywfmBcdcPutLe32(buf + 44, 600);
	cywfmBcdcPutLe32(buf + 48, 100);
	for (i = 0; i < 6; i++)
		cywfmBcdcPutLe32(buf + 52 + 4 * i, 1000 + i);
	cywfmBcdcPutLe32(buf + 72, 0xffffffffu);
}

static void
testStaInfo(void)
{
	struct cywfmWlApStaInfo info;
	uint8_t buf[200];

	staInfo(buf, 4, 160, 4);
	CHECK(cywfmWlApStaInfo(buf, 200, &info) == CYWFM_WL_OK);
	CHECK(info.ver == 4 && info.len == 160 && info.cap == 0x31);
	CHECK(info.flags == (CYWFM_WL_STA_ASSOC | CYWFM_WL_STA_AUTHO));
	CHECK(info.idle == 7 && memcmp(info.addr, sta, 6) == 0);
	CHECK(info.nRates == 4 && info.rates[3] == 0x85 && info.rates[4] == 0);
	CHECK(info.in == 600 && info.listen == 100 && info.haveStats);
	CHECK(info.txPkts == 1000 && info.txFailures == 1001);
	CHECK(info.rxUcast == 1002 && info.rxMcast == 1003);
	CHECK(info.txRate == 1004 && info.rxRate == 0xffffffffu);
	staInfo(buf, 4, 160, 20);
	CHECK(cywfmWlApStaInfo(buf, 76, &info) == CYWFM_WL_OK);
	CHECK(info.nRates == 16 && info.rates[15] == 0x91 && info.haveStats);
	CHECK(cywfmWlApStaInfo(buf, 75, &info) == CYWFM_WL_OK);
	CHECK(!info.haveStats && info.txPkts == 0);
	staInfo(buf, 2, 52, 1);
	CHECK(cywfmWlApStaInfo(buf, 200, &info) == CYWFM_WL_OK);
	CHECK(info.listen == 100 && !info.haveStats);
	staInfo(buf, 3, 51, 1);
	CHECK(cywfmWlApStaInfo(buf, 200, &info) == CYWFM_WL_SHORT);
	staInfo(buf, 3, 160, 1);
	CHECK(cywfmWlApStaInfo(buf, 51, &info) == CYWFM_WL_SHORT);
	CHECK(cywfmWlApStaInfo(buf, 3, &info) == CYWFM_WL_SHORT);
	staInfo(buf, 0, 160, 1);
	CHECK(cywfmWlApStaInfo(buf, 200, &info) == CYWFM_WL_BAD_VERSION);
}

/* Request elements for the join label: only the slots matter. */
static struct cywfmWlApIes
joinIes(const uint8_t *ie, size_t len)
{
	struct cywfmWlApIes ies;

	CHECK(cywfmWlApIes(ie, len, &ies) == CYWFM_WL_OK);
	return (ies);
}

static void
testJoinSec(void)
{
	static const uint8_t wme[] = { 221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0 };
	static const uint8_t wpa[] = { 221, 6, 0x00, 0x50, 0xf2, 1, 1, 0 };
	static const uint8_t rsn[] = { 48, 2, 1, 0 };
	static const uint8_t both[] = { 48, 2, 1, 0, 221, 6, 0x00, 0x50, 0xf2,
	    1, 1, 0 };
	static const uint8_t other[] = { 221, 6, 0x00, 0x10, 0x18, 1, 1, 0 };
	static const uint8_t cut[] = { 221, 3, 0x00, 0x50, 0xf2 };
	struct cywfmWlApIes none, w, ies;

	none = joinIes(NULL, 0);
	/* Nothing, WME, another OUI: no security element. */
	CHECK(cywfmWlApJoinKindOf(&none, false, false) == CYWFM_WL_AP_JK_OPEN);
	CHECK(cywfmWlApJoinKindOf(&none, true, false) == CYWFM_WL_AP_JK_WEP);
	CHECK(cywfmWlApJoinKindOf(&none, true, true) == CYWFM_WL_AP_JK_WPA_NOIE);
	ies = joinIes(wme, sizeof(wme));
	CHECK(cywfmWlApJoinKindOf(&ies, true, true) == CYWFM_WL_AP_JK_WPA_NOIE);
	CHECK(cywfmWlApJoinKindOf(&ies, true, false) == CYWFM_WL_AP_JK_WEP);
	ies = joinIes(other, sizeof(other));
	CHECK(cywfmWlApJoinKindOf(&ies, true, true) == CYWFM_WL_AP_JK_WPA_NOIE);
	/* A truncated vendor element is refused by the walk, never labelled. */
	CHECK(cywfmWlApIes(cut, sizeof(cut), &ies) == CYWFM_WL_BAD_IE);
	/* WPA type 1, RSN, both. */
	w = joinIes(wpa, sizeof(wpa));
	CHECK(cywfmWlApJoinKindOf(&w, true, true) == CYWFM_WL_AP_JK_WPA);
	ies = joinIes(rsn, sizeof(rsn));
	CHECK(cywfmWlApJoinKindOf(&ies, true, true) == CYWFM_WL_AP_JK_WPA2);
	ies = joinIes(both, sizeof(both));
	CHECK(cywfmWlApJoinKindOf(&ies, true, true) == CYWFM_WL_AP_JK_WPA_WPA2);
	/* The run of 2026-11-30: a WEP BSS, a request that carries WPA. */
	CHECK(cywfmWlApJoinKindOf(&w, true, false) == CYWFM_WL_AP_JK_WEP);
	CHECK(cywfmWlApJoinKindOf(&w, false, false) == CYWFM_WL_AP_JK_OPEN);
	CHECK(strcmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_OPEN), "open") == 0);
	CHECK(strcmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_WEP), "WEP") == 0);
	CHECK(strcmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_WPA), "WPA") == 0);
	CHECK(strcmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_WPA2), "WPA2") == 0);
	CHECK(strcmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_WPA_WPA2),
	    "WPA+WPA2") == 0);
	CHECK(strncmp(cywfmWlApJoinKindName(CYWFM_WL_AP_JK_WPA_NOIE), "WPA (no",
	    7) == 0);
}

int
main(void)
{

	testIes();
	testIesBad();
	testChan();
	testChanWide();
	testPass();
	testEvents();
	testScb();
	testAssocList();
	testStaInfo();
	testJoinSec();
	if (failures != 0) {
		printf("test_wlap: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlap: all tests passed\n");
	return (0);
}
