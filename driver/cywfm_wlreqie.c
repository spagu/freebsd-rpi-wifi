/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The RSN or WPA element of a station's association request against
 * the element the driver gave the firmware, and the rejoin of
 * hw.cywfm.join_ie_rejoin; rules in cywfm_wlreqie.h.  No kernel
 * dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlreqie.h"

#define	CYWFM_WL_RSN_MIN	2	/* RSN: version at least */
#define	CYWFM_WL_WPA_MIN	6	/* WPA: OUI, type, version */
#define	CYWFM_WL_CAPS_LEN	2
#define	CYWFM_WL_PMKID_CNT	2	/* PMKID count field */
#define	CYWFM_WL_PMKID_LIST	(CYWFM_WL_PMKID_CNT + 16)	/* one PMKID */

static const uint8_t cywfmWlWpaHead[CYWFM_WL_WPA_MIN] = {
	0x00, 0x50, 0xf2, 0x01, 0x01, 0x00
};

static uint32_t
cywfmWlReqLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

enum cywfmWlResult
cywfmWlAssocInfoGet(const uint8_t *buf, size_t len,
    struct cywfmWlAssocInfo *ai)
{
	uint32_t fixed;

	memset(ai, 0, sizeof(*ai));
	if (len < CYWFM_WL_ASSOC_INFO_MIN)
		return (CYWFM_WL_SHORT);
	ai->reqLen = cywfmWlReqLe32(buf);
	ai->respLen = cywfmWlReqLe32(buf + 4);
	if (len >= CYWFM_WL_ASSOC_INFO_FLAGS)
		ai->flags = cywfmWlReqLe32(buf + 8);
	fixed = (ai->flags & CYWFM_WL_ASSOC_REASSOC) != 0 ?
	    CYWFM_WL_REQ_FIXED_RE : CYWFM_WL_REQ_FIXED;
	if (ai->reqLen > fixed)
		ai->reqIeLen = ai->reqLen - fixed;
	return (CYWFM_WL_OK);
}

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
 * Walk the elements of req from their first byte.  A cut buffer may end
 * inside an element: the element found before that counts, and with
 * none found the elements are not readable.
 */
enum cywfmWlResult
cywfmWlReqIeFind(const uint8_t *req, size_t len, bool cut, size_t *off,
    size_t *ieLen)
{
	size_t p, elLen;

	*ieLen = 0;
	for (p = 0; len - p >= 2; p += elLen) {
		elLen = (size_t)req[p + 1] + 2;
		if (elLen > len - p)
			break;
		if (cywfmWlReqIeIs(req + p)) {
			*off = p;
			*ieLen = elLen;
			return (CYWFM_WL_OK);
		}
	}
	return (p == len && !cut ? CYWFM_WL_NO_IE : CYWFM_WL_BAD_IE);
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

/*
 * AKM 8: the request carries the PMKID the firmware found in its cache
 * (count 1 and 16 bytes) where the element given has none (nothing, or a
 * count of 0), and nothing else differs.  Not a difference to repair:
 * hostapd takes the PMKID in message 2 from the PMK it derived.
 */
static bool
cywfmWlReqIePmkidOnly(const uint8_t *air, size_t len, const uint8_t *given,
    size_t givenLen, size_t capsOff)
{
	struct cywfmWlRsnFields f;
	size_t tail = capsOff + CYWFM_WL_CAPS_LEN;

	if (cywfmWlRsnFields(given, givenLen, &f) != CYWFM_WL_OK ||
	    f.akm != CYWFM_WL_AKM_SAE || f.capsOff != capsOff ||
	    len != tail + CYWFM_WL_PMKID_LIST ||
	    (givenLen != tail && givenLen != tail + CYWFM_WL_PMKID_CNT))
		return (false);
	/* Byte 1, the element length, differs by the list. */
	if (memcmp(air + 2, given + 2, tail - 2) != 0)
		return (false);
	if (givenLen != tail && (given[tail] != 0 || given[tail + 1] != 0))
		return (false);
	return (air[tail] == 1 && air[tail + 1] == 0);
}

void
cywfmWlReqIeCompare(const uint8_t *given, size_t givenLen,
    const uint8_t *req, size_t reqLen, bool cut, struct cywfmWlReqIeCmp *c)
{
	const uint8_t *air;
	size_t at = 0, len = 0, airOff, givenOff, tail;
	enum cywfmWlResult res;

	c->airCaps = CYWFM_WL_REQIE_NOCAPS;
	if (givenLen == 0) {
		c->givenCaps = CYWFM_WL_REQIE_NOCAPS;
		c->kind = CYWFM_WL_REQIE_SKIP;
		return;
	}
	c->givenCaps = cywfmWlReqCaps(given, givenLen, &givenOff);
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
	if (airOff != 0 && cywfmWlReqIePmkidOnly(air, len, given, givenLen,
	    airOff)) {
		c->kind = CYWFM_WL_REQIE_SKIP;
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
	case CYWFM_WL_REQIE_SKIP:
		return ("no element given");
	}
	return ("?");
}

bool
cywfmWlReqIeDiffers(enum cywfmWlReqIe kind)
{

	return (kind == CYWFM_WL_REQIE_CAPS || kind == CYWFM_WL_REQIE_OTHER);
}

enum cywfmWlRejoinAct
cywfmWlRejoinWant(const struct cywfmWlRejoin *r, bool on,
    enum cywfmWlSec sec, enum cywfmWlReqIe kind, uint32_t gen)
{

	if (!on || (sec != CYWFM_WL_SEC_WPA && sec != CYWFM_WL_SEC_WPA2) ||
	    !cywfmWlReqIeDiffers(kind))
		return (CYWFM_WL_REJOIN_NO);
	if (!r->left)
		return (CYWFM_WL_REJOIN_GO);
	if (gen == r->leftGen)
		return (CYWFM_WL_REJOIN_NO);	/* left already */
	if (gen == r->leftGen + 1)
		return (CYWFM_WL_REJOIN_AGAIN);	/* the rejoin itself */
	return (CYWFM_WL_REJOIN_SPENT);		/* after a failed rejoin */
}

void
cywfmWlRejoinLeft(struct cywfmWlRejoin *r, uint32_t gen)
{

	r->leftGen = gen;
	r->left = true;
}

bool
cywfmWlRejoinLate(const struct cywfmWlRejoin *r, uint32_t gen)
{

	return (r->left && gen == r->leftGen);
}

enum cywfmWlRejoinEv
cywfmWlRejoinEvent(const struct cywfmWlRejoin *r, uint32_t gen,
    bool linkDown)
{

	if (!cywfmWlRejoinLate(r, gen))
		return (CYWFM_WL_REJOIN_EV_OURS);
	return (linkDown ? CYWFM_WL_REJOIN_EV_DOWN : CYWFM_WL_REJOIN_EV_LATE);
}

uint32_t
cywfmWlRejoinWait(bool down, uint32_t sinceLeave, uint32_t sinceDown)
{

	if (down)
		return (sinceDown >= CYWFM_WL_REJOIN_SETTLE_MS ? 0 :
		    CYWFM_WL_REJOIN_SETTLE_MS - sinceDown);
	if (sinceLeave >= CYWFM_WL_REJOIN_DOWN_MAX_MS)
		return (0);
	if (CYWFM_WL_REJOIN_DOWN_MAX_MS - sinceLeave < CYWFM_WL_REJOIN_STEP_MS)
		return (CYWFM_WL_REJOIN_DOWN_MAX_MS - sinceLeave);
	return (CYWFM_WL_REJOIN_STEP_MS);
}

int
cywfmWlRejoinUpWaitMs(int rejoin, int tunableMs)
{

	if (tunableMs < 0)
		tunableMs = 0;
	if (rejoin && tunableMs < CYWFM_WL_REJOIN_UP_WAIT_MS)
		return (CYWFM_WL_REJOIN_UP_WAIT_MS);
	return (tunableMs);
}

bool
cywfmWlRejoinOwn(const struct cywfmWlRejoin *r, uint32_t gen)
{

	return (r->left && gen == r->leftGen + 1);
}

void
cywfmWlRejoinReported(struct cywfmWlRejoin *r, uint32_t gen)
{

	if (!cywfmWlRejoinLate(r, gen))
		r->left = false;
}
