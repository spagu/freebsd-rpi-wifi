/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Firmware events and the scan request, with no kernel dependencies,
 * compiled into the kernel module and into the host tests
 * (tests/test_event.c).
 *
 * An event arrives as the payload of an SDPCM frame on the event
 * channel (cywfm_sdpcm.h):
 *
 *   BCDC data header, 4 bytes
 *     0    flags: protocol version in bits 4-7 (2)
 *     1    priority
 *     2    interface index in bits 0-3
 *     3    data offset: 4-byte words between this header and the packet
 *   Ethernet header, 14 bytes: destination, source, type 0x886c
 *   Broadcom header, 10 bytes, big endian:
 *     0-1  subtype 0x8001       2-3  length: bytes after this field to
 *                                    the end of the frame
 *     4    version              5-7  OUI 00:10:18
 *     8-9  user subtype 1 (event)
 *   event message, 48 bytes, big endian:
 *     0-1 version, 2-3 flags, 4-7 event type, 8-11 status, 12-15 reason,
 *     16-19 authentication type, 20-23 data length, 24-29 address,
 *     30-45 interface name, 46 interface index, 47 BSS configuration index
 *   then the event data (data length bytes; little endian structures).
 *
 * Join: parameters in cywfm_wlkey.h; the result comes as AUTH, ASSOC
 * and SET_SSID events.  The firmware of the Pi has no supplicant of its
 * own (variable sup_wpa unsupported): the WPA2 4-way handshake runs in
 * wpa_supplicant on the host.
 *
 * Scan ("escan"): the request is a set of the variable "escan" with
 * the parameters below; every network found comes back as an
 * ESCAN_RESULT event with status PARTIAL carrying one BSS description
 * (decoded by cywfm_wlscan.c), and the end of the scan as one more
 * ESCAN_RESULT with another status (SUCCESS, or the reason it stopped).
 * A scan in progress stops on the command SCAN with a channel list of
 * the one channel 0xffff, as brcmfmac does; it ends with status ABORT.
 *
 * The layout is the one OpenBSD bwfm(4) and Linux brcmfmac use; this
 * code is written from that description.  Events come from a device:
 * every length is checked before use.
 */

#ifndef _CYWFM_EVENT_H_
#define	_CYWFM_EVENT_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#include "cywfm_data.h"

#define	CYWFM_EVENT_BCDC_LEN	CYWFM_BDC_LEN	/* cywfm_data.h */
#define	CYWFM_EVENT_ETHER_LEN	14
#define	CYWFM_EVENT_ETHERTYPE	0x886c
#define	CYWFM_EVENT_BRCM_LEN	10
#define	CYWFM_EVENT_SUBTYPE	0x8001
#define	CYWFM_EVENT_USR_SUBTYPE	1
#define	CYWFM_EVENT_MSG_LEN	48
#define	CYWFM_EVENT_ADDR_LEN	6
/* Event message start, counted from the Ethernet header. */
#define	CYWFM_EVENT_PKT_LEN	(CYWFM_EVENT_ETHER_LEN +		\
				    CYWFM_EVENT_BRCM_LEN + CYWFM_EVENT_MSG_LEN)

/* Event mask ("event_msgs"): one bit per event type. */
#define	CYWFM_EVENT_MASK_LEN	18

/*
 * Event types (the firmware's numbers).  In access point mode the
 * station is the event's address; the event data of ASSOC_IND and
 * REASSOC_IND are the information elements of its (re)association
 * request, after the fixed fields (docs/hostap-firmware.md, section 4;
 * cywfmEventStaIes()).  Unverified on a chip: what status, reason and
 * authentication type hold in these events.
 */
#define	CYWFM_E_SET_SSID	0	/* join result */
#define	CYWFM_E_AUTH		3
#define	CYWFM_E_AUTH_IND	4	/* AP: a station authenticated */
#define	CYWFM_E_DEAUTH		5
#define	CYWFM_E_DEAUTH_IND	6
#define	CYWFM_E_ASSOC		7	/* association result */
#define	CYWFM_E_ASSOC_IND	8	/* AP: a station associated */
#define	CYWFM_E_REASSOC		9
#define	CYWFM_E_REASSOC_IND	10	/* AP: a station reassociated */
#define	CYWFM_E_DISASSOC	11
#define	CYWFM_E_DISASSOC_IND	12
#define	CYWFM_E_LINK		16
#define	CYWFM_E_MIC_ERROR	17	/* TKIP Michael failure */
#define	CYWFM_E_ROAM		19	/* firmware moved to another AP */
#define	CYWFM_E_PRUNE		23	/* AP: a station refused (limit?) */
#define	CYWFM_E_SCAN_COMPLETE	26
#define	CYWFM_E_IF		54	/* a firmware interface added or removed
					   (cywfm_wlif.h) */
#define	CYWFM_E_AP_STARTED	64	/* AP: the BSS is up (unverified) */
#define	CYWFM_E_DFS_AP_STOP	65
#define	CYWFM_E_DFS_AP_RESUME	66
#define	CYWFM_E_ESCAN_RESULT	69
#define	CYWFM_E_CSA_COMPLETE_IND 80	/* AP: the firmware switched channel */

/*
 * External SAE (docs/wpa3-sae.md, cywfm_wlsae.h): beyond the 144 bits of
 * "event_msgs", enabled through "event_msgs_ext".  The numbers are the
 * Infineon Wi-Fi Host Driver's [U]: the chip decides.
 */
#define	CYWFM_E_EXT_AUTH_REQ	187	/* start or abort of an authentication */
#define	CYWFM_E_EXT_AUTH_FRAME	188	/* an Authentication frame received */
#define	CYWFM_E_EXT_AUTH_TXSTAT	189	/* status of a "mgmt_frame" transmit */

/* Event status values. */
#define	CYWFM_E_STATUS_SUCCESS	0
#define	CYWFM_E_STATUS_ABORT	4
#define	CYWFM_E_STATUS_UNSOLICITED 6
#define	CYWFM_E_STATUS_PARTIAL	8

/*
 * What an event means for a station join in progress
 * (cywfmEventJoinVerdict()).  A failed SET_SSID, AUTH, ASSOC or
 * REASSOC ends the join (timeout, no ack, fail, abort, ...), a
 * successful ASSOC or REASSOC completes it.  AUTH, ASSOC and REASSOC
 * with status UNSOLICITED are no answer to the join: the Pi 4 reported
 * one 11 to 12 ms after a successful authentication, and the
 * association succeeded 19 to 20 ms later (docs/net80211-design.md,
 * "Join events").  OpenBSD bwfm(4) drops an unsolicited ASSOC and acts
 * on a failed AUTH only before the authentication succeeded.
 */
enum cywfmEventJoin {
	CYWFM_EVENT_JOIN_NONE = 0,	/* nothing to do for the join */
	CYWFM_EVENT_JOIN_ASSOCIATED,	/* association succeeded */
	CYWFM_EVENT_JOIN_FAILED,	/* the join is over, it failed */
	CYWFM_EVENT_JOIN_UNSOLICITED	/* no answer to the join: ignored */
};

#define	CYWFM_EVENT_FLAG_LINK	0x0001	/* LINK event: link is up */
#define	CYWFM_EVENT_FLAG_GROUP	0x0004	/* MIC_ERROR: the group key failed */

/*
 * A TKIP Michael failure (event MIC_ERROR), as Linux brcmfmac
 * reads it (cfg80211.c brcmf_notify_mic_status(), fweh.h): no event
 * data; flag GROUP set for a failure under the group key, clear for the
 * pairwise key; the address is the transmitter of the frame.  For
 * net80211 (ieee80211_notify_michael_failure()) it becomes the source
 * and destination of a frame header: the source the event's address,
 * the destination the broadcast address for the group key, the
 * interface's own address for the pairwise key.  wpa_supplicant and
 * hostapd (driver_bsd.c) take a multicast destination as a group key
 * failure.
 */
struct cywfmEventMic {
	bool		group;
	uint8_t		src[CYWFM_EVENT_ADDR_LEN];
	uint8_t		dst[CYWFM_EVENT_ADDR_LEN];
};

/*
 * Scan request: escan version 1, action start, sync ID, then the 64
 * bytes of scan parameters; every channel in 72 bytes, one channel
 * (its chanspec after the 64 bytes) in CYWFM_ESCAN_PARAMS_MAX.  The
 * scan parameters: SSID length and 32 bytes, BSSID, BSS type, scan
 * type, probes, active, passive and home time (ms, -1: firmware
 * default), channel count (low 16 bits) and SSID count (high 16 bits),
 * channel list; Linux brcmfmac, struct brcmf_scan_params_le in
 * fwil_types.h.
 */
#define	CYWFM_ESCAN_PARAMS_LEN	72
#define	CYWFM_ESCAN_CHAN_LEN	2	/* one chanspec in the list */
#define	CYWFM_ESCAN_PARAMS_MAX						\
	(CYWFM_ESCAN_PARAMS_LEN + CYWFM_ESCAN_CHAN_LEN)
#define	CYWFM_ESCAN_VERSION	1
#define	CYWFM_ESCAN_START	1
#define	CYWFM_SSID_MAX		32
/* Scan abort (command SCAN): scan parameters with the one channel -1. */
#define	CYWFM_SCAN_ABORT_LEN	66



/* What a scan asks for; 0 in a field: every channel, firmware default. */
struct cywfmEventScanReq {
	const uint8_t	*ssid;		/* NULL with ssidLen 0: any network */
	size_t		ssidLen;
	bool		passive;
	uint16_t	chanspec;	/* the one channel, 0: every channel */
	uint32_t	nprobes;	/* probe requests per channel */
	uint32_t	activeMs;	/* active time per channel */
};

enum cywfmEventResult {
	CYWFM_EVENT_OK = 0,
	CYWFM_EVENT_SHORT,	/* shorter than the headers */
	CYWFM_EVENT_BAD_VERSION,	/* BCDC version not 2 */
	CYWFM_EVENT_BAD_OFFSET,	/* data offset past the frame */
	CYWFM_EVENT_NOT_EVENT,	/* other Ethernet type, subtype or OUI */
	CYWFM_EVENT_BAD_LEN,	/* lengths inside do not add up */
	CYWFM_EVENT_NO_ROOM	/* does not fit the output buffer */
};

/* Decoded event message. */
struct cywfmEvent {
	uint8_t		bcdcIf;		/* interface index of the BCDC header */
	uint16_t	version;
	uint16_t	flags;
	uint32_t	type;
	uint32_t	status;
	uint32_t	reason;
	uint32_t	authType;
	uint32_t	dataLen;
	uint8_t		addr[CYWFM_EVENT_ADDR_LEN];
	uint8_t		ifIdx;
	uint8_t		bssIdx;
	size_t		dataOff;	/* event data, from the payload start */
};

enum cywfmEventResult cywfmEventParse(const uint8_t *buf, size_t len,
	    struct cywfmEvent *ev);
enum cywfmEventResult cywfmEventEscanParams(uint8_t *buf, size_t bufSize,
	    uint16_t syncId, const struct cywfmEventScanReq *req,
	    size_t *outLen);
enum cywfmEventResult cywfmEventScanAbortParams(uint8_t *buf,
	    size_t bufSize, size_t *outLen);
bool	cywfmEventMaskSet(uint8_t *mask, size_t len, uint32_t type);
bool	cywfmEventMaskAp(uint8_t *mask, size_t len);
bool	cywfmEventStaIes(const struct cywfmEvent *ev, size_t kept,
	    size_t *iesLen);
bool	cywfmEventMic(const struct cywfmEvent *ev,
	    const uint8_t own[CYWFM_EVENT_ADDR_LEN], struct cywfmEventMic *mic);
enum cywfmEventJoin cywfmEventJoinVerdict(uint32_t type, uint32_t status);
const char *cywfmEventName(uint32_t type);
const char *cywfmEventStatusName(uint32_t status);
const char *cywfmEventResultName(enum cywfmEventResult result);

#endif /* _CYWFM_EVENT_H_ */
