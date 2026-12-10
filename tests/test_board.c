/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_board.c. */

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_board.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testFind(void)
{
	static const char *const pi5Names[] = { "raspberrypi,5-model-b",
	    "raspberrypi,5-compute-module", "raspberrypi,500" };
	const struct cywfmBoard *zero, *pi3, *pi4, *pi5, *other;
	size_t i;

	zero = cywfmBoardFind("raspberrypi,model-zero-2-w");
	CHECK(strcmp(zero->name, "Raspberry Pi Zero 2 W") == 0);
	/* The SD card's pins stay alone; WL_ON is SoC GPIO 41. */
	CHECK(!zero->freeCardPins && zero->pullUpStart &&
	    zero->wlOnSocPin == 41);
	/* Its SD card has its own controller type and interrupt line. */
	CHECK(!zero->sharedIrq);

	/*
	 * The Pi 3 Model B: the SD card lives on GPIO 48-53, so those pins
	 * are never taken; WL_ON is on the expander, the interrupt is the
	 * controller's own and the chip table names the files.
	 */
	pi3 = cywfmBoardFind("raspberrypi,3-model-b");
	CHECK(strcmp(pi3->name, "Raspberry Pi 3 Model B") == 0);
	CHECK(pi3 != zero && !pi3->freeCardPins && !pi3->pullUpStart &&
	    pi3->wlOnSocPin < 0 && !pi3->sharedIrq);
	CHECK(pi3->numFw == 0 && pi3->fw == NULL && !pi3->sdiobOnly &&
	    pi3->hostDriver == NULL && !pi3->fwPins && pi3->product == NULL);
	CHECK(cywfmBoardFwFind(pi3, 0xa9a6, 1) == NULL);
	CHECK(!pi3->cardIntrOn && !pi3->f2BlockOn && !pi3->busHsOn);

	pi4 = cywfmBoardFind("raspberrypi,4-model-b");
	CHECK(strcmp(pi4->name, "Raspberry Pi 4 Model B") == 0);
	CHECK(pi4->freeCardPins && !pi4->pullUpStart && pi4->wlOnSocPin < 0);
	CHECK(pi4->numFw == 0);
	/* BCM2711: one line for both controllers, the filter is needed. */
	CHECK(pi4->sharedIrq);

	CHECK(!pi4->sdiobOnly && !zero->sdiobOnly);

	/* Boards with a device tree: the Arasan controller at its node. */
	CHECK(pi4->hostDriver == NULL && zero->hostDriver == NULL);
	CHECK(!pi4->fwPins && !zero->fwPins && pi4->product == NULL);

	/*
	 * The Pi 5 family: no pin of the BCM2711 kind to take and no
	 * shared interrupt.
	 */
	for (i = 0; i < sizeof(pi5Names) / sizeof(pi5Names[0]); i++) {
		pi5 = cywfmBoardFind(pi5Names[i]);
		CHECK(pi5 != pi4 && pi5 != zero);
		CHECK(!pi5->freeCardPins && !pi5->pullUpStart &&
		    !pi5->sharedIrq);
		CHECK(pi5->wlOnSocPin < 0 && pi5->numFw == 0);
	}
	/*
	 * The Pi 5 Model B as read from the board: a generic controller
	 * driver at the slot's address, pins left to the firmware, and a
	 * route on the classic stack.  The other two were never read.
	 */
	pi5 = cywfmBoardFind("raspberrypi,5-model-b");
	CHECK(strcmp(pi5->name, "Raspberry Pi 5 Model B") == 0);
	CHECK(!pi5->sdiobOnly && pi5->fwPins);
	CHECK(strcmp(pi5->hostDriver, "sdhci_acpi") == 0 &&
	    pi5->hostMemStart == 0x1001100000ull);
	CHECK(cywfmBoardFind("raspberrypi,5-compute-module")->sdiobOnly);
	CHECK(cywfmBoardFind("raspberrypi,500")->sdiobOnly);
	/* WL_ON on GIO bank 0, pin 28; only the Pi 5 Model B. */
	CHECK(pi5->gioBase == 0x107d508500ull && pi5->gioWlOnPin == 28);
	CHECK(cywfmBoardFind("raspberrypi,5-compute-module")->gioBase == 0);
	CHECK(cywfmBoardFind("raspberrypi,500")->gioBase == 0);
	CHECK(pi4->gioBase == 0 && zero->gioBase == 0);

	/* Without a device tree the SMBIOS product name finds the board. */
	CHECK(strcmp(cywfmBoardByProduct("Raspberry Pi 5 Model B"),
	    "raspberrypi,5-model-b") == 0);
	CHECK(cywfmBoardByProduct("Raspberry Pi 5 Model B Rev 1.0") == NULL);
	CHECK(cywfmBoardByProduct("Raspberry Pi 4 Model B") == NULL);
	CHECK(cywfmBoardByProduct("") == NULL);
	CHECK(cywfmBoardByProduct(NULL) == NULL);

	/* Any other board, no name at all: the fallback, not the Pi 4. */
	other = cywfmBoardFind(NULL);
	CHECK(other != pi4 && other != zero);
	CHECK(cywfmBoardFind("raspberrypi,400") == other);
	CHECK(cywfmBoardFind("") == other);
	/* Only the whole name counts. */
	CHECK(cywfmBoardFind("raspberrypi,model-zero-2-w-x") == other);
	CHECK(cywfmBoardFind("raspberrypi,model-zero-2") == other);
	CHECK(cywfmBoardFind("raspberrypi,4-model-b-x") == other);
	CHECK(cywfmBoardFind("raspberrypi,4-model") == other);
	CHECK(cywfmBoardFind("raspberrypi,3-model-b-plus") == other);
	CHECK(pi3 != other && pi3 != pi4);
	CHECK(strcmp(other->name, "unlisted board, Raspberry Pi 4 pins") == 0);
	/* The fallback has the hardware of the Pi 4 entry, no tuning. */
	CHECK(other->compatible == NULL);
	CHECK(other->freeCardPins == pi4->freeCardPins &&
	    other->pullUpStart == pi4->pullUpStart &&
	    other->sharedIrq == pi4->sharedIrq &&
	    other->wlOnSocPin == pi4->wlOnSocPin &&
	    other->sdiobOnly == pi4->sdiobOnly &&
	    other->numFw == pi4->numFw && other->fw == pi4->fw &&
	    other->hostDriver == pi4->hostDriver &&
	    other->hostMemStart == pi4->hostMemStart &&
	    other->fwPins == pi4->fwPins && other->product == pi4->product &&
	    other->gioBase == pi4->gioBase &&
	    other->gioWlOnPin == pi4->gioWlOnPin);
	CHECK(!other->cardIntrOn && !other->f2BlockOn && !other->busHsOn);
}

static void
testTuneFields(void)
{
	static const char *const offNames[] = { "raspberrypi,model-zero-2-w",
	    "raspberrypi,5-model-b", "raspberrypi,5-compute-module",
	    "raspberrypi,500", "", NULL };
	const struct cywfmBoard *b;
	size_t i;

	b = cywfmBoardFind("raspberrypi,4-model-b");
	CHECK(b->cardIntrOn && !b->f2BlockOn && !b->busHsOn);
	for (i = 0; i < sizeof(offNames) / sizeof(offNames[0]); i++) {
		b = cywfmBoardFind(offNames[i]);
		CHECK(!b->cardIntrOn && !b->f2BlockOn && !b->busHsOn);
	}
}

static void
testTune(void)
{
	static const int on[] = { 1, 2, -2, INT_MAX, INT_MIN };
	size_t i;

	CHECK(CYWFM_TUNE_BOARD == -1);
	CHECK(!cywfmBoardTune(0, true));
	CHECK(!cywfmBoardTune(0, false));
	CHECK(cywfmBoardTune(-1, true));
	CHECK(!cywfmBoardTune(-1, false));
	CHECK(cywfmBoardTune(CYWFM_TUNE_BOARD, true));
	for (i = 0; i < sizeof(on) / sizeof(on[0]); i++) {
		CHECK(cywfmBoardTune(on[i], false));
		CHECK(cywfmBoardTune(on[i], true));
	}
}

static void
testFirmware(void)
{
	const struct cywfmBoard *zero, *pi4;
	const struct cywfmBoardFw *fw;

	zero = cywfmBoardFind("raspberrypi,model-zero-2-w");
	pi4 = cywfmBoardFind("raspberrypi,4-model-b");

	/* The table of the Zero 2 W's device tree: by chip revision. */
	fw = cywfmBoardFwFind(zero, 0xa9a6, 1);
	CHECK(fw != NULL && strcmp(fw->fwBase, "brcmfmac43436s-sdio") == 0 &&
	    !fw->hasClm);
	fw = cywfmBoardFwFind(zero, 0xa9a6, 2);
	CHECK(fw != NULL && strcmp(fw->fwBase, "brcmfmac43436-sdio") == 0 &&
	    fw->hasClm);
	CHECK(cywfmBoardFwFind(zero, 0xa9a6, 0) == NULL);
	CHECK(cywfmBoardFwFind(zero, 0xa9a6, 3) == NULL);
	CHECK(cywfmBoardFwFind(zero, 0x4345, 1) == NULL);
	/* A revision the mask cannot hold is no entry, not a shift fault. */
	CHECK(cywfmBoardFwFind(zero, 0xa9a6, 32) == NULL);
	CHECK(cywfmBoardFwFind(zero, 0xa9a6, 255) == NULL);

	/* The Pi 4 leaves the choice to the chip table. */
	CHECK(cywfmBoardFwFind(pi4, 0x4345, 6) == NULL);
	CHECK(cywfmBoardFwFind(pi4, 0xa9a6, 1) == NULL);
}

int
main(void)
{

	testFind();
	testFirmware();
	testTuneFields();
	testTune();
	if (failures != 0) {
		printf("%d check(s) failed\n", failures);
		return (1);
	}
	printf("all checks passed\n");
	return (0);
}
