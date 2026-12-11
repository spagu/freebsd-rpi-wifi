/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * WL_ON decisions without kernel dependencies.  See cywfm_wlonrule.h
 * and docs/pi5-wlon-design.md.
 */

#ifndef _KERNEL
#include <stdio.h>
#include <string.h>
#endif

#include "cywfm_wlonrule.h"

#define	REV_NEW_STYLE	(1u << 23)	/* revision code flag */
#define	REV_TYPE(code)	(((code) >> 4) & 0xffu)
#define	REV_TYPE_PI5	0x17u		/* 0x18 CM5, 0x19 500, 0x1a CM5 Lite */
#define	SKU_MAX_DIGITS	16		/* the firmware writes 16 */

/*
 * The boot firmware releases whose use of GIO was read (the design's
 * section 2).  A new release needs a new review before it goes here.
 */
static const struct {
	const char	*vendor;
	const char	*version;
} cywfmGioFirmware[] = {
	{ "worproject", "v0.3" },
};

static const struct cywfmWlOnStep cywfmWlOnSteps[] = {
	{ "low", false, CYWFM_WL_ON_LOW_MS },
	{ "high", true, CYWFM_WL_ON_SETTLE_MS },
};

static const char *const cywfmGioGuardTexts[CYWFM_GIO_GUARD_NUM] = {
	[CYWFM_GIO_GUARD_OK] = "all guards hold",
	[CYWFM_GIO_GUARD_MANAGE_PINS] = "hw.cywfm.manage_pins=0",
	[CYWFM_GIO_GUARD_BOARD] = "the board has no WL_ON on GIO",
	[CYWFM_GIO_GUARD_OVERRIDE] = "board named by hw.cywfm.board, "
	    "not by SMBIOS",
	[CYWFM_GIO_GUARD_PRODUCT] = "SMBIOS product is not the board's",
	[CYWFM_GIO_GUARD_FIRMWARE] = "boot firmware not on the list",
	[CYWFM_GIO_GUARD_REVISION] = "SMBIOS SKU is not a Pi 5 revision "
	    "code",
	[CYWFM_GIO_GUARD_GPIO] = "a GPIO driver without the WL_ON pin is "
	    "attached",
	[CYWFM_GIO_GUARD_RESERVE] = "GIO bank 0 is not free to reserve",
	[CYWFM_GIO_GUARD_LINE] = "WL_ON not as the firmware leaves it",
};

/* A reported string a (may be absent) equals the expected b. */
static bool
cywfmStrEq(const char *a, const char *b)
{

	return (a != NULL && strcmp(a, b) == 0);
}

/* 0, 1 and 2 are the modes; anything else is off and gets logged. */
enum cywfmGioMode
cywfmGioModeParse(int value)
{

	switch (value) {
	case CYWFM_GIO_MODE_OFF:
	case CYWFM_GIO_MODE_CHECK:
	case CYWFM_GIO_MODE_DRIVE:
		return ((enum cywfmGioMode)value);
	default:
		return (CYWFM_GIO_MODE_BAD);
	}
}

/*
 * The SMBIOS SKU, which the firmware writes as the board revision code
 * in 16 hex digits: a 32-bit new-style code of type Pi 5 Model B.
 */
bool
cywfmGioRevisionOk(const char *sku)
{
	uint64_t code = 0;
	size_t i;
	char c;

	if (sku == NULL || sku[0] == '\0')
		return (false);
	for (i = 0; sku[i] != '\0'; i++) {
		if (i == SKU_MAX_DIGITS)
			return (false);
		c = sku[i];
		if (c >= '0' && c <= '9')
			code = code * 16 + (uint64_t)(c - '0');
		else if (c >= 'a' && c <= 'f')
			code = code * 16 + (uint64_t)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			code = code * 16 + (uint64_t)(c - 'A' + 10);
		else
			return (false);
	}
	return (code <= 0xffffffffu && (code & REV_NEW_STYLE) != 0 &&
	    REV_TYPE(code) == REV_TYPE_PI5);
}

/*
 * Guards 0-4 of the design that need no hardware, in order; the first
 * that fails is returned.  Guard 4 fails on a GPIO driver only when none
 * of them names the WL_ON pin; with one that does, the route is gpio(4).
 * The reservation and the line's state are checked by cywfm_gio.c
 * afterwards.
 */
enum cywfmGioGuard
cywfmGioGuardCheck(const struct cywfmGioFacts *f)
{
	size_t i;

	if (!f->managePins)
		return (CYWFM_GIO_GUARD_MANAGE_PINS);
	if (!f->boardHasGio || f->boardProduct == NULL)
		return (CYWFM_GIO_GUARD_BOARD);
	if (f->boardOverride)
		return (CYWFM_GIO_GUARD_OVERRIDE);
	if (!cywfmStrEq(f->product, f->boardProduct))
		return (CYWFM_GIO_GUARD_PRODUCT);
	for (i = 0; i < sizeof(cywfmGioFirmware) /
	    sizeof(cywfmGioFirmware[0]); i++)
		if (cywfmStrEq(f->biosVendor, cywfmGioFirmware[i].vendor) &&
		    cywfmStrEq(f->biosVersion, cywfmGioFirmware[i].version))
			break;
	if (i == sizeof(cywfmGioFirmware) / sizeof(cywfmGioFirmware[0]))
		return (CYWFM_GIO_GUARD_FIRMWARE);
	if (!cywfmGioRevisionOk(f->sku))
		return (CYWFM_GIO_GUARD_REVISION);
	if (f->gpioAttached && !f->gpioWlOn)
		return (CYWFM_GIO_GUARD_GPIO);
	return (CYWFM_GIO_GUARD_OK);
}

const char *
cywfmGioGuardText(enum cywfmGioGuard guard)
{

	if ((unsigned)guard >= CYWFM_GIO_GUARD_NUM)
		return ("unknown guard");
	return (cywfmGioGuardTexts[guard]);
}

bool
cywfmGioNameIsWlOn(const char *name)
{

	return (cywfmStrEq(name, CYWFM_WL_ON_NAME));
}

enum cywfmGioRoute
cywfmGioRouteOf(const struct cywfmGioFacts *f)
{

	return (f->gpioWlOn ? CYWFM_GIO_ROUTE_GPIO : CYWFM_GIO_ROUTE_OWN);
}

void
cywfmGioWordsOf(bool output, bool high, int pin, uint32_t *data,
    uint32_t *dir)
{
	uint32_t bit = 1u << pin;

	*data = high ? bit : 0;
	*dir = output ? 0 : bit;
}

bool
cywfmGioLineAsFirmware(uint32_t data, uint32_t dir, int pin)
{
	uint32_t bit = 1u << pin;

	return ((dir & bit) == 0 && (data & bit) != 0);
}

uint32_t
cywfmGioWord(uint32_t data, int pin, bool high)
{
	uint32_t bit = 1u << pin;

	return (high ? (data | bit) : (data & ~bit));
}

bool
cywfmGioWriteOk(uint32_t before, uint32_t after, int pin, bool high)
{

	return (after == cywfmGioWord(before, pin, high));
}

bool
cywfmGioOutputsKept(uint32_t d0, uint32_t dir0, uint32_t now, int pin)
{
	uint32_t outputs = ~dir0 & ~(1u << pin);

	return (((d0 ^ now) & outputs) == 0);
}

const struct cywfmWlOnStep *
cywfmWlOnStepAt(unsigned i)
{

	if (i >= sizeof(cywfmWlOnSteps) / sizeof(cywfmWlOnSteps[0]))
		return (NULL);
	return (&cywfmWlOnSteps[i]);
}

void
cywfmGioPinText(char *buf, size_t len, uint32_t data, uint32_t dir, int pin)
{
	uint32_t bit = 1u << pin;

	snprintf(buf, len, "pin %d %s %s", pin, (dir & bit) != 0 ? "in" : "out",
	    (data & bit) != 0 ? "high" : "low");
}

void
cywfmGioText(char *buf, size_t len, enum cywfmGioState state,
    enum cywfmGioGuard guard, uint32_t word1, uint32_t word2)
{

	switch (state) {
	case CYWFM_GIO_STATE_NOT_USED:
		snprintf(buf, len, "not used: %s", cywfmGioGuardText(guard));
		break;
	case CYWFM_GIO_STATE_CHECKED:
		snprintf(buf, len, "checked: data 0x%08x dir 0x%08x",
		    (unsigned)word1, (unsigned)word2);
		break;
	case CYWFM_GIO_STATE_CYCLED:
		snprintf(buf, len, "cycled: data 0x%08x", (unsigned)word1);
		break;
	case CYWFM_GIO_STATE_FAILED:
		snprintf(buf, len, "failed: before 0x%08x after 0x%08x",
		    (unsigned)word1, (unsigned)word2);
		break;
	case CYWFM_GIO_STATE_CHECKED_GPIO:
		snprintf(buf, len, "checked through gpio(4): pin %u out high",
		    (unsigned)word1);
		break;
	case CYWFM_GIO_STATE_CYCLED_GPIO:
		snprintf(buf, len, "cycled through gpio(4): pin %u",
		    (unsigned)word1);
		break;
	case CYWFM_GIO_STATE_FAILED_GPIO:
		snprintf(buf, len, "failed through gpio(4): pin %u error %d",
		    (unsigned)word1, (int)word2);
		break;
	default:
		snprintf(buf, len, "off");
		break;
	}
}
