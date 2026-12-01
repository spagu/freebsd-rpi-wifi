/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: elements of an association request, the channel
 * rule, the per-station port rules and the event classification.
 * Contract and spec references in cywfm_wlap.h.  No kernel
 * dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_event.h"
#include "cywfm_wlap.h"

#define	CYWFM_WL_EID_RATES	1
#define	CYWFM_WL_EID_HTCAP	45
#define	CYWFM_WL_EID_RSN	48
#define	CYWFM_WL_EID_XRATES	50
#define	CYWFM_WL_EID_VENDOR	221
#define	CYWFM_WL_RATES_IE_MAX	15	/* net80211 IEEE80211_RATE_MAXSIZE */
#define	CYWFM_WL_RSN_IE_MIN	2	/* version */
#define	CYWFM_WL_VENDOR_IE_MIN	4	/* OUI and type */
#define	CYWFM_WL_HTCAP_IE_MIN	26	/* 802.11-2020 9.4.2.55 */
#define	CYWFM_WL_MS_TYPE_WPA	1
#define	CYWFM_WL_MS_TYPE_WME	2

static const uint8_t cywfmWlMsOui[3] = { 0x00, 0x50, 0xf2 };

/* Record one element in its slot; a second one is malformed. */
static enum cywfmWlResult
cywfmWlApKeep(struct cywfmWlApIe *slot, size_t off, size_t len)
{

	if (slot->len != 0)
		return (CYWFM_WL_BAD_IE);
	slot->off = off;
	slot->len = len;
	return (CYWFM_WL_OK);
}

/* The slot of a vendor element (body of 4 bytes or more), or NULL. */
static struct cywfmWlApIe *
cywfmWlApVendor(const uint8_t *body, struct cywfmWlApIes *ies)
{

	if (memcmp(body, cywfmWlMsOui, sizeof(cywfmWlMsOui)) != 0)
		return (NULL);
	if (body[3] == CYWFM_WL_MS_TYPE_WPA)
		return (&ies->wpa);
	if (body[3] == CYWFM_WL_MS_TYPE_WME)
		return (&ies->wme);
	return (NULL);
}

/*
 * Check the body length n of element id against its minimum and
 * maximum and return its slot, NULL for an element not tracked.  *bad
 * is set when the length is wrong.
 */
static struct cywfmWlApIe *
cywfmWlApSlot(uint8_t id, const uint8_t *body, size_t n,
    struct cywfmWlApIes *ies, bool *bad)
{

	switch (id) {
	case CYWFM_WL_EID_RATES:
	case CYWFM_WL_EID_XRATES:
		*bad = n < 1 || n > CYWFM_WL_RATES_IE_MAX;
		return (id == CYWFM_WL_EID_RATES ? &ies->rates : &ies->xrates);
	case CYWFM_WL_EID_RSN:
		*bad = n < CYWFM_WL_RSN_IE_MIN;
		return (&ies->rsn);
	case CYWFM_WL_EID_HTCAP:
		*bad = n < CYWFM_WL_HTCAP_IE_MIN;
		return (&ies->htcap);
	case CYWFM_WL_EID_VENDOR:
		*bad = n < CYWFM_WL_VENDOR_IE_MIN;
		return (*bad ? NULL : cywfmWlApVendor(body, ies));
	default:
		*bad = false;
		return (NULL);
	}
}

enum cywfmWlResult
cywfmWlApIes(const uint8_t *ie, size_t len, struct cywfmWlApIes *ies)
{
	struct cywfmWlApIe *slot;
	size_t off, n;
	bool bad;

	memset(ies, 0, sizeof(*ies));
	for (off = 0; off < len; off += 2 + n) {
		if (len - off < 2)
			return (CYWFM_WL_BAD_IE);
		n = ie[off + 1];
		if (len - off - 2 < n)
			return (CYWFM_WL_BAD_IE);
		slot = cywfmWlApSlot(ie[off], ie + off + 2, n, ies, &bad);
		if (bad)
			return (CYWFM_WL_BAD_IE);
		if (slot != NULL && cywfmWlApKeep(slot, off, 2 + n) !=
		    CYWFM_WL_OK)
			return (CYWFM_WL_BAD_IE);
	}
	return (CYWFM_WL_OK);
}

enum cywfmWlApJoinKind
cywfmWlApJoinKindOf(const struct cywfmWlApIes *ies, bool privacy, bool wpa)
{

	if (!privacy)
		return (CYWFM_WL_AP_JK_OPEN);
	if (!wpa)
		return (CYWFM_WL_AP_JK_WEP);
	if (ies->wpa.len != 0 && ies->rsn.len != 0)
		return (CYWFM_WL_AP_JK_WPA_WPA2);
	if (ies->rsn.len != 0)
		return (CYWFM_WL_AP_JK_WPA2);
	if (ies->wpa.len != 0)
		return (CYWFM_WL_AP_JK_WPA);
	return (CYWFM_WL_AP_JK_WPA_NOIE);
}

const char *
cywfmWlApJoinKindName(enum cywfmWlApJoinKind sec)
{

	switch (sec) {
	case CYWFM_WL_AP_JK_OPEN:
		return ("open");
	case CYWFM_WL_AP_JK_WEP:
		return ("WEP");
	case CYWFM_WL_AP_JK_WPA:
		return ("WPA");
	case CYWFM_WL_AP_JK_WPA2:
		return ("WPA2");
	case CYWFM_WL_AP_JK_WPA_WPA2:
		return ("WPA+WPA2");
	default:
		return ("WPA (no WPA or RSN element in the request)");
	}
}

/*
 * The 20 MHz channels of a 5 GHz start: the firmware's marks.  No range
 * rule of the driver's (wide channels review): admission is what the firmware
 * lists; only a number past the marks table is refused.
 */
static enum cywfmWlResult
cywfmWlApChanSubs(const struct cywfmWlApChan *ch)
{
	unsigned n = ch->width / 20, s, i;

	for (i = 0, s = ch->centre - 2 * (n - 1); i < n; i++, s += 4) {
		if (s >= CYWFM_WL_CHAN_NUM)
			return (CYWFM_WL_BAD_CHAN);
		if (ch->wide != NULL &&
		    (ch->wide->bits[s] & CYWFM_WL_WIDE_NOAP) != 0)
			return (CYWFM_WL_UNSUPPORTED);
	}
	return (CYWFM_WL_OK);
}

bool
cywfmWlApChanRadar(const struct cywfmWlApChan *ch)
{
	unsigned n = ch->width / 20, s, i;

	if (ch->band != CYWFM_WL_BAND_5G || ch->wide == NULL ||
	    cywfmWlApChanspec(ch) == 0)
		return (false);
	for (i = 0, s = ch->centre - 2 * (n - 1); i < n &&
	    s < CYWFM_WL_CHAN_NUM; i++, s += 4)
		if ((ch->wide->bits[s] & CYWFM_WL_WIDE_RADAR) != 0)
			return (true);
	return (false);
}

uint16_t
cywfmWlApChanspec(const struct cywfmWlApChan *ch)
{

	return (cywfmWlChanspecBw(ch->ctl, ch->centre, ch->band, ch->width));
}

enum cywfmWlResult
cywfmWlApChanOk(const struct cywfmWlApChan *ch)
{

	if (cywfmWlApChanspec(ch) == 0)
		return (CYWFM_WL_BAD_CHAN);
	if (ch->band == CYWFM_WL_BAND_2G) {
		if (ch->ctl > 14)
			return (CYWFM_WL_BAD_CHAN);
		return (ch->width == 20 ? CYWFM_WL_OK : CYWFM_WL_UNSUPPORTED);
	}
	if (!ch->dualband)
		return (CYWFM_WL_BAD_CHAN);
	if (ch->width != 20 && (ch->wide == NULL ||
	    !cywfmWlWideHas(ch->wide, ch->ctl, ch->centre, ch->width)))
		return (CYWFM_WL_UNSUPPORTED);
	return (cywfmWlApChanSubs(ch));
}

bool
cywfmWlApRxPass(bool authorised, bool eapol)
{

	return (authorised || eapol);
}

bool
cywfmWlApTxPass(bool group, bool authorised, bool eapol)
{

	return (group || authorised || eapol);
}

bool
cywfmWlApAuthAtJoin(bool wpa, bool dot1x)
{

	return (!wpa && !dot1x);
}

/* An (RE)ASSOC_IND counts when the fields the check names are 0. */
static bool
cywfmWlApEvOk(uint32_t status, uint32_t reason, unsigned check)
{

	if ((check & CYWFM_WL_AP_EVCHK_STATUS) != 0 &&
	    status != CYWFM_E_STATUS_SUCCESS)
		return (false);
	if ((check & CYWFM_WL_AP_EVCHK_REASON) != 0 && reason != 0)
		return (false);
	return (true);
}

enum cywfmWlApEv
cywfmWlApEventKind(uint32_t code, uint32_t status, uint32_t reason,
    uint16_t flags, unsigned check)
{
	bool ok;

	ok = cywfmWlApEvOk(status, reason, check);
	switch (code) {
	case CYWFM_E_ASSOC_IND:
		return (ok ? CYWFM_WL_AP_EV_JOIN : CYWFM_WL_AP_EV_IGNORE);
	case CYWFM_E_REASSOC_IND:
		return (ok ? CYWFM_WL_AP_EV_REJOIN : CYWFM_WL_AP_EV_IGNORE);
	case CYWFM_E_DEAUTH:
	case CYWFM_E_DEAUTH_IND:
	case CYWFM_E_DISASSOC:
	case CYWFM_E_DISASSOC_IND:
		return (CYWFM_WL_AP_EV_LEAVE);
	case CYWFM_E_AUTH_IND:
		return (CYWFM_WL_AP_EV_AUTH);
	case CYWFM_E_AP_STARTED:
		return (CYWFM_WL_AP_EV_BSS_UP);
	case CYWFM_E_SET_SSID:
		return (status == CYWFM_E_STATUS_SUCCESS ?
		    CYWFM_WL_AP_EV_BSS_UP : CYWFM_WL_AP_EV_BSS_DOWN);
	case CYWFM_E_LINK:
		return ((flags & CYWFM_EVENT_FLAG_LINK) != 0 ?
		    CYWFM_WL_AP_EV_BSS_UP : CYWFM_WL_AP_EV_BSS_DOWN);
	case CYWFM_E_DFS_AP_STOP:
	case CYWFM_E_CSA_COMPLETE_IND:	/* the firmware moved the BSS */
		return (CYWFM_WL_AP_EV_BSS_DOWN);
	case CYWFM_E_DFS_AP_RESUME:
		return (CYWFM_WL_AP_EV_LOG);
	default:
		return (CYWFM_WL_AP_EV_IGNORE);
	}
}
