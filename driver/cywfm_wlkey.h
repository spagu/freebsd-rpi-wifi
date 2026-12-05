/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Join, security and key parameters for the firmware, with no kernel
 * dependencies, compiled into the kernel module and into the host tests
 * (tests/test_wlkey.c).  All structures little endian, laid out with the
 * natural alignment of the firmware's C structures.
 *
 * Join ("join" variable, 72 bytes)
 *   0-3 SSID length, 4-35 SSID
 *   36 scan type (0xff: default), 40-43 probes, 44-47 active dwell (ms),
 *   48-51 passive dwell (ms), 52-55 home time; -1 means default
 *   56-61 BSSID (broadcast: any), 64-67 number of chanspecs (0 or 1),
 *   68-69 the chanspec
 * With a channel the dwell times are those a join uses on a noisy
 * channel (320 ms active, 400 ms passive, one probe per 20 ms).
 *
 * Join (command SET_SSID, 52 bytes): the SSID part as above, then
 * BSSID at 36-41, number of chanspecs at 44-47 and the chanspec at 48.
 * Used when the firmware refuses the "join" variable.
 *
 * Chanspec of a join: 20 MHz on the channel, cywfmWlChanspec(), the
 * 20 MHz case of cywfmWlChanspecBw() (cywfm_wlchan.h).
 *
 * Key ("wsec_key" variable, 164 bytes)
 *   0-3 index, 4-7 length, 8-39 key bytes, 112-115 algorithm,
 *   116-119 flags (0x2: primary key), 156-161 peer address
 * The pairwise key has index 0 and the address of the access point;
 * a group key has its own index (0-3), the primary flag and no
 * address.  A static WEP key has its own index (0-3) and no address;
 * only the transmit key carries the primary flag, as Linux brcmfmac
 * sets it for the key of a WEP connect (OpenBSD bwfm(4) flags every WEP
 * key).  The integrity group key of 802.11w (IGTK, BIP-CMAC-128) goes
 * in at index 4 or 5 with algorithm AES-CCM and the primary flag, as
 * Linux brcmfmac installs it; the firmware does BIP for those indexes.  A
 * TKIP key from net80211 holds the temporal key, then the own transmit
 * and receive MIC keys (wk_txmic at 16, wk_rxmic at 24): wpa_supplicant
 * swaps the halves of the PTK and GTK for that, hostapd hands them over
 * in the order of the PTK.  The firmware takes the order of the PTK
 * (authenticator to supplicant at 16) in both roles: a station's two MIC
 * keys go in the other way round, as Linux brcmfmac swaps them for a
 * station only; an access point's go in as given (brcmfmac: no swap in
 * AP mode; OpenBSD bwfm(4) copies k_key, whose order is the PTK's in
 * both roles).  WPA-PSK access point: cywfmWlKey() with ap set.
 * Deleting a key sends the same entry with algorithm 0 and length 0.
 *
 * Disassociation (command DISASSOC) and removing a station
 * (SCB_DEAUTHENTICATE_FOR_REASON), 12 bytes: reason code (32 bits),
 * the 6-byte address, 2 bytes of padding.  The firmware's structure is
 * a 32-bit value and an address with natural alignment: Linux
 * brcmfmac, fwil_types.h, struct brcmf_scb_val_le, sent with
 * sizeof() (12) from cfg80211.c (brcmf_cfg80211_del_station(),
 * brcmf_cfg80211_disconnect()).  OpenBSD bwfm(4) (bwfmreg.h) only
 * names command 201 and defines no structure for it.  With 10 bytes
 * the firmware answered status -14 (AP run of 2026-11-30).
 *
 * Multicast list ("mcast_list" variable): number of addresses (32
 * bits), then the addresses, 6 bytes each.  The driver sends at most
 * CYWFM_WL_MCAST_MAX; with more it sets "allmulti" instead.
 *
 * Security of a join: open, static WEP, or WPA/WPA2 with a pre-shared
 * key (the handshake runs in wpa_supplicant).  WPA2 (RSN) uses wpa_auth
 * 0x80, WPA uses 0x04; wsec allows AES and TKIP (6) for either, so a
 * network with a TKIP group key still joins; the RSN or WPA element of
 * wpa_supplicant tells the firmware which ciphers it chose.  Static WEP
 * uses wsec 1 and wpa_auth 0, has no element and no handshake, and is
 * the one case where the authentication type (SET_AUTH) may be shared
 * key (1) or automatic (2) instead of open system (0).  WEP algorithms:
 * 1 for 40-bit keys (5 bytes), 3 for 104-bit keys (13 bytes).  Values
 * from OpenBSD bwfmreg.h (BWFM_CRYPTO_ALGO_*, BWFM_WSEC_*, BWFM_AUTH_*)
 * and Linux brcmu_wifi.h (CRYPTO_ALGO_*, WEP_ENABLED).
 *
 * RSN element of a WPA2 join (cywfmWlRsnSecurity()): wpa_supplicant
 * names the one AKM it chose.  PSK (00-0f-ac:2) keeps wpa_auth 0x80,
 * PSK-SHA256 (:6) takes 0x8000; the SAE AKMs (:8, :9, :24, :25) are
 * refused, because no wpa_supplicant of FreeBSD 15 can run SAE through
 * this driver (docs/net80211-design.md, section 9), except AKM 8 when the
 * caller allows SAE (external authentication, docs/wpa3-sae.md): wpa_auth
 * 0x40000 and authentication type 3 (both from the Infineon Wi-Fi Host
 * Driver headers, [U] until a chip takes them).  The "mfp" value
 * follows the RSN capabilities: MFPR 2 (required), MFPC 1 (capable),
 * else 0.  Fields the element leaves out take the defaults of
 * 802.11-2020 9.4.2.24: AKM 802.1X (:1), capabilities 0.  The walk
 * itself is cywfmWlRsnFields(), which also gives where the capabilities
 * sit (cywfm_wlreqie.c).
 *
 * The layouts are the ones OpenBSD bwfm(4) and Linux brcmfmac use;
 * this code is written from that description.
 */

#ifndef _CYWFM_WLKEY_H_
#define	_CYWFM_WLKEY_H_

#include "cywfm_wlchan.h"

#define	CYWFM_WL_JOIN_LEN	72
#define	CYWFM_WL_SSIDJOIN_LEN	52
#define	CYWFM_WL_KEY_LEN	164
#define	CYWFM_WL_KEY_MAX	32	/* key bytes in an entry */
#define	CYWFM_WL_KEY_PRIMARY	0x2
#define	CYWFM_WL_KEY_IDX_MAX	5	/* 0-3 group, 4-5 IGTK */
#define	CYWFM_WL_SCBVAL_LEN	12	/* 4 + 6, padded to 4 */
#define	CYWFM_WL_IE_MAX		257	/* header and 255 bytes */
#define	CYWFM_WL_IE_RSN		48
#define	CYWFM_WL_IE_VENDOR	221	/* WPA element */
#define	CYWFM_WL_MCAST_MAX	16	/* addresses in "mcast_list" */
#define	CYWFM_WL_MCAST_LEN(n)	(4 + (n) * CYWFM_WL_ADDR_LEN)

#define	CYWFM_WL_WSEC_WEP	0x1
#define	CYWFM_WL_WSEC_TKIP	0x2
#define	CYWFM_WL_WSEC_AES	0x4
#define	CYWFM_WL_WPA_PSK	0x04
#define	CYWFM_WL_WPA2_PSK	0x80
#define	CYWFM_WL_WEP_NKEY	4	/* static WEP key slots */
#define	CYWFM_WL_WEP40_LEN	5	/* key bytes */
#define	CYWFM_WL_WEP104_LEN	13
#define	CYWFM_WL_WPA2_PSK_SHA256 0x8000
#define	CYWFM_WL_WPA_SAE	0x40000	/* WPA3_AUTH_SAE_PSK [U] */
#define	CYWFM_WL_AKM_SAE	8	/* RSN AKM type of SAE */

/* Values of the "mfp" variable. */
#define	CYWFM_WL_MFP_NONE	0
#define	CYWFM_WL_MFP_CAPABLE	1
#define	CYWFM_WL_MFP_REQUIRED	2

/* Firmware key algorithms. */
enum cywfmWlAlgo {
	CYWFM_WL_ALGO_OFF = 0,
	CYWFM_WL_ALGO_WEP40 = 1,
	CYWFM_WL_ALGO_TKIP = 2,
	CYWFM_WL_ALGO_WEP104 = 3,
	CYWFM_WL_ALGO_AES = 4
};

/* What a join asks for, from the flags of the vap. */
enum cywfmWlSec {
	CYWFM_WL_SEC_OPEN = 0,	/* no privacy */
	CYWFM_WL_SEC_WPA,	/* privacy with WPA */
	CYWFM_WL_SEC_WPA2,	/* privacy with WPA2, or both */
	CYWFM_WL_SEC_WEP	/* privacy without WPA: static WEP */
};

/* Authentication type of a join, the firmware's SET_AUTH values. */
enum cywfmWlAuth {
	CYWFM_WL_AUTH_OPEN = 0,		/* open system */
	CYWFM_WL_AUTH_SHARED = 1,	/* shared key, WEP only */
	CYWFM_WL_AUTH_AUTO = 2,		/* the firmware tries both */
	CYWFM_WL_AUTH_SAE = 3		/* WL_AUTH_SAE [U], external SAE */
};

/* Fields of an RSN element (cywfmWlRsnFields()). */
struct cywfmWlRsnFields {
	unsigned	akm;		/* first AKM type; 0: another OUI */
	uint16_t	caps;		/* RSN capabilities, 0 when absent */
	size_t		capsOff;	/* their offset in the element, 0: none */
};

/* What a join sends for its security. */
struct cywfmWlSecSet {
	uint32_t	wsec;		/* SET_WSEC */
	uint32_t	wpaAuth;	/* SET_WPA_AUTH */
	uint32_t	auth;		/* SET_AUTH */
	bool		handshake;	/* WPA: element, host handshake */
};

/* A join request as the kernel side copies it from net80211. */
struct cywfmWlJoin {
	uint8_t		ssid[CYWFM_WL_SSID_MAX];
	size_t		ssidLen;
	uint8_t		bssid[CYWFM_WL_ADDR_LEN];
	unsigned	chan;		/* 0: any channel */
	enum cywfmWlBand band;
};

uint16_t cywfmWlChanspec(unsigned chan, enum cywfmWlBand band);
enum cywfmWlResult cywfmWlJoinParams(const struct cywfmWlJoin *join,
	    uint8_t *buf, size_t bufSize, size_t *outLen);
enum cywfmWlResult cywfmWlSsidJoinParams(const struct cywfmWlJoin *join,
	    uint8_t *buf, size_t bufSize, size_t *outLen);
enum cywfmWlSec cywfmWlSecOf(bool privacy, bool wpa1, bool wpa2);
enum cywfmWlResult cywfmWlSecurity(enum cywfmWlSec sec, enum cywfmWlAuth auth,
	    struct cywfmWlSecSet *set);
enum cywfmWlAlgo cywfmWlWepAlgo(size_t keyLen);
enum cywfmWlResult cywfmWlIe(bool handshake, const uint8_t *ie, size_t len,
	    size_t *ieLen);
enum cywfmWlResult cywfmWlRsnFields(const uint8_t *ie, size_t len,
	    struct cywfmWlRsnFields *f);
enum cywfmWlResult cywfmWlRsnSecurity(const uint8_t *ie, size_t len,
	    bool saeAllowed, uint32_t *wpaAuth, uint32_t *mfp);
enum cywfmWlResult cywfmWlKey(uint8_t *buf, size_t bufSize, uint32_t index,
	    enum cywfmWlAlgo algo, const uint8_t *key, size_t keyLen,
	    const uint8_t *peer, bool primary, bool ap, size_t *outLen);
enum cywfmWlResult cywfmWlScbVal(uint8_t *buf, size_t bufSize,
	    uint32_t reason, const uint8_t *addr, size_t *outLen);
enum cywfmWlResult cywfmWlMcastList(uint8_t *buf, size_t bufSize,
	    const uint8_t *addrs, size_t count, size_t *outLen);

#endif /* _CYWFM_WLKEY_H_ */
