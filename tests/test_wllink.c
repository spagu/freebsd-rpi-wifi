/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wllink.c: the country structure
 * (encode, decode of the answer), dBm, rate and power answers of the
 * firmware (the chanspec decoder: test_wlchan.c).  Every field is
 * checked at its offset.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wllink.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

static void
testCountry(void)
{
	uint8_t buf[CYWFM_WL_COUNTRY_LEN];
	size_t len = 0;

	CHECK(cywfmWlCountry("DE", buf, sizeof(buf) - 1, &len) ==
	    CYWFM_WL_NO_ROOM);
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlCountry("DE", buf, sizeof(buf), &len) == CYWFM_WL_OK);
	CHECK(len == 12);
	/* abbrev "DE", NUL, NUL; revision -1; ccode "DE", NUL, NUL */
	CHECK(memcmp(buf, "DE\0\0", 4) == 0);
	CHECK(getLe32(buf + 4) == 0xffffffffu);
	CHECK(memcmp(buf + 8, "DE\0\0", 4) == 0);
	/* Lower case is accepted and sent in upper case. */
	CHECK(cywfmWlCountry("pl", buf, sizeof(buf), &len) == CYWFM_WL_OK);
	CHECK(memcmp(buf, "PL\0\0", 4) == 0 && memcmp(buf + 8, "PL\0\0", 4) == 0);
	/* Anything that is not two letters is refused, nothing written. */
	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmWlCountry("D", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("DEU", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("1A", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("A1", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("@Z", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("A[", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("`z", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry("a{", buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(cywfmWlCountry(NULL, buf, sizeof(buf), &len) ==
	    CYWFM_WL_UNSUPPORTED);
	CHECK(buf[0] == 0xaa);
}

static void
testCountryGet(void)
{
	uint8_t buf[CYWFM_WL_COUNTRY_LEN] = {
		'D', 'E', 0, 0, 0xff, 0xff, 0xff, 0xff, 'D', 'E', 0, 0
	};
	char cc[3];

	CHECK(cywfmWlCountryGet(buf, sizeof(buf) - 1, cc) == CYWFM_WL_SHORT);
	CHECK(cywfmWlCountryGet(buf, sizeof(buf), cc) == CYWFM_WL_OK);
	CHECK(strcmp(cc, "DE") == 0);
	/* The firmware's "worldwide" and any odd bytes stay printable. */
	buf[0] = 'X'; buf[1] = 0x01;
	CHECK(cywfmWlCountryGet(buf, sizeof(buf), cc) == CYWFM_WL_OK);
	CHECK(strcmp(cc, "X?") == 0);
	buf[0] = 0x7f; buf[1] = 'w';
	CHECK(cywfmWlCountryGet(buf, sizeof(buf), cc) == CYWFM_WL_OK);
	CHECK(strcmp(cc, "?w") == 0);
	buf[0] = 0x20; buf[1] = 0x7e;
	CHECK(cywfmWlCountryGet(buf, sizeof(buf), cc) == CYWFM_WL_OK);
	CHECK(cc[0] == ' ' && cc[1] == '~' && cc[2] == '\0');
}

static void
testDbm(void)
{
	int dbm = 99;

	CHECK(cywfmWlDbm((uint32_t)-52, &dbm) && dbm == -52);
	CHECK(cywfmWlDbm((uint32_t)-127, &dbm) && dbm == -127);
	CHECK(cywfmWlDbm((uint32_t)-1, &dbm) && dbm == -1);
	/* 0 is "not measured". */
	CHECK(cywfmWlDbm(0, &dbm) && dbm == 0);
	dbm = 99;
	CHECK(!cywfmWlDbm(1, &dbm) && dbm == 99);
	CHECK(!cywfmWlDbm((uint32_t)-128, &dbm) && dbm == 99);
	CHECK(!cywfmWlDbm(0x80000000u, &dbm) && dbm == 99);
}

static void
testRate(void)
{
	uint8_t rate = 0;

	/* 500 kbit/s units, as net80211's dot11 rates. */
	CHECK(cywfmWlRate(108, &rate) && rate == 108);
	CHECK(cywfmWlRate(2, &rate) && rate == 2);
	CHECK(cywfmWlRate(127, &rate) && rate == 127);
	/* Faster than a legacy rate code holds: the largest one. */
	CHECK(cywfmWlRate(128, &rate) && rate == 127);
	CHECK(cywfmWlRate(866, &rate) && rate == 127);
	CHECK(cywfmWlRate(0xffffffffu, &rate) && rate == 127);
	/* 0: no rate known. */
	rate = 7;
	CHECK(!cywfmWlRate(0, &rate) && rate == 7);
}

static void
testTxPower(void)
{
	int half = 99;

	/* Quarter dBm to net80211's half dBm: 31 dBm (124), 20 dBm (80). */
	CHECK(cywfmWlTxPower(124, &half) && half == 62);
	CHECK(cywfmWlTxPower(80, &half) && half == 40);
	/* Odd quarters round down; the override flag (bit 31) is ignored. */
	CHECK(cywfmWlTxPower(79, &half) && half == 39);
	CHECK(cywfmWlTxPower(0x80000000u | 80, &half) && half == 40);
	/* The largest half dBm an int8_t holds. */
	CHECK(cywfmWlTxPower(254, &half) && half == 127);
	half = 99;
	/* No value, below half a dB, or beyond the range. */
	CHECK(!cywfmWlTxPower(0, &half) && half == 99);
	CHECK(!cywfmWlTxPower(1, &half) && half == 99);
	CHECK(!cywfmWlTxPower(0x80000000u, &half) && half == 99);
	CHECK(!cywfmWlTxPower(256, &half) && half == 99);
	CHECK(!cywfmWlTxPower(0x7fffffffu, &half) && half == 99);
}

static void
putLe32(uint8_t *p, uint32_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

/* Flat form header: version, length (the Pi 4 answer: 0a 00 50 03). */
static void
cntHeader(uint8_t *buf, unsigned version, unsigned len)
{

	buf[0] = (uint8_t)version;
	buf[1] = (uint8_t)(version >> 8);
	buf[2] = (uint8_t)len;
	buf[3] = (uint8_t)(len >> 8);
}

static void
testCounters(void)
{
	static uint8_t a[896], b[896];
	struct cywfmWlCntDelta d[2];
	size_t len = 0;

	memset(a, 0, sizeof(a));
	cntHeader(a, 10, 848);
	CHECK(cywfmWlCounters(a, sizeof(a), &len) == CYWFM_WL_OK);
	CHECK(len == 848);
	cntHeader(a, 6, 740);
	CHECK(cywfmWlCounters(a, 740, &len) == CYWFM_WL_OK && len == 740);
	cntHeader(a, 7, 744);
	CHECK(cywfmWlCounters(a, 744, &len) == CYWFM_WL_OK && len == 744);
	cntHeader(a, 8, 804);
	CHECK(cywfmWlCounters(a, 804, &len) == CYWFM_WL_OK && len == 804);
	/* Answer shorter than the structure, wrong length, other forms. */
	CHECK(cywfmWlCounters(a, 803, &len) == CYWFM_WL_SHORT);
	CHECK(cywfmWlCounters(a, 3, &len) == CYWFM_WL_SHORT);
	cntHeader(a, 10, 772);
	CHECK(cywfmWlCounters(a, sizeof(a), &len) == CYWFM_WL_BAD_LEN);
	cntHeader(a, 30, 772);
	CHECK(cywfmWlCounters(a, sizeof(a), &len) == CYWFM_WL_BAD_VERSION);

	/* Words that changed, with a wrap and a counter that went back. */
	cntHeader(a, 10, 848);
	memcpy(b, a, sizeof(b));
	putLe32(a + 4, 4);		/* txframe */
	putLe32(b + 4, 6);
	putLe32(a + 436, 0xffffffffu);	/* txretry wraps */
	putLe32(b + 436, 1);
	putLe32(a + 844, 9);		/* last word, went back */
	putLe32(b + 844, 7);
	putLe32(b + 848, 5);		/* past the structure: ignored */
	CHECK(cywfmWlCountersDiff(a, b, 848, d, 2) == 3);
	CHECK(d[0].off == 4 && d[0].delta == 2);
	CHECK(d[1].off == 436 && d[1].delta == 2);
	CHECK(cywfmWlCountersDiff(a, a, 848, d, 2) == 0);
	CHECK(cywfmWlCountersDiff(a, b, 848, NULL, 0) == 3);
	CHECK(getLe32(b + 844) - getLe32(a + 844) == 0xfffffffeu);
}

int
main(void)
{

	testCountry();
	testCountryGet();
	testDbm();
	testRate();
	testTxPower();
	testCounters();
	if (failures != 0) {
		printf("test_wllink: %d failures\n", failures);
		return (1);
	}
	printf("test_wllink: ok\n");
	return (0);
}
