/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_hs.c (T56, high-speed bus). */

#include <stdio.h>
#include <string.h>

#include "cywfm_hs.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testSpeedRegister(void)
{

	/* Support bit, read only. */
	CHECK(cywfmSpeedHasHs(0x01));
	CHECK(cywfmSpeedHasHs(0x03));
	CHECK(!cywfmSpeedHasHs(0x00));
	CHECK(!cywfmSpeedHasHs(0x02));

	/* Select field: high speed is code 1 (SDR25) in bits 3:1 only. */
	CHECK(cywfmSpeedIsHs(0x02));
	CHECK(cywfmSpeedIsHs(0x03));
	CHECK(!cywfmSpeedIsHs(0x01));
	CHECK(!cywfmSpeedIsHs(0x04));	/* SDR50 */
	CHECK(!cywfmSpeedIsHs(0x06));	/* SDR104 */
	CHECK(!cywfmSpeedIsHs(0x0e));

	/* Enable: field set to the code, other bits kept. */
	CHECK(cywfmSpeedValue(0x01, true) == 0x03);
	CHECK(cywfmSpeedValue(0x05, true) == 0x03);
	CHECK(cywfmSpeedValue(0xf1, true) == 0xf3);
	/* Disable: field cleared, support bit and upper bits kept. */
	CHECK(cywfmSpeedValue(0x03, false) == 0x01);
	CHECK(cywfmSpeedValue(0xff, false) == 0xf1);
	CHECK(cywfmSpeedValue(0x00, false) == 0x00);
	/* Round trip. */
	CHECK(cywfmSpeedIsHs(cywfmSpeedValue(0x01, true)));
	CHECK(!cywfmSpeedIsHs(cywfmSpeedValue(0x03, false)));
}

static void
testDecide(void)
{
	struct cywfmHsInput in;

	/* The Zero 2 W as read from the sources: 200 MHz base, HS cap. */
	memset(&in, 0, sizeof(in));
	in.enabled = true;
	in.busOurs = true;
	in.hostHs = true;
	in.hostMax = 200000000;
	in.speedReg = 0x01;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_GO);

	in.speedReg = 0x00;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_CARD_NO_HS);
	in.speedReg = 0x01;

	in.hostMax = 25000000;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_HOST_SLOW);
	in.hostMax = 25000001;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_GO);

	in.hostHs = false;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_HOST_NO_HS);
	in.hostHs = true;

	in.busOurs = false;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_BUS_KERNEL);
	in.busOurs = true;

	/* The tunable wins over everything; default off. */
	in.enabled = false;
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_OFF);
	memset(&in, 0, sizeof(in));
	CHECK(cywfmHsDecide(&in) == CYWFM_HS_OFF);
}

static void
testWhyName(void)
{
	int why;

	for (why = CYWFM_HS_GO; why <= CYWFM_HS_REFUSED; why++)
		CHECK(strcmp(cywfmHsWhyName(why), "unknown") != 0);
	CHECK(strcmp(cywfmHsWhyName(CYWFM_HS_OFF), "off") == 0);
	CHECK(strcmp(cywfmHsWhyName(CYWFM_HS_ON), "on") == 0);
	CHECK(strcmp(cywfmHsWhyName((enum cywfmHsWhy)99), "unknown") == 0);
	CHECK(strcmp(cywfmHsWhyName((enum cywfmHsWhy)-1), "unknown") == 0);
}

int
main(void)
{

	testSpeedRegister();
	testDecide();
	testWhyName();
	if (failures != 0) {
		printf("%d check(s) failed\n", failures);
		return (1);
	}
	printf("all checks passed\n");
	return (0);
}
