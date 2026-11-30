/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_monprobe.c (T64c): the rules of
 * hw.cywfm.mon_set, the classes of data channel frames, the counters and
 * the log rate.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_monprobe.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t mac[CYWFM_MON_MAC_LEN] = {
	0x02, 0x11, 0x22, 0x33, 0x44, 0x55
};

static uint8_t frame[2400];

/* A BCDC header (flags, data offset words), then pktLen bytes of dst. */
static size_t
build(uint8_t flags, uint8_t offWords, const uint8_t *dst, size_t pktLen)
{
	size_t off = CYWFM_BDC_LEN + (size_t)offWords * 4;

	memset(frame, 0xa5, sizeof(frame));
	frame[0] = flags;
	frame[1] = 0x00;
	frame[2] = 0x00;
	frame[3] = offWords;
	if (dst != NULL)
		memcpy(frame + off, dst, CYWFM_MON_MAC_LEN);
	frame[off + 12] = 0x08;		/* IPv4 */
	frame[off + 13] = 0x00;
	return (off + pktLen);
}

static void
testValues(void)
{

	CHECK(cywfmMonValueOk(0));
	CHECK(cywfmMonValueOk(1));
	CHECK(cywfmMonValueOk(3));
	CHECK(!cywfmMonValueOk(2));
	CHECK(!cywfmMonValueOk(4));
	CHECK(!cywfmMonValueOk(-1));
}

static void
testSetCheck(void)
{

	/* Without the tunable every value is refused first. */
	CHECK(cywfmMonSetCheck(false, false, true, false, 1) ==
	    CYWFM_MON_SET_OFF);
	CHECK(cywfmMonSetCheck(false, true, false, true, 7) ==
	    CYWFM_MON_SET_OFF);
	CHECK(cywfmMonSetCheck(true, false, true, false, 2) ==
	    CYWFM_MON_SET_VALUE);
	CHECK(cywfmMonSetCheck(true, true, true, false, 1) ==
	    CYWFM_MON_SET_GOING);
	CHECK(cywfmMonSetCheck(true, true, true, false, 0) ==
	    CYWFM_MON_SET_GOING);
	CHECK(cywfmMonSetCheck(true, false, false, false, 1) ==
	    CYWFM_MON_SET_DOWN);
	CHECK(cywfmMonSetCheck(true, false, false, false, 0) ==
	    CYWFM_MON_SET_DOWN);
	CHECK(cywfmMonSetCheck(true, false, true, true, 1) ==
	    CYWFM_MON_SET_AP);
	CHECK(cywfmMonSetCheck(true, false, true, true, 3) ==
	    CYWFM_MON_SET_AP);
	/* 0 is the way back, also beside an access point. */
	CHECK(cywfmMonSetCheck(true, false, true, true, 0) ==
	    CYWFM_MON_SET_OK);
	CHECK(cywfmMonSetCheck(true, false, true, false, 1) ==
	    CYWFM_MON_SET_OK);
	CHECK(cywfmMonSetCheck(true, false, true, false, 3) ==
	    CYWFM_MON_SET_OK);

	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_OK) == 0);
	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_OFF) == EPERM);
	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_VALUE) == EINVAL);
	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_GOING) == ENXIO);
	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_DOWN) == ENETDOWN);
	CHECK(cywfmMonSetErrno(CYWFM_MON_SET_AP) == EBUSY);

	CHECK(strcmp(cywfmMonSetName(CYWFM_MON_SET_OK), "ok") == 0);
	CHECK(strstr(cywfmMonSetName(CYWFM_MON_SET_OFF), "mon_probe") !=
	    NULL);
	CHECK(strstr(cywfmMonSetName(CYWFM_MON_SET_VALUE), "0, 1 or 3") !=
	    NULL);
	CHECK(strstr(cywfmMonSetName(CYWFM_MON_SET_GOING), "unloads") != NULL);
	CHECK(strstr(cywfmMonSetName(CYWFM_MON_SET_DOWN), "down") != NULL);
	CHECK(strstr(cywfmMonSetName(CYWFM_MON_SET_AP), "access point") !=
	    NULL);
	CHECK(strcmp(cywfmMonSetName((enum cywfmMonSetResult)99),
	    "unknown result") == 0);
}

static void
testClassify(void)
{
	static const uint8_t bcast[CYWFM_MON_MAC_LEN] = {
		0xff, 0xff, 0xff, 0xff, 0xff, 0xff
	};
	static const uint8_t mcast[CYWFM_MON_MAC_LEN] = {
		0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb
	};
	static const uint8_t other[CYWFM_MON_MAC_LEN] = {
		0x02, 0x11, 0x22, 0x33, 0x44, 0x56
	};
	struct cywfmMonFrame f;
	size_t len;

	/* What the normal path expects: to us, broadcast, multicast. */
	len = build(0x20, 0, mac, 60);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_ETHER);
	CHECK(f.len == len && f.flags == 0x20 && f.res == CYWFM_DATA_OK);
	len = build(0x24, 2, bcast, 60);	/* good checksum, 8 bytes */
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_ETHER);
	CHECK(f.flags == 0x24 && f.dataOff == 2);
	len = build(0x20, 0, mcast, 60);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_ETHER);

	/* Another station's address, and an 802.11 beacon read as 802.3. */
	len = build(0x20, 0, other, 60);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_NOT_OURS);
	len = build(0x20, 0, NULL, 60);
	frame[4] = 0x80;			/* frame control: beacon */
	frame[5] = 0x00;
	frame[6] = 0x00;
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_NOT_OURS);

	/* Version bits not 2: no matter what follows. */
	len = build(0x10, 0, mac, 60);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_NOT_BCDC);
	CHECK(f.flags == 0x10 && f.res == CYWFM_DATA_OK);
	frame[1] = 0x07;
	frame[2] = 0x01;
	frame[3] = 0xff;			/* offset past the frame */
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_NOT_BCDC);
	CHECK(f.prio == 0x07 && f.flags2 == 0x01 && f.dataOff == 0xff);

	/* What the header checks refuse. */
	CHECK(cywfmMonClassify(frame, 3, mac, &f) == CYWFM_MON_REFUSED);
	CHECK(f.len == 3 && f.flags == 0 && f.res == CYWFM_DATA_SHORT);
	CHECK(cywfmMonClassify(frame, 0, mac, &f) == CYWFM_MON_REFUSED);
	len = build(0x20, 0, mac, 10);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_REFUSED);
	CHECK(f.res == CYWFM_DATA_SHORT);
	len = build(0x20, 0, mac, CYWFM_ETHER_MAX + 1);
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_REFUSED);
	CHECK(f.res == CYWFM_DATA_LONG);
	len = build(0x20, 0, mac, 60);
	frame[3] = 100;
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_REFUSED);
	CHECK(f.res == CYWFM_DATA_BAD_OFFSET);
	len = build(0x20, 0, mac, 60);
	frame[4 + 12] = 0x88;
	frame[4 + 13] = 0x6c;
	CHECK(cywfmMonClassify(frame, len, mac, &f) == CYWFM_MON_REFUSED);
	CHECK(f.res == CYWFM_DATA_FW_EVENT);

	CHECK(!cywfmMonDrops(CYWFM_MON_ETHER));
	CHECK(!cywfmMonDrops(CYWFM_MON_REFUSED));
	CHECK(cywfmMonDrops(CYWFM_MON_NOT_BCDC));
	CHECK(cywfmMonDrops(CYWFM_MON_NOT_OURS));

	CHECK(strcmp(cywfmMonClassName(CYWFM_MON_ETHER), "802.3") == 0);
	CHECK(strstr(cywfmMonClassName(CYWFM_MON_REFUSED), "refused") != NULL);
	CHECK(strstr(cywfmMonClassName(CYWFM_MON_NOT_BCDC), "version") !=
	    NULL);
	CHECK(strstr(cywfmMonClassName(CYWFM_MON_NOT_OURS), "destination") !=
	    NULL);
	CHECK(strcmp(cywfmMonClassName(CYWFM_MON_NUM), "unknown class") == 0);
}

static void
testCount(void)
{
	struct cywfmMonStats st;

	memset(&st, 0, sizeof(st));
	cywfmMonCount(&st, CYWFM_MON_ETHER, 100);	/* not counted */
	cywfmMonCount(&st, CYWFM_MON_NUM, 100);
	CHECK(st.bytes == 0 && st.frames[CYWFM_MON_ETHER] == 0);
	cywfmMonCount(&st, CYWFM_MON_NOT_OURS, 100);
	cywfmMonCount(&st, CYWFM_MON_NOT_OURS, 50);
	cywfmMonCount(&st, CYWFM_MON_REFUSED, 3);
	cywfmMonCount(&st, CYWFM_MON_NOT_BCDC, 7);
	CHECK(st.frames[CYWFM_MON_NOT_OURS] == 2);
	CHECK(st.frames[CYWFM_MON_REFUSED] == 1);
	CHECK(st.frames[CYWFM_MON_NOT_BCDC] == 1);
	CHECK(st.bytes == 160);
}

static void
testRate(void)
{
	struct cywfmMonRate r;
	unsigned int i, skipped;

	memset(&r, 0, sizeof(r));
	for (i = 0; i < CYWFM_MON_LOG_BURST; i++) {
		skipped = 99;
		CHECK(cywfmMonRateTake(&r, 5000 + i, &skipped));
		CHECK(skipped == 0);
	}
	CHECK(!cywfmMonRateTake(&r, 5100, &skipped));
	CHECK(!cywfmMonRateTake(&r, 5999, &skipped));
	CHECK(r.skipped == 2);
	/* A new window: the line says how many were not logged. */
	CHECK(cywfmMonRateTake(&r, 6000, &skipped));
	CHECK(skipped == 2 && r.skipped == 0 && r.inWindow == 1);
	/* A clock that went back starts a window too. */
	CHECK(cywfmMonRateTake(&r, 10, &skipped));
	CHECK(r.windowMs == 10 && r.inWindow == 1);
}

int
main(void)
{

	testValues();
	testSetCheck();
	testClassify();
	testCount();
	testRate();
	if (failures != 0) {
		printf("test_monprobe: %d failures\n", failures);
		return (1);
	}
	printf("test_monprobe: all passed\n");
	return (0);
}
