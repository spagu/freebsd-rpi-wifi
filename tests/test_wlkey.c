/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlkey.c: join parameters with and
 * without a channel, the SET_SSID variant, security settings (open,
 * WPA, WPA2, static WEP with each authentication type), the RSN and WPA
 * element check, wpa_auth and mfp from the RSN element (AKM, 802.11w
 * bits, truncated elements, SAE refused, AKM 8 allowed when asked), key
 * entries (pairwise, group, TKIP, WEP-40, WEP-104, IGTK, delete), the
 * disassociation parameter and the multicast list.  Every field is checked at its offset, every byte
 * outside the fields is zero.  WEP keys are made-up constants.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlkey.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t bssid[CYWFM_WL_ADDR_LEN] = {
	0x02, 0x11, 0x22, 0x33, 0x44, 0x55
};

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

/* True when buf[from..to) is all zero. */
static int
zero(const uint8_t *buf, size_t from, size_t to)
{

	for (; from < to; from++)
		if (buf[from] != 0)
			return (0);
	return (1);
}

static void
setJoin(struct cywfmWlJoin *j, unsigned chan, enum cywfmWlBand band)
{

	memset(j, 0, sizeof(*j));
	memcpy(j->ssid, "test-net", 8);
	j->ssidLen = 8;
	memcpy(j->bssid, bssid, sizeof(bssid));
	j->chan = chan;
	j->band = band;
}

static void
testChanspec(void)
{

	CHECK(cywfmWlChanspec(1, CYWFM_WL_BAND_2G) == 0x1001);
	CHECK(cywfmWlChanspec(13, CYWFM_WL_BAND_2G) == 0x100d);
	CHECK(cywfmWlChanspec(36, CYWFM_WL_BAND_5G) == 0xd024);
	CHECK(cywfmWlChanspec(165, CYWFM_WL_BAND_5G) == 0xd0a5);
}

static void
testJoin(void)
{
	uint8_t buf[CYWFM_WL_JOIN_LEN + 4];
	struct cywfmWlJoin j;
	size_t len = 0;

	setJoin(&j, 36, CYWFM_WL_BAND_5G);
	CHECK(cywfmWlJoinParams(&j, buf, CYWFM_WL_JOIN_LEN - 1, &len) ==
	    CYWFM_WL_NO_ROOM);
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmWlJoinParams(&j, buf, sizeof(buf), &len) == CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_JOIN_LEN);
	CHECK(getLe32(buf) == 8);
	CHECK(memcmp(buf + 4, "test-net", 8) == 0);
	CHECK(zero(buf, 12, 36));
	CHECK(buf[36] == 0xff && zero(buf, 37, 40));
	CHECK(getLe32(buf + 40) == 16);
	CHECK(getLe32(buf + 44) == 320);
	CHECK(getLe32(buf + 48) == 400);
	CHECK(getLe32(buf + 52) == 0xffffffffu);
	CHECK(memcmp(buf + 56, bssid, 6) == 0);
	CHECK(zero(buf, 62, 64));
	CHECK(getLe32(buf + 64) == 1);
	CHECK(getLe16(buf + 68) == 0xd024);
	CHECK(zero(buf, 70, 72));
	CHECK(buf[72] == 0x55);

	/* Any channel: default dwell times, no chanspec. */
	setJoin(&j, 0, CYWFM_WL_BAND_2G);
	CHECK(cywfmWlJoinParams(&j, buf, sizeof(buf), &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf + 40) == 0xffffffffu);
	CHECK(getLe32(buf + 44) == 0xffffffffu);
	CHECK(getLe32(buf + 48) == 0xffffffffu);
	CHECK(zero(buf, 64, 72));

	/* SSID bounds. */
	j.ssidLen = 0;
	CHECK(cywfmWlJoinParams(&j, buf, sizeof(buf), &len) ==
	    CYWFM_WL_BAD_SSID);
	j.ssidLen = CYWFM_WL_SSID_MAX + 1;
	CHECK(cywfmWlJoinParams(&j, buf, sizeof(buf), &len) ==
	    CYWFM_WL_BAD_SSID);
	j.ssidLen = CYWFM_WL_SSID_MAX;
	CHECK(cywfmWlJoinParams(&j, buf, sizeof(buf), &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == CYWFM_WL_SSID_MAX);
}

static void
testSsidJoin(void)
{
	uint8_t buf[CYWFM_WL_SSIDJOIN_LEN + 4];
	struct cywfmWlJoin j;
	size_t len = 0;

	setJoin(&j, 6, CYWFM_WL_BAND_2G);
	CHECK(cywfmWlSsidJoinParams(&j, buf, CYWFM_WL_SSIDJOIN_LEN - 1,
	    &len) == CYWFM_WL_NO_ROOM);
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmWlSsidJoinParams(&j, buf, sizeof(buf), &len) ==
	    CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_SSIDJOIN_LEN);
	CHECK(getLe32(buf) == 8);
	CHECK(memcmp(buf + 4, "test-net", 8) == 0);
	CHECK(memcmp(buf + 36, bssid, 6) == 0);
	CHECK(zero(buf, 42, 44));
	CHECK(getLe32(buf + 44) == 1);
	CHECK(getLe16(buf + 48) == 0x1006);
	CHECK(zero(buf, 50, 52));
	CHECK(buf[52] == 0x55);
	j.ssidLen = 0;
	CHECK(cywfmWlSsidJoinParams(&j, buf, sizeof(buf), &len) ==
	    CYWFM_WL_BAD_SSID);
}

static void
testSecOf(void)
{

	CHECK(cywfmWlSecOf(false, false, false) == CYWFM_WL_SEC_OPEN);
	CHECK(cywfmWlSecOf(false, true, true) == CYWFM_WL_SEC_OPEN);
	CHECK(cywfmWlSecOf(true, false, false) == CYWFM_WL_SEC_WEP);
	CHECK(cywfmWlSecOf(true, true, false) == CYWFM_WL_SEC_WPA);
	CHECK(cywfmWlSecOf(true, false, true) == CYWFM_WL_SEC_WPA2);
	CHECK(cywfmWlSecOf(true, true, true) == CYWFM_WL_SEC_WPA2);
}

static void
testSecurity(void)
{
	struct cywfmWlSecSet set;

	memset(&set, 0x55, sizeof(set));
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_OPEN, CYWFM_WL_AUTH_OPEN, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 0 && set.wpaAuth == 0 && set.auth == 0 &&
	    !set.handshake);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WPA, CYWFM_WL_AUTH_OPEN, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 6 && set.wpaAuth == 0x04 && set.auth == 0 &&
	    set.handshake);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WPA2, CYWFM_WL_AUTH_OPEN, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 6 && set.wpaAuth == 0x80 && set.auth == 0 &&
	    set.handshake);

	/* Shared key needs WEP: a WPA or open join stays open system. */
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WPA2, CYWFM_WL_AUTH_SHARED,
	    &set) == CYWFM_WL_OK && set.auth == 0);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_OPEN, CYWFM_WL_AUTH_AUTO, &set) ==
	    CYWFM_WL_OK && set.auth == 0);

	/* Static WEP: wsec 1, no WPA, the authentication type as given. */
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WEP, CYWFM_WL_AUTH_OPEN, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 1 && set.wpaAuth == 0 && set.auth == 0 &&
	    !set.handshake);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WEP, CYWFM_WL_AUTH_SHARED, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 1 && set.wpaAuth == 0 && set.auth == 1);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WEP, CYWFM_WL_AUTH_AUTO, &set) ==
	    CYWFM_WL_OK);
	CHECK(set.wsec == 1 && set.auth == 2);
	CHECK(cywfmWlSecurity(CYWFM_WL_SEC_WEP, (enum cywfmWlAuth)3, &set) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlSecurity((enum cywfmWlSec)9, CYWFM_WL_AUTH_OPEN, &set) ==
	    CYWFM_WL_UNSUPPORTED);
}

static void
testIe(void)
{
	/* RSN: version 1, CCMP group and pairwise, PSK, then a WPA one. */
	static const uint8_t rsn[] = {
		48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
		1, 0, 0x00, 0x0f, 0xac, 2, 0, 0, 221, 1, 0
	};
	static const uint8_t wpa[] = { 221, 4, 0x00, 0x50, 0xf2, 1 };
	static const uint8_t other[] = { 0, 2, 'a', 'b' };
	size_t len = 0;

	CHECK(cywfmWlIe(true, rsn, sizeof(rsn), &len) == CYWFM_WL_OK);
	CHECK(len == 22);
	CHECK(cywfmWlIe(true, wpa, sizeof(wpa), &len) == CYWFM_WL_OK);
	CHECK(len == 6);
	CHECK(cywfmWlIe(true, rsn, 1, &len) == CYWFM_WL_BAD_IE);
	CHECK(cywfmWlIe(true, rsn, 21, &len) == CYWFM_WL_BAD_IE);
	CHECK(cywfmWlIe(true, other, sizeof(other), &len) == CYWFM_WL_BAD_IE);
	/*
	 * A join without a handshake (open, WEP) sends an empty element,
	 * whatever net80211 holds, so the firmware's element of an earlier
	 * WPA join is cleared (run ap4: a WEP join carried it).
	 */
	len = 99;
	CHECK(cywfmWlIe(false, wpa, sizeof(wpa), &len) == CYWFM_WL_OK);
	CHECK(len == 0);
	len = 99;
	CHECK(cywfmWlIe(false, other, 0, &len) == CYWFM_WL_OK);
	CHECK(len == 0);
}

/* An RSN element: CCMP group and pairwise, one AKM, capabilities. */
static size_t
rsnIe(uint8_t *ie, uint8_t akm, uint16_t caps)
{
	static const uint8_t head[] = {
		48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
		1, 0, 0x00, 0x0f, 0xac, 2, 0, 0
	};

	memcpy(ie, head, sizeof(head));
	ie[19] = akm;
	ie[20] = (uint8_t)caps;
	ie[21] = (uint8_t)(caps >> 8);
	return (sizeof(head));
}

static void
testRsnSecurity(void)
{
	uint8_t ie[64];
	uint32_t wpa = 99, mfp = 99;
	size_t len;

	/* WPA2-PSK without 802.11w: what every join sent before. */
	len = rsnIe(ie, 2, 0);
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA2_PSK && mfp == CYWFM_WL_MFP_NONE);
	/* 802.11w capable, then required; PSK-SHA256. */
	len = rsnIe(ie, 2, 0x0080);
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == 0x80 && mfp == CYWFM_WL_MFP_CAPABLE);
	len = rsnIe(ie, 6, 0x00c0);
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == 0x8000 && mfp == CYWFM_WL_MFP_REQUIRED);
	/* The SAE AKMs are refused. */
	len = rsnIe(ie, 8, 0x00c0);
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	ie[19] = 9;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	ie[19] = 24;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	ie[19] = 25;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	/* An AKM of another OUI is not SAE: WPA2 values, as before. */
	len = rsnIe(ie, 8, 0);
	ie[16] = 0x00;
	ie[17] = 0x50;
	ie[18] = 0xf2;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == 0x80 && mfp == 0);
	/* Two pairwise ciphers, two AKMs: the first AKM counts. */
	{
		static const uint8_t two[] = {
			48, 30, 1, 0, 0x00, 0x0f, 0xac, 4,
			2, 0, 0x00, 0x0f, 0xac, 4, 0x00, 0x0f, 0xac, 2,
			2, 0, 0x00, 0x0f, 0xac, 6, 0x00, 0x0f, 0xac, 8,
			0x80, 0, 0, 0
		};

		CHECK(cywfmWlRsnSecurity(two, sizeof(two), false, &wpa, &mfp) ==
		    CYWFM_WL_OK);
		CHECK(wpa == 0x8000 && mfp == CYWFM_WL_MFP_CAPABLE);
	}
	/* Fields left out at the end take their defaults. */
	len = rsnIe(ie, 2, 0x00c0);
	ie[1] = 18;		/* no capabilities */
	CHECK(cywfmWlRsnSecurity(ie, 20, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == 0x80 && mfp == 0);
	ie[1] = 12;		/* no AKM: 802.1X */
	CHECK(cywfmWlRsnSecurity(ie, 14, false, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == 0x80 && mfp == 0);
	ie[1] = 6;		/* no pairwise list */
	CHECK(cywfmWlRsnSecurity(ie, 8, false, &wpa, &mfp) == CYWFM_WL_OK);
	ie[1] = 2;		/* version only */
	CHECK(cywfmWlRsnSecurity(ie, 4, false, &wpa, &mfp) == CYWFM_WL_OK);
	/* A field cut in the middle. */
	ie[1] = 19;
	CHECK(cywfmWlRsnSecurity(ie, 21, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 17;
	CHECK(cywfmWlRsnSecurity(ie, 19, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 13;
	CHECK(cywfmWlRsnSecurity(ie, 15, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 11;
	CHECK(cywfmWlRsnSecurity(ie, 13, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 7;
	CHECK(cywfmWlRsnSecurity(ie, 9, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 4;
	CHECK(cywfmWlRsnSecurity(ie, 6, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[1] = 1;
	CHECK(cywfmWlRsnSecurity(ie, 3, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	/* No AKM in a present AKM list; wrong version; other element. */
	len = rsnIe(ie, 2, 0);
	ie[14] = 0;
	ie[1] = 14;
	CHECK(cywfmWlRsnSecurity(ie, 16, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	len = rsnIe(ie, 2, 0);
	ie[2] = 2;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[2] = 1;
	ie[0] = 221;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	ie[0] = 48;
	CHECK(cywfmWlRsnSecurity(ie, 1, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	CHECK(cywfmWlRsnSecurity(ie, len - 1, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
	/* A pairwise count larger than the element. */
	ie[8] = 9;
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) == CYWFM_WL_BAD_IE);
}

/* SAE allowed: AKM 8 gives wpa_auth 0x40000, the others stay refused. */
static void
testRsnSae(void)
{
	uint8_t ie[64];
	uint32_t wpa = 99, mfp = 99;
	size_t len;

	_Static_assert(CYWFM_WL_WPA_SAE == 0x40000, "wpa_auth of SAE");
	_Static_assert(CYWFM_WL_AUTH_SAE == 3, "authentication type of SAE");
	len = rsnIe(ie, 8, 0x00c0);
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA_SAE && mfp == CYWFM_WL_MFP_REQUIRED);
	len = rsnIe(ie, 8, 0x0080);
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA_SAE && mfp == CYWFM_WL_MFP_CAPABLE);
	len = rsnIe(ie, 8, 0);
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA_SAE && mfp == CYWFM_WL_MFP_NONE);
	/* FT over SAE, SAE-EXT-KEY and its FT variant stay refused. */
	ie[19] = 9;
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	ie[19] = 24;
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	ie[19] = 25;
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	/* The other AKMs are as without it. */
	len = rsnIe(ie, 2, 0x0080);
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA2_PSK && mfp == CYWFM_WL_MFP_CAPABLE);
	len = rsnIe(ie, 6, 0x00c0);
	CHECK(cywfmWlRsnSecurity(ie, len, true, &wpa, &mfp) == CYWFM_WL_OK);
	CHECK(wpa == CYWFM_WL_WPA2_PSK_SHA256);
	/* Not allowed: the refusal stays. */
	len = rsnIe(ie, 8, 0x00c0);
	CHECK(cywfmWlRsnSecurity(ie, len, false, &wpa, &mfp) ==
	    CYWFM_WL_UNSUPPORTED);
	/* A damaged element is damaged either way. */
	CHECK(cywfmWlRsnSecurity(ie, len - 1, true, &wpa, &mfp) ==
	    CYWFM_WL_BAD_IE);
}

/* the AKM, the capabilities and where they sit. */
static void
testRsnFields(void)
{
	uint8_t ie[64];
	struct cywfmWlRsnFields f;
	size_t len;

	len = rsnIe(ie, 2, 0x000c);
	CHECK(cywfmWlRsnFields(ie, len, &f) == CYWFM_WL_OK);
	CHECK(f.akm == 2 && f.caps == 0x000c && f.capsOff == 20);
	/* No capabilities field: offset 0, capabilities 0. */
	ie[1] = 18;
	CHECK(cywfmWlRsnFields(ie, 20, &f) == CYWFM_WL_OK);
	CHECK(f.akm == 2 && f.caps == 0 && f.capsOff == 0);
	/* Version only: the default AKM. */
	ie[1] = 2;
	CHECK(cywfmWlRsnFields(ie, 4, &f) == CYWFM_WL_OK);
	CHECK(f.akm == 1 && f.capsOff == 0);
	/* An SAE element is read, not refused, here. */
	len = rsnIe(ie, 8, 0x00c0);
	CHECK(cywfmWlRsnFields(ie, len, &f) == CYWFM_WL_OK);
	CHECK(f.akm == 8 && f.caps == 0x00c0);
	/* Cut in the capabilities field; not an RSN element. */
	ie[1] = 19;
	CHECK(cywfmWlRsnFields(ie, 21, &f) == CYWFM_WL_BAD_IE);
	ie[1] = 20;
	ie[0] = 221;
	CHECK(cywfmWlRsnFields(ie, len, &f) == CYWFM_WL_BAD_IE);
}

static void
testKeys(void)
{
	uint8_t buf[CYWFM_WL_KEY_LEN + 4], key[CYWFM_WL_KEY_MAX];
	size_t len = 0, i;

	for (i = 0; i < sizeof(key); i++)
		key[i] = (uint8_t)(0xa0 + i);

	/* Pairwise AES key: index 0, peer address, no flags. */
	CHECK(cywfmWlKey(buf, CYWFM_WL_KEY_LEN - 1, 0, CYWFM_WL_ALGO_AES, key,
	    16, bssid, false, false, &len) == CYWFM_WL_NO_ROOM);
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, CYWFM_WL_ALGO_AES, key, 16,
	    bssid, true, false, &len) == CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_KEY_LEN);
	CHECK(getLe32(buf) == 0 && getLe32(buf + 4) == 16);
	CHECK(memcmp(buf + 8, key, 16) == 0);
	CHECK(zero(buf, 24, 112));
	CHECK(getLe32(buf + 112) == 4 && getLe32(buf + 116) == 0);
	CHECK(zero(buf, 120, 156));
	CHECK(memcmp(buf + 156, bssid, 6) == 0);
	CHECK(zero(buf, 162, 164));
	CHECK(buf[164] == 0x55);

	/* Group TKIP key: index 2, primary, MIC halves swapped. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 2, CYWFM_WL_ALGO_TKIP, key, 32,
	    NULL, true, false, &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == 2 && getLe32(buf + 4) == 32);
	CHECK(memcmp(buf + 8, key, 16) == 0);
	CHECK(memcmp(buf + 24, key + 24, 8) == 0);
	CHECK(memcmp(buf + 32, key + 16, 8) == 0);
	CHECK(getLe32(buf + 112) == 2 && getLe32(buf + 116) == 2);
	CHECK(zero(buf, 156, 164));

	/* an access point's TKIP keys keep the PTK order, no swap. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, CYWFM_WL_ALGO_TKIP, key, 32,
	    bssid, false, true, &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == 0 && getLe32(buf + 4) == 32);
	CHECK(memcmp(buf + 8, key, 32) == 0);
	CHECK(getLe32(buf + 112) == 2 && getLe32(buf + 116) == 0);
	CHECK(memcmp(buf + 156, bssid, 6) == 0);
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, CYWFM_WL_ALGO_TKIP, key, 32,
	    NULL, true, true, &len) == CYWFM_WL_OK);
	CHECK(memcmp(buf + 8, key, 32) == 0 && getLe32(buf + 116) == 2);
	/* The role changes nothing for AES-CCM. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, CYWFM_WL_ALGO_AES, key, 16,
	    NULL, true, true, &len) == CYWFM_WL_OK);
	CHECK(memcmp(buf + 8, key, 16) == 0 && zero(buf, 24, 112));

	/* Delete: algorithm off, no key bytes. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, CYWFM_WL_ALGO_OFF, NULL, 0,
	    NULL, true, false, &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == 1 && getLe32(buf + 4) == 0);
	CHECK(zero(buf, 8, 112) && getLe32(buf + 112) == 0);

	/* IGTK of 802.11w: index 4 or 5, AES-CCM, primary, no address. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 5, CYWFM_WL_ALGO_AES, key, 16,
	    NULL, true, false, &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == 5 && getLe32(buf + 4) == 16);
	CHECK(memcmp(buf + 8, key, 16) == 0 && zero(buf, 24, 112));
	CHECK(getLe32(buf + 112) == 4 && getLe32(buf + 116) == 2);
	CHECK(zero(buf, 120, 164));

	/* Wrong index or length. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 6, CYWFM_WL_ALGO_AES, key, 16,
	    NULL, true, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, CYWFM_WL_ALGO_AES, key, 32,
	    bssid, false, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, CYWFM_WL_ALGO_TKIP, key, 16,
	    bssid, false, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, (enum cywfmWlAlgo)5, key, 13,
	    bssid, false, false, &len) == CYWFM_WL_BAD_KEY);
}

static void
testWepKeys(void)
{
	/* Made-up keys, not from any network. */
	static const uint8_t wep40[CYWFM_WL_WEP40_LEN] = {
		0x01, 0x23, 0x45, 0x67, 0x89
	};
	static const uint8_t wep104[CYWFM_WL_WEP104_LEN] = {
		0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe, 0x01, 0x23,
		0x45, 0x67, 0x89
	};
	uint8_t buf[CYWFM_WL_KEY_LEN + 4];
	size_t len = 0;

	CHECK(cywfmWlWepAlgo(5) == CYWFM_WL_ALGO_WEP40);
	CHECK(cywfmWlWepAlgo(13) == CYWFM_WL_ALGO_WEP104);
	CHECK(cywfmWlWepAlgo(0) == CYWFM_WL_ALGO_WEP104);
	CHECK(cywfmWlWepAlgo(16) == CYWFM_WL_ALGO_WEP104);

	/* 40-bit transmit key in slot 0: algorithm 1, primary flag. */
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmWlKey(buf, sizeof(buf), 0, cywfmWlWepAlgo(5), wep40, 5,
	    NULL, true, false, &len) == CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_KEY_LEN);
	CHECK(getLe32(buf) == 0 && getLe32(buf + 4) == 5);
	CHECK(memcmp(buf + 8, wep40, 5) == 0 && zero(buf, 13, 112));
	CHECK(getLe32(buf + 112) == 1 && getLe32(buf + 116) == 2);
	CHECK(zero(buf, 120, 164) && buf[164] == 0x55);

	/* 104-bit key in slot 3, not the transmit key: no flags. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 3, cywfmWlWepAlgo(13), wep104, 13,
	    NULL, false, false, &len) == CYWFM_WL_OK);
	CHECK(getLe32(buf) == 3 && getLe32(buf + 4) == 13);
	CHECK(memcmp(buf + 8, wep104, 13) == 0 && zero(buf, 21, 112));
	CHECK(getLe32(buf + 112) == 3 && getLe32(buf + 116) == 0);
	CHECK(zero(buf, 120, 164));

	/* Wrong lengths: never a delete, always refused. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, cywfmWlWepAlgo(0), wep104, 0,
	    NULL, true, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, cywfmWlWepAlgo(16), wep104, 16,
	    NULL, true, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 1, CYWFM_WL_ALGO_WEP40, wep104, 13,
	    NULL, true, false, &len) == CYWFM_WL_BAD_KEY);
	CHECK(cywfmWlKey(buf, sizeof(buf), 4, CYWFM_WL_ALGO_WEP40, wep40, 5,
	    NULL, true, false, &len) == CYWFM_WL_BAD_KEY);	/* Indexes 4 and 5 are the 802.11w slots: no WEP key there. */
	CHECK(cywfmWlKey(buf, sizeof(buf), 5, CYWFM_WL_ALGO_WEP104, wep104,
	    13, NULL, true, false, &len) == CYWFM_WL_BAD_KEY);
}

static void
testScbVal(void)
{
	uint8_t buf[CYWFM_WL_SCBVAL_LEN];
	size_t len = 0;

	CHECK(cywfmWlScbVal(buf, sizeof(buf) - 1, 3, bssid, &len) ==
	    CYWFM_WL_NO_ROOM);
	memset(buf, 0xff, sizeof(buf));
	CHECK(cywfmWlScbVal(buf, sizeof(buf), 3, bssid, &len) == CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_SCBVAL_LEN);
	CHECK(len == 12);	/* sizeof(struct brcmf_scb_val_le) */
	CHECK(getLe32(buf) == 3 && memcmp(buf + 4, bssid, 6) == 0);
	CHECK(buf[10] == 0 && buf[11] == 0);	/* padding is zero */
}

static void
testMcastList(void)
{
	uint8_t addrs[2 * CYWFM_WL_ADDR_LEN] = {
		0x01, 0x00, 0x5e, 0x00, 0x00, 0x01,
		0x33, 0x33, 0x00, 0x00, 0x00, 0x01
	};
	uint8_t buf[CYWFM_WL_MCAST_LEN(CYWFM_WL_MCAST_MAX)];
	size_t len = 0;

	CHECK(cywfmWlMcastList(buf, CYWFM_WL_MCAST_LEN(2) - 1, addrs, 2,
	    &len) == CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlMcastList(buf, sizeof(buf), addrs,
	    CYWFM_WL_MCAST_MAX + 1, &len) == CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlMcastList(buf, sizeof(buf), addrs, 2, &len) ==
	    CYWFM_WL_OK);
	CHECK(len == CYWFM_WL_MCAST_LEN(2) && len == 16);
	CHECK(getLe32(buf) == 2 && memcmp(buf + 4, addrs, 12) == 0);
	/* An empty list is the count alone. */
	CHECK(cywfmWlMcastList(buf, sizeof(buf), NULL, 0, &len) ==
	    CYWFM_WL_OK);
	CHECK(len == 4 && getLe32(buf) == 0);
}

int
main(void)
{

	testChanspec();
	testJoin();
	testSsidJoin();
	testSecOf();
	testSecurity();
	testIe();
	testRsnSecurity();
	testRsnSae();
	testRsnFields();
	testKeys();
	testWepKeys();
	testScbVal();
	testMcastList();
	if (failures != 0) {
		printf("test_wlkey: %d failures\n", failures);
		return (1);
	}
	printf("test_wlkey: ok\n");
	return (0);
}
