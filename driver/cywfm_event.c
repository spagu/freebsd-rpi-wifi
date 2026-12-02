/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Firmware event and scan codec; see cywfm_event.h for the layout.
 * Fields are read and written byte by byte, so the code does not depend
 * on the host's byte order or on the alignment of the buffer.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_event.h"

static const uint8_t brcmOui[3] = { 0x00, 0x10, 0x18 };

/* Names of the event types the log shows; others print as "unknown". */
static const struct {
	uint32_t	type;
	const char	*name;
} eventNames[] = {
	{ CYWFM_E_SET_SSID, "join result" },
	{ 1, "join" },
	{ 2, "start" },
	{ CYWFM_E_AUTH, "authentication" },
	{ CYWFM_E_AUTH_IND, "authentication indication" },
	{ CYWFM_E_DEAUTH, "deauthentication" },
	{ CYWFM_E_DEAUTH_IND, "deauthentication indication" },
	{ CYWFM_E_ASSOC, "association" },
	{ CYWFM_E_ASSOC_IND, "association indication" },
	{ CYWFM_E_REASSOC, "reassociation" },
	{ CYWFM_E_REASSOC_IND, "reassociation indication" },
	{ CYWFM_E_DISASSOC, "disassociation" },
	{ CYWFM_E_DISASSOC_IND, "disassociation indication" },
	{ CYWFM_E_LINK, "link" },
	{ CYWFM_E_MIC_ERROR, "MIC error" },
	{ CYWFM_E_ROAM, "roam" },
	{ CYWFM_E_PRUNE, "prune" },
	{ 25, "EAPOL message" },
	{ CYWFM_E_SCAN_COMPLETE, "scan complete" },
	{ 40, "radio" },
	{ 46, "PSK supplicant" },
	{ 47, "country code changed" },
	{ 54, "interface" },
	{ CYWFM_E_AP_STARTED, "access point started" },
	{ CYWFM_E_DFS_AP_STOP, "DFS access point stop" },
	{ CYWFM_E_DFS_AP_RESUME, "DFS access point resume" },
	{ CYWFM_E_ESCAN_RESULT, "scan result" },
	{ CYWFM_E_CSA_COMPLETE_IND, "channel switch complete" },
};

/*
 * Events access point mode adds to the mask: the station indications, and for
 * diagnosis prune and the BSS start and DFS events (docs/hostap-firmware.md,
 * section 4).  The other events it uses (0, 5, 6, 11, 12, 16, and MIC error 17
 * since the Michael failure handling) are in the station mode mask already.
 */
static const uint8_t apEvents[] = {
	CYWFM_E_AUTH_IND, CYWFM_E_ASSOC_IND, CYWFM_E_REASSOC_IND,
	CYWFM_E_PRUNE, CYWFM_E_AP_STARTED,
	CYWFM_E_DFS_AP_STOP, CYWFM_E_DFS_AP_RESUME, CYWFM_E_CSA_COMPLETE_IND,
};

static const char *const statusNames[] = {
	"success", "fail", "timeout", "no networks", "abort", "no ack",
	"unsolicited", "attempt", "partial", "new scan", "new association"
};

#define	NITEMS(a)	(sizeof(a) / sizeof((a)[0]))
/* Broadcom header after its length field, plus the event message. */
#define	BRCM_AFTER_LEN	(CYWFM_EVENT_BRCM_LEN - 4 + CYWFM_EVENT_MSG_LEN)

static uint16_t
getBe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] << 8 | p[1]));
}

static uint32_t
getBe32(const uint8_t *p)
{

	return ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	    (uint32_t)p[2] << 8 | (uint32_t)p[3]);
}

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
 * Decode the event in an event channel payload of len bytes.  The
 * event data are at ev->dataOff, ev->dataLen bytes, inside the payload.
 */
enum cywfmEventResult
cywfmEventParse(const uint8_t *buf, size_t len, struct cywfmEvent *ev)
{
	const uint8_t *pkt, *brcm, *msg;
	struct cywfmBdcHdr bdc;
	size_t off, brcmLen;

	switch (cywfmBdcParse(buf, len, &bdc)) {
	case CYWFM_DATA_OK:
		break;
	case CYWFM_DATA_BAD_OFFSET:
		return (CYWFM_EVENT_BAD_OFFSET);
	default:
		return (CYWFM_EVENT_SHORT);
	}
	if (bdc.version != CYWFM_BDC_VER)
		return (CYWFM_EVENT_BAD_VERSION);
	off = bdc.pktOff;
	if (len - off < CYWFM_EVENT_PKT_LEN)
		return (CYWFM_EVENT_SHORT);
	pkt = buf + off;
	brcm = pkt + CYWFM_EVENT_ETHER_LEN;
	msg = brcm + CYWFM_EVENT_BRCM_LEN;
	if (getBe16(pkt + 12) != CYWFM_EVENT_ETHERTYPE ||
	    getBe16(brcm) != CYWFM_EVENT_SUBTYPE ||
	    memcmp(brcm + 5, brcmOui, sizeof(brcmOui)) != 0 ||
	    getBe16(brcm + 8) != CYWFM_EVENT_USR_SUBTYPE)
		return (CYWFM_EVENT_NOT_EVENT);

	ev->bcdcIf = bdc.ifIdx;
	ev->version = getBe16(msg);
	ev->flags = getBe16(msg + 2);
	ev->type = getBe32(msg + 4);
	ev->status = getBe32(msg + 8);
	ev->reason = getBe32(msg + 12);
	ev->authType = getBe32(msg + 16);
	ev->dataLen = getBe32(msg + 20);
	memcpy(ev->addr, msg + 24, CYWFM_EVENT_ADDR_LEN);
	ev->ifIdx = msg[46];
	ev->bssIdx = msg[47];
	ev->dataOff = off + CYWFM_EVENT_PKT_LEN;
	/*
	 * The Broadcom length covers the rest of the frame (the firmware
	 * pads it, seen: 2 bytes) and holds the event message and its
	 * data; with that, the data also lie inside the frame.
	 */
	brcmLen = getBe16(brcm + 2);
	if (brcmLen > len - off - (CYWFM_EVENT_ETHER_LEN + 4) ||
	    brcmLen < BRCM_AFTER_LEN ||
	    ev->dataLen > brcmLen - BRCM_AFTER_LEN)
		return (CYWFM_EVENT_BAD_LEN);
	return (CYWFM_EVENT_OK);
}

/*
 * Scan parameters (64 bytes) at buf for req: its SSID (length and 32
 * bytes, zero for any network), broadcast BSSID, any BSS type, active
 * or passive, its probe count and active time or the firmware's
 * default, default passive and home time, no channel list.
 */
static void
cywfmEventScanBody(uint8_t *buf, const struct cywfmEventScanReq *req)
{
	size_t i;

	putLe32(buf, (uint32_t)req->ssidLen);
	if (req->ssidLen > 0)
		memcpy(buf + 4, req->ssid, req->ssidLen);
	memset(buf + 36, 0xff, CYWFM_EVENT_ADDR_LEN);	/* BSSID */
	buf[42] = 2;					/* any BSS type */
	buf[43] = req->passive ? 1 : 0;
	for (i = 44; i < 60; i += 4)	/* probes and dwell times: default */
		putLe32(buf + i, 0xffffffff);
	if (req->nprobes != 0)
		putLe32(buf + 44, req->nprobes);
	if (req->activeMs != 0)
		putLe32(buf + 48, req->activeMs);
	/* 60-63: channel and SSID count 0, every channel. */
}

/*
 * Write the parameters of a scan: escan version, action start, sync
 * ID, then the scan parameters of req, and the chanspec of its one
 * channel when it names one.
 */
enum cywfmEventResult
cywfmEventEscanParams(uint8_t *buf, size_t bufSize, uint16_t syncId,
    const struct cywfmEventScanReq *req, size_t *outLen)
{
	size_t len;

	if (req->ssidLen > CYWFM_SSID_MAX)
		return (CYWFM_EVENT_BAD_LEN);
	len = req->chanspec != 0 ? CYWFM_ESCAN_PARAMS_MAX :
	    CYWFM_ESCAN_PARAMS_LEN;
	if (bufSize < len)
		return (CYWFM_EVENT_NO_ROOM);
	memset(buf, 0, len);
	putLe32(buf, CYWFM_ESCAN_VERSION);
	putLe16(buf + 4, CYWFM_ESCAN_START);
	putLe16(buf + 6, syncId);
	cywfmEventScanBody(buf + 8, req);
	if (req->chanspec != 0) {
		putLe32(buf + 8 + 60, 1);	/* one channel, no SSID list */
		putLe16(buf + CYWFM_ESCAN_PARAMS_LEN, req->chanspec);
	}
	*outLen = len;
	return (CYWFM_EVENT_OK);
}

/*
 * Write the parameter of the command SCAN that stops a scan in
 * progress: scan parameters with a channel count of 1 and the channel
 * 0xffff.
 */
enum cywfmEventResult
cywfmEventScanAbortParams(uint8_t *buf, size_t bufSize, size_t *outLen)
{
	static const struct cywfmEventScanReq any;

	if (bufSize < CYWFM_SCAN_ABORT_LEN)
		return (CYWFM_EVENT_NO_ROOM);
	memset(buf, 0, CYWFM_SCAN_ABORT_LEN);
	cywfmEventScanBody(buf, &any);
	putLe32(buf + 60, 1);
	putLe16(buf + 64, 0xffff);
	*outLen = CYWFM_SCAN_ABORT_LEN;
	return (CYWFM_EVENT_OK);
}

/* Set the bit of type in an event mask of len bytes. */
bool
cywfmEventMaskSet(uint8_t *mask, size_t len, uint32_t type)
{

	if (type / 8 >= len)
		return (false);
	mask[type / 8] |= (uint8_t)(1u << (type % 8));
	return (true);
}

/*
 * Add the events of access point mode (apEvents) to an event mask of
 * len bytes; the bits already set stay.  False, with the mask
 * unchanged, when the mask is too short for all of them.
 */
bool
cywfmEventMaskAp(uint8_t *mask, size_t len)
{
	size_t i;

	if (len < CYWFM_E_CSA_COMPLETE_IND / 8 + 1)	/* highest of apEvents */
		return (false);
	for (i = 0; i < NITEMS(apEvents); i++)
		(void)cywfmEventMaskSet(mask, len, apEvents[i]);
	return (true);
}

/*
 * The association request elements a station sent, for an ASSOC_IND
 * or REASSOC_IND event: the whole event data, from its first byte, of
 * which kept bytes were kept (the event queue cuts at its entry size).
 * False for another event or for data that were cut; the elements
 * themselves are bytes from the air and still to be walked with checks.
 */
bool
cywfmEventStaIes(const struct cywfmEvent *ev, size_t kept, size_t *iesLen)
{

	if (ev->type != CYWFM_E_ASSOC_IND && ev->type != CYWFM_E_REASSOC_IND)
		return (false);
	if (kept != ev->dataLen)
		return (false);
	*iesLen = ev->dataLen;
	return (true);
}

/*
 * The frame addresses of a Michael failure (cywfm_event.h): own is the
 * address of the interface the event belongs to.  False, mic untouched,
 * for another event.  Whether a TKIP key is in use is the caller's
 * check (cywfm_mic.c).
 */
bool
cywfmEventMic(const struct cywfmEvent *ev,
    const uint8_t own[CYWFM_EVENT_ADDR_LEN], struct cywfmEventMic *mic)
{

	if (ev->type != CYWFM_E_MIC_ERROR)
		return (false);
	mic->group = (ev->flags & CYWFM_EVENT_FLAG_GROUP) != 0;
	memcpy(mic->src, ev->addr, CYWFM_EVENT_ADDR_LEN);
	if (mic->group)
		memset(mic->dst, 0xff, CYWFM_EVENT_ADDR_LEN);
	else
		memcpy(mic->dst, own, CYWFM_EVENT_ADDR_LEN);
	return (true);
}

/*
 * The meaning of an event of type and status for a station join in
 * progress (rule in cywfm_event.h, enum cywfmEventJoin).
 */
enum cywfmEventJoin
cywfmEventJoinVerdict(uint32_t type, uint32_t status)
{
	bool ok = status == CYWFM_E_STATUS_SUCCESS;

	switch (type) {
	case CYWFM_E_AUTH:
	case CYWFM_E_ASSOC:
	case CYWFM_E_REASSOC:
		if (status == CYWFM_E_STATUS_UNSOLICITED)
			return (CYWFM_EVENT_JOIN_UNSOLICITED);
		if (!ok)
			return (CYWFM_EVENT_JOIN_FAILED);
		return (type == CYWFM_E_AUTH ? CYWFM_EVENT_JOIN_NONE :
		    CYWFM_EVENT_JOIN_ASSOCIATED);
	case CYWFM_E_SET_SSID:
		return (ok ? CYWFM_EVENT_JOIN_NONE : CYWFM_EVENT_JOIN_FAILED);
	default:
		return (CYWFM_EVENT_JOIN_NONE);
	}
}

const char *
cywfmEventName(uint32_t type)
{
	size_t i;

	for (i = 0; i < NITEMS(eventNames); i++) {
		if (eventNames[i].type == type)
			return (eventNames[i].name);
	}
	return ("unknown");
}

const char *
cywfmEventStatusName(uint32_t status)
{

	return (status < NITEMS(statusNames) ? statusNames[status] :
	    "unknown");
}

const char *
cywfmEventResultName(enum cywfmEventResult result)
{

	switch (result) {
	case CYWFM_EVENT_OK:
		return ("ok");
	case CYWFM_EVENT_SHORT:
		return ("shorter than the headers");
	case CYWFM_EVENT_BAD_VERSION:
		return ("BCDC version not 2");
	case CYWFM_EVENT_BAD_OFFSET:
		return ("data offset past the frame");
	case CYWFM_EVENT_NOT_EVENT:
		return ("not an event");
	case CYWFM_EVENT_BAD_LEN:
		return ("lengths do not add up");
	case CYWFM_EVENT_NO_ROOM:
		return ("no room");
	default:
		return ("unknown result");
	}
}
