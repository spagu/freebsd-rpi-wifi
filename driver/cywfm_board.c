/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Board profiles.  See cywfm_board.h.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_board.h"

#define	MAX_REV		31

/*
 * The Zero 2 W's device tree carries this table itself (node
 * "firmwares" below the Wi-Fi node, tests/fixtures/zero2w-device-tree.txt): chip
 * 0xa9a6 is the 43436s at revision 1 and the 43436 at revision 2.  The
 * same chip number at revision 1 on other boards is the CYW43438 with
 * other files, so the chip table cannot hold these.  No regulatory file
 * exists for the 43436s in the firmware repository.
 */
static const struct cywfmBoardFw zero2wFw[] = {
	{ 0xa9a6, 1u << 1, "brcmfmac43436s-sdio", false },
	{ 0xa9a6, 1u << 2, "brcmfmac43436-sdio", true },
};

/* The last entry, without a device tree name, is the fallback. */
static const struct cywfmBoard cywfmBoards[] = {
	{
		.compatible = "raspberrypi,model-zero-2-w",
		.name = "Raspberry Pi Zero 2 W",
		.pullUpStart = true,
		.wlOnSocPin = 41,
		.fw = zero2wFw,
		.numFw = sizeof(zero2wFw) / sizeof(zero2wFw[0]),
	},
	{
		/*
		 * BCM2837: the SD card is on the SDHOST controller over GPIO
		 * 48-53 with its own interrupt, the Arasan controller reaches
		 * the chip over GPIO 34-39 and WL_ON is line 1 of the firmware
		 * expander (the board's device tree).  The chip table names
		 * the files of chip 0xa9a6 revision 1 on this board.
		 */
		.compatible = "raspberrypi,3-model-b",
		.name = "Raspberry Pi 3 Model B",
		.wlOnSocPin = -1,
	},
	{
		.compatible = "raspberrypi,5-model-b",
		.name = "Raspberry Pi 5 Model B",
		.wlOnSocPin = -1,
		.product = "Raspberry Pi 5 Model B",
		.hostDriver = "sdhci_acpi",
		.hostMemStart = 0x1001100000ull,
		.fwPins = true,
		/* bcm2712-rpi-5-b.dts and the UEFI v0.3 sources agree. */
		.gioBase = 0x107d508500ull,
		.gioWlOnPin = 28,
	},
	{
		.compatible = "raspberrypi,5-compute-module",
		.name = "Raspberry Pi Compute Module 5",
		.wlOnSocPin = -1,
		.sdiobOnly = true,
	},
	{
		.compatible = "raspberrypi,500",
		.name = "Raspberry Pi 500",
		.wlOnSocPin = -1,
		.sdiobOnly = true,
	},
	{
		.compatible = "raspberrypi,4-model-b",
		.name = "Raspberry Pi 4 Model B",
		.freeCardPins = true,
		.sharedIrq = true,
		.wlOnSocPin = -1,
		.cardIntrOn = true,
	},
	{
		/*
		 * Any board not listed: the hardware of the Pi 4 entry, no
		 * tuning default.
		 */
		.name = "unlisted board, Raspberry Pi 4 pins",
		.freeCardPins = true,
		.sharedIrq = true,
		.wlOnSocPin = -1,
	},
};

#define	NUM_BOARDS	(sizeof(cywfmBoards) / sizeof(cywfmBoards[0]))

/* Profile of the board with this device tree name; never NULL. */
const struct cywfmBoard *
cywfmBoardFind(const char *compatible)
{
	size_t i;

	for (i = 0; i < NUM_BOARDS - 1; i++)
		if (compatible != NULL &&
		    strcmp(cywfmBoards[i].compatible, compatible) == 0)
			break;
	return (&cywfmBoards[i]);
}

/*
 * Whether a switch is on: tunable 0 is off, -1 (CYWFM_TUNE_BOARD) is
 * what the board profile says, any other value is on.
 */
bool
cywfmBoardTune(int tunable, bool boardOn)
{

	if (tunable == CYWFM_TUNE_BOARD)
		return (boardOn);
	return (tunable != 0);
}

/*
 * Device tree name of the board with this SMBIOS product name, for
 * machines started without a device tree; NULL when none is listed.
 */
const char *
cywfmBoardByProduct(const char *product)
{
	size_t i;

	for (i = 0; i < NUM_BOARDS && product != NULL; i++)
		if (cywfmBoards[i].product != NULL &&
		    strcmp(cywfmBoards[i].product, product) == 0)
			return (cywfmBoards[i].compatible);
	return (NULL);
}

/* The board's own firmware choice for this chip, or NULL: chip table. */
const struct cywfmBoardFw *
cywfmBoardFwFind(const struct cywfmBoard *board, uint16_t chipId,
    uint8_t rev)
{
	size_t i;

	if (rev > MAX_REV)
		return (NULL);
	for (i = 0; i < board->numFw; i++)
		if (board->fw[i].chipId == chipId &&
		    (board->fw[i].revMask & (1u << rev)) != 0)
			return (&board->fw[i]);
	return (NULL);
}
