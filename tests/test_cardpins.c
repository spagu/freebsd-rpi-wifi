/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_cardpins.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_cardpins.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
fill(const char *f[CYWFM_CARD_PINS], const char *func)
{
	int i;

	for (i = 0; i < CYWFM_CARD_PINS; i++)
		f[i] = func;
}

int
main(void)
{
	const char *f[CYWFM_CARD_PINS];
	static const char *const other[] = { "input", "", "alt3x", "alt",
	    "alt0", "ALT3" };
	size_t j;
	int i;

	/*
	 * Pi 4, stock: Arasan on the pins.  A card on that controller
	 * (dtoverlay=mmc) is refused by the host check before the pins
	 * are set up, so it does not reach this decision.
	 */
	fill(f, "alt3");
	CHECK(cywfmCardPinsFreeable(f));
	/* Pi 3 B, Zero 2 W: the SDHOST controller (alt0) is on the pins. */
	fill(f, "alt0");
	CHECK(!cywfmCardPinsFreeable(f));
	/* Any one pin that is not alt3 keeps them all. */
	for (i = 0; i < CYWFM_CARD_PINS; i++)
		for (j = 0; j < sizeof(other) / sizeof(other[0]); j++) {
			fill(f, "alt3");
			f[i] = other[j];
			CHECK(!cywfmCardPinsFreeable(f));
		}
	if (failures == 0)
		printf("test_cardpins: all passed\n");
	return (failures != 0);
}
