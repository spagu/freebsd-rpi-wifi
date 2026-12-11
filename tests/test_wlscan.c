/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlscan.c: the scan results captured
 * from the chip (fixtures/cyw43455-events.inc), records built field by
 * field with real information elements, malformed records, the signal
 * conversion, the channel list and the rule for a scan asked for during a
 * join (cywfmWlScanGo()).
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_event.h"
#include "cywfm_wlscan.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const struct {
	size_t		len;
	uint8_t		data[700];
} captured[] = {
#include "fixtures/cyw43455-events.inc"
};

#define	NCAPTURED	(sizeof(captured) / sizeof(captured[0]))
#define	BI		CYWFM_WL_ESCAN_FIXED	/* record in the data */
#define	IE_OFF		128			/* elements in the record */
/* Where the elements copied from the record start in a built frame. */
#define	FRAME_IES(ssidLen, nRates)	(size_t)(CYWFM_WL_HDR_LEN +	\
	    CYWFM_WL_BODY_FIXED + 2 + (ssidLen) +			\
	    2 + ((nRates) < 8 ? (nRates) : 8) +				\
	    ((nRates) > 8 ? 2 + (nRates) - 8 : 0) + 3)

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void
putLe32(uint8_t *p, uint32_t v)
{

	putLe16(p, (uint16_t)v);
	putLe16(p + 2, (uint16_t)(v >> 16));
}

/*
 * Event data with one record whose ieLen bytes of elements are ies;
 * SSID "test", 4 rates, channel chan.  Returns the data length.
 */
static size_t
buildRecord(uint8_t *d, const uint8_t *ies, size_t ieLen, uint8_t chan)
{
	static const uint8_t rates[] = { 0x82, 0x84, 0x8b, 0x96 };
	uint8_t *bi = d + BI;
	size_t biLen = IE_OFF + ieLen;

	memset(d, 0, BI + biLen);
	putLe32(d, (uint32_t)(BI + biLen));
	putLe32(d + 4, 109);
	putLe16(d + 8, 7);
	putLe16(d + 10, 1);
	putLe32(bi, CYWFM_WL_BSS_VERSION);
	putLe32(bi + 4, (uint32_t)biLen);
	memset(bi + 8, 0xcc, 6);
	putLe16(bi + 14, 100);
	putLe16(bi + 16, 0x0431);
	bi[18] = 4;
	memcpy(bi + 19, "test", 4);
	putLe32(bi + 52, sizeof(rates));
	memcpy(bi + 56, rates, sizeof(rates));
	putLe16(bi + 72, 0x1000 | chan);
	putLe16(bi + 78, (uint16_t)-52);
	bi[80] = (uint8_t)-91;
	bi[88] = chan;
	putLe16(bi + 116, IE_OFF);
	putLe32(bi + 120, (uint32_t)ieLen);
	memcpy(bi + IE_OFF, ies, ieLen);
	return (BI + biLen);
}

/* Check the header and the four built elements of a frame. */
static void
checkFrameHead(const uint8_t *f, const struct cywfmWlBss *bss)
{
	const uint8_t *p = f + CYWFM_WL_HDR_LEN + CYWFM_WL_BODY_FIXED;
	size_t n;

	CHECK(f[0] == 0x50 && f[1] == 0);
	CHECK(f[4] == 0xff && f[9] == 0xff);
	CHECK(memcmp(f + 10, bss->bssid, 6) == 0);
	CHECK(memcmp(f + 16, bss->bssid, 6) == 0);
	CHECK(f[32] == (bss->bintval & 0xff) && f[33] == bss->bintval >> 8);
	CHECK(f[34] == (bss->capinfo & 0xff) && f[35] == bss->capinfo >> 8);
	CHECK(p[0] == 0 && p[1] == bss->ssidLen);
	CHECK(memcmp(p + 2, bss->ssid, bss->ssidLen) == 0);
	p += 2 + p[1];
	n = bss->nRates < 8 ? bss->nRates : 8;
	CHECK(p[0] == 1 && p[1] == n && memcmp(p + 2, bss->rates, n) == 0);
	p += 2 + p[1];
	if (bss->nRates > 8) {
		CHECK(p[0] == 50 && p[1] == bss->nRates - 8);
		CHECK(memcmp(p + 2, bss->rates + 8, bss->nRates - 8) == 0);
		p += 2 + p[1];
	}
	CHECK(p[0] == 3 && p[1] == 1 && p[2] == bss->chan);
}

/* The records from the chip decode and turn into frames. */
static void
testCaptured(void)
{
	static const uint8_t chan[] = { 36, 6, 11 };
	static const int rssi[] = { -72, -74, -64 };
	static const uint8_t nRates[] = { 8, 12, 12 };
	static const size_t ieLen[] = { 426, 327, 418 };
	uint8_t frame[CYWFM_WL_FRAME_MAX];
	struct cywfmWlBss bss;
	struct cywfmEvent ev;
	const uint8_t *d;
	uint16_t sync, count;
	size_t i, len;

	for (i = 0; i < NCAPTURED; i++) {
		CHECK(cywfmEventParse(captured[i].data, captured[i].len, &ev) ==
		    CYWFM_EVENT_OK);
		d = captured[i].data + ev.dataOff;
		CHECK(cywfmWlEscan(d, ev.dataLen, &sync, &count, &bss) ==
		    CYWFM_WL_OK);
		CHECK(sync == 1);
		if (i == NCAPTURED - 1) {
			CHECK(count == 0);
			continue;
		}
		CHECK(count == 1);
		CHECK(bss.chan == chan[i] && bss.rssi == rssi[i]);
		CHECK(bss.band == (i == 0 ? CYWFM_WL_BAND_5G :
		    CYWFM_WL_BAND_2G));
		CHECK(bss.bssid[0] == 0x02 && bss.bssid[5] == i + 1);
		CHECK(bss.ssidLen > 0 && bss.ssid[0] == 'x');
		CHECK(bss.nRates == nRates[i] && bss.bintval == 100);
		CHECK(bss.noise == 0);
		CHECK(bss.ieOff == BI + IE_OFF && bss.ieLen == ieLen[i]);
		/*
		 * The masked elements are all zero: empty SSID elements,
		 * left out; the odd length leaves one byte of padding.
		 */
		CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
		    CYWFM_WL_OK);
		CHECK(len == FRAME_IES(bss.ssidLen, nRates[i]));
		checkFrameHead(frame, &bss);
		/* A record cut short no longer adds up. */
		CHECK(cywfmWlEscan(d, ev.dataLen - 1, &sync, &count, &bss) ==
		    CYWFM_WL_BAD_LEN);
	}
}

/* Elements: kept, left out for their length, rebuilt, unknown. */
static void
testElements(void)
{
	static const uint8_t ies[] = {
		0, 4, 'e', 'v', 'i', 'l',	/* SSID: from the record */
		1, 1, 0x02,			/* rates: from the record */
		3, 1, 99,			/* DS: from the record */
		50, 1, 0x6c,			/* xrates: from the record */
		5, 4, 0, 1, 0, 0,		/* TIM: kept */
		5, 3, 0, 1, 0,			/* TIM too short */
		45, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,	/* HT cap too short */
		48, 2, 1, 0,			/* RSN version only: kept */
		221, 3, 0x00, 0x50, 0xf2,	/* vendor without type */
		221, 4, 0x00, 0x50, 0xf2, 1,	/* vendor: kept */
		200, 0,				/* unknown, empty: kept */
	};
	static const uint8_t kept[] = {
		5, 4, 0, 1, 0, 0,
		48, 2, 1, 0,
		221, 4, 0x00, 0x50, 0xf2, 1,
		200, 0,
	};
	uint8_t d[512], frame[CYWFM_WL_FRAME_MAX];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t len, off;

	len = buildRecord(d, ies, sizeof(ies), 149);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(sync == 7 && count == 1 && bss.band == CYWFM_WL_BAND_5G);
	CHECK(bss.rssi == -52 && bss.noise == -91 && bss.capinfo == 0x0431);
	CHECK(bss.chanspec == (0x1000 | 149));
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	checkFrameHead(frame, &bss);
	off = FRAME_IES(4, 4);
	CHECK(len == off + sizeof(kept));
	CHECK(memcmp(frame + off, kept, sizeof(kept)) == 0);

	/* Room: exactly enough, one byte less. */
	CHECK(cywfmWlFrame(&bss, d, frame, CYWFM_WL_FRAME_FIXED + bss.ieLen,
	    &len) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, CYWFM_WL_FRAME_FIXED +
	    bss.ieLen - 1, &len) == CYWFM_WL_NO_ROOM);
}

/*
 * a record of an access point with Privacy and a WPA (TKIP) element,
 * and one with Privacy and no security element (WEP), both with HT
 * elements as the firmware's own beacon carries, pass the checks and
 * keep Privacy and the WPA element in the frame.
 */
static void
testPrivacyRecords(void)
{
	static const uint8_t wpa[] = {
		221, 22, 0x00, 0x50, 0xf2, 1, 1, 0,	/* WPA, version 1 */
		0x00, 0x50, 0xf2, 2,			/* group TKIP */
		1, 0, 0x00, 0x50, 0xf2, 2,		/* pairwise TKIP */
		1, 0, 0x00, 0x50, 0xf2, 2,		/* AKM PSK */
	};
	static const uint8_t ht[] = {
		42, 1, 0,				/* ERP */
		45, 26, 0x21, 0, 0x1f, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,	/* HT capabilities */
		61, 22, 1, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0,			/* HT information */
		221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0,	/* WME information */
	};
	uint8_t ies[sizeof(wpa) + sizeof(ht)], d[512];
	uint8_t frame[CYWFM_WL_FRAME_MAX];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t len, off;

	/* WPA1-TKIP: capability ESS, Privacy, short slot (0x0411). */
	memcpy(ies, wpa, sizeof(wpa));
	memcpy(ies + sizeof(wpa), ht, sizeof(ht));
	len = buildRecord(d, ies, sizeof(ies), 1);
	putLe16(d + BI + 16, 0x0411);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(bss.capinfo == 0x0411);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	CHECK((frame[34] | frame[35] << 8) == 0x0411);
	off = FRAME_IES(4, 4);
	CHECK(memcmp(frame + off, wpa, sizeof(wpa)) == 0);
	CHECK(len == off + sizeof(ies));

	/* WEP: Privacy, no security element, HT elements only. */
	len = buildRecord(d, ht, sizeof(ht), 1);
	putLe16(d + BI + 16, 0x0411);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	CHECK((frame[34] | frame[35] << 8) == 0x0411);
	CHECK(len == off + sizeof(ht));
	CHECK(memcmp(frame + off, ht, sizeof(ht)) == 0);
}

/* An element longer than what is left is refused. */
static void
testElementOverrun(void)
{
	static const uint8_t over[] = { 5, 4, 0, 1, 0, 0, 48, 3, 1, 0 };
	static const uint8_t pad[] = { 48, 2, 1, 0, 7 };
	uint8_t d[512], frame[CYWFM_WL_FRAME_MAX];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t len;

	len = buildRecord(d, over, sizeof(over), 6);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_BAD_IE);
	/* One byte after the last element: padding, not an error. */
	len = buildRecord(d, pad, sizeof(pad), 6);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	CHECK(len == FRAME_IES(4, 4) + 4);
	/* No elements at all. */
	len = buildRecord(d, NULL, 0, 6);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	CHECK(len == FRAME_IES(4, 4));
}

/* Rate sets: capped at 15, split into rates and extended rates. */
static void
testRates(void)
{
	uint8_t d[512], frame[CYWFM_WL_FRAME_MAX];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t dlen, len, i;

	dlen = buildRecord(d, NULL, 0, 1);
	putLe32(d + BI + 52, 16);
	for (i = 0; i < 16; i++)
		d[BI + 56 + i] = (uint8_t)(2 + i);
	CHECK(cywfmWlEscan(d, dlen, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(bss.nRates == 15 && bss.rates[14] == 16);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	checkFrameHead(frame, &bss);
	CHECK(len == FRAME_IES(4, 15));
	putLe32(d + BI + 52, 9);
	CHECK(cywfmWlEscan(d, dlen, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &len) ==
	    CYWFM_WL_OK);
	checkFrameHead(frame, &bss);
	putLe32(d + BI + 52, 17);
	CHECK(cywfmWlEscan(d, dlen, &sync, &count, &bss) ==
	    CYWFM_WL_BAD_RATES);
	putLe32(d + BI + 52, 0);
	CHECK(cywfmWlEscan(d, dlen, &sync, &count, &bss) ==
	    CYWFM_WL_BAD_RATES);
}

/* Malformed records, one field at a time. */
static void
testBad(void)
{
	uint8_t d[512];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t len;

	len = buildRecord(d, NULL, 0, 6);
	CHECK(cywfmWlEscan(d, 11, &sync, &count, &bss) == CYWFM_WL_SHORT);
	CHECK(cywfmWlEscan(d, len - 1, &sync, &count, &bss) ==
	    CYWFM_WL_BAD_LEN);
	putLe32(d, 11);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	/* The end of a scan is the fixed part only. */
	putLe32(d, 12);
	putLe16(d + 10, 0);
	CHECK(cywfmWlEscan(d, 12, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(count == 0);

	len = buildRecord(d, NULL, 0, 6);
	putLe16(d + 10, 2);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	/* Too short for the fixed fields of a record. */
	len = buildRecord(d, NULL, 0, 6);
	putLe32(d, BI + CYWFM_WL_BSS_FIXED - 1);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_SHORT);
	len = buildRecord(d, NULL, 0, 6);
	putLe32(d + BI + 4, IE_OFF - 1);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	len = buildRecord(d, NULL, 0, 6);
	putLe32(d + BI, 108);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) ==
	    CYWFM_WL_BAD_VERSION);
	/* Elements before the fixed fields, past the record, too long. */
	len = buildRecord(d, NULL, 0, 6);
	putLe16(d + BI + 116, CYWFM_WL_BSS_FIXED - 1);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	putLe16(d + BI + 116, IE_OFF + 1);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	putLe16(d + BI + 116, IE_OFF);
	putLe32(d + BI + 120, 1);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	putLe32(d + BI + 120, 0xffffffff);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_LEN);
	/* Elements right after the fixed fields are fine. */
	putLe16(d + BI + 116, CYWFM_WL_BSS_FIXED);
	putLe32(d + BI + 120, 4);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);

	len = buildRecord(d, NULL, 0, 6);
	d[BI + 18] = 33;
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_SSID);
	d[BI + 18] = 32;
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	d[BI + 18] = 0;			/* hidden network */
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(bss.ssidLen == 0);
	d[BI + 88] = 0;
	putLe16(d + BI + 72, 0);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_CHAN);
	d[BI + 88] = 15;
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_BAD_CHAN);
}

/*
 * A hidden network can beacon an SSID element of full length with zero
 * bytes.  The record's length and bytes reach the frame unchanged: no
 * terminator, no shortening.
 */
static void
testZeroSsid(void)
{
	static const uint8_t zero[6];
	uint8_t d[CYWFM_WL_FRAME_MAX], frame[CYWFM_WL_FRAME_MAX];
	const uint8_t *p = frame + CYWFM_WL_HDR_LEN + CYWFM_WL_BODY_FIXED;
	struct cywfmWlBss bss;
	uint16_t sync, count;
	size_t len, outLen;

	len = buildRecord(d, NULL, 0, 6);
	d[BI + 18] = 6;
	memset(d + BI + 19, 0, 6);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(bss.ssidLen == 6);
	CHECK(cywfmWlFrame(&bss, d, frame, sizeof(frame), &outLen) ==
	    CYWFM_WL_OK);
	CHECK(p[0] == 0 && p[1] == 6);
	CHECK(memcmp(p + 2, zero, sizeof(zero)) == 0);
	CHECK(outLen == FRAME_IES(6, 4));
}

/*
 * A record with no control channel (offset 88 is 0, as seen for TKIP and
 * WEP networks, which carry no HT elements) takes it from the chanspec.
 */
static void
testCtlFromChanspec(void)
{
	static const struct {
		uint16_t chanspec;
		uint8_t chan;
	} ok[] = {
		{ 0x1006, 6 },		/* 2.4 GHz, 20 MHz */
		{ 0x100e, 14 },		/* 2.4 GHz, 20 MHz, top */
		{ 0xd024, 36 },		/* 5 GHz, 20 MHz */
		{ 0xd826, 36 },		/* 5 GHz, 40 MHz, lower */
		{ 0xd926, 40 },		/* 5 GHz, 40 MHz, upper */
		{ 0xe02a, 36 },		/* 5 GHz, 80 MHz, sideband 0 */
		{ 0xe32a, 48 },		/* 5 GHz, 80 MHz, sideband 3 */
	};
	static const uint16_t bad[] = {
		0,			/* nothing */
		0x1000,			/* channel 0 */
		0x0006,			/* width without a code */
		0xd224,			/* sideband beyond 20 MHz */
		0x100f,			/* 2.4 GHz channel 15 */
		0x4006,			/* unknown band */
	};
	uint8_t d[512];
	struct cywfmWlBss bss;
	uint16_t sync, count;
	enum cywfmWlBand want;
	size_t i, len;

	for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
		len = buildRecord(d, NULL, 0, 6);
		d[BI + 88] = 0;
		putLe16(d + BI + 72, ok[i].chanspec);
		CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) ==
		    CYWFM_WL_OK);
		want = ok[i].chan <= 14 ? CYWFM_WL_BAND_2G : CYWFM_WL_BAND_5G;
		CHECK(bss.chan == ok[i].chan && bss.band == want);
		CHECK(bss.chanspec == ok[i].chanspec);
	}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		len = buildRecord(d, NULL, 0, 6);
		d[BI + 88] = 0;
		putLe16(d + BI + 72, bad[i]);
		CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) ==
		    CYWFM_WL_BAD_CHAN);
	}
	/* A control channel present wins over the chanspec. */
	len = buildRecord(d, NULL, 0, 11);
	putLe16(d + BI + 72, 0x1006);
	CHECK(cywfmWlEscan(d, len, &sync, &count, &bss) == CYWFM_WL_OK);
	CHECK(bss.chan == 11 && bss.band == CYWFM_WL_BAND_2G);
}

static void
testSignal(void)
{
	int rssi, nf;

	cywfmWlSignal(-72, 0, &rssi, &nf);
	CHECK(nf == CYWFM_WL_NOISE_DEFAULT && rssi == 46);
	cywfmWlSignal(-30, -90, &rssi, &nf);
	CHECK(nf == -90 && rssi == 120);
	cywfmWlSignal(-10, -95, &rssi, &nf);
	CHECK(rssi == 127);
	cywfmWlSignal(-100, -95, &rssi, &nf);
	CHECK(rssi == 0);
	cywfmWlSignal(-50, 5, &rssi, &nf);
	CHECK(nf == CYWFM_WL_NOISE_DEFAULT);
}

/* A noise in the record that no radio measures: counted, not changed. */
static void
testNoiseOdd(void)
{
	int rssi, nf;

	CHECK(!cywfmWlNoiseOdd(0));			/* not reported */
	CHECK(!cywfmWlNoiseOdd(-95));
	CHECK(!cywfmWlNoiseOdd(-92));
	CHECK(!cywfmWlNoiseOdd(CYWFM_WL_NOISE_ODD_MIN));
	CHECK(cywfmWlNoiseOdd(CYWFM_WL_NOISE_ODD_MIN + 1));
	CHECK(cywfmWlNoiseOdd(-23));			/* seen on the Pi 3 B */
	CHECK(!cywfmWlNoiseOdd(CYWFM_WL_NOISE_ODD_MIN - 1));
	CHECK(!cywfmWlNoiseOdd(-128));
	CHECK(cywfmWlNoiseOdd(-1));
	CHECK(cywfmWlNoiseOdd(1));
	CHECK(cywfmWlNoiseOdd(127));
	/* The values for net80211 stay what cywfmWlSignal() makes of them. */
	cywfmWlSignal(-60, -23, &rssi, &nf);
	CHECK(nf == -23 && rssi == 0);
}

static void
testBand(void)
{
	enum cywfmWlBand band = CYWFM_WL_BAND_5G;

	CHECK(!cywfmWlBandOf(0, &band));
	CHECK(cywfmWlBandOf(1, &band) && band == CYWFM_WL_BAND_2G);
	CHECK(cywfmWlBandOf(14, &band) && band == CYWFM_WL_BAND_2G);
	CHECK(!cywfmWlBandOf(15, &band) && !cywfmWlBandOf(31, &band));
	CHECK(cywfmWlBandOf(32, &band) && band == CYWFM_WL_BAND_5G);
	CHECK(cywfmWlBandOf(196, &band) && band == CYWFM_WL_BAND_5G);
	CHECK(!cywfmWlBandOf(197, &band));
}

static void
testChanList(void)
{
	static const uint32_t chans[] = { 1, 6, 6, 0, 15, 36, 200, 165, 11 };
	uint8_t buf[4 + 4 * 80], ch2g[CYWFM_WL_CHAN_MAX];
	uint8_t ch5g[CYWFM_WL_CHAN_MAX];
	size_t n2g, n5g, i;

	memset(buf, 0, sizeof(buf));
	CHECK(cywfmWlChanList(buf, 3, ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_SHORT);
	putLe32(buf, 2);
	CHECK(cywfmWlChanList(buf, 11, ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_BAD_LEN);
	putLe32(buf, 0);
	CHECK(cywfmWlChanList(buf, 4, ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_BAD_CHAN);

	putLe32(buf, sizeof(chans) / sizeof(chans[0]));
	for (i = 0; i < sizeof(chans) / sizeof(chans[0]); i++)
		putLe32(buf + 4 + 4 * i, chans[i]);
	CHECK(cywfmWlChanList(buf, 4 + 4 * i, ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_OK);
	CHECK(n2g == 3 && ch2g[0] == 1 && ch2g[1] == 6 && ch2g[2] == 11);
	CHECK(n5g == 2 && ch5g[0] == 36 && ch5g[1] == 165);
	/* A number above 255 is no channel, not its low byte. */
	putLe32(buf, 1);
	putLe32(buf + 4, 0x106);
	CHECK(cywfmWlChanList(buf, 8, ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_BAD_CHAN);

	/* More channels than kept: the list stops at its size. */
	putLe32(buf, 80);
	for (i = 0; i < 80; i++)
		putLe32(buf + 4 + 4 * i, (uint32_t)(100 + i));
	CHECK(cywfmWlChanList(buf, sizeof(buf), ch2g, &n2g, ch5g, &n5g) ==
	    CYWFM_WL_OK);
	CHECK(n2g == 0 && n5g == CYWFM_WL_CHAN_MAX && ch5g[63] == 163);

	cywfmWlChanDefault(ch2g, &n2g, ch5g, &n5g);
	CHECK(n2g == 13 && ch2g[12] == 13);
	CHECK(n5g == 25 && ch5g[0] == 36 && ch5g[24] == 165);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_OK), "ok") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_SHORT), "too short") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_LEN),
	    "lengths do not add up") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_VERSION),
	    "BSS description not version 109") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_SSID), "SSID too long") ==
	    0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_RATES),
	    "rate set empty or too long") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_CHAN), "no channel") ==
	    0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_IE),
	    "element past the end") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_NO_ROOM), "no room") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_BAD_KEY),
	    "key index or length wrong") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_NO_IE),
	    "element not delivered yet") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_NO_SSID),
	    "SSID not set yet") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_PAIR_DIFF),
	    "pairwise ciphers of the WPA and RSN elements differ or list "
	    "two") == 0);
	CHECK(strcmp(cywfmWlResultName(CYWFM_WL_UNSUPPORTED),
	    "security not supported") == 0);
	CHECK(strcmp(cywfmWlResultName((enum cywfmWlResult)99),
	    "unknown result") == 0);
	/* a start waits for these two, every other result is final. */
	CHECK(cywfmWlResultWaits(CYWFM_WL_NO_IE));
	CHECK(cywfmWlResultWaits(CYWFM_WL_NO_SSID));
	CHECK(!cywfmWlResultWaits(CYWFM_WL_OK));
	CHECK(!cywfmWlResultWaits(CYWFM_WL_BAD_SSID));
	CHECK(!cywfmWlResultWaits(CYWFM_WL_PAIR_DIFF));
	CHECK(!cywfmWlResultWaits(CYWFM_WL_UNSUPPORTED));
}

static void
testScanBusy(void)
{
	static const uint8_t escan[] = "escan\0params";
	static const uint8_t other[] = "escanx\0v";
	static const uint8_t cut[] = "escan";

	CHECK(cywfmWlScanBusy(escan, sizeof(escan), CYWFM_WL_FW_BUSY));
	CHECK(!cywfmWlScanBusy(escan, sizeof(escan), -23));	/* other error */
	CHECK(!cywfmWlScanBusy(escan, sizeof(escan), 0));
	CHECK(!cywfmWlScanBusy(other, sizeof(other), CYWFM_WL_FW_BUSY));
	CHECK(!cywfmWlScanBusy(cut, 5, CYWFM_WL_FW_BUSY));	/* no NUL */
	CHECK(!cywfmWlScanBusy(escan, 0, CYWFM_WL_FW_BUSY));
	CHECK(!cywfmWlScanBusy(NULL, 10, CYWFM_WL_FW_BUSY));
}

static void
testScanGo(void)
{
	CHECK(cywfmWlScanGo(false, 0) == CYWFM_WL_SCAN_SEND);
	CHECK(cywfmWlScanGo(false, 7) == CYWFM_WL_SCAN_SENT);
	CHECK(cywfmWlScanGo(true, 0) == CYWFM_WL_SCAN_CANCEL);
	/* No such state should exist; the rule still cancels. */
	CHECK(cywfmWlScanGo(true, 7) == CYWFM_WL_SCAN_CANCEL);
}

int
main(void)
{

	testCaptured();
	testElements();
	testPrivacyRecords();
	testElementOverrun();
	testRates();
	testBad();
	testCtlFromChanspec();
	testZeroSsid();
	testSignal();
	testNoiseOdd();
	testBand();
	testChanList();
	testNames();
	testScanBusy();
	testScanGo();
	if (failures != 0) {
		printf("test_wlscan: %d failures\n", failures);
		return (1);
	}
	printf("test_wlscan: ok\n");
	return (0);
}
