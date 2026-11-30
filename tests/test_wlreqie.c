/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlreqie.c (T78): the RSN or WPA
 * element of a station's association request against the element the
 * driver gave the firmware.  Requests with the fixed fields of an
 * association, of a reassociation and without any; the element with
 * and without the capabilities field, with a PMKID list, cut, malformed;
 * the WPA vendor element and other vendor elements; a request longer
 * than the driver's buffer; every kind's name.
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

/* wpa_supplicant's element of run ap6: WPA2-PSK, CCMP, capabilities 0. */
static const uint8_t rsnGiven[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x00, 0x00
};
static const uint8_t wpaGiven[] = {
	221, 22, 0x00, 0x50, 0xf2, 1, 1, 0, 0x00, 0x50, 0xf2, 2,
	1, 0, 0x00, 0x50, 0xf2, 2, 1, 0, 0x00, 0x50, 0xf2, 2
};
static const uint8_t fixedPart[] = { 0x31, 0x04, 0x0a, 0x00 };
static const uint8_t reassocPart[] = {
	0x31, 0x04, 0x0a, 0x00, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55
};
static const uint8_t ssidEl[] = { 0, 4, 't', 'e', 's', 't' };
static const uint8_t ratesEl[] = { 1, 4, 0x82, 0x84, 0x8b, 0x96 };
static const uint8_t wmmEl[] = {
	221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0
};
static const uint8_t shortRsnEl[] = { 48, 1, 1 };
static const uint8_t shortVenEl[] = { 221, 5, 0x00, 0x50, 0xf2, 1, 1 };

/* Append n bytes of p to buf at *len. */
static void
put(uint8_t *buf, size_t *len, const uint8_t *p, size_t n)
{

	memcpy(buf + *len, p, n);
	*len += n;
}

/* A request: fixed part, SSID, rates, then the element el. */
static size_t
request(uint8_t *buf, const uint8_t *fixed, size_t fixedLen,
    const uint8_t *el, size_t elLen)
{
	size_t len = 0;

	put(buf, &len, fixed, fixedLen);
	put(buf, &len, ssidEl, sizeof(ssidEl));
	put(buf, &len, ratesEl, sizeof(ratesEl));
	put(buf, &len, el, elLen);
	return (len);
}

static void
testFind(void)
{
	uint8_t req[128];
	size_t len, off = 99, ieLen = 99;

	/* Association: after the 4 fixed bytes. */
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 16 && ieLen == sizeof(rsnGiven));
	/* Reassociation: after 10. */
	len = request(req, reassocPart, sizeof(reassocPart), rsnGiven,
	    sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 22 && ieLen == sizeof(rsnGiven));
	/* Elements only. */
	len = request(req, fixedPart, 0, rsnGiven, sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 12 && ieLen == sizeof(rsnGiven));
	/* The WMM element and too short ones are passed over. */
	len = request(req, fixedPart, sizeof(fixedPart), wmmEl,
	    sizeof(wmmEl));
	put(req, &len, shortRsnEl, sizeof(shortRsnEl));
	put(req, &len, shortVenEl, sizeof(shortVenEl));
	put(req, &len, wpaGiven, sizeof(wpaGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 16 + sizeof(wmmEl) + sizeof(shortRsnEl) +
	    sizeof(shortVenEl) && ieLen == sizeof(wpaGiven));
	/* None in the elements. */
	len = request(req, fixedPart, sizeof(fixedPart), wmmEl,
	    sizeof(wmmEl));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	/* Nothing at all; a single stray byte. */
	CHECK(cywfmWlReqIeFind(req, 0, false, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	req[0] = 0x31;
	CHECK(cywfmWlReqIeFind(req, 1, false, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	CHECK(cywfmWlReqIeFind(req, 1, true, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	/* The last element runs past the end. */
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len - 1, false, &off, &ieLen) ==
	    CYWFM_WL_BAD_IE);
	/* Cut by the driver's buffer: in the element, before it. */
	CHECK(cywfmWlReqIeFind(req, len - 1, true, &off, &ieLen) ==
	    CYWFM_WL_NO_IE);
	put(req, &len, wmmEl, sizeof(wmmEl));
	CHECK(cywfmWlReqIeFind(req, len - 3, true, &off, &ieLen) ==
	    CYWFM_WL_OK);
	CHECK(off == 16 && ieLen == sizeof(rsnGiven));
	/* Whole, a second RSN-like element after it: the first counts. */
	put(req, &len, rsnGiven, sizeof(rsnGiven));
	CHECK(cywfmWlReqIeFind(req, len, false, &off, &ieLen) == CYWFM_WL_OK);
	CHECK(off == 16 && ieLen == sizeof(rsnGiven));
}

static void
testCompare(void)
{
	struct cywfmWlReqIeCmp c;
	uint8_t req[160], el[64];
	size_t len;

	/* What was given went out. */
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
	CHECK(c.airCaps == 0 && c.givenCaps == 0);
	/* Run ap6: 16 PTKSA replay counters on air, 0 given. */
	memcpy(el, rsnGiven, sizeof(rsnGiven));
	el[20] = 0x0c;
	len = request(req, fixedPart, sizeof(fixedPart), el,
	    sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_CAPS);
	CHECK(c.airCaps == 0x000c && c.givenCaps == 0);
	/* The capabilities and a cipher differ: not only the capabilities. */
	el[13] = 2;
	len = request(req, fixedPart, sizeof(fixedPart), el,
	    sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER && c.airCaps == 0x000c);
	/* Only a byte after the capabilities: a PMKID count, say. */
	{
		uint8_t g[24], a[24];

		memcpy(g, rsnGiven, sizeof(rsnGiven));
		g[1] = 22;
		g[22] = 0;
		g[23] = 0;
		memcpy(a, g, sizeof(g));
		a[22] = 1;
		len = request(req, fixedPart, sizeof(fixedPart), a, sizeof(a));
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
	len = request(req, fixedPart, sizeof(fixedPart), el, 40);
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == 0x000c && c.givenCaps == 0);
	/* Given without the capabilities field, sent with it. */
	memcpy(el, rsnGiven, 20);
	el[1] = 18;
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	req[len - 2] = 0x0c;
	cywfmWlReqIeCompare(el, 20, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == 0x000c && c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* Both without the field and equal. */
	len = request(req, fixedPart, sizeof(fixedPart), el, 20);
	cywfmWlReqIeCompare(el, 20, req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS &&
	    c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* Same length, version 2 on air: not readable, differs. */
	memcpy(el, rsnGiven, sizeof(rsnGiven));
	el[2] = 2;
	len = request(req, fixedPart, sizeof(fixedPart), el,
	    sizeof(rsnGiven));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS && c.givenCaps == 0);
	/* Same length, the given one not readable. */
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	cywfmWlReqIeCompare(el, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_OTHER && c.airCaps == 0 &&
	    c.givenCaps == CYWFM_WL_REQIE_NOCAPS);
	/* The WPA element is compared as bytes only. */
	len = request(req, fixedPart, sizeof(fixedPart), wpaGiven,
	    sizeof(wpaGiven));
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
	len = request(req, fixedPart, sizeof(fixedPart), wmmEl,
	    sizeof(wmmEl));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len, false, &c);
	CHECK(c.kind == CYWFM_WL_REQIE_NONE);
	CHECK(c.airCaps == CYWFM_WL_REQIE_NOCAPS && c.givenCaps == 0);
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len - 1, false,
	    &c);
	CHECK(c.kind == CYWFM_WL_REQIE_BAD);
	/* Longer than the driver's buffer, the element before the cut. */
	len = request(req, fixedPart, sizeof(fixedPart), rsnGiven,
	    sizeof(rsnGiven));
	put(req, &len, wmmEl, sizeof(wmmEl));
	cywfmWlReqIeCompare(rsnGiven, sizeof(rsnGiven), req, len - 4, true,
	    &c);
	CHECK(c.kind == CYWFM_WL_REQIE_SAME);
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
	CHECK(strcmp(cywfmWlReqIeName((enum cywfmWlReqIe)99), "?") == 0);
}

int
main(void)
{

	testFind();
	testCompare();
	testNames();
	if (failures != 0) {
		printf("test_wlreqie: %d failures\n", failures);
		return (1);
	}
	printf("test_wlreqie: ok\n");
	return (0);
}
