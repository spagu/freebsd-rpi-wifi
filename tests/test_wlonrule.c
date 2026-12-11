/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlonrule.c: the mode of
 * hw.cywfm.pi5_wl_on, the guards, the data word that changes only the
 * line's bit, the read-back checks, the timing and the state text.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlonrule.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	PIN		28
#define	BIT		(1u << PIN)

/* What the Pi 5 Model B under UEFI v0.3 reports (docs/pi5-wlon-design.md). */
static struct cywfmGioFacts
pi5Facts(void)
{
	struct cywfmGioFacts f;

	memset(&f, 0, sizeof(f));
	f.managePins = true;
	f.boardHasGio = true;
	f.boardProduct = "Raspberry Pi 5 Model B";
	f.product = "Raspberry Pi 5 Model B";
	f.biosVendor = "worproject";
	f.biosVersion = "v0.3";
	f.sku = "0000000000D04170";
	return (f);
}

static void
testMode(void)
{

	CHECK(cywfmGioModeParse(0) == CYWFM_GIO_MODE_OFF);
	CHECK(cywfmGioModeParse(1) == CYWFM_GIO_MODE_CHECK);
	CHECK(cywfmGioModeParse(2) == CYWFM_GIO_MODE_DRIVE);
	CHECK(cywfmGioModeParse(3) == CYWFM_GIO_MODE_BAD);
	CHECK(cywfmGioModeParse(-1) == CYWFM_GIO_MODE_BAD);
	CHECK(cywfmGioModeParse(100) == CYWFM_GIO_MODE_BAD);
}

static void
testRevision(void)
{

	/* The board's own SKU, lower case, and the code without padding. */
	CHECK(cywfmGioRevisionOk("0000000000D04170"));
	CHECK(cywfmGioRevisionOk("0000000000d04170"));
	CHECK(cywfmGioRevisionOk("D04170"));
	/* 4 GB and 2 GB Pi 5 Model B: type 0x17 too. */
	CHECK(cywfmGioRevisionOk("C04170"));
	CHECK(cywfmGioRevisionOk("B04170"));
	/* CM5 (0x18), Pi 500 (0x19), CM5 Lite (0x1a). */
	CHECK(!cywfmGioRevisionOk("D04180"));
	CHECK(!cywfmGioRevisionOk("D04190"));
	CHECK(!cywfmGioRevisionOk("D041A0"));
	/* Pi 4 Model B (0x11). */
	CHECK(!cywfmGioRevisionOk("D03114"));
	/* Type 0x17 without the new-style flag (bit 23). */
	CHECK(!cywfmGioRevisionOk("000170"));
	/* Wider than 32 bits, too long, not hex, empty, absent. */
	CHECK(!cywfmGioRevisionOk("0000000100D04170"));
	CHECK(!cywfmGioRevisionOk("00000000000D04170"));
	CHECK(!cywfmGioRevisionOk("D04170 "));
	CHECK(!cywfmGioRevisionOk("D0417G"));
	CHECK(!cywfmGioRevisionOk("d0417g"));
	CHECK(!cywfmGioRevisionOk("0x0D04170"));
	CHECK(!cywfmGioRevisionOk(""));
	CHECK(!cywfmGioRevisionOk(NULL));
}

static void
testGuards(void)
{
	struct cywfmGioFacts f;

	f = pi5Facts();
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_OK);

	f = pi5Facts();
	f.managePins = false;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_MANAGE_PINS);

	/* The Pi 4 and every other profile: no GIO line, no product. */
	f = pi5Facts();
	f.boardHasGio = false;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_BOARD);
	f = pi5Facts();
	f.boardProduct = NULL;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_BOARD);

	/* hw.cywfm.board names files; it never unlocks a write. */
	f = pi5Facts();
	f.boardOverride = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_OVERRIDE);

	f = pi5Facts();
	f.product = "Raspberry Pi 500";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_PRODUCT);
	f.product = NULL;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_PRODUCT);

	/* Exactly worproject v0.3. */
	f = pi5Facts();
	f.biosVersion = "v0.4";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_FIRMWARE);
	f.biosVersion = "v0.3 ";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_FIRMWARE);
	f.biosVersion = NULL;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_FIRMWARE);
	f = pi5Facts();
	f.biosVendor = "other";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_FIRMWARE);
	f.biosVendor = NULL;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_FIRMWARE);

	/* A CM5 or Pi 500 that reported the Pi 5's product name. */
	f = pi5Facts();
	f.sku = "0000000000D04180";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_REVISION);
	f.sku = NULL;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_REVISION);

	/* A GPIO driver without the WL_ON pin; with it, the guard holds. */
	f = pi5Facts();
	f.gpioAttached = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_GPIO);
	f.gpioWlOn = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_OK);
	/* The controller does not unlock the guards before it. */
	f.sku = "0000000000D04180";
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_REVISION);
	f = pi5Facts();
	f.boardOverride = true;
	f.gpioAttached = f.gpioWlOn = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_OVERRIDE);

	/* The order: the first failing guard is the one reported. */
	f = pi5Facts();
	f.managePins = false;
	f.boardOverride = true;
	f.gpioAttached = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_MANAGE_PINS);
	f.managePins = true;
	CHECK(cywfmGioGuardCheck(&f) == CYWFM_GIO_GUARD_OVERRIDE);
}

static void
testGuardText(void)
{
	int g;

	for (g = 0; g < CYWFM_GIO_GUARD_NUM; g++)
		CHECK(cywfmGioGuardText((enum cywfmGioGuard)g) != NULL &&
		    cywfmGioGuardText((enum cywfmGioGuard)g)[0] != '\0');
	CHECK(strcmp(cywfmGioGuardText(CYWFM_GIO_GUARD_LINE),
	    "WL_ON not as the firmware leaves it") == 0);
	CHECK(strcmp(cywfmGioGuardText(CYWFM_GIO_GUARD_NUM),
	    "unknown guard") == 0);
	CHECK(strcmp(cywfmGioGuardText((enum cywfmGioGuard)-1),
	    "unknown guard") == 0);
}

static void
testRoute(void)
{
	struct cywfmGioFacts f;

	f = pi5Facts();
	CHECK(cywfmGioRouteOf(&f) == CYWFM_GIO_ROUTE_OWN);
	f.gpioAttached = true;
	CHECK(cywfmGioRouteOf(&f) == CYWFM_GIO_ROUTE_OWN);
	f.gpioWlOn = true;
	CHECK(cywfmGioRouteOf(&f) == CYWFM_GIO_ROUTE_GPIO);
	CHECK(strcmp(CYWFM_WL_ON_NAME, "WL_ON") == 0);
	CHECK(cywfmGioNameIsWlOn("WL_ON"));
	CHECK(!cywfmGioNameIsWlOn("WL_ON "));
	CHECK(!cywfmGioNameIsWlOn("wl_on"));
	CHECK(!cywfmGioNameIsWlOn("BT_ON"));
	CHECK(!cywfmGioNameIsWlOn(""));
	CHECK(!cywfmGioNameIsWlOn(NULL));
}

static void
testWords(void)
{
	uint32_t data, dir;

	cywfmGioWordsOf(true, true, PIN, &data, &dir);
	CHECK(data == BIT && dir == 0);
	CHECK(cywfmGioLineAsFirmware(data, dir, PIN));
	cywfmGioWordsOf(true, false, PIN, &data, &dir);
	CHECK(data == 0 && dir == 0 && !cywfmGioLineAsFirmware(data, dir, PIN));
	cywfmGioWordsOf(false, true, PIN, &data, &dir);
	CHECK(data == BIT && dir == BIT &&
	    !cywfmGioLineAsFirmware(data, dir, PIN));
	cywfmGioWordsOf(false, false, 20, &data, &dir);
	CHECK(data == 0 && dir == (1u << 20));
}

static void
testLine(void)
{

	/* Output (direction bit 0) and high: what Peripherals.c leaves. */
	CHECK(cywfmGioLineAsFirmware(BIT, 0, PIN));
	CHECK(cywfmGioLineAsFirmware(0xffffffffu, ~BIT, PIN));
	CHECK(!cywfmGioLineAsFirmware(0, 0, PIN));		/* low */
	CHECK(!cywfmGioLineAsFirmware(BIT, BIT, PIN));		/* input */
	CHECK(!cywfmGioLineAsFirmware(0, BIT, PIN));
}

static void
testWord(void)
{
	static const unsigned words[] = { 0, BIT, 0xffffffffu, 0x00100000u,
	    0x30100000u, 0x2fefffffu };
	uint32_t w, low, high;
	size_t i;

	for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
		w = words[i];
		low = cywfmGioWord(w, PIN, false);
		high = cywfmGioWord(w, PIN, true);
		CHECK((low & BIT) == 0 && (high & BIT) != 0);
		/* Every other bit stays as read. */
		CHECK((low & ~BIT) == (w & ~BIT));
		CHECK((high & ~BIT) == (w & ~BIT));
	}
}

static void
testWriteCheck(void)
{
	uint32_t before = 0x30100002u;	/* 28, 29, 20 and 1 high */

	CHECK(cywfmGioWriteOk(before, before & ~BIT, PIN, false));
	CHECK(cywfmGioWriteOk(before & ~BIT, before, PIN, true));
	/* Already in the wanted state: nothing differs, fine. */
	CHECK(cywfmGioWriteOk(before, before, PIN, true));
	/* The bit did not take. */
	CHECK(!cywfmGioWriteOk(before, before, PIN, false));
	/* Another bit moved, whether an input or an output. */
	CHECK(!cywfmGioWriteOk(before, (before & ~BIT) ^ (1u << 20), PIN,
	    false));
	CHECK(!cywfmGioWriteOk(before, (before & ~BIT) ^ (1u << 29), PIN,
	    false));
	CHECK(!cywfmGioWriteOk(before, (before & ~BIT) ^ 1u, PIN, false));
}

static void
testOutputsKept(void)
{
	uint32_t d0 = 0x30100002u;
	uint32_t dir0 = 0x00100000u;	/* pin 20 the only input */

	CHECK(cywfmGioOutputsKept(d0, dir0, d0, PIN));
	CHECK(cywfmGioOutputsKept(d0, dir0, d0 & ~BIT, PIN));
	/* The power button is an input: it follows the pin. */
	CHECK(cywfmGioOutputsKept(d0, dir0, d0 ^ (1u << 20), PIN));
	/* BT_ON or pin 1, outputs here, must not move. */
	CHECK(!cywfmGioOutputsKept(d0, dir0, d0 ^ (1u << 29), PIN));
	CHECK(!cywfmGioOutputsKept(d0, dir0, d0 ^ 2u, PIN));
}

static void
testTiming(void)
{
	const struct cywfmWlOnStep *low, *high;

	low = cywfmWlOnStepAt(0);
	high = cywfmWlOnStepAt(1);
	CHECK(low != NULL && high != NULL && cywfmWlOnStepAt(2) == NULL);
	CHECK(!low->high && high->high);
	CHECK(strcmp(low->name, "low") == 0 && strcmp(high->name, "high") == 0);
	CHECK(low->waitMs == CYWFM_WL_ON_LOW_MS);
	CHECK(high->waitMs == CYWFM_WL_ON_SETTLE_MS);
	/* The data sheet's 10 ms, its 150 ms and the dts's 150 ms. */
	CHECK(low->waitMs >= CYWFM_WL_ON_LOW_MIN_MS);
	CHECK(high->waitMs >= CYWFM_WL_ON_SETTLE_MIN_MS);
	/* The Pi 4 and Zero 2 W values, unchanged. */
	CHECK(CYWFM_WL_ON_LOW_MS == 100 && CYWFM_WL_ON_SETTLE_MS == 250);
}

static void
testPinText(void)
{
	char buf[32];

	cywfmGioPinText(buf, sizeof(buf), BIT, 0, PIN);
	CHECK(strcmp(buf, "pin 28 out high") == 0);
	cywfmGioPinText(buf, sizeof(buf), 0, 1u << 20, 20);
	CHECK(strcmp(buf, "pin 20 in low") == 0);
	cywfmGioPinText(buf, sizeof(buf), 1u << 20, 1u << 20, 20);
	CHECK(strcmp(buf, "pin 20 in high") == 0);
	cywfmGioPinText(buf, sizeof(buf), 0, 0, 29);
	CHECK(strcmp(buf, "pin 29 out low") == 0);
}

static void
testText(void)
{
	char buf[CYWFM_GIO_TEXT_LEN];

	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_OFF,
	    CYWFM_GIO_GUARD_OK, 0, 0);
	CHECK(strcmp(buf, "off") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_NOT_USED,
	    CYWFM_GIO_GUARD_FIRMWARE, 0, 0);
	CHECK(strcmp(buf, "not used: boot firmware not on the list") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_CHECKED,
	    CYWFM_GIO_GUARD_OK, 0x10000002u, 0x00100000u);
	CHECK(strcmp(buf, "checked: data 0x10000002 dir 0x00100000") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_CYCLED,
	    CYWFM_GIO_GUARD_OK, 0x10000002u, 0);
	CHECK(strcmp(buf, "cycled: data 0x10000002") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_FAILED,
	    CYWFM_GIO_GUARD_OK, 0x10000002u, 0x00000002u);
	CHECK(strcmp(buf, "failed: before 0x10000002 after 0x00000002") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_CHECKED_GPIO,
	    CYWFM_GIO_GUARD_OK, PIN, 0);
	CHECK(strcmp(buf, "checked through gpio(4): pin 28 out high") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_CYCLED_GPIO,
	    CYWFM_GIO_GUARD_OK, PIN, 0);
	CHECK(strcmp(buf, "cycled through gpio(4): pin 28") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_FAILED_GPIO,
	    CYWFM_GIO_GUARD_OK, PIN, 5);
	CHECK(strcmp(buf, "failed through gpio(4): pin 28 error 5") == 0);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_FAILED_GPIO,
	    CYWFM_GIO_GUARD_OK, 31, (uint32_t)-2147483647 - 1);
	CHECK(strlen(buf) < sizeof(buf) - 1);
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_NOT_USED,
	    CYWFM_GIO_GUARD_GPIO, 0, 0);
	CHECK(strcmp(buf, "not used: a GPIO driver without the WL_ON pin is "
	    "attached") == 0);
	/* Every guard text fits the sysctl's buffer. */
	cywfmGioText(buf, sizeof(buf), CYWFM_GIO_STATE_NOT_USED,
	    CYWFM_GIO_GUARD_OVERRIDE, 0, 0);
	CHECK(strlen(buf) < sizeof(buf) - 1);
}

int
main(void)
{

	testMode();
	testRevision();
	testGuards();
	testGuardText();
	testRoute();
	testWords();
	testLine();
	testWord();
	testWriteCheck();
	testOutputsKept();
	testTiming();
	testPinText();
	testText();
	if (failures != 0) {
		printf("test_wlonrule: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlonrule: all tests passed\n");
	return (0);
}
