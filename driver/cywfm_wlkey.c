/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Join, security and key parameters for the firmware; layouts in
 * cywfm_wlkey.h.  No kernel dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlkey.h"

#define	CYWFM_WL_JOIN_ACTIVE	320	/* ms on the channel of the BSS */
#define	CYWFM_WL_JOIN_PASSIVE	400
#define	CYWFM_WL_JOIN_PROBE	20	/* ms between probe requests */
#define	CYWFM_WL_DEFAULT	0xffffffffu
#define	CYWFM_WL_SUITE_LEN	4	/* OUI and type */
#define	CYWFM_WL_AKM_8021X	1	/* default when the element has none */
#define	CYWFM_WL_AKM_PSK_SHA256	6
#define	CYWFM_WL_AKM_SAE	8
#define	CYWFM_WL_RSN_MFPR	0x0040	/* RSN capabilities */
#define	CYWFM_WL_RSN_MFPC	0x0080

static const uint8_t cywfmWlRsnOui[3] = { 0x00, 0x0f, 0xac };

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

/* 20 MHz on chan: the one encoder, cywfm_wlchan.c. */
uint16_t
cywfmWlChanspec(unsigned chan, enum cywfmWlBand band)
{

	return (cywfmWlChanspecBw(chan, chan, band, 20));
}

/* SSID length and SSID at buf; the caller zeroed buf. */
static enum cywfmWlResult
cywfmWlPutSsid(const struct cywfmWlJoin *join, uint8_t *buf)
{

	if (join->ssidLen == 0 || join->ssidLen > CYWFM_WL_SSID_MAX)
		return (CYWFM_WL_BAD_SSID);
	putLe32(buf, (uint32_t)join->ssidLen);
	memcpy(buf + 4, join->ssid, join->ssidLen);
	return (CYWFM_WL_OK);
}

/* BSSID, chanspec count and chanspec at buf (16 bytes). */
static void
cywfmWlPutAssoc(const struct cywfmWlJoin *join, uint8_t *buf)
{

	memcpy(buf, join->bssid, CYWFM_WL_ADDR_LEN);
	if (join->chan == 0)
		return;
	putLe32(buf + 8, 1);
	putLe16(buf + 12, cywfmWlChanspec(join->chan, join->band));
}

enum cywfmWlResult
cywfmWlJoinParams(const struct cywfmWlJoin *join, uint8_t *buf,
    size_t bufSize, size_t *outLen)
{
	enum cywfmWlResult res;

	if (bufSize < CYWFM_WL_JOIN_LEN)
		return (CYWFM_WL_NO_ROOM);
	memset(buf, 0, CYWFM_WL_JOIN_LEN);
	res = cywfmWlPutSsid(join, buf);
	if (res != CYWFM_WL_OK)
		return (res);
	buf[36] = 0xff;
	putLe32(buf + 52, CYWFM_WL_DEFAULT);
	if (join->chan != 0) {
		putLe32(buf + 40, CYWFM_WL_JOIN_ACTIVE / CYWFM_WL_JOIN_PROBE);
		putLe32(buf + 44, CYWFM_WL_JOIN_ACTIVE);
		putLe32(buf + 48, CYWFM_WL_JOIN_PASSIVE);
	} else {
		putLe32(buf + 40, CYWFM_WL_DEFAULT);
		putLe32(buf + 44, CYWFM_WL_DEFAULT);
		putLe32(buf + 48, CYWFM_WL_DEFAULT);
	}
	cywfmWlPutAssoc(join, buf + 56);
	*outLen = CYWFM_WL_JOIN_LEN;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlSsidJoinParams(const struct cywfmWlJoin *join, uint8_t *buf,
    size_t bufSize, size_t *outLen)
{
	enum cywfmWlResult res;

	if (bufSize < CYWFM_WL_SSIDJOIN_LEN)
		return (CYWFM_WL_NO_ROOM);
	memset(buf, 0, CYWFM_WL_SSIDJOIN_LEN);
	res = cywfmWlPutSsid(join, buf);
	if (res != CYWFM_WL_OK)
		return (res);
	cywfmWlPutAssoc(join, buf + 36);
	*outLen = CYWFM_WL_SSIDJOIN_LEN;
	return (CYWFM_WL_OK);
}

/*
 * The security of a join from the flags of the vap: no privacy is open,
 * privacy with WPA2 (alone or with WPA) is WPA2, with WPA alone WPA,
 * privacy without either is static WEP.
 */
enum cywfmWlSec
cywfmWlSecOf(bool privacy, bool wpa1, bool wpa2)
{

	if (!privacy)
		return (CYWFM_WL_SEC_OPEN);
	if (wpa2)
		return (CYWFM_WL_SEC_WPA2);
	if (wpa1)
		return (CYWFM_WL_SEC_WPA);
	return (CYWFM_WL_SEC_WEP);
}

/*
 * The settings a join sends.  Shared key and automatic authentication
 * need a WEP key, so only WEP takes auth as given; the others are open
 * system, as before.
 */
enum cywfmWlResult
cywfmWlSecurity(enum cywfmWlSec sec, enum cywfmWlAuth auth,
    struct cywfmWlSecSet *set)
{

	memset(set, 0, sizeof(*set));
	switch (sec) {
	case CYWFM_WL_SEC_OPEN:
		return (CYWFM_WL_OK);
	case CYWFM_WL_SEC_WPA:
		set->wsec = CYWFM_WL_WSEC_AES | CYWFM_WL_WSEC_TKIP;
		set->wpaAuth = CYWFM_WL_WPA_PSK;
		set->handshake = true;
		return (CYWFM_WL_OK);
	case CYWFM_WL_SEC_WPA2:
		set->wsec = CYWFM_WL_WSEC_AES | CYWFM_WL_WSEC_TKIP;
		set->wpaAuth = CYWFM_WL_WPA2_PSK;
		set->handshake = true;
		return (CYWFM_WL_OK);
	case CYWFM_WL_SEC_WEP:
		if (auth != CYWFM_WL_AUTH_OPEN &&
		    auth != CYWFM_WL_AUTH_SHARED && auth != CYWFM_WL_AUTH_AUTO)
			return (CYWFM_WL_UNSUPPORTED);
		set->wsec = CYWFM_WL_WSEC_WEP;
		set->auth = (uint32_t)auth;
		return (CYWFM_WL_OK);
	default:
		return (CYWFM_WL_UNSUPPORTED);
	}
}

/*
 * The "wpaie" a join sends, its length in ieLen.  With a handshake
 * (WPA, WPA2): the first element of the elements wpa_supplicant gave for
 * the association, an RSN or WPA element that fits.  Without one (open,
 * WEP): length 0, whatever net80211 holds, so that the element of an
 * earlier WPA join does not stay in the firmware (run ap4: a WEP join
 * sent it; Linux sends "wpaie" with every connect, cfg80211.c
 * brcmf_cfg80211_connect()).
 */
enum cywfmWlResult
cywfmWlIe(bool handshake, const uint8_t *ie, size_t len, size_t *ieLen)
{

	*ieLen = 0;
	if (!handshake)
		return (CYWFM_WL_OK);
	if (len < 2 || (size_t)ie[1] + 2 > len)
		return (CYWFM_WL_BAD_IE);
	if (ie[0] != CYWFM_WL_IE_RSN && ie[0] != CYWFM_WL_IE_VENDOR)
		return (CYWFM_WL_BAD_IE);
	*ieLen = (size_t)ie[1] + 2;
	return (CYWFM_WL_OK);
}

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

/* SAE, FT over SAE, and both with the extended key (802.11-2020). */
static bool
cywfmWlAkmSae(unsigned akm)
{

	return (akm == CYWFM_WL_AKM_SAE || akm == 9 || akm == 24 || akm == 25);
}

/*
 * The first AKM and the capabilities of an RSN element, with the
 * offset of the capabilities (compared with the element of an
 * association request, cywfm_wlreqie.c).  The element may end after
 * any whole field, those left out take the defaults of 802.11-2020
 * 9.4.2.24; a field cut in the middle is an error.  The PMKID list and
 * what follows are not read.
 */
enum cywfmWlResult
cywfmWlRsnFields(const uint8_t *ie, size_t len, struct cywfmWlRsnFields *f)
{
	const uint8_t *p, *end;
	size_t n;

	f->akm = CYWFM_WL_AKM_8021X;
	f->caps = 0;
	f->capsOff = 0;
	if (len < 2 || ie[0] != CYWFM_WL_IE_RSN || (size_t)ie[1] + 2 > len)
		return (CYWFM_WL_BAD_IE);
	p = ie + 2;
	end = p + ie[1];
	if (end - p < 2 || getLe16(p) != 1)
		return (CYWFM_WL_BAD_IE);
	p += 2;
	/* Group cipher, then the pairwise ciphers: skipped. */
	if (p < end) {
		if (end - p < CYWFM_WL_SUITE_LEN)
			return (CYWFM_WL_BAD_IE);
		p += CYWFM_WL_SUITE_LEN;
	}
	if (p < end) {
		if (end - p < 2)
			return (CYWFM_WL_BAD_IE);
		n = getLe16(p);
		p += 2;
		if ((size_t)(end - p) < n * CYWFM_WL_SUITE_LEN)
			return (CYWFM_WL_BAD_IE);
		p += n * CYWFM_WL_SUITE_LEN;
	}
	/* The AKM: the first one; another OUI is none of ours (0). */
	if (p < end) {
		if (end - p < 2)
			return (CYWFM_WL_BAD_IE);
		n = getLe16(p);
		p += 2;
		if (n == 0 || (size_t)(end - p) < n * CYWFM_WL_SUITE_LEN)
			return (CYWFM_WL_BAD_IE);
		f->akm = memcmp(p, cywfmWlRsnOui, sizeof(cywfmWlRsnOui)) ==
		    0 ? p[3] : 0;
		p += n * CYWFM_WL_SUITE_LEN;
	}
	if (p < end) {
		if (end - p < 2)
			return (CYWFM_WL_BAD_IE);
		f->caps = getLe16(p);
		f->capsOff = (size_t)(p - ie);
	}
	return (CYWFM_WL_OK);
}

/*
 * The wpa_auth and mfp values of a WPA2 join from the RSN element
 * wpa_supplicant gave (rules in cywfm_wlkey.h).  saeAllowed: AKM 8 is
 * a join with external authentication (wpa_auth CYWFM_WL_WPA_SAE); the
 * other SAE AKMs are refused either way.
 */
enum cywfmWlResult
cywfmWlRsnSecurity(const uint8_t *ie, size_t len, bool saeAllowed,
    uint32_t *wpaAuth, uint32_t *mfp)
{
	struct cywfmWlRsnFields f;
	enum cywfmWlResult res;

	res = cywfmWlRsnFields(ie, len, &f);
	if (res != CYWFM_WL_OK)
		return (res);
	if (cywfmWlAkmSae(f.akm) && !(saeAllowed && f.akm == CYWFM_WL_AKM_SAE))
		return (CYWFM_WL_UNSUPPORTED);
	*wpaAuth = f.akm == CYWFM_WL_AKM_SAE ? CYWFM_WL_WPA_SAE :
	    f.akm == CYWFM_WL_AKM_PSK_SHA256 ? CYWFM_WL_WPA2_PSK_SHA256 :
	    CYWFM_WL_WPA2_PSK;
	*mfp = (f.caps & CYWFM_WL_RSN_MFPR) != 0 ? CYWFM_WL_MFP_REQUIRED :
	    (f.caps & CYWFM_WL_RSN_MFPC) != 0 ? CYWFM_WL_MFP_CAPABLE :
	    CYWFM_WL_MFP_NONE;
	return (CYWFM_WL_OK);
}

static size_t
cywfmWlKeyLen(enum cywfmWlAlgo algo)
{

	switch (algo) {
	case CYWFM_WL_ALGO_OFF:
		return (0);
	case CYWFM_WL_ALGO_WEP40:
		return (CYWFM_WL_WEP40_LEN);
	case CYWFM_WL_ALGO_WEP104:
		return (CYWFM_WL_WEP104_LEN);
	case CYWFM_WL_ALGO_TKIP:
		return (32);
	case CYWFM_WL_ALGO_AES:
		return (16);
	default:
		return ((size_t)-1);
	}
}

/*
 * The algorithm of a static WEP key from its length.  A length that is
 * neither 40 nor 104 bits gives WEP104, which cywfmWlKey() then refuses
 * for its length; never OFF, which would turn the entry into a delete.
 */
enum cywfmWlAlgo
cywfmWlWepAlgo(size_t keyLen)
{

	return (keyLen == CYWFM_WL_WEP40_LEN ? CYWFM_WL_ALGO_WEP40 :
	    CYWFM_WL_ALGO_WEP104);
}

/*
 * A key entry: pairwise when peer is not NULL (index 0 expected), else
 * the key of that index, with the primary flag when primary (a group
 * key, the transmit key of static WEP).  Algorithm OFF deletes the key.
 * ap: the key of an access point (hostapd's), whose TKIP MIC halves
 * already are in the firmware's order; a station's are swapped.
 */
enum cywfmWlResult
cywfmWlKey(uint8_t *buf, size_t bufSize, uint32_t index,
    enum cywfmWlAlgo algo, const uint8_t *key, size_t keyLen,
    const uint8_t *peer, bool primary, bool ap, size_t *outLen)
{

	if (bufSize < CYWFM_WL_KEY_LEN)
		return (CYWFM_WL_NO_ROOM);
	if (index > CYWFM_WL_KEY_IDX_MAX || keyLen != cywfmWlKeyLen(algo))
		return (CYWFM_WL_BAD_KEY);
	/* Indexes 4 and 5 are the IGTK slots of 802.11w, never WEP. */
	if (index >= CYWFM_WL_WEP_NKEY &&
	    (algo == CYWFM_WL_ALGO_WEP40 || algo == CYWFM_WL_ALGO_WEP104))
		return (CYWFM_WL_BAD_KEY);
	memset(buf, 0, CYWFM_WL_KEY_LEN);
	putLe32(buf, index);
	putLe32(buf + 4, (uint32_t)keyLen);
	if (keyLen > 0)
		memcpy(buf + 8, key, keyLen);
	if (algo == CYWFM_WL_ALGO_TKIP && !ap) {
		/* The station's transmit MIC key at 24, receive at 16. */
		memcpy(buf + 8 + 16, key + 24, 8);
		memcpy(buf + 8 + 24, key + 16, 8);
	}
	putLe32(buf + 112, (uint32_t)algo);
	if (peer != NULL)
		memcpy(buf + 156, peer, CYWFM_WL_ADDR_LEN);
	else if (primary)
		putLe32(buf + 116, CYWFM_WL_KEY_PRIMARY);
	*outLen = CYWFM_WL_KEY_LEN;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlScbVal(uint8_t *buf, size_t bufSize, uint32_t reason,
    const uint8_t *addr, size_t *outLen)
{

	if (bufSize < CYWFM_WL_SCBVAL_LEN)
		return (CYWFM_WL_NO_ROOM);
	memset(buf, 0, CYWFM_WL_SCBVAL_LEN);
	putLe32(buf, reason);
	memcpy(buf + 4, addr, CYWFM_WL_ADDR_LEN);
	*outLen = CYWFM_WL_SCBVAL_LEN;
	return (CYWFM_WL_OK);
}

/* The multicast list: count, then count addresses of 6 bytes each. */
enum cywfmWlResult
cywfmWlMcastList(uint8_t *buf, size_t bufSize, const uint8_t *addrs,
    size_t count, size_t *outLen)
{

	if (count > CYWFM_WL_MCAST_MAX ||
	    bufSize < CYWFM_WL_MCAST_LEN(count))
		return (CYWFM_WL_NO_ROOM);
	putLe32(buf, (uint32_t)count);
	if (count > 0)
		memcpy(buf + 4, addrs, count * CYWFM_WL_ADDR_LEN);
	*outLen = CYWFM_WL_MCAST_LEN(count);
	return (CYWFM_WL_OK);
}
