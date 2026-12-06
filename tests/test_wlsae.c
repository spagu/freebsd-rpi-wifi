/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlsae.c and the ABI of
 * driver/cywfm_extauth.h: the size and offset of every structure, the
 * "cap" word match, the "event_msgs_ext" encoders, events 187 and 188,
 * the "mgmt_frame" and "auth_status" buffers, the state machine against
 * every state, the ring (order, full, wrap-around, EMSGSIZE).  SSIDs and
 * addresses are made-up constants.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_extauth.h"
#include "cywfm_wlsae.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* The ABI of the userland interface. */
_Static_assert(CYWFM_XA_RTM == 0xcf00, "rtm");
_Static_assert(CYWFM_XA_IOC_CAPS == 0xcf00, "caps");
_Static_assert(CYWFM_XA_IOC_RECV == 0xcf01, "recv");
_Static_assert(CYWFM_XA_IOC_TX == 0xcf02, "tx");
_Static_assert(CYWFM_XA_IOC_STATUS == 0xcf03, "status");
_Static_assert(CYWFM_XA_AKM_SAE == 0x000fac08, "akm");
_Static_assert(sizeof(struct cywfmXaNotify) == 8, "notify size");
_Static_assert(offsetof(struct cywfmXaNotify, version) == 0, "n version");
_Static_assert(offsetof(struct cywfmXaNotify, kind) == 1, "n kind");
_Static_assert(offsetof(struct cywfmXaNotify, seq) == 4, "n seq");
_Static_assert(sizeof(struct cywfmXaCaps) == 12, "caps size");
_Static_assert(offsetof(struct cywfmXaCaps, version) == 0, "c version");
_Static_assert(offsetof(struct cywfmXaCaps, flags) == 4, "c flags");
_Static_assert(offsetof(struct cywfmXaCaps, bodyMax) == 8, "c bodyMax");
_Static_assert(sizeof(struct cywfmXaRecord) == 56, "record size");
_Static_assert(offsetof(struct cywfmXaRecord, version) == 0, "r version");
_Static_assert(offsetof(struct cywfmXaRecord, kind) == 1, "r kind");
_Static_assert(offsetof(struct cywfmXaRecord, action) == 2, "r action");
_Static_assert(offsetof(struct cywfmXaRecord, ssidLen) == 3, "r ssidLen");
_Static_assert(offsetof(struct cywfmXaRecord, seq) == 4, "r seq");
_Static_assert(offsetof(struct cywfmXaRecord, len) == 8, "r len");
_Static_assert(offsetof(struct cywfmXaRecord, freq) == 10, "r freq");
_Static_assert(offsetof(struct cywfmXaRecord, akm) == 12, "r akm");
_Static_assert(offsetof(struct cywfmXaRecord, bssid) == 16, "r bssid");
_Static_assert(offsetof(struct cywfmXaRecord, ssid) == 24, "r ssid");
_Static_assert(sizeof(struct cywfmXaStatus) == 60, "status size");
_Static_assert(offsetof(struct cywfmXaStatus, version) == 0, "s version");
_Static_assert(offsetof(struct cywfmXaStatus, pmkidValid) == 1, "s valid");
_Static_assert(offsetof(struct cywfmXaStatus, status) == 2, "s status");
_Static_assert(offsetof(struct cywfmXaStatus, bssid) == 4, "s bssid");
_Static_assert(offsetof(struct cywfmXaStatus, ssidLen) == 10, "s ssidLen");
_Static_assert(offsetof(struct cywfmXaStatus, ssid) == 12, "s ssid");
_Static_assert(offsetof(struct cywfmXaStatus, pmkid) == 44, "s pmkid");
/* The notice fits an mbuf without a cluster (MLEN is at least 100). */
_Static_assert(sizeof(struct cywfmXaNotify) < 100, "notice and MLEN");
_Static_assert(CYWFM_WL_SAE_RECORD_MAX == 56 + 24 + 1024, "record max");

static const uint8_t bssid[CYWFM_XA_ADDR_LEN] = {
	0x02, 0x11, 0x22, 0x33, 0x44, 0x55
};
static const uint8_t other[CYWFM_XA_ADDR_LEN] = {
	0x02, 0x11, 0x22, 0x33, 0x44, 0x56
};
static const uint8_t zeroAddr[CYWFM_XA_ADDR_LEN];
static const uint8_t ssid[] = { 't', 'e', 's', 't', 'n', 'e', 't' };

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

/*
 * An Authentication frame at buf: 24-byte header from bssid (address 1
 * is the station, 2 and 3 the BSSID), algorithm 3, sequence 1, status
 * 0, then body bytes of 0x40 + i up to bodyLen in all (at least 6).
 */
static size_t
mkFrame(uint8_t *buf, const uint8_t *from, size_t bodyLen)
{
	size_t i;

	memset(buf, 0, 30);
	buf[0] = 0xb0;
	memcpy(buf + 4, other, 6);	/* address 1: the station */
	memcpy(buf + 10, from, 6);
	memcpy(buf + 16, from, 6);
	buf[24] = 3;
	buf[26] = 1;
	buf[28] = 0;
	buf[29] = 0;
	for (i = 6; i < bodyLen; i++)
		buf[24 + i] = (uint8_t)(0x40 + i);
	return (24 + bodyLen);
}

/* The frame of mkFrame() at off in an event's data, junk before it. */
static size_t
mkEvData(uint8_t *buf, size_t off, size_t bodyLen)
{

	memset(buf, 0xee, off);
	return (off + mkFrame(buf + off, bssid, bodyLen));
}

static void
testCapHas(void)
{
	static const uint8_t pad[] = { 's', 'a', 'e', '_', 'e', 'x', 't', 0,
	    0, 0 };
	const char *w = CYWFM_WL_SAE_CAP_WORD;
	const char *t;

	CHECK(strcmp(w, "sae_ext") == 0);
	t = "sae_ext sae extsae";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "ampdu sae_ext extsae";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "ampdu extsae sae_ext";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "sae_ext";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	/* extsae is neither sae nor sae_ext. */
	t = "ampdu extsae sae";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), "sae_ext"));
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), "sae"));
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), "extsae"));
	t = "ampdu sae_extra";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "ampdu xsae_ext";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "sae_ex";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	/* No terminating NUL: the length ends the text. */
	t = "ampdu sae_ext";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, 13, w));
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, 12, w));
	/* A NUL ends it too; the buffer of a read is zero-padded. */
	CHECK(cywfmWlSaeCapHas(pad, sizeof(pad), w));
	t = "a\0sae_ext";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, 9, w));
	/* Empty text, empty word. */
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)"", 0, w));
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)"x", 1, ""));
	/* Same length, other letters; spaces up to the end of the text. */
	t = "ampdu sae_exx";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	t = "ampdu   ";
	CHECK(!cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
	/* Runs of spaces. */
	t = "  ampdu   sae_ext  ";
	CHECK(cywfmWlSaeCapHas((const uint8_t *)t, strlen(t), w));
}

static void
testGate(void)
{

	CHECK(cywfmWlSaeGate(false, true, true) == CYWFM_WL_SAE_GATE_OFF);
	CHECK(cywfmWlSaeGate(true, false, true) ==
	    CYWFM_WL_SAE_GATE_NEEDS_MFP);
	CHECK(cywfmWlSaeGate(true, true, false) == CYWFM_WL_SAE_GATE_NO_ROUTE);
	CHECK(cywfmWlSaeGate(true, true, true) == CYWFM_WL_SAE_GATE_ON);
	CHECK(strstr(cywfmWlSaeGateName(CYWFM_WL_SAE_GATE_NEEDS_MFP),
	    "hw.cywfm.mfp=1") != NULL);
	CHECK(strstr(cywfmWlSaeGateName(CYWFM_WL_SAE_GATE_NO_ROUTE),
	    "no firmware route") != NULL);
	CHECK(cywfmWlSaeGateName(CYWFM_WL_SAE_GATE_OFF)[0] != '\0');
	CHECK(cywfmWlSaeGateName(CYWFM_WL_SAE_GATE_ON)[0] != '\0');
	CHECK(cywfmWlSaeGateName((enum cywfmWlSaeGate)99)[0] != '\0');
}

static void
testEmx(void)
{
	uint8_t buf[40], ans[40];
	size_t len, i;

	/* The get input: version 1, command 0, length 24, answer 24. */
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlSaeEmxGet(buf, 4, &len) == CYWFM_WL_SAE_OK);
	CHECK(len == 4);
	CHECK(buf[0] == 1 && buf[1] == 0 && buf[2] == 24 && buf[3] == 24);
	CHECK(buf[4] == 0xaa);
	CHECK(cywfmWlSaeEmxGet(buf, 3, &len) == CYWFM_WL_SAE_NO_ROOM);

	/* The set: the mask read, byte 23 gets bits 3, 4 and 5. */
	memset(ans, 0, sizeof(ans));
	ans[0] = 1;
	ans[2] = 24;
	ans[3] = 24;
	for (i = 0; i < 24; i++)
		ans[4 + i] = (uint8_t)(i == 23 ? 0x01 : 0x10 + i);
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlSaeEmxSet(ans, 28, buf, 28, &len) == CYWFM_WL_SAE_OK);
	CHECK(len == 28);
	CHECK(buf[0] == 1 && buf[1] == 3 && buf[2] == 24 && buf[3] == 0);
	for (i = 0; i < 23; i++)
		CHECK(buf[4 + i] == 0x10 + i);
	CHECK(buf[4 + 23] == 0x39);
	CHECK(buf[28] == 0xaa);
	/* The bits sit at 187 = 23 * 8 + 3, 188 and 189. */
	_Static_assert(CYWFM_E_EXT_AUTH_REQ == 23 * 8 + 3, "187");
	_Static_assert(CYWFM_E_EXT_AUTH_FRAME == 23 * 8 + 4, "188");
	_Static_assert(CYWFM_E_EXT_AUTH_TXSTAT == 23 * 8 + 5, "189");
	/* Bits already set stay, an all-zero mask gets exactly 0x38. */
	memset(ans + 4, 0, 24);
	CHECK(cywfmWlSaeEmxSet(ans, 40, buf, 28, &len) == CYWFM_WL_SAE_OK);
	CHECK(buf[27] == 0x38 && zero(buf, 4, 27));
	/* A buffer too small, an answer too short. */
	CHECK(cywfmWlSaeEmxSet(ans, 28, buf, 27, &len) == CYWFM_WL_SAE_NO_ROOM);
	CHECK(cywfmWlSaeEmxSet(ans, 27, buf, 28, &len) ==
	    CYWFM_WL_SAE_BAD_ANSWER);
}

static void
testReqDecode(void)
{
	struct cywfmWlSaeReq r;
	uint8_t d[80];

	memset(&r, 0xff, sizeof(r));
	cywfmWlSaeReqDecode(NULL, 0, &r);
	CHECK(r.action == CYWFM_XA_ACT_START && r.ssidLen == 0);
	memset(d, 0, sizeof(d));
	d[0] = 2;
	d[8] = 4;
	memcpy(d + 12, "abcd", 4);
	/* Under 60 bytes: start, nothing else read. */
	cywfmWlSaeReqDecode(d, 59, &r);
	CHECK(r.action == CYWFM_XA_ACT_START && r.ssidLen == 0);
	/* 60 bytes: flags 2 abort, the SSID. */
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.action == CYWFM_XA_ACT_ABORT && r.ssidLen == 4);
	CHECK(memcmp(r.ssid, "abcd", 4) == 0);
	CHECK(zero(r.ssid, 4, sizeof(r.ssid)));
	/* Flags 1, 0 and 7 and more data: start. */
	d[0] = 1;
	cywfmWlSaeReqDecode(d, 80, &r);
	CHECK(r.action == CYWFM_XA_ACT_START && r.ssidLen == 4);
	d[0] = 0;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.action == CYWFM_XA_ACT_START);
	d[0] = 7;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.action == CYWFM_XA_ACT_START);
	/* Flags are 16 bits: byte 1 alone does not make an abort. */
	d[0] = 0;
	d[1] = 2;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.action == CYWFM_XA_ACT_START);
	/* SSID length 32 is read, 33 and 0 are not. */
	d[1] = 0;
	d[8] = 32;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.ssidLen == 32);
	d[8] = 33;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.ssidLen == 0 && zero(r.ssid, 0, sizeof(r.ssid)));
	d[8] = 0;
	d[9] = 0;
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.ssidLen == 0);
	d[9] = 1;			/* 256: the length is 32 bits */
	cywfmWlSaeReqDecode(d, 60, &r);
	CHECK(r.ssidLen == 0);
}

static void
testFrameFind(void)
{
	uint8_t d[1200];
	size_t len, off;

	/* At 0, behind a header, at the last even offset. */
	len = mkEvData(d, 0, 6);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 0);
	len = mkEvData(d, 12, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 12);
	len = mkEvData(d, 64, 6);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 64);
	/* An odd offset and one past 64 are not tried. */
	len = mkEvData(d, 13, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 66, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	/* Frame control, algorithm, address 2, address 3. */
	len = mkEvData(d, 8, 40);
	d[8] = 0xb1;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 8, 40);
	d[9] = 0x08;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 8, 40);
	d[8 + 24] = 1;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 8, 40);
	d[8 + 25] = 1;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 8, 40);
	d[8 + 10 + 5] ^= 1;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	len = mkEvData(d, 8, 40);
	d[8 + 16 + 5] ^= 1;
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	/* The BSSID asked for is another one. */
	len = mkEvData(d, 8, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, other, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	/* A truncated body: 30 bytes of frame are the least. */
	len = mkEvData(d, 8, 6);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_FOUND);
	CHECK(cywfmWlSaeFrameFind(d, len - 1, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	CHECK(cywfmWlSaeFrameFind(d, 3, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	CHECK(cywfmWlSaeFrameFind(d, 0, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	/* The body limit: 1024 passes, 1025 is too big. */
	len = mkEvData(d, 4, 1024);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 4);
	len = mkEvData(d, 4, 1025);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, false, 0, &off) ==
	    CYWFM_WL_SAE_TOO_BIG);
	/* A known offset is the only one tried. */
	len = mkEvData(d, 12, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, 12, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 12);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, 14, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, 0, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, len, &off) ==
	    CYWFM_WL_SAE_NOT_FOUND);
	/* A known offset beyond the scan limit is still tried. */
	len = mkEvData(d, 100, 40);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, 100, &off) ==
	    CYWFM_WL_SAE_FOUND && off == 100);
	len = mkEvData(d, 4, 1025);
	CHECK(cywfmWlSaeFrameFind(d, len, bssid, true, 4, &off) ==
	    CYWFM_WL_SAE_TOO_BIG);
}

static void
testTxCheck(void)
{
	uint8_t f[CYWFM_XA_FRAME_MAX + 8];
	size_t len;

	/* The frame of a send_mlme() call: address 1 is the BSSID. */
	len = mkFrame(f, bssid, 6);
	memcpy(f + 4, bssid, 6);
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_OK);
	CHECK(cywfmWlSaeTxCheck(f, len - 1, bssid) ==
	    CYWFM_WL_SAE_TXCHK_SHORT);
	CHECK(cywfmWlSaeTxCheck(f, 0, bssid) == CYWFM_WL_SAE_TXCHK_SHORT);
	len = mkFrame(f, bssid, 1024);
	memcpy(f + 4, bssid, 6);
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_OK);
	len = mkFrame(f, bssid, 1025);
	memcpy(f + 4, bssid, 6);
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_BIG);
	len = mkFrame(f, bssid, 40);
	memcpy(f + 4, bssid, 6);
	f[0] = 0xc0;			/* deauthentication */
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_NOT_AUTH);
	f[0] = 0xb0;
	f[1] = 0x40;			/* flags in the second byte count */
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_NOT_AUTH);
	f[1] = 0;
	f[4 + 5] ^= 1;
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_DEST);
	f[4 + 5] ^= 1;
	f[24] = 0;			/* open system */
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_ALG);
	f[24] = 3;
	f[25] = 1;
	CHECK(cywfmWlSaeTxCheck(f, len, bssid) == CYWFM_WL_SAE_TXCHK_ALG);
}

static void
testMgmtFrame(void)
{
	uint8_t f[200], buf[CYWFM_WL_SAE_MGMT_HDR + CYWFM_XA_BODY_MAX + 8];
	size_t len, outLen;
	uint8_t big[CYWFM_XA_FRAME_MAX + 8];

	len = mkFrame(f, bssid, 50);
	memcpy(f + 4, bssid, 6);
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlSaeMgmtFrame(buf, sizeof(buf), f, len, bssid, 6, 0x1234,
	    &outLen) == CYWFM_WL_SAE_OK);
	CHECK(outLen == 32 + 50);
	CHECK(getLe32(buf) == 0);			/* version */
	CHECK(getLe32(buf + 4) == CYWFM_WL_SAE_DWELL_MS);
	CHECK(getLe32(buf + 8) == 50);			/* body length */
	CHECK(getLe16(buf + 12) == 0x00b0);		/* frame control */
	CHECK(getLe16(buf + 14) == 6);			/* channel */
	CHECK(memcmp(buf + 16, bssid, 6) == 0);		/* destination */
	CHECK(memcmp(buf + 22, bssid, 6) == 0);		/* BSSID */
	CHECK(buf[28] == 0 && buf[29] == 0);
	CHECK(getLe16(buf + 30) == 0x1234);		/* packet id */
	/* The body without its 802.11 header. */
	CHECK(memcmp(buf + 32, f + 24, 50) == 0);
	CHECK(buf[32 + 50] == 0xaa);
	/* Destination from the frame, BSSID from the argument. */
	f[4 + 5] = 0x99;
	CHECK(cywfmWlSaeMgmtFrame(buf, sizeof(buf), f, len, other, 36, 1,
	    &outLen) == CYWFM_WL_SAE_OK);
	CHECK(buf[16 + 5] == 0x99 && memcmp(buf + 22, other, 6) == 0);
	CHECK(getLe16(buf + 14) == 36);
	/* No room: the header and body together. */
	CHECK(cywfmWlSaeMgmtFrame(buf, 32 + 49, f, len, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_NO_ROOM);
	CHECK(cywfmWlSaeMgmtFrame(buf, 32 + 50, f, len, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_OK);
	/* The largest frame fits the buffer of the limit. */
	len = mkFrame(big, bssid, 1024);
	CHECK(cywfmWlSaeMgmtFrame(buf, 32 + 1024, big, len, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_OK && outLen == 32 + 1024);
	/* Under a header, or a body over the limit, is no frame. */
	CHECK(cywfmWlSaeMgmtFrame(buf, sizeof(buf), f, 23, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_BAD_FRAME);
	CHECK(cywfmWlSaeMgmtFrame(buf, sizeof(buf), f, 24, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_OK && outLen == 32);
	len = mkFrame(big, bssid, 1025);
	CHECK(cywfmWlSaeMgmtFrame(buf, sizeof(buf), big, len, bssid, 6, 1,
	    &outLen) == CYWFM_WL_SAE_BAD_FRAME);
}

static void
testAuthStatus(void)
{
	uint8_t buf[64];
	uint8_t pmkid[16], longSsid[40];
	size_t len, i;

	for (i = 0; i < sizeof(pmkid); i++)
		pmkid[i] = (uint8_t)(0xa0 + i);
	memset(longSsid, 'z', sizeof(longSsid));
	/* Success, with a PMKID, exactly 60 bytes. */
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlSaeAuthStatus(buf, 60, true, bssid, ssid, sizeof(ssid),
	    pmkid, &len) == CYWFM_WL_SAE_OK);
	CHECK(len == 60);
	CHECK(getLe16(buf) == 4);
	CHECK(memcmp(buf + 2, bssid, 6) == 0);
	CHECK(getLe32(buf + 8) == sizeof(ssid));
	CHECK(memcmp(buf + 12, ssid, sizeof(ssid)) == 0);
	CHECK(zero(buf, 12 + sizeof(ssid), 44));
	CHECK(memcmp(buf + 44, pmkid, 16) == 0);
	CHECK(buf[60] == 0xaa);
	/* Fail, no PMKID: zeros. */
	CHECK(cywfmWlSaeAuthStatus(buf, 60, false, bssid, ssid, sizeof(ssid),
	    NULL, &len) == CYWFM_WL_SAE_OK);
	CHECK(getLe16(buf) == 3);
	CHECK(zero(buf, 44, 60));
	/* The SSID length is clamped to 32. */
	CHECK(cywfmWlSaeAuthStatus(buf, 60, false, bssid, longSsid, 40, NULL,
	    &len) == CYWFM_WL_SAE_OK);
	CHECK(getLe32(buf + 8) == 32);
	CHECK(memcmp(buf + 12, longSsid, 32) == 0);
	CHECK(zero(buf, 44, 60));
	/* An empty SSID. */
	CHECK(cywfmWlSaeAuthStatus(buf, 60, true, bssid, NULL, 0, NULL,
	    &len) == CYWFM_WL_SAE_OK);
	CHECK(getLe32(buf + 8) == 0 && zero(buf, 12, 60));
	/* No room. */
	CHECK(cywfmWlSaeAuthStatus(buf, 59, true, bssid, ssid, sizeof(ssid),
	    NULL, &len) == CYWFM_WL_SAE_NO_ROOM);
}

static void
testFreq(void)
{

	CHECK(cywfmWlSaeFreq(0) == 0);
	CHECK(cywfmWlSaeFreq(1) == 2412);
	CHECK(cywfmWlSaeFreq(6) == 2437);
	CHECK(cywfmWlSaeFreq(13) == 2472);
	CHECK(cywfmWlSaeFreq(14) == 2484);
	CHECK(cywfmWlSaeFreq(15) == 0);
	CHECK(cywfmWlSaeFreq(31) == 0);
	CHECK(cywfmWlSaeFreq(32) == 5160);
	CHECK(cywfmWlSaeFreq(36) == 5180);
	CHECK(cywfmWlSaeFreq(177) == 5885);
	CHECK(cywfmWlSaeFreq(178) == 0);
	CHECK(cywfmWlSaeFreq(255) == 0);
}

static void
testNotice(void)
{
	struct cywfmXaNotify n;

	memset(&n, 0xff, sizeof(n));
	cywfmWlSaeNotice(CYWFM_XA_KIND_FRAME, 77, &n);
	CHECK(n.version == CYWFM_XA_VERSION);
	CHECK(n.kind == CYWFM_XA_KIND_FRAME);
	CHECK(n.reserved == 0);
	CHECK(n.seq == 77);
}

/* A state machine armed for ssid and bssid on channel 6. */
static void
armed(struct cywfmWlSae *s)
{

	cywfmWlSaeReset(s);
	cywfmWlSaeArm(s, ssid, sizeof(ssid), bssid, 6);
}

static void
testReset(void)
{
	static struct cywfmWlSae s;

	memset(&s, 0xaa, sizeof(s));
	cywfmWlSaeReset(&s);
	CHECK(s.state == CYWFM_WL_SAE_IDLE);
	CHECK(s.count == 0 && s.head == 0 && !s.inFlight && !s.offKnown);
	CHECK(s.gen == 0 && s.seq == 0 && s.cnt.requests == 0);
	CHECK(zero((const uint8_t *)&s.ring[0], 0, sizeof(s.ring[0])));
}

static void
testRequest(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaNotify n;
	struct cywfmXaRecord r;
	uint8_t buf[CYWFM_WL_SAE_RECORD_MAX], d[60];
	size_t size;

	/* IDLE and the states that do not take it. */
	cywfmWlSaeReset(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_NOT_ACTIVE);
	CHECK(s.cnt.rxDropped == 1 && s.count == 0);
	CHECK(s.cnt.reqDropped == 1 && s.cnt.frameDropped == 0);
	armed(&s);
	s.state = CYWFM_WL_SAE_LEAVING;
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_NOT_ACTIVE);
	s.state = CYWFM_WL_SAE_DONE;
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_NOT_ACTIVE);
	CHECK(s.cnt.requests == 0);

	/* ARMED, no data: start; the record follows from the join. */
	armed(&s);
	CHECK(s.state == CYWFM_WL_SAE_ARMED);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.state == CYWFM_WL_SAE_ACTIVE && s.gen == 1);
	CHECK(s.cnt.requests == 1 && s.cnt.aborts == 0);
	CHECK(n.version == 1 && n.kind == CYWFM_XA_KIND_REQUEST && n.seq == 1);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	CHECK(size == sizeof(r));
	memcpy(&r, buf, sizeof(r));
	CHECK(r.version == 1 && r.kind == CYWFM_XA_KIND_REQUEST);
	CHECK(r.action == CYWFM_XA_ACT_START && r.seq == 1 && r.len == 0);
	CHECK(r.akm == CYWFM_XA_AKM_SAE && r.freq == 2437);
	CHECK(r.ssidLen == sizeof(ssid) && memcmp(r.ssid, ssid, r.ssidLen) == 0);
	CHECK(zero(r.ssid, r.ssidLen, sizeof(r.ssid)));
	CHECK(memcmp(r.bssid, bssid, 6) == 0);
	CHECK(zero(r.reserved, 0, sizeof(r.reserved)));
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_NONE);

	/* A repeated start: a new generation and record. */
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.state == CYWFM_WL_SAE_ACTIVE && s.gen == 2 && n.seq == 2);
	CHECK(s.cnt.requests == 2);

	/* The event's address is the BSSID; all zero keeps the armed one. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, other, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(memcmp(s.bssid, other, 6) == 0);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	memcpy(&r, buf, sizeof(r));
	CHECK(memcmp(r.bssid, other, 6) == 0);
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, zeroAddr, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(memcmp(s.bssid, bssid, 6) == 0);

	/* Event data: the SSID of the event, and the abort flag. */
	armed(&s);
	memset(d, 0, sizeof(d));
	d[8] = 3;
	memcpy(d + 12, "xyz", 3);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, d, 60, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	memcpy(&r, buf, sizeof(r));
	CHECK(r.ssidLen == 3 && memcmp(r.ssid, "xyz", 3) == 0);
	CHECK(r.action == CYWFM_XA_ACT_START);
	d[0] = 2;
	CHECK(cywfmWlSaeOnRequest(&s, bssid, d, 60, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.state == CYWFM_WL_SAE_ARMED && s.cnt.aborts == 1);
	CHECK(s.cnt.requests == 1 && n.kind == CYWFM_XA_KIND_REQUEST);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	memcpy(&r, buf, sizeof(r));
	CHECK(r.action == CYWFM_XA_ACT_ABORT);
	/* The abort comes in ARMED too, and an ACTIVE one goes back. */
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.state == CYWFM_WL_SAE_ACTIVE);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, d, 60, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.state == CYWFM_WL_SAE_ARMED);

	/* A channel the join did not have: no frequency. */
	cywfmWlSaeReset(&s);
	cywfmWlSaeArm(&s, ssid, sizeof(ssid), bssid, 0);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	memcpy(&r, buf, sizeof(r));
	CHECK(r.freq == 0);
	/* A join SSID longer than 32 bytes is clamped when armed. */
	cywfmWlSaeArm(&s, buf, 40, bssid, 36);
	CHECK(s.ssidLen == 32 && s.chan == 36);
}

static void
testRing(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaNotify n;
	struct cywfmXaRecord r;
	uint8_t buf[CYWFM_WL_SAE_RECORD_MAX];
	size_t size, i;

	armed(&s);
	/* Four fit, the fifth is dropped and counted. */
	for (i = 0; i < CYWFM_WL_SAE_RING; i++)
		CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
		    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_FULL);
	CHECK(s.cnt.rxDropped == 1 && s.count == CYWFM_WL_SAE_RING);
	CHECK(s.cnt.reqDropped == 1 && s.cnt.frameDropped == 0);
	CHECK(s.seq == 4);
	/* Oldest first. */
	for (i = 1; i <= CYWFM_WL_SAE_RING; i++) {
		CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
		    CYWFM_WL_SAE_RECV_OK);
		memcpy(&r, buf, sizeof(r));
		CHECK(r.seq == i);
	}
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_NONE);
	/* Wrap-around: head is at 0 again after four; move it. */
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	for (i = 0; i < 3; i++)
		CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
		    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(s.head == 2 && s.count == 4);
	for (i = 7; i <= 10; i++) {
		CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
		    CYWFM_WL_SAE_RECV_OK);
		memcpy(&r, buf, sizeof(r));
		CHECK(r.seq == i);
	}
	CHECK(s.count == 0);
	/* The record in the ring does not leak into the next: a frame. */
	armed(&s);
	CHECK(s.count == 0 && s.head == 0);
}

static void
testFrameEvent(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaNotify n;
	struct cywfmXaRecord r;
	uint8_t d[1200], buf[CYWFM_WL_SAE_RECORD_MAX], small[8];
	size_t len, size, i;

	armed(&s);
	len = mkEvData(d, 12, 40);
	/* Not before an external authentication is active. */
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_NOT_ACTIVE);
	CHECK(s.cnt.rxDropped == 1 && s.cnt.rx == 0);
	CHECK(s.cnt.frameDropped == 1 && s.cnt.reqDropped == 0);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	/* A frame behind a header: passed up, the offset is learned. */
	CHECK(!s.offKnown);
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_QUEUED);
	CHECK(n.kind == CYWFM_XA_KIND_FRAME && n.seq == s.seq);
	CHECK(s.cnt.rx == 1 && s.offKnown && s.off == 12);
	/* A smaller buffer than record and frame: EMSGSIZE, size given. */
	CHECK(cywfmWlSaeRecv(&s, small, sizeof(small), &size) ==
	    CYWFM_WL_SAE_RECV_SMALL);
	CHECK(size == sizeof(r) + 24 + 40);
	CHECK(cywfmWlSaeRecv(&s, buf, size - 1, &size) ==
	    CYWFM_WL_SAE_RECV_SMALL);
	CHECK(size == sizeof(r) + 24 + 40 && s.count == 1);
	CHECK(cywfmWlSaeRecv(&s, buf, size, &size) == CYWFM_WL_SAE_RECV_OK);
	CHECK(size == sizeof(r) + 24 + 40 && s.count == 0);
	memcpy(&r, buf, sizeof(r));
	CHECK(r.kind == CYWFM_XA_KIND_FRAME && r.len == 24 + 40);
	CHECK(r.action == 0 && r.freq == 2437);
	CHECK(memcmp(buf + sizeof(r), d + 12, 24 + 40) == 0);
	/* From now on only that offset: the same frame at 4 is not found. */
	len = mkEvData(d, 4, 40);
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_NO_MATCH);
	CHECK(s.cnt.rxDropped == 2 && s.cnt.frameDropped == 2);
	/* Too big. */
	cywfmWlSaeReset(&s);
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	len = mkEvData(d, 4, 1025);
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_TOO_BIG);
	CHECK(s.cnt.rxDropped == 1 && s.cnt.frameDropped == 1 && !s.offKnown);
	/* The largest frame passes whole. */
	len = mkEvData(d, 4, 1024);
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK && size == sizeof(r) + 24 + 1024);
	/* Ring full. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	len = mkEvData(d, 4, 40);
	for (i = 1; i < CYWFM_WL_SAE_RING; i++)
		CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) ==
		    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeOnFrame(&s, d, len, &n) == CYWFM_WL_SAE_RX_FULL);
	CHECK(s.cnt.rxDropped == 1 && s.cnt.frameDropped == 1);
	CHECK(s.cnt.reqDropped == 0);
}

/* An event dropped outside the state machine (another interface). */
static void
testDrop(void)
{
	static struct cywfmWlSae s;

	cywfmWlSaeReset(&s);
	cywfmWlSaeDrop(&s, false);
	CHECK(s.cnt.rxDropped == 1 && s.cnt.reqDropped == 1);
	CHECK(s.cnt.frameDropped == 0);
	cywfmWlSaeDrop(&s, true);
	CHECK(s.cnt.rxDropped == 2 && s.cnt.reqDropped == 1);
	CHECK(s.cnt.frameDropped == 1);
	CHECK(s.count == 0 && s.state == CYWFM_WL_SAE_IDLE);
}

static void
testStateName(void)
{

	CHECK(strcmp(cywfmWlSaeStateName(CYWFM_WL_SAE_IDLE), "IDLE") == 0);
	CHECK(strcmp(cywfmWlSaeStateName(CYWFM_WL_SAE_ARMED), "ARMED") == 0);
	CHECK(strcmp(cywfmWlSaeStateName(CYWFM_WL_SAE_ACTIVE), "ACTIVE") ==
	    0);
	CHECK(strcmp(cywfmWlSaeStateName(CYWFM_WL_SAE_LEAVING), "LEAVING") ==
	    0);
	CHECK(strcmp(cywfmWlSaeStateName(CYWFM_WL_SAE_DONE), "DONE") == 0);
	CHECK(strcmp(cywfmWlSaeStateName((enum cywfmWlSaeState)99),
	    "unknown") == 0);
}

static void
testTx(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaNotify n;
	uint8_t f[100], bs[6];
	unsigned chan;
	size_t len;

	len = mkFrame(f, bssid, 30);
	memcpy(f + 4, bssid, 6);
	armed(&s);
	/* Not active; the first check, before the country. */
	CHECK(cywfmWlSaeTxBegin(&s, false, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_NOT_ACTIVE);
	CHECK(s.cnt.txRefused == 1 && s.cnt.tx == 0 && !s.inFlight);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	/* No country write; before the frame check. */
	CHECK(cywfmWlSaeTxBegin(&s, false, f, 3, &chan, bs) ==
	    CYWFM_WL_SAE_TX_NO_COUNTRY);
	CHECK(s.cnt.txRefused == 2);
	/* A bad frame, before the in-flight check. */
	s.inFlight = true;
	CHECK(cywfmWlSaeTxBegin(&s, true, f, 3, &chan, bs) ==
	    CYWFM_WL_SAE_TX_BAD_FRAME);
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_BUSY);
	CHECK(s.cnt.txRefused == 4 && s.cnt.tx == 0);
	s.inFlight = false;
	/* The frame of another BSSID. */
	f[4] ^= 1;
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_BAD_FRAME);
	f[4] ^= 1;
	/* Accepted: in flight, channel and BSSID handed out. */
	chan = 0;
	memset(bs, 0, sizeof(bs));
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_OK);
	CHECK(s.inFlight && s.cnt.tx == 1 && s.cnt.txRefused == 5);
	CHECK(chan == 6 && memcmp(bs, bssid, 6) == 0);
	/* A second one while the first runs. */
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_BUSY);
	cywfmWlSaeTxEnd(&s);
	CHECK(!s.inFlight && s.state == CYWFM_WL_SAE_ACTIVE);
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_OK);
	cywfmWlSaeTxEnd(&s);
	/* Not in the states that follow ACTIVE. */
	s.state = CYWFM_WL_SAE_LEAVING;
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_NOT_ACTIVE);
	s.state = CYWFM_WL_SAE_DONE;
	CHECK(cywfmWlSaeTxBegin(&s, true, f, len, &chan, bs) ==
	    CYWFM_WL_SAE_TX_NOT_ACTIVE);
}

static void
mkStatus(struct cywfmXaStatus *st, uint16_t status, const uint8_t *addr)
{

	memset(st, 0, sizeof(*st));
	st->version = CYWFM_XA_VERSION;
	st->status = status;
	memcpy(st->bssid, addr, 6);
	st->ssidLen = sizeof(ssid);
	memcpy(st->ssid, ssid, sizeof(ssid));
}

static void
testStatus(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaStatus st;
	struct cywfmXaNotify n;
	uint8_t buf[CYWFM_WL_SAE_ASTAT_LEN];
	size_t len, i;

	armed(&s);
	mkStatus(&st, 0, bssid);
	/* Not active: no write. */
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_NOT_ACTIVE);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	/* Another BSSID. */
	mkStatus(&st, 0, other);
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_BAD_BSSID);
	/* Busy. */
	mkStatus(&st, 0, bssid);
	s.inFlight = true;
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_BUSY);
	s.inFlight = false;
	/* No room: nothing in flight afterwards. */
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, 59, &len) ==
	    CYWFM_WL_SAE_ST_NO_ROOM);
	CHECK(!s.inFlight && s.cnt.status == 0);
	/* Success without a PMKID: flags 4, zeros whatever pmkid holds. */
	for (i = 0; i < sizeof(st.pmkid); i++)
		st.pmkid[i] = 0x55;
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_OK);
	CHECK(len == 60 && s.inFlight && s.cnt.status == 1);
	CHECK(getLe16(buf) == 4 && memcmp(buf + 2, bssid, 6) == 0);
	CHECK(getLe32(buf + 8) == sizeof(ssid));
	CHECK(memcmp(buf + 12, ssid, sizeof(ssid)) == 0);
	CHECK(zero(buf, 44, 60));
	/* A write that failed leaves the state. */
	cywfmWlSaeStatusEnd(&s, true, 60);
	CHECK(!s.inFlight && s.state == CYWFM_WL_SAE_ACTIVE);
	/* With a PMKID, success: DONE. */
	st.pmkidValid = 1;
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_OK);
	CHECK(memcmp(buf + 44, st.pmkid, 16) == 0);
	cywfmWlSaeStatusEnd(&s, true, 0);
	CHECK(!s.inFlight && s.state == CYWFM_WL_SAE_DONE);
	/* Fail: flags 3, IDLE. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	mkStatus(&st, 1, bssid);
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_OK);
	CHECK(getLe16(buf) == 3);
	cywfmWlSaeStatusEnd(&s, false, 0);
	CHECK(s.state == CYWFM_WL_SAE_IDLE && !s.inFlight);
	/* A leave in between: the state stays LEAVING. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	mkStatus(&st, 0, bssid);
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_OK);
	CHECK(cywfmWlSaeLeaveBegin(&s));
	cywfmWlSaeStatusEnd(&s, true, 0);
	CHECK(s.state == CYWFM_WL_SAE_LEAVING && !s.inFlight);
	/* The SSID of the request is clamped when it is too long. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	mkStatus(&st, 0, bssid);
	st.ssidLen = 255;
	CHECK(cywfmWlSaeStatusBegin(&s, &st, buf, sizeof(buf), &len) ==
	    CYWFM_WL_SAE_ST_OK);
	CHECK(getLe32(buf + 8) == 32);
}

static void
testLeave(void)
{
	static struct cywfmWlSae s;
	struct cywfmXaNotify n;
	struct cywfmXaRecord r;
	uint8_t buf[CYWFM_WL_SAE_RECORD_MAX];
	size_t size, i;

	/* IDLE: nothing. */
	cywfmWlSaeReset(&s);
	CHECK(!cywfmWlSaeLeaveBegin(&s) && s.state == CYWFM_WL_SAE_IDLE);
	/* ARMED goes to IDLE with nothing to write. */
	armed(&s);
	CHECK(!cywfmWlSaeLeaveBegin(&s) && s.state == CYWFM_WL_SAE_IDLE);
	/* DONE likewise. */
	armed(&s);
	s.state = CYWFM_WL_SAE_DONE;
	CHECK(!cywfmWlSaeLeaveBegin(&s) && s.state == CYWFM_WL_SAE_IDLE);
	/* ACTIVE: LEAVING and a write is due; a second leave: none. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeLeaveBegin(&s) && s.state == CYWFM_WL_SAE_LEAVING);
	CHECK(!cywfmWlSaeLeaveBegin(&s) && s.state == CYWFM_WL_SAE_LEAVING);
	/* The end: IDLE and an abort record for userland. */
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	CHECK(cywfmWlSaeLeaveEnd(&s, &n));
	CHECK(s.state == CYWFM_WL_SAE_IDLE);
	CHECK(n.kind == CYWFM_XA_KIND_REQUEST && n.seq == s.seq);
	CHECK(cywfmWlSaeRecv(&s, buf, sizeof(buf), &size) ==
	    CYWFM_WL_SAE_RECV_OK);
	memcpy(&r, buf, sizeof(r));
	CHECK(r.kind == CYWFM_XA_KIND_REQUEST);
	CHECK(r.action == CYWFM_XA_ACT_ABORT && r.seq == n.seq);
	CHECK(memcmp(r.bssid, bssid, 6) == 0 && r.ssidLen == sizeof(ssid));
	CHECK(s.cnt.aborts == 0);
	/* A full ring: the state still ends, nothing is queued. */
	armed(&s);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	for (i = 1; i < CYWFM_WL_SAE_RING; i++)
		CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
		    CYWFM_WL_SAE_RX_QUEUED);
	CHECK(cywfmWlSaeLeaveBegin(&s));
	CHECK(!cywfmWlSaeLeaveEnd(&s, &n) && s.state == CYWFM_WL_SAE_IDLE);
	/* Arming again clears the ring, keeps the counters. */
	armed(&s);
	cywfmWlSaeReset(&s);
	cywfmWlSaeArm(&s, ssid, sizeof(ssid), bssid, 6);
	CHECK(cywfmWlSaeOnRequest(&s, bssid, NULL, 0, &n) ==
	    CYWFM_WL_SAE_RX_QUEUED);
	cywfmWlSaeArm(&s, ssid, sizeof(ssid), other, 1);
	CHECK(s.state == CYWFM_WL_SAE_ARMED && s.count == 0 && s.head == 0);
	CHECK(s.cnt.requests == 1 && s.gen == 1);
	CHECK(memcmp(s.bssid, other, 6) == 0 && s.chan == 1);
	/* A command in flight stays so across the arming. */
	s.inFlight = true;
	cywfmWlSaeArm(&s, ssid, sizeof(ssid), other, 1);
	CHECK(s.inFlight);
}

int
main(void)
{

	testCapHas();
	testGate();
	testEmx();
	testReqDecode();
	testFrameFind();
	testTxCheck();
	testMgmtFrame();
	testAuthStatus();
	testFreq();
	testNotice();
	testReset();
	testRequest();
	testRing();
	testFrameEvent();
	testDrop();
	testStateName();
	testTx();
	testStatus();
	testLeave();
	if (failures != 0) {
		printf("test_wlsae: %d failures\n", failures);
		return (1);
	}
	printf("test_wlsae: ok\n");
	return (0);
}
