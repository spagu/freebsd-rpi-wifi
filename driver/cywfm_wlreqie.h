/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The RSN or WPA element of a station's association request, as the
 * firmware sent it, against the element the driver gave the firmware
 * ("wpaie", wpa_supplicant's).  No kernel dependencies: compiled into
 * the module and into the host test tests/test_wlreqie.c (T78).
 *
 * Why: wpa_supplicant puts its own element into message 2 of 4; on
 * FreeBSD it never sees the request elements, because driver_bsd.c
 * reports an association without them (EVENT_ASSOC with no data), so
 * the path that would take the element from the request
 * (wpa_supplicant_event_associnfo(), events.c) does not run.  hostapd
 * compares the element of message 2 with the request's byte for byte
 * (wpa_compare_rsn_ie(), wpa_common.c) and deauthenticates on a
 * difference.  Run ap6 measured such a refusal at every first WPA2 join
 * between two boards; the difference reported was the RSN capabilities.
 *
 * Layout of "assoc_req_ies" (after "assoc_info" gave its length): the
 * request body from its fixed fields on, 4 bytes for an association
 * (capability, listen interval), 10 for a reassociation (and the
 * current access point).  Run ap6 measured 133 bytes at the station
 * against 129 bytes of elements at the access point.  Linux brcmfmac
 * passes the buffer on unchanged (brcmf_get_assoc_ies(), cfg80211.c),
 * so the fixed part is not taken on trust: the first offset of 4, 10
 * and 0 from which the elements fill the buffer exactly is used.  A
 * buffer the driver had to cut (cut set) may end inside an element.
 *
 * The element looked for is the one wpa_supplicant would take from
 * request elements (events.c, wpa_supplicant_event_associnfo()): the
 * first RSN element with at least 2 bytes, or vendor element with at
 * least 6 bytes starting 00:50:f2, type 1, version 1 (WPA).
 */

#ifndef _CYWFM_WLREQIE_H_
#define	_CYWFM_WLREQIE_H_

#include "cywfm_wlkey.h"

#define	CYWFM_WL_REQ_FIXED	4	/* capability, listen interval */
#define	CYWFM_WL_REQ_FIXED_RE	10	/* and the current access point */
#define	CYWFM_WL_REQIE_NOCAPS	(-1)	/* no capabilities field */

/* The request's element against the one given. */
enum cywfmWlReqIe {
	CYWFM_WL_REQIE_SAME = 0,	/* byte for byte */
	CYWFM_WL_REQIE_CAPS,		/* RSN: only the capabilities differ */
	CYWFM_WL_REQIE_OTHER,		/* other bytes, or the length, differ */
	CYWFM_WL_REQIE_NONE,		/* no RSN or WPA element sent */
	CYWFM_WL_REQIE_BAD		/* the request elements do not parse */
};

struct cywfmWlReqIeCmp {
	enum cywfmWlReqIe kind;
	int32_t		airCaps;	/* RSN capabilities sent, or NOCAPS */
	int32_t		givenCaps;	/* in the element given, or NOCAPS */
};

/* Where the element is in req: *off and *ieLen.  CYWFM_WL_NO_IE when
 * the elements hold none, CYWFM_WL_BAD_IE when they do not parse. */
enum cywfmWlResult cywfmWlReqIeFind(const uint8_t *req, size_t len,
	    bool cut, size_t *off, size_t *ieLen);

/* Compare the element given (givenLen bytes) with the request's. */
void	cywfmWlReqIeCompare(const uint8_t *given, size_t givenLen,
	    const uint8_t *req, size_t reqLen, bool cut,
	    struct cywfmWlReqIeCmp *c);

const char *cywfmWlReqIeName(enum cywfmWlReqIe kind);

#endif /* _CYWFM_WLREQIE_H_ */
