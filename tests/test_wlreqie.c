/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlreqie.c: the RSN or WPA element of
 * a station's association request against the element the driver gave
 * the firmware.  The answer of "assoc_info" (association, reassociation,
 * short); the elements of "assoc_req_ies" from their first byte; the
 * request measured on the Pi 5 (133 bytes by "assoc_info", 129 bytes of
 * elements, RSN element at 36, capabilities 0x000c), whose SSID makes a
 * walk from offset 4 parse to the end; the element with and without the
 * capabilities field, with a PMKID list, cut, malformed; the WPA vendor
 * element; open and WEP joins (nothing given); every kind's name; the
 * rejoin of hw.cywfm.join_ie_rejoin (each input, the rejoin's own
 * request differing too, open and WEP never, no second rejoin before an
 * association is reported); the events of the association left against
 * the join numbers, its link down among them; the wait before the
 * rejoin's join (link down, settle, bound); the rejoin's own join, and
 * the failing loads measured on the Pi 5 played through.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlreqie.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* wpa_supplicant's element: WPA2-PSK, CCMP, capabilities 0. */
static const uint8_t rsnGiven[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x00, 0x00
};
/* WPA3: SAE (AKM 8), CCMP, capabilities MFPC; no PMKID list. */
static const uint8_t saeGiven[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 8, 0x80, 0x00
};
static const uint8_t wpaGiven[] = {
	221, 22, 0x00, 0x50, 0xf2, 1, 1, 0, 0x00, 0x50, 0xf2, 2,
	1, 0, 0x00, 0x50, 0xf2, 2, 1, 0, 0x00, 0x50, 0xf2, 2
};
static const uint8_t ssidEl[] = { 0, 4, 't', 'e', 's', 't' };
static const uint8_t ratesEl[] = { 1, 4, 0x82, 0x84, 0x8b, 0x96 };
static const uint8_t wmmEl[] = {
	221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0
};
static const uint8_t shortRsnEl[] = { 48, 1, 1 };
static const uint8_t shortVenEl[] = { 221, 5, 0x00, 0x50, 0xf2, 1, 1 };

/*
 * The request measured on the Pi 5, SSID replaced by 10 letters whose
 * third and fourth bytes ('c', 'd') make a walk from offset 4 jump into
 * the zeros of the vendor element at 86 and end at 129 or 133.
 */
#define	MEAS_LEN	133	/* "assoc_info" request length */
#define	MEAS_IE_LEN	129	/* elements */
#define	MEAS_RSN_OFF	36
#define	MEAS_CAPS_OFF	(MEAS_RSN_OFF + 20)
static const uint8_t measHead[] = {
	0, 10, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j',
	1, 8, 0x82, 0x84, 0x8b, 0x96, 0x24, 0x30, 0x48, 0x6c,
	50, 4, 0x0c, 0x12, 0x18, 0x60,
	33, 2, 0x03, 0x14,
	36, 2, 0x01, 0x0d
};
static const uint8_t measHt[] = { 45, 26, 0x21, 0x00, 0x17, 0xff };
static const uint8_t measVen1[] = {
	221, 30, 0x00, 0x90, 0x4c, 0x33, 0x21, 0x00, 0x17, 0xff
};
static const uint8_t measVen2[] = {
	221, 9, 0x00, 0x10, 0x18, 0x02, 0x00, 0x00, 0x10, 0x00, 0x00
};

/* Append n bytes of p to buf at *len. */
static void
put(uint8_t *buf, size_t *len, const uint8_t *p, size_t n)
{

	memcpy(buf + *len, p, n);
	*len += n;
}

/* Request elements: SSID, rates, then the element el. */
static size_t
request(uint8_t *buf, const uint8_t *el, size_t elLen)
{
	size_t len = 0;

	put(buf, &len, ssidEl, sizeof(ssidEl));
	put(buf, &len, ratesEl, sizeof(ratesEl));
	put(buf, &len, el, elLen);
	return (len);
}

/* The measured request, el (22 bytes) as its RSN element; 133 bytes. */
static void
measured(uint8_t *buf, const uint8_t *el)
{
	size_t len = 0;

	memset(buf, 0, MEAS_LEN);
	put(buf, &len, measHead, sizeof(measHead));
	put(buf, &len, el, sizeof(rsnGiven));
	put(buf, &len, measHt, sizeof(measHt));
	len = 58 + 28;
	put(buf, &len, measVen1, sizeof(measVen1));
	len = 86 + 32;
	put(buf, &len, measVen2, sizeof(measVen2));
}

/* An "assoc_info" answer: three little-endian words. */
static void
assocInfo(uint8_t *buf, uint32_t req, uint32_t resp, uint32_t flags)
{
	const uint32_t w[3] = { req, resp, flags };
	size_t i;

	for (i = 0; i < 12; i++)
		buf[i] = (uint8_t)(w[i / 4] >> (8 * (i % 4)));
}

static void
testAssocInfo(void)
{
	struct cywfmWlAssocInfo ai;
	uint8_t buf[16];

	/* Measured: 133 with the 4 fixed bytes, 129 of elements. */
	assocInfo(buf, MEAS_LEN, 88, 0);
	CHECK(cywfmWlAssocInfoGet(buf, sizeof(buf), &ai) == CYWFM_WL_OK);
	CHECK(ai.reqLen == MEAS_LEN && ai.respLen == 88 && ai.flags == 0);
	CHECK(ai.reqIeLen == MEAS_IE_LEN);
	/* Reassociation: 10 fixed bytes. */
	assocInfo(buf, MEAS_LEN + 6, 88, CYWFM_WL_ASSOC_REASSOC);
	CHECK(cywfmWlAssocInfoGet(buf, 12, &ai) == CYWFM_WL_OK);
	CHECK(ai.flags == CYWFM_WL_ASSOC_REASSOC);
	CHECK(ai.reqIeLen == MEAS_IE_LEN);
	/* Without the flags word: an association. */
	CHECK(cywfmWlAssocInfoGet(buf, 11, &ai) == CYWFM_WL_OK);
	CHECK(ai.flags == 0 && ai.reqIeLen == MEAS_IE_LEN + 6);
	/* No request, or only fixed fields. */
	assocInfo(buf, 0, 0, 0);
	CHECK(cywfmWlAssocInfoGet(buf, 12, &ai) == CYWFM_WL_OK);
	CHECK(ai.reqLen == 0 && ai.reqIeLen == 0);
	assocInfo(buf, 4, 6, 0);
	CHECK(cywfmWlAssocInfoGet(buf, 12, &ai) == CYWFM_WL_OK);
	CHECK(ai.reqLen == 4 && ai.reqIeLen == 0);
	assocInfo(buf, 10, 6, CYWFM_WL_ASSOC_REASSOC);
	CHECK(cywfmWlAssocInfoGet(buf, 12, &ai) == CYWFM_WL_OK);
	CHECK(ai.reqIeLen == 0);
	/* Too short for the two lengths. */
	CHECK(cywfmWlAssocInfoGet(buf, 7, &ai) == CYWFM_WL_SHORT);
	CHECK(ai.reqLen == 0 && ai.reqIeLen == 0);
}

static void
testFind(void)
{
	uint8_t req[160];
	size_t len, off = 99, ieLen = 99;

	/* The elements from their first byte. */
	len = request(req, rsnGiven, sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 12 && ieLen == sizeof(rsnGiven));
	/* Measured: RSN at 36, over 129 bytes and over all 133. */
	measured(req, rsnGiven);
	CHECK(cywfmWlReqIeFind(req, MEAS_IE_LEN, false, &off, &ieLen) ==
	    CYWFM_WL_OK);
	CHECK(off == MEAS_RSN_OFF && ieLen == sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, MEAS_LEN, false, &off, &ieLen) ==
	    CYWFM_WL_OK);
	CHECK(off == MEAS_RSN_OFF);
	/* The WMM element and too short ones are passed over. */
	len = request(req, wmmEl, sizeof(wmmEl));
	put(req, &len, shortRsnEl, sizeof(shortRsnEl));
	put(req, &len, shortVenEl, sizeof(shortVenEl));
	put(req, &len, wpaGiven, sizeof(wpaGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 12 + sizeof(wmmEl) + sizeof(shortRsnEl) +
	    sizeof(shortVenEl) && ieLen == sizeof(wpaGiven));
	/* None in the elements. */
	len = request(req, wmmEl, sizeof(wmmEl));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	/* None before a cut on an element's end: the rest is unknown. */
	CHECK(cywfmWlReqIeFind(req, len, true, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	/* Nothing at all; a single stray byte. */
	CHECK(cywfmWlReqIeFind(req, 0, false, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	CHECK(cywfmWlReqIeFind(req, 1, false, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	CHECK(cywfmWlReqIeFind(req, 1, true, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	/* The last element runs past the end. */
	len = request(req, rsnGiven, sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len - 1, false, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	/* Cut by the driver's buffer: in the element, behind it. */
	CHECK(cywfmWlReqIeFind(req, len - 1, true, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	put(req, &len, wmmEl, sizeof(wmmEl));
	CHECK(cywfmWlReqIeFind(req, len - 3, true, &off, &ieLen) ==
	    CYWFM_WL_OK);
	CHECK(off == 12 && ieLen == sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len - 1, true, &off, &ieLen) ==
	    CYWFM_WL_OK);
	/* Whole, a second RSN-like element after it: the first counts. */
	put(req, &len, rsnGiven, sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 12 && ieLen == sizeof(rsnGiven));
}

/* The measured request against wpa_supplicant's element. */
static void
testMeasured(void)
{
	struct cywfmWlReqIeCmp c;
	struct cywfmWlAssocInfo ai;
	uint8_t req[MEAS_LEN], el[sizeof(rsnGiven)], info[12];

	memcpy(el, rsnGiven, sizeof(el));
	el[20] = 0x0c;
	measured(req, el);
	assocInfo(info, MEAS_LEN, 88, 0);
	CHECK(cywfmWlAssocInfoGet(info, sizeof(info), &ai) == CYWFM_WL_OK);
	/* First association after a load: 0x000c sent, 0x0000 given. */
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, ai.reqIeLen,
	    false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_CAPS);
	CHECK(c.airCaps == 0x000c && c.givenCaps == 0);
	CHECK(cywfmWlReqIeDiffers(c.kind));
	/* Equal capabilities: nothing to say. */
	req[MEAS_CAPS_OFF] = 0;
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, ai.reqIeLen,
	    false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME && c.airCaps == 0);
	CHECK(!cywfmWlReqIeDiffers(c.kind));
	/* Cut short inside the RSN element: not readable. */
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, 50, true, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_BAD);
	CHECK(!cywfmWlReqIeDiffers(c.kind));
	/* Cut behind it: compared. */
	req[MEAS_CAPS_OFF] = 0x0c;
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, 60, true, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_CAPS && c.airCaps == 0x000c);
	/* Open or WEP join: nothing given, not checked. */
	cywfmWlReqIeCompare(NULL, 0, req, ai.reqIeLen, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SKIP);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS &&
	    c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	CHECK(!cywfmWlReqIeDiffers(c.kind));
}

static void
testCompare(void)
{
	struct cywfmWlReqIeCmp c;
	uint8_t req[160], el[64];
	size_t len;

	/* What was given went out. */
	len = request(req, rsnGiven, sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
	CHECK(c.airCaps == 0 && c.givenCaps == 0);
	/* 16 PTKSA replay counters on air, 0 given. */
	memcpy(el, rsnGiven, sizeof(rsnGiven));
	el[20] = 0x0c;
	len = request(req, el, sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_CAPS);
	CHECK(c.airCaps == 0x000c && c.givenCaps == 0);
	/* The capabilities and a cipher differ: not only the capabilities. */
	el[13] = 2;
	len = request(req, el, sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER && c.airCaps == 0x000c);
	CHECK(cywfmWlReqIeDiffers(c.kind));
	/* Only a byte after the capabilities: a PMKID count, say. */
	{
		uint8_t g[24], a[24];

		memcpy(g, rsnGiven, sizeof(rsnGiven));
		g[1] = 22;
		g[22] = 0;
		g[23] = 0;
		memcpy(a, g, sizeof(g));
		a[22] = 1;
		len = request(req, a, sizeof(a));
		cywfmWlReqIeCompare(g, sizeof(g), req, len, false, &c);
		CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
		CHECK(c.airCaps == 0 && c.givenCaps == 0);
	}
	/* A PMKID list on air: longer element. */
	memcpy(el, rsnGiven, sizeof(rsnGiven));
	el[1] = 20 + 2 + 16;
	el[20] = 0x0c;
	el[22] = 1;
	el[23] = 0;
	memset(el + 24, 0xab, 16);
	len = request(req, el, 40);
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == 0x000c && c.givenCaps == 0);
	/* Given without the capabilities field, sent with it. */
	memcpy(el, rsnGiven, 20);
	el[1] = 18;
	len = request(req, rsnGiven, sizeof(rsnGiven));
	req[len - 2] = 0x0c;
	cywfmWlReqIeCompare(el, 20, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == 0x000c && c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* Both without the field and equal. */
	len = request(req, el, 20);
	cywfmWlReqIeCompare(el, 20, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS &&
	    c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* Same length, version 2 on air: not readable, differs. */
	memcpy(el, rsnGiven, sizeof(rsnGiven));
	el[2] = 2;
	len = request(req, el, sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS && c.givenCaps == 0);
	/* Same length, the given one not readable. */
	len = request(req, rsnGiven, sizeof(rsnGiven));
	cywfmWlReqIeCompare(el, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER && c.airCaps == 0 &&
	    c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* The WPA element is compared as bytes only. */
	len = request(req, wpaGiven, sizeof(wpaGiven));
	cywfmWlReqIeCompare(wpaGiven, sizeof(wpaGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS);
	req[len - 1] = 4;
	cywfmWlReqIeCompare(wpaGiven, sizeof(wpaGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* RSN given, WPA sent: other. */
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* No element sent; elements that do not parse. */
	len = request(req, wmmEl, sizeof(wmmEl));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_NONE);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS && c.givenCaps == 0);
	CHECK(!cywfmWlReqIeDiffers(c.kind));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len - 1, false,
	    &c);
	CHECK(c.kind == CYWFM_WL_REQIE_BAD);
}

/* AKM 8: a PMKID in the request alone is no difference. */
static void
testSaePmkid(void)
{
	struct cywfmWlReqIeCmp c;
	uint8_t req[160], el[64], g[64];
	size_t len;

	memcpy(el, saeGiven, sizeof(saeGiven));
	el[1] = 20 + 18;
	el[22] = 1;
	el[23] = 0;
	memset(el + 24, 0xab, 16);
	/* Given with no count: skipped, the capabilities read. */
	len = request(req, el, 40);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SKIP);
	CHECK(c.airCaps == 0x0080 && c.givenCaps == 0x0080);
	CHECK(!cywfmWlReqIeDiffers(c.kind));
	/* Given with a count of 0: skipped too. */
	memcpy(g, saeGiven, sizeof(saeGiven));
	g[1] = 22;
	g[22] = 0;
	g[23] = 0;
	cywfmWlReqIeCompare(g, 24, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SKIP);
	/* Given with a count of 1: not the case. */
	g[22] = 1;
	cywfmWlReqIeCompare(g, 24, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* Given with a second count byte set. */
	g[22] = 0;
	g[23] = 1;
	cywfmWlReqIeCompare(g, 24, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* The capabilities differ as well. */
	el[20] = 0xc0;
	len = request(req, el, 40);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	el[20] = 0x80;
	/* Two PMKIDs on air. */
	el[1] = 20 + 34;
	el[22] = 2;
	len = request(req, el, 56);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* A count of 0 on air with a list length. */
	el[1] = 20 + 18;
	el[22] = 0;
	len = request(req, el, 40);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* Another cipher on air. */
	el[22] = 1;
	el[13] = 2;
	len = request(req, el, 40);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	el[13] = 4;
	/* PSK given: the PMKID is a difference (checked above too). */
	memcpy(g, rsnGiven, sizeof(rsnGiven));
	len = request(req, el, 40);
	cywfmWlReqIeCompare(g, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* Given not readable. */
	g[2] = 2;
	cywfmWlReqIeCompare(g, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* Given without the capabilities field. */
	memcpy(g, saeGiven, 20);
	g[1] = 18;
	cywfmWlReqIeCompare(g, 20, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* Given with a stray byte after the count of 0. */
	memcpy(g, saeGiven, sizeof(saeGiven));
	g[1] = 23;
	g[22] = 0;
	g[23] = 0;
	g[24] = 0;
	cywfmWlReqIeCompare(g, 25, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* A count of 257 on air. */
	el[22] = 1;
	el[23] = 1;
	len = request(req, el, 40);
	cywfmWlReqIeCompare(saeGiven, sizeof(saeGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	/* And no rejoin for the skipped kind. */
	CHECK(cywfmWlRejoinWant(&(struct cywfmWlRejoin){ 0, false }, true,
	    CYWFM_WL_SEC_WPA2, CYWFM_WL_REQIE_SKIP, 1) == CYWFM_WL_REJOIN_NO);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_SAME), "same") == 0);
	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_CAPS),
	    "RSN capabilities differ") == 0);
	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_OTHER),
	    "element differs") == 0);
	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_NONE),
	    "no RSN or WPA element sent") == 0);
	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_BAD),
	    "request elements not readable") == 0);
	CHECK(strcmp(cywfmWlReqIeName(CYWFM_WL_REQIE_SKIP),
	    "no element given") == 0);
	CHECK(strcmp(cywfmWlReqIeName((enum cywfmWlReqIe)99), "?") == 0);
}

/*
 * The rejoin (hw.cywfm.join_ie_rejoin): the switch, the security, every
 * kind of the request check, the join left and the rejoin itself.
 */
static void
testRejoinWant(void)
{
	struct cywfmWlRejoin r;
	enum cywfmWlReqIe k;

	memset(&r, 0, sizeof(r));
	/* The default of hw.cywfm.join_ie_rejoin is on. */
	CHECK(CYWFM_JOIN_IE_REJOIN_DEFAULT == 1);
	CHECK(cywfmWlRejoinWant(&r, CYWFM_JOIN_IE_REJOIN_DEFAULT != 0,
	    CYWFM_WL_SEC_WPA2, CYWFM_WL_REQIE_CAPS, 1) ==
	    CYWFM_WL_REJOIN_GO);
	/* The measured first join after a load: WPA2, capabilities differ. */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 1) == CYWFM_WL_REJOIN_GO);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA,
	    CYWFM_WL_REQIE_OTHER, 1) == CYWFM_WL_REJOIN_GO);
	/* Switch off: reported as before. */
	CHECK(cywfmWlRejoinWant(&r, false, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 1) == CYWFM_WL_REJOIN_NO);
	/* Open and WEP never, whatever the check said. */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_OPEN,
	    CYWFM_WL_REQIE_CAPS, 1) == CYWFM_WL_REJOIN_NO);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WEP,
	    CYWFM_WL_REQIE_OTHER, 1) == CYWFM_WL_REJOIN_NO);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WEP,
	    CYWFM_WL_REQIE_SKIP, 1) == CYWFM_WL_REJOIN_NO);
	/* The kinds not counted in join_ie_differs never rejoin. */
	for (k = CYWFM_WL_REQIE_SAME; k <= CYWFM_WL_REQIE_SKIP; k++)
		CHECK((cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2, k, 1) ==
		    CYWFM_WL_REJOIN_GO) == cywfmWlReqIeDiffers(k));
	/* Join 1 left: its own late event is no new decision. */
	cywfmWlRejoinLeft(&r, 1);
	CHECK(r.left && r.leftGen == 1);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 1) == CYWFM_WL_REJOIN_NO);
	/* The rejoin's request differs too: reported, one line, no loop. */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 2) == CYWFM_WL_REJOIN_AGAIN);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_OTHER, 2) == CYWFM_WL_REJOIN_AGAIN);
	/* The rejoin's request matches: reported, nothing to say. */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_SAME, 2) == CYWFM_WL_REJOIN_NO);
	/* Switched off between the two: as without the switch. */
	CHECK(cywfmWlRejoinWant(&r, false, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 2) == CYWFM_WL_REJOIN_NO);
	/*
	 * The rejoin's join failed (no association reported): a later
	 * request is reported as it is, never a second rejoin, no loop.
	 */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 3) == CYWFM_WL_REJOIN_SPENT);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_OTHER, 9) == CYWFM_WL_REJOIN_SPENT);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_SAME, 3) == CYWFM_WL_REJOIN_NO);
	/* A report under the number left (never sent so) changes nothing. */
	cywfmWlRejoinReported(&r, 1);
	CHECK(r.left && r.leftGen == 1);
	/* Once an association was reported, a later request may rejoin. */
	cywfmWlRejoinReported(&r, 3);
	CHECK(!r.left);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 3) == CYWFM_WL_REJOIN_GO);
	/* Reported with nothing left: stays so. */
	cywfmWlRejoinReported(&r, 4);
	CHECK(!r.left);
	/* The numbers wrap: join 0 after join 0xffffffff is its rejoin. */
	cywfmWlRejoinLeft(&r, 0xffffffffu);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 0) == CYWFM_WL_REJOIN_AGAIN);
}

/* A join-result event of the association left, against the numbers. */
static void
testRejoinLate(void)
{
	struct cywfmWlRejoin r;

	memset(&r, 0, sizeof(r));
	/* Nothing left: no event is late, join 0 included. */
	CHECK(!cywfmWlRejoinLate(&r, 0));
	CHECK(!cywfmWlRejoinLate(&r, 5));
	cywfmWlRejoinLeft(&r, 5);
	/* The rejoin's "join" not sent yet: the events are join 5's. */
	CHECK(cywfmWlRejoinLate(&r, 5));
	/* Sent: from here on the events are the rejoin's own. */
	CHECK(!cywfmWlRejoinLate(&r, 6));
	/* A rejoin that was never sent, then a new join: not late. */
	CHECK(!cywfmWlRejoinLate(&r, 7));
}

/* Every event in AUTH against the join numbers, link down or not. */
static void
testRejoinEvent(void)
{
	struct cywfmWlRejoin r;

	memset(&r, 0, sizeof(r));
	/* Nothing left: every event is handled as before. */
	CHECK(cywfmWlRejoinEvent(&r, 0, false) == CYWFM_WL_REJOIN_EV_OURS);
	CHECK(cywfmWlRejoinEvent(&r, 3, true) == CYWFM_WL_REJOIN_EV_OURS);
	cywfmWlRejoinLeft(&r, 3);
	/*
	 * Before the rejoin's join: link up, join result, disassociation
	 * of the association left are ignored; its link down is noted.
	 */
	CHECK(cywfmWlRejoinEvent(&r, 3, false) == CYWFM_WL_REJOIN_EV_LATE);
	CHECK(cywfmWlRejoinEvent(&r, 3, true) == CYWFM_WL_REJOIN_EV_DOWN);
	/* The rejoin's join sent: its own events, a link down too. */
	CHECK(cywfmWlRejoinEvent(&r, 4, false) == CYWFM_WL_REJOIN_EV_OURS);
	CHECK(cywfmWlRejoinEvent(&r, 4, true) == CYWFM_WL_REJOIN_EV_OURS);
	CHECK(cywfmWlRejoinEvent(&r, 5, true) == CYWFM_WL_REJOIN_EV_OURS);
}

/* The pause after the UP of a join. */
static void
testRejoinUpWait(void)
{

	CHECK(CYWFM_WL_REJOIN_UP_WAIT_MS == 1000);
	/* An ordinary join: the tunable, as before. */
	CHECK(cywfmWlRejoinUpWaitMs(0, 0) == 0);
	CHECK(cywfmWlRejoinUpWaitMs(0, 300) == 300);
	CHECK(cywfmWlRejoinUpWaitMs(0, 2000) == 2000);
	CHECK(cywfmWlRejoinUpWaitMs(0, -5) == 0);
	/* The rejoin's join: the larger of the two. */
	CHECK(cywfmWlRejoinUpWaitMs(1, 0) == 1000);
	CHECK(cywfmWlRejoinUpWaitMs(1, 300) == 1000);
	CHECK(cywfmWlRejoinUpWaitMs(1, 1000) == 1000);
	CHECK(cywfmWlRejoinUpWaitMs(1, 2000) == 2000);
	CHECK(cywfmWlRejoinUpWaitMs(1, -1) == 1000);
}

/* The wait between the rejoin's leave and its join. */
static void
testRejoinWait(void)
{

	/* No link down yet: steps of STEP, up to the bound. */
	CHECK(cywfmWlRejoinWait(false, 0, 0) == CYWFM_WL_REJOIN_STEP_MS);
	CHECK(cywfmWlRejoinWait(false, CYWFM_WL_REJOIN_DOWN_MAX_MS -
	    CYWFM_WL_REJOIN_STEP_MS, 0) == CYWFM_WL_REJOIN_STEP_MS);
	CHECK(cywfmWlRejoinWait(false, CYWFM_WL_REJOIN_DOWN_MAX_MS - 3, 0) ==
	    3);
	/* The bound reached without a link down: join now. */
	CHECK(cywfmWlRejoinWait(false, CYWFM_WL_REJOIN_DOWN_MAX_MS, 0) == 0);
	CHECK(cywfmWlRejoinWait(false, CYWFM_WL_REJOIN_DOWN_MAX_MS + 700,
	    0) == 0);
	/* Link down seen: the settle after it, whole or what is left. */
	CHECK(cywfmWlRejoinWait(true, 5, 0) == CYWFM_WL_REJOIN_SETTLE_MS);
	CHECK(cywfmWlRejoinWait(true, 400, 100) ==
	    CYWFM_WL_REJOIN_SETTLE_MS - 100);
	CHECK(cywfmWlRejoinWait(true, 900, CYWFM_WL_REJOIN_SETTLE_MS) == 0);
	/* A link down near the bound still gets its settle: no cut. */
	CHECK(cywfmWlRejoinWait(true, CYWFM_WL_REJOIN_DOWN_MAX_MS + 10, 10) ==
	    CYWFM_WL_REJOIN_SETTLE_MS - 10);
	/* The settle fits inside the 8 s join timeout with the bound. */
	CHECK(CYWFM_WL_REJOIN_DOWN_MAX_MS + CYWFM_WL_REJOIN_SETTLE_MS < 8000);
}

/* The rejoin's own join: the one after the join left. */
static void
testRejoinOwn(void)
{
	struct cywfmWlRejoin r;

	memset(&r, 0, sizeof(r));
	CHECK(!cywfmWlRejoinOwn(&r, 1));
	cywfmWlRejoinLeft(&r, 1);
	CHECK(!cywfmWlRejoinOwn(&r, 1));
	CHECK(cywfmWlRejoinOwn(&r, 2));
	CHECK(!cywfmWlRejoinOwn(&r, 3));
	cywfmWlRejoinReported(&r, 2);
	CHECK(!cywfmWlRejoinOwn(&r, 2));
}

/*
 * The failing loads measured on the Pi 5 (station) played through with
 * the numbers: join 1 differs and is left; link up, join result,
 * disassociation and link down of join 1 arrive before join 2; join 2
 * fails its authentication (timeout), as do joins 3 to 5 that
 * wpa_supplicant asks for; join 6 associates.  Nothing is left for a
 * second rejoin, every failure after join 2 is an ordinary one, and a
 * later request may rejoin again once join 6 was reported.
 */
static void
testRejoinMeasured(void)
{
	struct cywfmWlRejoin r;
	uint32_t gen;

	memset(&r, 0, sizeof(r));
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 1) == CYWFM_WL_REJOIN_GO);
	cywfmWlRejoinLeft(&r, 1);
	/* link up, join result: ignored; disassociation too. */
	CHECK(cywfmWlRejoinEvent(&r, 1, false) == CYWFM_WL_REJOIN_EV_LATE);
	CHECK(cywfmWlRejoinEvent(&r, 1, false) == CYWFM_WL_REJOIN_EV_LATE);
	/* The AUTH to AUTH change of the rejoin sees it as one. */
	CHECK(cywfmWlRejoinLate(&r, 1));
	/* link down reason 2: noted, then the settle. */
	CHECK(cywfmWlRejoinEvent(&r, 1, true) == CYWFM_WL_REJOIN_EV_DOWN);
	CHECK(cywfmWlRejoinWait(true, 3, 0) == CYWFM_WL_REJOIN_SETTLE_MS);
	/* Join 2, the rejoin's: authentication timeout is its own. */
	CHECK(cywfmWlRejoinEvent(&r, 2, false) == CYWFM_WL_REJOIN_EV_OURS);
	CHECK(cywfmWlRejoinOwn(&r, 2));
	/* Joins 3 to 5 come from SCAN: never the rejoin, nothing late. */
	for (gen = 3; gen <= 5; gen++) {
		CHECK(!cywfmWlRejoinLate(&r, gen));
		CHECK(!cywfmWlRejoinOwn(&r, gen));
		CHECK(cywfmWlRejoinEvent(&r, gen, false) ==
		    CYWFM_WL_REJOIN_EV_OURS);
	}
	/* Join 6 associates with 0x0000: reported. */
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_SAME, 6) == CYWFM_WL_REJOIN_NO);
	cywfmWlRejoinReported(&r, 6);
	CHECK(cywfmWlRejoinWant(&r, true, CYWFM_WL_SEC_WPA2,
	    CYWFM_WL_REQIE_CAPS, 7) == CYWFM_WL_REJOIN_GO);
}

int
main(void)
{

	testAssocInfo();
	testFind();
	testMeasured();
	testCompare();
	testSaePmkid();
	testNames();
	testRejoinWant();
	testRejoinLate();
	testRejoinEvent();
	testRejoinWait();
	testRejoinUpWait();
	testRejoinOwn();
	testRejoinMeasured();
	if (failures != 0) {
		printf("test_wlreqie: %d failures\n", failures);
		return (1);
	}
	printf("test_wlreqie: ok\n");
	return (0);
}
