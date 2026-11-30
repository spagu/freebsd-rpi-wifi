/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_intr.c (card interrupt, T55). */

#include <stdio.h>

#include "cywfm_intr.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Signal enable of an idle SD card slot (docs/hardware.md, run 3). */
#define	SDHCI_INIT_MASK	0x01ff003bu

static void
testConstants(void)
{

	/* SDIO 2.00 CCCR and dev/sdhci/sdhci.h of 15.1. */
	CHECK(CYWFM_CCCR_INT_ENABLE == 0x04);
	CHECK(CYWFM_CCCR_INT_PENDING == 0x05);
	CHECK(CYWFM_CCCR_IEN_WIFI == 0x07);
	CHECK(CYWFM_SDHCI_INT_ENABLE == 0x34);
	CHECK(CYWFM_SDHCI_SIGNAL_ENABLE == 0x38);
	CHECK(CYWFM_INT_CARD == 0x100u);
	/* The stock mask has no card interrupt (sdhci.c, sdhci_init()). */
	CHECK((SDHCI_INIT_MASK & CYWFM_INT_CARD) == 0);
}

static void
testDecide(void)
{

	CHECK(cywfmIntrDecide(0, true) == CYWFM_INTR_OFF);
	CHECK(cywfmIntrDecide(0, false) == CYWFM_INTR_OFF);
	CHECK(cywfmIntrDecide(1, true) == CYWFM_INTR_ON);
	CHECK(cywfmIntrDecide(1, false) == CYWFM_INTR_NO_ROUTE);
	/* Any value but 0 asks for it, as for the other switches. */
	CHECK(cywfmIntrDecide(-1, true) == CYWFM_INTR_ON);
}

static void
testCccr(void)
{

	CHECK(cywfmIntrCccrValue(0x00, true) == 0x07);
	/* Bits of other functions stay as the card has them. */
	CHECK(cywfmIntrCccrValue(0x08, true) == 0x0f);
	CHECK(cywfmIntrCccrValue(0x07, true) == 0x07);
	/* Off: every function and the master bit. */
	CHECK(cywfmIntrCccrValue(0xff, false) == 0x00);
	CHECK(cywfmIntrCccrValue(0x00, false) == 0x00);

	CHECK(cywfmIntrCccrHeld(0x07));
	CHECK(cywfmIntrCccrHeld(0xff));
	CHECK(!cywfmIntrCccrHeld(0x06));	/* master bit missing */
	CHECK(!cywfmIntrCccrHeld(0x03));	/* function 2 missing */
	CHECK(!cywfmIntrCccrHeld(0x00));
}

static void
testHostMask(void)
{

	CHECK(cywfmIntrHostMask(SDHCI_INIT_MASK, true) ==
	    (SDHCI_INIT_MASK | CYWFM_INT_CARD));
	CHECK(cywfmIntrHostMask(SDHCI_INIT_MASK | CYWFM_INT_CARD, false) ==
	    SDHCI_INIT_MASK);
	/* Idempotent both ways. */
	CHECK(cywfmIntrHostMask(CYWFM_INT_CARD, true) == CYWFM_INT_CARD);
	CHECK(cywfmIntrHostMask(SDHCI_INIT_MASK, false) == SDHCI_INIT_MASK);
	/* Signal enable during DMA (data bits masked) keeps its shape. */
	CHECK(cywfmIntrHostMask(SDHCI_INIT_MASK & ~0x32u, true) ==
	    ((SDHCI_INIT_MASK & ~0x32u) | CYWFM_INT_CARD));
}

static void
testFilter(void)
{
	bool seen;

	/* Wi-Fi slot: the bit is taken out and reported. */
	CHECK(cywfmIntrFilterStatus(CYWFM_INT_CARD, true, &seen) == 0);
	CHECK(seen);
	CHECK(cywfmIntrFilterStatus(CYWFM_INT_CARD | 0x1u, true, &seen) ==
	    0x1u);
	CHECK(seen);
	CHECK(cywfmIntrFilterStatus(0x1u, true, &seen) == 0x1u);
	CHECK(!seen);
	CHECK(cywfmIntrFilterStatus(0, true, &seen) == 0);
	CHECK(!seen);
	/* Controller gone: all ones pass, nothing seen. */
	CHECK(cywfmIntrFilterStatus(CYWFM_INTR_GONE, true, &seen) ==
	    CYWFM_INTR_GONE);
	CHECK(!seen);
	/* Another slot (the SD card): unchanged. */
	seen = true;
	CHECK(cywfmIntrFilterStatus(CYWFM_INT_CARD | 0x2u, false, &seen) ==
	    (CYWFM_INT_CARD | 0x2u));
	CHECK(!seen);
}

static void
testSleep(void)
{

	CHECK(cywfmIntrSleep(false, 1));
	CHECK(cywfmIntrSleep(false, 100));
	CHECK(!cywfmIntrSleep(true, 1));	/* interrupt in the round */
	CHECK(!cywfmIntrSleep(false, 0));	/* packets to send */
	CHECK(!cywfmIntrSleep(true, 0));
}

int
main(void)
{

	testConstants();
	testDecide();
	testCccr();
	testHostMask();
	testFilter();
	testSleep();
	if (failures != 0) {
		printf("test_intr: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_intr: all passed\n");
	return (0);
}
