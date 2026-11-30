/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_wlcc.c (T80: country claimed at attach). */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlcc.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Values of net80211's CTRY_* (ieee80211_regdomain.h of 15.1). */
#define	ISO_US		840
#define	ISO_GB		826
#define	ISO_DE		276
#define	ISO_JP		392
#define	ISO_AE		784	/* first row */
#define	ISO_ZW		716	/* last row */
#define	SKU_DEBUG	0x1ff

static bool
claimIs(const struct cywfmWlCcClaim *c, uint16_t rd, uint16_t cc,
    const char *iso, char loc)
{

	return (c->regdomain == rd && c->country == cc &&
	    c->isocc[0] == iso[0] && c->isocc[1] == iso[1] &&
	    c->location == loc);
}

static bool
claimZero(const struct cywfmWlCcClaim *c)
{

	return (claimIs(c, 0, 0, "\0\0", '\0'));
}

/* Letters to the ISO 3166 number of regdomain.xml; 0 for the rest. */
static void
testIso(void)
{

	CHECK(cywfmWlCcIso("US") == ISO_US);
	CHECK(cywfmWlCcIso("GB") == ISO_GB);
	CHECK(cywfmWlCcIso("DE") == ISO_DE);
	CHECK(cywfmWlCcIso("JP") == ISO_JP);
	CHECK(cywfmWlCcIso("AE") == ISO_AE);
	CHECK(cywfmWlCcIso("ZW") == ISO_ZW);
	/* Broadcom world and vendor codes, revisions, not two letters. */
	CHECK(cywfmWlCcIso("XX") == 0);
	CHECK(cywfmWlCcIso("X0") == 0);
	CHECK(cywfmWlCcIso("00") == 0);
	CHECK(cywfmWlCcIso("EU") == 0);
	CHECK(cywfmWlCcIso("??") == 0);
	CHECK(cywfmWlCcIso("gb") == 0);
	CHECK(cywfmWlCcIso("GBR") == 0);
	CHECK(cywfmWlCcIso("G") == 0);
	CHECK(cywfmWlCcIso("") == 0);
	CHECK(cywfmWlCcIso(NULL) == 0);
	/* regdomain.xml's non-ISO entries stay out (DEBUG, F2, J1, K2). */
	CHECK(cywfmWlCcIso("F2") == 0);
	CHECK(cywfmWlCcIso("J1") == 0);
	CHECK(cywfmWlCcIso("K2") == 0);
}

/* Each row two upper-case letters, sorted, unique, a non-zero number. */
static void
testTable(void)
{
	const struct cywfmWlCcRow *t;
	size_t i, n;

	t = cywfmWlCcTable(&n);
	CHECK(n == CYWFM_WL_CC_ROWS);
	for (i = 0; i < n; i++) {
		CHECK(t[i].cc[0] >= 'A' && t[i].cc[0] <= 'Z');
		CHECK(t[i].cc[1] >= 'A' && t[i].cc[1] <= 'Z');
		CHECK(t[i].cc[2] == '\0');
		CHECK(t[i].iso != 0);
		CHECK(cywfmWlCcIso(t[i].cc) == t[i].iso);
		if (i > 0)
			CHECK(strcmp(t[i - 1].cc, t[i].cc) < 0);
	}
}

/* hw.cywfm.country wins, with today's claim: SKU_DEBUG, letters, no number. */
static void
testTunable(void)
{
	struct cywfmWlCcClaim c;

	CHECK(cywfmWlCcDecide("GB", "US", &c) == CYWFM_WL_CC_TUNABLE);
	CHECK(claimIs(&c, SKU_DEBUG, 0, "GB", ' '));
	/* As typed, as before (the firmware upper-cases it itself). */
	CHECK(cywfmWlCcDecide("de", NULL, &c) == CYWFM_WL_CC_TUNABLE);
	CHECK(claimIs(&c, SKU_DEBUG, 0, "de", ' '));
	/* A code net80211 lacks is still the owner's choice. */
	CHECK(cywfmWlCcDecide("XX", "US", &c) == CYWFM_WL_CC_TUNABLE);
	CHECK(claimIs(&c, SKU_DEBUG, 0, "XX", ' '));
}

/* No usable tunable: the firmware's country, when net80211 has it. */
static void
testFirmware(void)
{
	struct cywfmWlCcClaim c;

	CHECK(cywfmWlCcDecide(NULL, "US", &c) == CYWFM_WL_CC_FIRMWARE);
	CHECK(claimIs(&c, SKU_DEBUG, ISO_US, "US", ' '));
	CHECK(cywfmWlCcDecide("", "GB", &c) == CYWFM_WL_CC_FIRMWARE);
	CHECK(claimIs(&c, SKU_DEBUG, ISO_GB, "GB", ' '));
	/* One letter: not sent before either, the firmware kept its own. */
	CHECK(cywfmWlCcDecide("G", "GB", &c) == CYWFM_WL_CC_FIRMWARE);
	CHECK(claimIs(&c, SKU_DEBUG, ISO_GB, "GB", ' '));
}

/* World or vendor code, or nothing readable: ic_regdomain stays 0. */
static void
testFallback(void)
{
	struct cywfmWlCcClaim c;

	memset(&c, 0xa5, sizeof(c));
	CHECK(cywfmWlCcDecide(NULL, "XX", &c) == CYWFM_WL_CC_UNKNOWN);
	CHECK(claimZero(&c));
	memset(&c, 0xa5, sizeof(c));
	CHECK(cywfmWlCcDecide("", "00", &c) == CYWFM_WL_CC_UNKNOWN);
	CHECK(claimZero(&c));
	memset(&c, 0xa5, sizeof(c));
	CHECK(cywfmWlCcDecide(NULL, NULL, &c) == CYWFM_WL_CC_NONE);
	CHECK(claimZero(&c));
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmWlCcFromName(CYWFM_WL_CC_NONE),
	    "firmware country not readable") == 0);
	CHECK(strcmp(cywfmWlCcFromName(CYWFM_WL_CC_TUNABLE),
	    "hw.cywfm.country") == 0);
	CHECK(strcmp(cywfmWlCcFromName(CYWFM_WL_CC_FIRMWARE),
	    "firmware country") == 0);
	CHECK(strcmp(cywfmWlCcFromName(CYWFM_WL_CC_UNKNOWN),
	    "firmware country without a net80211 code") == 0);
	CHECK(strcmp(cywfmWlCcFromName((enum cywfmWlCcFrom)99), "?") == 0);
}

int
main(void)
{

	testIso();
	testTable();
	testTunable();
	testFirmware();
	testFallback();
	testNames();
	if (failures != 0) {
		printf("test_wlcc: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlcc: all passed\n");
	return (0);
}
