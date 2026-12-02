/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_event.c: events built field by
 * field, the frames captured from the chip (fixtures/cyw43455-events.inc)
 * and malformed ones.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_event.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	PKT	(CYWFM_EVENT_BCDC_LEN + CYWFM_EVENT_PKT_LEN)
/* Broadcom header of an event built with no data offset. */
#define	BRCM(b)	((b) + CYWFM_EVENT_BCDC_LEN + CYWFM_EVENT_ETHER_LEN)

/* Captured frames (masked); see the file for where they come from. */
static const struct {
	size_t		len;
	uint8_t		data[700];
} captured[] = {
#include "fixtures/cyw43455-events.inc"
};

#define	NCAPTURED	(sizeof(captured) / sizeof(captured[0]))

static void
putBe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void
putBe32(uint8_t *p, uint32_t v)
{

	putBe16(p, (uint16_t)(v >> 16));
	putBe16(p + 2, (uint16_t)v);
}

/*
 * An event payload as the firmware sends it, with words words of BCDC
 * data offset; returns the payload length.
 */
static size_t
buildEvent(uint8_t *buf, uint8_t words, uint32_t type, uint32_t status,
    uint32_t dataLen, size_t extra)
{
	uint8_t *pkt, *brcm, *msg;
	size_t i;

	memset(buf, 0, PKT + words * 4 + dataLen + extra);
	buf[0] = 0x20;			/* version 2 */
	buf[2] = 0x01;			/* interface 1 */
	buf[3] = words;
	pkt = buf + CYWFM_EVENT_BCDC_LEN + words * 4;
	memset(pkt, 0xaa, 6);
	memset(pkt + 6, 0xbb, 6);
	putBe16(pkt + 12, CYWFM_EVENT_ETHERTYPE);
	brcm = pkt + CYWFM_EVENT_ETHER_LEN;
	putBe16(brcm, CYWFM_EVENT_SUBTYPE);
	putBe16(brcm + 2, (uint16_t)(CYWFM_EVENT_MSG_LEN + 6 + dataLen +
	    extra));
	brcm[5] = 0x00;
	brcm[6] = 0x10;
	brcm[7] = 0x18;
	putBe16(brcm + 8, CYWFM_EVENT_USR_SUBTYPE);
	msg = brcm + CYWFM_EVENT_BRCM_LEN;
	putBe16(msg, 2);
	putBe16(msg + 2, CYWFM_EVENT_FLAG_LINK);
	putBe32(msg + 4, type);
	putBe32(msg + 8, status);
	putBe32(msg + 12, 7);
	putBe32(msg + 16, 1);
	putBe32(msg + 20, dataLen);
	for (i = 0; i < 6; i++)
		msg[24 + i] = (uint8_t)(0x10 + i);
	memcpy(msg + 30, "wlan0", 5);
	msg[46] = 0;
	msg[47] = 3;
	for (i = 0; i < dataLen; i++)
		msg[CYWFM_EVENT_MSG_LEN + i] = (uint8_t)i;
	return (PKT + words * 4 + dataLen + extra);
}

static void
testParse(void)
{
	uint8_t buf[512];
	struct cywfmEvent ev;
	size_t len;

	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 4, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(ev.bcdcIf == 1 && ev.version == 2);
	CHECK(ev.flags == CYWFM_EVENT_FLAG_LINK);
	CHECK(ev.type == CYWFM_E_LINK && ev.status == 0 && ev.reason == 7);
	CHECK(ev.authType == 1 && ev.dataLen == 4);
	CHECK(ev.addr[0] == 0x10 && ev.addr[5] == 0x15);
	CHECK(ev.ifIdx == 0 && ev.bssIdx == 3);
	CHECK(ev.dataOff == PKT && buf[ev.dataOff + 3] == 3);

	/* Data offset of two words, trailing padding after the data. */
	len = buildEvent(buf, 2, CYWFM_E_ESCAN_RESULT, 8, 0, 6);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(ev.dataOff == PKT + 8 && ev.dataLen == 0);
	CHECK(ev.type == CYWFM_E_ESCAN_RESULT && ev.status == 8);
}

static void
testParseBad(void)
{
	uint8_t buf[512];
	struct cywfmEvent ev;
	size_t len;

	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 4, 0);
	CHECK(cywfmEventParse(buf, 3, &ev) == CYWFM_EVENT_SHORT);
	CHECK(cywfmEventParse(buf, PKT - 1, &ev) == CYWFM_EVENT_SHORT);
	/* Frame one byte short of the Broadcom length. */
	CHECK(cywfmEventParse(buf, len - 1, &ev) == CYWFM_EVENT_BAD_LEN);
	/* Broadcom length below the event message. */
	putBe16(BRCM(buf) + 2, 53);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_BAD_LEN);
	/* Data longer than the Broadcom length leaves room for. */
	putBe16(BRCM(buf) + 2, 57);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_BAD_LEN);
	/* A data length that would wrap. */
	putBe16(BRCM(buf) + 2, 58);
	putBe32(BRCM(buf) + CYWFM_EVENT_BRCM_LEN + 20, 0xffffffff);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_BAD_LEN);

	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 0, 0);
	buf[0] = 0x10;
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_BAD_VERSION);
	buf[0] = 0x20;
	buf[3] = 0xff;				/* offset past the frame */
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_BAD_OFFSET);
	buf[3] = 1;				/* offset leaves too little */
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_SHORT);
	buf[3] = 0;

	/* Each of the four identifying fields wrong in turn. */
	buf[CYWFM_EVENT_BCDC_LEN + 12] = 0x08;		/* IPv4 */
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_NOT_EVENT);
	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 0, 0);
	buf[CYWFM_EVENT_BCDC_LEN + CYWFM_EVENT_ETHER_LEN + 1] = 0x02;
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_NOT_EVENT);
	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 0, 0);
	buf[CYWFM_EVENT_BCDC_LEN + CYWFM_EVENT_ETHER_LEN + 7] = 0x19;
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_NOT_EVENT);
	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 0, 0);
	buf[CYWFM_EVENT_BCDC_LEN + CYWFM_EVENT_ETHER_LEN + 9] = 0x02;
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_NOT_EVENT);
}

/* The frames from the chip parse (their scan data: test_wlscan.c). */
static void
testCaptured(void)
{
	struct cywfmEvent ev;
	size_t i;

	CHECK(NCAPTURED == 4);
	for (i = 0; i < NCAPTURED; i++) {
		const uint8_t *f = captured[i].data;

		CHECK(cywfmEventParse(f, captured[i].len, &ev) ==
		    CYWFM_EVENT_OK);
		CHECK(ev.type == CYWFM_E_ESCAN_RESULT && ev.version == 2);
		CHECK(ev.dataOff == PKT);
		CHECK(ev.dataOff + ev.dataLen + 2 == captured[i].len);
		if (i == NCAPTURED - 1) {
			CHECK(ev.status == CYWFM_E_STATUS_SUCCESS);
			continue;
		}
		CHECK(ev.status == CYWFM_E_STATUS_PARTIAL);
		/* Cut short by one byte: the lengths no longer add up. */
		CHECK(cywfmEventParse(f, captured[i].len - 1, &ev) ==
		    CYWFM_EVENT_BAD_LEN);
	}
}

/* The 64 bytes of scan parameters at p, for any network, active. */
static void
checkScanBody(const uint8_t *p, size_t ssidLen, uint8_t scanType)
{
	size_t i;

	CHECK(p[0] == ssidLen && p[1] == 0 && p[2] == 0 && p[3] == 0);
	for (i = 4 + ssidLen; i < 36; i++)
		CHECK(p[i] == 0);
	for (i = 36; i < 42; i++)
		CHECK(p[i] == 0xff);
	CHECK(p[42] == 2 && p[43] == scanType);
	for (i = 44; i < 60; i++)
		CHECK(p[i] == 0xff);
}

static void
testEscanParams(void)
{
	uint8_t buf[CYWFM_ESCAN_PARAMS_MAX + 4];
	const uint8_t ssid[CYWFM_SSID_MAX + 1] = "home-net";
	struct cywfmEventScanReq req;
	size_t len, i;

	memset(&req, 0, sizeof(req));
	CHECK(cywfmEventEscanParams(buf, CYWFM_ESCAN_PARAMS_LEN - 1, 1, &req,
	    &len) == CYWFM_EVENT_NO_ROOM);
	req.ssid = ssid;
	req.ssidLen = CYWFM_SSID_MAX + 1;
	CHECK(cywfmEventEscanParams(buf, sizeof(buf), 1, &req, &len) ==
	    CYWFM_EVENT_BAD_LEN);
	memset(&req, 0, sizeof(req));
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmEventEscanParams(buf, sizeof(buf), 0x1234, &req, &len) ==
	    CYWFM_EVENT_OK);
	CHECK(len == CYWFM_ESCAN_PARAMS_LEN);
	CHECK(buf[0] == 1 && buf[1] == 0 && buf[2] == 0 && buf[3] == 0);
	CHECK(buf[4] == 1 && buf[5] == 0);
	CHECK(buf[6] == 0x34 && buf[7] == 0x12);
	checkScanBody(buf + 8, 0, 0);
	for (i = 68; i < 72; i++)
		CHECK(buf[i] == 0);
	CHECK(buf[72] == 0x55);		/* nothing written past the end */

	/* One network by name, passive; every channel fits 72 bytes. */
	req.ssid = ssid;
	req.ssidLen = 8;
	req.passive = true;
	CHECK(cywfmEventEscanParams(buf, CYWFM_ESCAN_PARAMS_LEN, 2, &req,
	    &len) == CYWFM_EVENT_OK);
	CHECK(memcmp(buf + 12, "home-net", 8) == 0);
	checkScanBody(buf + 8, 8, 1);
	req.ssidLen = CYWFM_SSID_MAX;
	req.passive = false;
	CHECK(cywfmEventEscanParams(buf, sizeof(buf), 3, &req, &len) ==
	    CYWFM_EVENT_OK);
}

/*
 * The probe burst of hw.cywfm.join_seq_burst: one channel, a probe
 * count and an active time; the chanspec follows the 64 bytes.
 */
static void
testEscanOneChannel(void)
{
	uint8_t buf[CYWFM_ESCAN_PARAMS_MAX + 4];
	const uint8_t ssid[] = "home-net";
	struct cywfmEventScanReq req;
	size_t len, i;

	memset(&req, 0, sizeof(req));
	req.ssid = ssid;
	req.ssidLen = 8;
	req.chanspec = 0x100b;		/* 2.4 GHz, 20 MHz, channel 11 */
	req.nprobes = 7;
	req.activeMs = 140;
	CHECK(cywfmEventEscanParams(buf, CYWFM_ESCAN_PARAMS_MAX - 1, 4, &req,
	    &len) == CYWFM_EVENT_NO_ROOM);
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmEventEscanParams(buf, sizeof(buf), 5, &req, &len) ==
	    CYWFM_EVENT_OK);
	CHECK(len == CYWFM_ESCAN_PARAMS_MAX);
	CHECK(buf[6] == 5 && buf[7] == 0);
	CHECK(memcmp(buf + 12, "home-net", 8) == 0);
	CHECK(buf[8 + 43] == 0);			/* active */
	CHECK(buf[8 + 44] == 7 && buf[8 + 45] == 0 && buf[8 + 46] == 0 &&
	    buf[8 + 47] == 0);				/* probes */
	CHECK(buf[8 + 48] == 140 && buf[8 + 49] == 0 && buf[8 + 50] == 0 &&
	    buf[8 + 51] == 0);				/* active ms */
	for (i = 52; i < 60; i++)			/* passive, home */
		CHECK(buf[8 + i] == 0xff);
	CHECK(buf[8 + 60] == 1 && buf[8 + 61] == 0 && buf[8 + 62] == 0 &&
	    buf[8 + 63] == 0);			/* one channel, no SSID list */
	CHECK(buf[72] == 0x0b && buf[73] == 0x10);
	CHECK(buf[74] == 0x55);

	/* A probe count alone keeps the firmware's active time. */
	req.activeMs = 0;
	req.chanspec = 0;
	CHECK(cywfmEventEscanParams(buf, sizeof(buf), 6, &req, &len) ==
	    CYWFM_EVENT_OK);
	CHECK(len == CYWFM_ESCAN_PARAMS_LEN);
	CHECK(buf[8 + 44] == 7);
	for (i = 48; i < 52; i++)
		CHECK(buf[8 + i] == 0xff);
	for (i = 60; i < 64; i++)
		CHECK(buf[8 + i] == 0);
}

static void
testAbortParams(void)
{
	uint8_t buf[CYWFM_SCAN_ABORT_LEN + 2];
	size_t len;

	CHECK(cywfmEventScanAbortParams(buf, CYWFM_SCAN_ABORT_LEN - 1, &len) ==
	    CYWFM_EVENT_NO_ROOM);
	memset(buf, 0x55, sizeof(buf));
	CHECK(cywfmEventScanAbortParams(buf, sizeof(buf), &len) ==
	    CYWFM_EVENT_OK);
	CHECK(len == CYWFM_SCAN_ABORT_LEN);
	checkScanBody(buf, 0, 0);
	CHECK(buf[60] == 1 && buf[61] == 0 && buf[62] == 0 && buf[63] == 0);
	CHECK(buf[64] == 0xff && buf[65] == 0xff);
	CHECK(buf[66] == 0x55);
}

static void
testMask(void)
{
	uint8_t mask[CYWFM_EVENT_MASK_LEN];

	memset(mask, 0, sizeof(mask));
	CHECK(cywfmEventMaskSet(mask, sizeof(mask), CYWFM_E_SET_SSID));
	CHECK(cywfmEventMaskSet(mask, sizeof(mask), CYWFM_E_LINK));
	CHECK(cywfmEventMaskSet(mask, sizeof(mask), CYWFM_E_ESCAN_RESULT));
	CHECK(cywfmEventMaskSet(mask, sizeof(mask), 143));
	CHECK(!cywfmEventMaskSet(mask, sizeof(mask), 144));
	CHECK(mask[0] == 0x01 && mask[2] == 0x01 && mask[8] == 0x20);
	CHECK(mask[17] == 0x80);
}

/* The access point events join the bits already set, nothing else. */
static void
testMaskAp(void)
{
	uint8_t mask[CYWFM_EVENT_MASK_LEN];
	size_t i;

	memset(mask, 0, sizeof(mask));
	CHECK(cywfmEventMaskSet(mask, sizeof(mask), CYWFM_E_LINK));
	CHECK(cywfmEventMaskAp(mask, sizeof(mask)));
	/* 4; 8, 10; 16 (kept), 23; 64, 65, 66; 80 (17: station mask). */
	CHECK(mask[0] == 0x10 && mask[1] == 0x05 && mask[2] == 0x81);
	CHECK(mask[8] == 0x07 && mask[10] == 0x01);
	for (i = 3; i < sizeof(mask); i++) {
		if (i != 8 && i != 10)
			CHECK(mask[i] == 0);
	}

	/* Too short for event 80: refused, nothing written. */
	memset(mask, 0, sizeof(mask));
	CHECK(!cywfmEventMaskAp(mask, 10));
	for (i = 0; i < sizeof(mask); i++)
		CHECK(mask[i] == 0);
	CHECK(cywfmEventMaskAp(mask, 11));
}

/* The request elements of the two association indications. */
static void
testStaIes(void)
{
	uint8_t buf[512];
	struct cywfmEvent ev;
	size_t len, iesLen;

	len = buildEvent(buf, 0, CYWFM_E_ASSOC_IND, 0, 40, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(ev.addr[0] == 0x10 && ev.addr[5] == 0x15);
	iesLen = 0;
	CHECK(cywfmEventStaIes(&ev, 40, &iesLen) && iesLen == 40);
	CHECK(buf[ev.dataOff] == 0 && buf[ev.dataOff + 39] == 39);
	/* Cut by the event queue: refused. */
	CHECK(!cywfmEventStaIes(&ev, 39, &iesLen));

	len = buildEvent(buf, 0, CYWFM_E_REASSOC_IND, 0, 0, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(cywfmEventStaIes(&ev, 0, &iesLen) && iesLen == 0);

	len = buildEvent(buf, 0, CYWFM_E_ASSOC, 0, 8, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(!cywfmEventStaIes(&ev, 8, &iesLen));
}

/* A Michael failure: group or pairwise by the flag, addresses. */
static void
testMic(void)
{
	static const uint8_t own[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	static const uint8_t src[6] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15 };
	uint8_t buf[512], *flags;
	struct cywfmEvent ev;
	struct cywfmEventMic mic;
	size_t len;

	/* Pairwise: buildEvent() sets flag LINK only, GROUP is clear. */
	len = buildEvent(buf, 0, CYWFM_E_MIC_ERROR, 0, 0, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	memset(&mic, 0xee, sizeof(mic));
	CHECK(cywfmEventMic(&ev, own, &mic));
	CHECK(!mic.group);
	CHECK(memcmp(mic.src, src, 6) == 0 && memcmp(mic.dst, own, 6) == 0);

	/* Group key: the destination is the broadcast address. */
	flags = BRCM(buf) + CYWFM_EVENT_BRCM_LEN + 2;
	putBe16(flags, CYWFM_EVENT_FLAG_GROUP | CYWFM_EVENT_FLAG_LINK);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(cywfmEventMic(&ev, own, &mic));
	CHECK(mic.group);
	CHECK(memcmp(mic.src, src, 6) == 0 && memcmp(mic.dst, bcast, 6) == 0);

	/* Flush flag (0x02) alone is not the group flag. */
	putBe16(flags, 0x0002);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	CHECK(cywfmEventMic(&ev, own, &mic) && !mic.group);

	/* Another event: refused, nothing written. */
	len = buildEvent(buf, 0, CYWFM_E_LINK, 0, 0, 0);
	CHECK(cywfmEventParse(buf, len, &ev) == CYWFM_EVENT_OK);
	memset(&mic, 0xee, sizeof(mic));
	CHECK(!cywfmEventMic(&ev, own, &mic));
	CHECK(mic.src[0] == 0xee && mic.dst[5] == 0xee);
	CHECK(strcmp(cywfmEventName(CYWFM_E_MIC_ERROR), "MIC error") == 0);
}

/*
 * The join rule: the Pi 4 sequence of run R1 (AUTH 0, AUTH 6, ASSOC 0)
 * goes on to the association; real failures still end the join.
 */
static void
testJoinVerdict(void)
{
	static const uint32_t results[] = {
		CYWFM_E_AUTH, CYWFM_E_ASSOC, CYWFM_E_REASSOC
	};
	static const uint32_t failStatus[] = { 1, 2, 3, 4, 5, 7, 16, 99 };
	size_t i, j;

	CHECK(cywfmEventJoinVerdict(CYWFM_E_AUTH, 0) == CYWFM_EVENT_JOIN_NONE);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_AUTH, 6) ==
	    CYWFM_EVENT_JOIN_UNSOLICITED);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_ASSOC, 0) ==
	    CYWFM_EVENT_JOIN_ASSOCIATED);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_REASSOC, 0) ==
	    CYWFM_EVENT_JOIN_ASSOCIATED);
	for (i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
		CHECK(cywfmEventJoinVerdict(results[i],
		    CYWFM_E_STATUS_UNSOLICITED) == CYWFM_EVENT_JOIN_UNSOLICITED);
		for (j = 0; j < sizeof(failStatus) / sizeof(failStatus[0]); j++)
			CHECK(cywfmEventJoinVerdict(results[i], failStatus[j]) ==
			    CYWFM_EVENT_JOIN_FAILED);
	}
	/* The join result: any status but success fails, 6 included. */
	CHECK(cywfmEventJoinVerdict(CYWFM_E_SET_SSID, 0) ==
	    CYWFM_EVENT_JOIN_NONE);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_SET_SSID, 1) ==
	    CYWFM_EVENT_JOIN_FAILED);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_SET_SSID, 6) ==
	    CYWFM_EVENT_JOIN_FAILED);
	/* Other events are no join result, whatever their status. */
	CHECK(cywfmEventJoinVerdict(CYWFM_E_LINK, 1) == CYWFM_EVENT_JOIN_NONE);
	CHECK(cywfmEventJoinVerdict(CYWFM_E_DEAUTH, 6) ==
	    CYWFM_EVENT_JOIN_NONE);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmEventName(CYWFM_E_LINK), "link") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_ESCAN_RESULT), "scan result") ==
	    0);
	CHECK(strcmp(cywfmEventName(9999), "unknown") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_ASSOC_IND),
	    "association indication") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_PRUNE), "prune") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_AP_STARTED),
	    "access point started") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_DFS_AP_RESUME),
	    "DFS access point resume") == 0);
	CHECK(strcmp(cywfmEventName(CYWFM_E_CSA_COMPLETE_IND),
	    "channel switch complete") == 0);
	CHECK(strcmp(cywfmEventStatusName(0), "success") == 0);
	CHECK(strcmp(cywfmEventStatusName(8), "partial") == 0);
	CHECK(strcmp(cywfmEventStatusName(10), "new association") == 0);
	CHECK(strcmp(cywfmEventStatusName(11), "unknown") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_OK), "ok") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_SHORT),
	    "shorter than the headers") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_BAD_VERSION),
	    "BCDC version not 2") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_BAD_OFFSET),
	    "data offset past the frame") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_NOT_EVENT),
	    "not an event") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_BAD_LEN),
	    "lengths do not add up") == 0);
	CHECK(strcmp(cywfmEventResultName(CYWFM_EVENT_NO_ROOM), "no room") ==
	    0);
	CHECK(strcmp(cywfmEventResultName((enum cywfmEventResult)99),
	    "unknown result") == 0);
}

int
main(void)
{

	testParse();
	testParseBad();
	testCaptured();
	testEscanParams();
	testEscanOneChannel();
	testAbortParams();
	testMask();
	testMaskAp();
	testStaIes();
	testMic();
	testJoinVerdict();
	testNames();
	if (failures != 0) {
		printf("test_event: %d failures\n", failures);
		return (1);
	}
	printf("test_event: ok\n");
	return (0);
}
