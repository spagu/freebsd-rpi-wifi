/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode (T46 open, T47 WPA2-PSK with CCMP, T48 static WEP)
 * with no kernel dependencies, compiled into the kernel module and into
 * the host tests (tests/test_wlap.c).  Two headers, four sources:
 *
 *   cywfm_wlap.h     this file: commands, elements, events, stations
 *   cywfm_wlap.c     elements of an association request, channel rule,
 *                    per-station port rules, event classification
 *   cywfm_wlapsta.c  station commands: authorise, association list,
 *                    sta_info
 *   cywfm_wlapcfg.h  security and the firmware settings of a BSS start
 *                    and stop: cywfm_wlapsec.c, cywfm_wlapcfg.c
 *
 * Specifications: docs/hostap-net80211.md (design; "net80211 x.y" below),
 * docs/hostap-firmware.md ("firmware x"), docs/hostap-firmware-security.md
 * ("security x").  All payloads little endian, 32-bit integers.  Bytes
 * from the air or from the firmware are checked before every use.
 *
 * Removing a station (net80211 2.3) needs no builder of its own: the
 * payload of SCB_DEAUTHENTICATE_FOR_REASON (201) is the 12-byte
 * reason-and-address layout of cywfmWlScbVal() (cywfm_wlkey.h).
 * Keys are cywfmWlKey() entries (security 3).
 */

#ifndef _CYWFM_WLAP_H_
#define	_CYWFM_WLAP_H_

#include "cywfm_bcdc.h"
#include "cywfm_wlkey.h"

/* The BCDC commands of access point mode (firmware 2, 3, 5; security 3)
 * are in cywfm_bcdc.h. */

#define	CYWFM_WL_AP_ASSOC_MAX	80	/* addresses in one control frame */
#define	CYWFM_WL_AP_ASSOC_LEN(n) (4 + (n) * CYWFM_WL_ADDR_LEN)
#define	CYWFM_WL_AP_STAINFO_REQ	(sizeof("sta_info") + CYWFM_WL_ADDR_LEN)
#define	CYWFM_WL_AP_STAINFO_ROOM 256	/* answer room asked for */
#define	CYWFM_WL_AP_STAINFO_MIN	52	/* through the listen interval */
#define	CYWFM_WL_AP_STAINFO_STATS 76	/* through rx_rate, version 3+ */

/* sta_info flags (firmware 5). */
#define	CYWFM_WL_STA_WME	0x00000002
#define	CYWFM_WL_STA_AUTHE	0x00000008	/* authenticated */
#define	CYWFM_WL_STA_ASSOC	0x00000010
#define	CYWFM_WL_STA_AUTHO	0x00000020	/* authorised */
#define	CYWFM_WL_STA_PS		0x00000100	/* in power save */
#define	CYWFM_WL_STA_HT		0x00002000
#define	CYWFM_WL_STA_STATS	0x00004000	/* statistics valid */
#define	CYWFM_WL_STA_VHT	0x00100000

/* A little-endian 16-bit field (RSN element, sta_info answer). */
static inline uint16_t
cywfmWlApGetLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

/* One element of an association request: offset of its ID byte and its
 * whole length (header included); len 0 when absent. */
struct cywfmWlApIe {
	size_t	off;
	size_t	len;
};

/* The elements net80211 needs from an association request. */
struct cywfmWlApIes {
	struct cywfmWlApIe rates;	/* supported rates (1) */
	struct cywfmWlApIe xrates;	/* extended supported rates (50) */
	struct cywfmWlApIe rsn;		/* RSN (48) */
	struct cywfmWlApIe wpa;		/* vendor 00:50:f2 type 1 */
	struct cywfmWlApIe wme;		/* vendor 00:50:f2 type 2 */
	struct cywfmWlApIe htcap;	/* HT capabilities (45) */
};

/* The security a joined station has in this BSS (cywfmWlApJoinKindOf()). */
enum cywfmWlApJoinKind {
	CYWFM_WL_AP_JK_OPEN = 0,	/* no privacy */
	CYWFM_WL_AP_JK_WEP,		/* privacy, no WPA: static WEP */
	CYWFM_WL_AP_JK_WPA,		/* WPA (type 1) element only */
	CYWFM_WL_AP_JK_WPA2,		/* RSN element only */
	CYWFM_WL_AP_JK_WPA_WPA2,	/* both elements */
	CYWFM_WL_AP_JK_WPA_NOIE	/* WPA BSS, request names neither */
};

/* What an event means for the access point (cywfmWlApEventKind()). */
enum cywfmWlApEv {
	CYWFM_WL_AP_EV_IGNORE = 0,	/* not for the access point */
	CYWFM_WL_AP_EV_JOIN,		/* ASSOC_IND accepted: add the node */
	CYWFM_WL_AP_EV_REJOIN,		/* REASSOC_IND accepted */
	CYWFM_WL_AP_EV_LEAVE,		/* station gone: remove the node */
	CYWFM_WL_AP_EV_AUTH,		/* AUTH_IND: log only */
	CYWFM_WL_AP_EV_BSS_UP,		/* candidate BSS confirmation: log */
	CYWFM_WL_AP_EV_BSS_DOWN,	/* start refused, link or radar down */
	CYWFM_WL_AP_EV_LOG		/* DFS resume: log only (MIC failure:
					   cywfm_mic.c since T62b) */
};

/* Which event fields mean success for ASSOC_IND and REASSOC_IND. */
#define	CYWFM_WL_AP_EVCHK_STATUS 0x1	/* status 0 (net80211 2.1, default) */
#define	CYWFM_WL_AP_EVCHK_REASON 0x2	/* reason 0 (Linux, firmware 4) */

/* Fields of a sta_info answer (firmware 5). */
struct cywfmWlApStaInfo {
	uint16_t	ver, len, cap;
	uint32_t	flags;		/* CYWFM_WL_STA_* */
	uint32_t	idle;		/* s since the last packet */
	uint8_t		addr[CYWFM_WL_ADDR_LEN];
	uint8_t		nRates;		/* at most CYWFM_WL_RATES_FW */
	uint8_t		rates[CYWFM_WL_RATES_FW];	/* 500 kbit/s, 0x80 basic */
	uint32_t	in;		/* s associated */
	uint32_t	listen;		/* listen interval, ms */
	bool		haveStats;	/* version 3+, fields below valid */
	uint32_t	txPkts, txFailures, rxUcast, rxMcast;
	uint32_t	txRate, rxRate;	/* kbit/s; 0xffffffff: none yet */
};

/* --- cywfm_wlap.c ------------------------------------------------- */

/* Walk the len bytes of elements of an association request (data of
 * ASSOC_IND/REASSOC_IND) and fill *ies (net80211 2.1 step 2).  Every
 * element must fit; minimum lengths: rates and extended rates 1-15,
 * RSN 2, vendor 4, HT capabilities 26; a tracked element seen twice is
 * malformed.  CYWFM_WL_OK, or CYWFM_WL_BAD_IE: kick the station. */
enum cywfmWlResult cywfmWlApIes(const uint8_t *ie, size_t len,
	    struct cywfmWlApIes *ies);

/* The security of a joined station, for the join line only (nothing
 * decides on it: the port follows cywfmWlApAuthAtJoin()).  privacy and
 * wpa are the BSS's own flags (IEEE80211_F_PRIVACY, IEEE80211_F_WPA);
 * the elements of the request count only in a WPA BSS, so a request
 * with a WPA element to a WEP BSS is WEP.  Both elements: JK_WPA_WPA2; a
 * WPA BSS whose request has neither: JK_WPA_NOIE. */
enum cywfmWlApJoinKind cywfmWlApJoinKindOf(const struct cywfmWlApIes *ies,
	    bool privacy, bool wpa);

/* Words for the join line: "open", "WEP", "WPA", "WPA2", "WPA+WPA2",
 * "WPA (no WPA or RSN element in the request)". */
const char *cywfmWlApJoinKindName(enum cywfmWlApJoinKind sec);

/* The channel of a BSS start (net80211 1.4, firmware 7; wide 3, 5). */
struct cywfmWlApChan {
	unsigned	ctl;		/* control channel, never 0 */
	unsigned	centre;		/* centre channel; ctl at 20 MHz */
	unsigned	width;		/* 20, 40 or 80 MHz */
	enum cywfmWlBand band;
	bool		dualband;	/* the chip has 5 GHz ("cap") */
	const struct cywfmWlWide *wide;	/* firmware's list; NULL: none */
};

/* Channel *ch admissible for an access point: 2.4 GHz 1-14 at 20 MHz
 * only; 5 GHz only with dualband, at 20 MHz, or at 40 and 80 MHz when
 * wide lists the chanspec; every 20 MHz channel of it below 256 and not
 * marked CYWFM_WL_WIDE_NOAP in wide.  The firmware's list decides, the
 * driver has no range rule of its own: radar (DFS) channels are
 * admitted, the firmware runs their availability check (T53,
 * docs/hostap-dfs.md).
 * CYWFM_WL_OK; CYWFM_WL_BAD_CHAN (0, unknown, other band, no 5 GHz,
 * ctl not inside the width, a sub-channel over 255);
 * CYWFM_WL_UNSUPPORTED for 2.4 GHz wider than 20 MHz, a width the
 * firmware did not list, or a channel the firmware does not permit for
 * an access point (NOAP). */
enum cywfmWlResult cywfmWlApChanOk(const struct cywfmWlApChan *ch);

/* True when a 20 MHz channel of a 5 GHz start is marked
 * CYWFM_WL_WIDE_RADAR: the firmware runs DFS, the host waits for it. */
bool	cywfmWlApChanRadar(const struct cywfmWlApChan *ch);

/* The chanspec of *ch (cywfmWlChanspecBw()); 0 when it has none. */
uint16_t cywfmWlApChanspec(const struct cywfmWlApChan *ch);

/* Receive port rule (net80211 4.1 step 3): true when a frame from a
 * station passes: authorised, or an EAPOL frame. */
bool	cywfmWlApRxPass(bool authorised, bool eapol);

/* Transmit port rule (net80211 4.2): true when a frame passes: group
 * addressed (node iv_bss), to an authorised station, or EAPOL. */
bool	cywfmWlApTxPass(bool group, bool authorised, bool eapol);

/* Whether a station is authorised at its join (net80211 2.1 step 9):
 * open and static WEP (no WPA, authmode not 802.1X); WPA waits for
 * hostapd's MLME_AUTHORIZE. */
bool	cywfmWlApAuthAtJoin(bool wpa, bool dot1x);

/* Classify a firmware event for the access point (firmware 4).  code
 * is the event number, status, reason and flags the fields of the event
 * message; check a mask of CYWFM_WL_AP_EVCHK_* for (RE)ASSOC_IND (0:
 * accept either way).  LINK is BSS_UP with the link flag (0x0001), else
 * BSS_DOWN; SET_SSID BSS_UP on status 0, else BSS_DOWN; DFS_AP_STOP
 * and CSA_COMPLETE_IND (the firmware moved the BSS) BSS_DOWN. */
enum cywfmWlApEv cywfmWlApEventKind(uint32_t code, uint32_t status,
	    uint32_t reason, uint16_t flags, unsigned check);

/* --- cywfm_wlapsta.c ---------------------------------------------- */

/* Payload of SET_SCB_AUTHORIZE (121) or SET_SCB_DEAUTHORIZE (122): the
 * 6-byte address (firmware 5, net80211 2.4).  CYWFM_WL_OK or NO_ROOM. */
enum cywfmWlResult cywfmWlApScbAddr(uint8_t *buf, size_t bufSize,
	    const uint8_t *addr, size_t *outLen);

/* Request of GET_ASSOCLIST (159): count = capacity in 4 bytes, *msgLen
 * the room to ask for the answer.  capacity 1-80 (484-byte control
 * frame, firmware 5), else NO_ROOM, as for a buffer under 4 bytes. */
enum cywfmWlResult cywfmWlApAssocListReq(uint8_t *buf, size_t bufSize,
	    uint32_t capacity, size_t *outLen, size_t *msgLen);

/* Answer of GET_ASSOCLIST, len bytes: *count addresses copied to addrs
 * (room for max).  SHORT under 4 bytes; BAD_LEN when the count exceeds
 * the answer or 80; NO_ROOM when it exceeds max. */
enum cywfmWlResult cywfmWlApAssocList(const uint8_t *buf, size_t len,
	    uint8_t *addrs, size_t max, size_t *count);

/* GET_VAR data for "sta_info" of addr: name, NUL, address (15 bytes);
 * ask CYWFM_WL_AP_STAINFO_ROOM for the answer.  OK or NO_ROOM. */
enum cywfmWlResult cywfmWlApStaInfoReq(uint8_t *buf, size_t bufSize,
	    const uint8_t *addr, size_t *outLen);

/* Decode a sta_info answer of len bytes into *info.  Reads no further
 * than the smaller of len and the answer's own length field.  SHORT
 * under 52 usable bytes; BAD_VERSION for version 0; statistics only
 * for version 3+ with 76 usable bytes; a rate count over 16 is cut. */
enum cywfmWlResult cywfmWlApStaInfo(const uint8_t *buf, size_t len,
	    struct cywfmWlApStaInfo *info);

#endif /* _CYWFM_WLAP_H_ */
