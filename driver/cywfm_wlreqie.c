/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The RSN or WPA element of a station's association request against
 * the element the driver gave the firmware (T78); rules in
 * cywfm_wlreqie.h.  No kernel dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlreqie.h"

#define	CYWFM_WL_RSN_MIN	2	/* RSN: version at least */
#define	CYWFM_WL_WPA_MIN	6	/* WPA: OUI, type, version */
#define	CYWFM_WL_CAPS_LEN	2

static const uint8_t cywfmWlWpaHead[CYWFM_WL_WPA_MIN] = {
	0x00, 0x50, 0xf2, 0x01, 0x01, 0x00
};
static const size_t cywfmWlReqOff[] = {
	CYWFM_WL_REQ_FIXED, CYWFM_WL_REQ_FIXED_RE, 0
};

/* The element wpa_supplicant would take from the request. */
static bool
cywfmWlReqIeIs(const uint8_t *el)
{

	if (el[0] == CYWFM_WL_IE_RSN)
		return (el[1] >= CYWFM_WL_RSN_MIN);
	return (el[0] == CYWFM_WL_IE_VENDOR && el[1] >= CYWFM_WL_WPA_MIN &&
	    memcmp(el + 2, cywfmWlWpaHead, sizeof(cywfmWlWpaHead)) == 0);
}

/*
 * Walk the elements of req from off.  False when they do not fill len
 * exactly (with cut: when they do not reach it).  *ieLen 0: none found.
 */
static bool
cywfmWlReqWalk(const uint8_t *req, size_t len, bool cut, size_t off,
    size_t *at, size_t *ieLen)
{
	size_t p, elLen;

	*ieLen = 0;
	if (off > len)
		return (false);
	for (p = off; len - p >= 2; p += elLen) {
		elLen = (size_t)req[p + 1] + 2;
		if (elLen > len - p)
			return (cut);
		if (*ieLen == 0 && cywfmWlReqIeIs(req + p)) {
			*at = p;
			*ieLen = elLen;
		}
	}
	return (p == len || cut);
}

enum cywfmWlResult
cywfmWlReqIeFind(const uint8_t *req, size_t len, bool cut, size_t *off,
    size_t *ieLen)
{
	size_t i;

	for (i = 0; i < sizeof(cywfmWlReqOff) / sizeof(cywfmWlReqOff[0]);
	    i++) {
		if (!cywfmWlReqWalk(req, len, cut, cywfmWlReqOff[i], off,
		    ieLen))
			continue;
		return (*ieLen != 0 ? CYWFM_WL_OK : CYWFM_WL_NO_IE);
	}
	return (CYWFM_WL_BAD_IE);
}

/* The RSN capabilities of el, or NOCAPS; *off their offset. */
static int32_t
cywfmWlReqCaps(const uint8_t *el, size_t len, size_t *off)
{
	struct cywfmWlRsnFields f;

	*off = 0;
	if (cywfmWlRsnFields(el, len, &f) != CYWFM_WL_OK || f.capsOff == 0)
		return (CYWFM_WL_REQIE_NOCAPS);
	*off = f.capsOff;
	return (f.caps);
}

void
cywfmWlReqIeCompare(const uint8_t *given, size_t givenLen,
    const uint8_t *req, size_t reqLen, bool cut, struct cywfmWlReqIeCmp *c)
{
	const uint8_t *air;
	size_t at = 0, len = 0, airOff, givenOff, tail;
	enum cywfmWlResult res;

	c->givenCaps = cywfmWlReqCaps(given, givenLen, &givenOff);
	c->airCaps = CYWFM_WL_REQIE_NOCAPS;
	res = cywfmWlReqIeFind(req, reqLen, cut, &at, &len);
	if (res != CYWFM_WL_OK) {
		c->kind = res == CYWFM_WL_NO_IE ? CYWFM_WL_REQIE_NONE :
		    CYWFM_WL_REQIE_BAD;
		return;
	}
	air = req + at;
	c->airCaps = cywfmWlReqCaps(air, len, &airOff);
	if (len == givenLen && memcmp(air, given, len) == 0) {
		c->kind = CYWFM_WL_REQIE_SAME;
		return;
	}
	/* Both RSN with the field at one place, equal around it. */
	tail = airOff + CYWFM_WL_CAPS_LEN;
	c->kind = len == givenLen && airOff != 0 && airOff == givenOff &&
	    memcmp(air, given, airOff) == 0 &&
	    memcmp(air + tail, given + tail, len - tail) == 0 ?
	    CYWFM_WL_REQIE_CAPS : CYWFM_WL_REQIE_OTHER;
}

const char *
cywfmWlReqIeName(enum cywfmWlReqIe kind)
{

	switch (kind) {
	case CYWFM_WL_REQIE_SAME:
		return ("same");
	case CYWFM_WL_REQIE_CAPS:
		return ("RSN capabilities differ");
	case CYWFM_WL_REQIE_OTHER:
		return ("element differs");
	case CYWFM_WL_REQIE_NONE:
		return ("no RSN or WPA element sent");
	case CYWFM_WL_REQIE_BAD:
		return ("request elements not readable");
	}
	return ("?");
}
