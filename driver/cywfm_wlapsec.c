/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: the security of a BSS from the vap's flags and
 * hostapd's RSN and WPA elements.  Contract and spec references in
 * cywfm_wlapcfg.h.  No kernel dependencies: tested on the host.
 *
 * Both elements share one layout after their header: version (16 bits,
 * 1), group cipher suite, pairwise suite count and list, AKM suite
 * count and list, capabilities (16 bits), each optional from its start
 * on (802.11-2020 9.4.2.24; the WPA element of WPA 1.0 likewise).  The
 * RSN element uses the OUI 00-0f-ac, the WPA element 00-50-f2; cipher
 * type 2 is TKIP and 4 CCMP, AKM type 2 PSK, in both.
 *
 * TKIP (T62) is deprecated since 802.11-2012: it is taken only from a
 * WPA element or from the RSN element of a mixed WPA/WPA2 network,
 * that is when hostapd.conf asks for WPA (wpa=1 or wpa=3); a WPA2-only
 * network stays CCMP only.  Compiled, never run on a board.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlapcfg.h"

#define	CYWFM_WL_SUITE_LEN	4	/* OUI and type */
#define	CYWFM_WL_SUITE_TKIP	2	/* 00-0f-ac:2, 00-50-f2:2 */
#define	CYWFM_WL_SUITE_CCMP	4	/* 00-0f-ac:4, 00-50-f2:4 */
#define	CYWFM_WL_AKM_PSK	2	/* 00-0f-ac:2, 00-50-f2:2 */
#define	CYWFM_WL_RSN_REPLAY	0x000c	/* PTKSA replay counter bits */
#define	CYWFM_WL_RSN_MFP	0x00c0	/* MFPR, MFPC */
#define	CYWFM_WL_IE_RSN		48
#define	CYWFM_WL_IE_VENDOR	221
#define	CYWFM_WL_WPA_HDR	4	/* OUI 00:50:f2 and type 1 */

static const uint8_t cywfmWlApRsnOui[3] = { 0x00, 0x0f, 0xac };
static const uint8_t cywfmWlApWpaOui[3] = { 0x00, 0x50, 0xf2 };

/* What one element may name. */
struct cywfmWlApRule {
	const uint8_t	*oui;
	bool		tkip;		/* TKIP admitted (T62) */
	uint32_t	defGroup;	/* wsec bit of an absent group suite */
	uint32_t	defPair;	/* ... of an absent pairwise list */
};

/* What one element names (T73 added the pairwise bits). */
struct cywfmWlApElem {
	uint32_t	wsec;		/* group and pairwise bits */
	uint32_t	group;		/* the group cipher's bit */
	uint32_t	pair;		/* the pairwise ciphers' bits */
	uint16_t	caps;		/* RSN capabilities (absent: 0) */
};

/*
 * The wsec bit of the cipher suite at p, or for an AKM suite 1 when it
 * is PSK; 0 when the rule refuses it.
 */
static uint32_t
cywfmWlApSuiteBit(const uint8_t *p, const struct cywfmWlApRule *r, bool akm)
{

	if (memcmp(p, r->oui, 3) != 0)
		return (0);
	if (akm)
		return (p[3] == CYWFM_WL_AKM_PSK ? 1 : 0);
	if (p[3] == CYWFM_WL_SUITE_CCMP)
		return (CYWFM_WL_WSEC_AES);
	return (p[3] == CYWFM_WL_SUITE_TKIP && r->tkip ? CYWFM_WL_WSEC_TKIP :
	    0);
}

/* The group cipher at *pp, if present (absent: the rule's default). */
static enum cywfmWlResult
cywfmWlApGroup(const uint8_t **pp, const uint8_t *end,
    const struct cywfmWlApRule *r, uint32_t *group)
{

	if (*pp == end) {
		*group = r->defGroup;
		return (CYWFM_WL_OK);
	}
	if (end - *pp < CYWFM_WL_SUITE_LEN)
		return (CYWFM_WL_BAD_IE);
	*group = cywfmWlApSuiteBit(*pp, r, false);
	if (*group == 0)
		return (CYWFM_WL_UNSUPPORTED);
	*pp += CYWFM_WL_SUITE_LEN;
	return (CYWFM_WL_OK);
}

/*
 * A counted suite list at *pp in which the rule must admit every suite;
 * *bits gets the OR of their bits.  An absent list is fine only when
 * absent is not 0, and then gives absent.
 */
static enum cywfmWlResult
cywfmWlApList(const uint8_t **pp, const uint8_t *end,
    const struct cywfmWlApRule *r, bool akm, uint32_t absent, uint32_t *bits)
{
	const uint8_t *p = *pp;
	size_t n, i;
	uint32_t b;

	if (p == end) {
		*bits = absent;
		return (absent != 0 ? CYWFM_WL_OK : CYWFM_WL_UNSUPPORTED);
	}
	if (end - p < 2)
		return (CYWFM_WL_BAD_IE);
	n = cywfmWlApGetLe16(p);
	p += 2;
	if (n == 0 || (size_t)(end - p) < n * CYWFM_WL_SUITE_LEN)
		return (CYWFM_WL_BAD_IE);
	*bits = 0;
	for (i = 0; i < n; i++) {
		b = cywfmWlApSuiteBit(p + i * CYWFM_WL_SUITE_LEN, r, akm);
		if (b == 0)
			return (CYWFM_WL_UNSUPPORTED);
		*bits |= b;
	}
	*pp = p + n * CYWFM_WL_SUITE_LEN;
	return (CYWFM_WL_OK);
}

/*
 * The body of an RSN or WPA element from its version field to end:
 * PSK only, no 802.11w.  *e gets the bits of the group and pairwise
 * ciphers together and each alone, and the capabilities (absent: 0).
 * Defaults for absent fields as in the rule; AKM 802.1X (refused).
 */
static enum cywfmWlResult
cywfmWlApBody(const uint8_t *p, const uint8_t *end,
    const struct cywfmWlApRule *r, struct cywfmWlApElem *e)
{
	enum cywfmWlResult res;
	uint32_t akm;

	if (end - p < 2 || cywfmWlApGetLe16(p) != 1)
		return (CYWFM_WL_BAD_IE);
	p += 2;
	res = cywfmWlApGroup(&p, end, r, &e->group);
	if (res == CYWFM_WL_OK)
		res = cywfmWlApList(&p, end, r, false, r->defPair, &e->pair);
	if (res == CYWFM_WL_OK)
		res = cywfmWlApList(&p, end, r, true, 0, &akm);
	if (res != CYWFM_WL_OK)
		return (res);
	if (p == end)
		e->caps = 0;
	else if (end - p < 2)
		return (CYWFM_WL_BAD_IE);
	else
		e->caps = cywfmWlApGetLe16(p);
	e->wsec = e->group | e->pair;
	return ((e->caps & CYWFM_WL_RSN_MFP) != 0 ? CYWFM_WL_UNSUPPORTED :
	    CYWFM_WL_OK);
}

/* hostapd's RSN element; TKIP only with tkip (mixed network). */
static enum cywfmWlResult
cywfmWlApRsn(const uint8_t *ie, size_t len, bool tkip,
    struct cywfmWlApElem *e)
{
	const struct cywfmWlApRule r = { cywfmWlApRsnOui, tkip,
	    CYWFM_WL_WSEC_AES, CYWFM_WL_WSEC_AES };

	if (ie == NULL || len == 0)
		return (CYWFM_WL_NO_IE);
	if (len < 2 || ie[0] != CYWFM_WL_IE_RSN ||
	    (size_t)ie[1] + 2 > len)
		return (CYWFM_WL_BAD_IE);
	return (cywfmWlApBody(ie + 2, ie + 2 + ie[1], &r, e));
}

/* hostapd's WPA element (T62): TKIP is WPA 1.0's default cipher. */
static enum cywfmWlResult
cywfmWlApWpa(const uint8_t *ie, size_t len, struct cywfmWlApElem *e)
{
	const struct cywfmWlApRule r = { cywfmWlApWpaOui, true,
	    CYWFM_WL_WSEC_TKIP, CYWFM_WL_WSEC_TKIP };

	if (ie == NULL || len == 0)
		return (CYWFM_WL_NO_IE);
	if (len < 2 + CYWFM_WL_WPA_HDR ||
	    ie[0] != CYWFM_WL_IE_VENDOR || ie[1] < CYWFM_WL_WPA_HDR ||
	    (size_t)ie[1] + 2 > len ||
	    memcmp(ie + 2, cywfmWlApWpaOui, sizeof(cywfmWlApWpaOui)) != 0 ||
	    ie[5] != 1)
		return (CYWFM_WL_BAD_IE);
	return (cywfmWlApBody(ie + 2 + CYWFM_WL_WPA_HDR, ie + 2 + ie[1], &r,
	    e));
}

/*
 * Can the firmware's one wsec word give both elements of a mixed
 * network the pairwise list hostapd wrote?  The firmware builds the
 * WPA and the RSN element from wsec and wpa_auth alone: every cipher
 * bit of wsec is listed in both, TKIP before CCMP (measured, Pi 5 run
 * v4b of 2026-11-30: wsec 6 gave "TKIP, CCMP" in both elements).
 * hostapd writes CCMP before TKIP (wpa_cipher_put_suites(),
 * src/common/wpa_common.c) and wpa_supplicant compares the elements of
 * message 3 byte for byte (wpa_compare_rsn_ie(), same file; only a
 * fast-transition association is looser).  So the lists match only
 * when each element names one pairwise cipher, the same in both, and
 * it is also the group cipher.
 */
static bool
cywfmWlApPairOk(const struct cywfmWlApElem *wpa,
    const struct cywfmWlApElem *rsn)
{

	return (wpa->pair == rsn->pair &&
	    (wpa->pair == CYWFM_WL_WSEC_TKIP ||
	    wpa->pair == CYWFM_WL_WSEC_AES) &&
	    (wpa->wsec | rsn->wsec) == wpa->pair);
}

/* WPA-PSK and WPA/WPA2 mixed, *sec set up for WPA or WPA2 (T62). */
static enum cywfmWlResult
cywfmWlApWpaSec(const struct cywfmWlApBss *bss, struct cywfmWlApSec *sec)
{
	enum cywfmWlResult res;
	struct cywfmWlApElem wpa = { 0, 0, 0, 0 }, rsn = { 0, 0, 0, 0 };
	bool mixed;

	mixed = sec->sec == CYWFM_WL_SEC_WPA2 && bss->wpa1 &&
	    bss->wpaIe != NULL;
	if (sec->sec == CYWFM_WL_SEC_WPA || mixed) {
		res = cywfmWlApWpa(bss->wpaIe, bss->wpaIeLen, &wpa);
		if (res != CYWFM_WL_OK)
			return (res);
	}
	if (sec->sec == CYWFM_WL_SEC_WPA2) {
		res = cywfmWlApRsn(bss->rsnIe, bss->rsnIeLen, mixed, &rsn);
		if (res != CYWFM_WL_OK)
			return (res);
		/* One group key for both elements. */
		if (mixed && wpa.group != rsn.group)
			return (CYWFM_WL_UNSUPPORTED);
		/* T73: the firmware cannot list two different pairwise lists. */
		if (mixed && !cywfmWlApPairOk(&wpa, &rsn))
			return (CYWFM_WL_PAIR_DIFF);
		sec->wmeBssDisable = bss->wmeOffAlways ||
		    (rsn.caps & CYWFM_WL_RSN_REPLAY) == 0 ? 1 : 0;
	}
	sec->set.wsec = wpa.wsec | rsn.wsec;
	if (mixed)
		sec->set.wpaAuth = CYWFM_WL_WPA_PSK | CYWFM_WL_WPA2_PSK;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlApSecurity(const struct cywfmWlApBss *bss, struct cywfmWlApSec *sec)
{
	enum cywfmWlResult res;
	enum cywfmWlSec s;

	memset(sec, 0, sizeof(*sec));
	sec->wmeBssDisable = CYWFM_WL_AP_UNKNOWN;
	s = cywfmWlSecOf(bss->privacy, bss->wpa1, bss->wpa2);
	res = cywfmWlSecurity(s, s == CYWFM_WL_SEC_WEP ? bss->auth :
	    CYWFM_WL_AUTH_OPEN, &sec->set);
	if (res != CYWFM_WL_OK)
		return (res);
	sec->sec = s;
	if (s != CYWFM_WL_SEC_WPA && s != CYWFM_WL_SEC_WPA2)
		return (CYWFM_WL_OK);
	return (cywfmWlApWpaSec(bss, sec));
}
