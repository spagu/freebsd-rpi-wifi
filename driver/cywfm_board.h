/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * What differs between boards, with no kernel dependencies: which pins
 * the module may take, where the chip's power line is, the order of the
 * power-up, and firmware files that the chip ID register alone does not
 * select.  cywfm_board.[ch] is compiled into the kernel module and into
 * the host tests (tests/).
 *
 * A board is found by the first "compatible" string of the device tree
 * root.  A board that is not listed gets the last entry: the hardware
 * fields of the Raspberry Pi 4 profile, which is what the module did
 * before it knew boards, and no tuning default.
 *
 *   Raspberry Pi 4 Model B   the stock boot routes the Arasan controller
 *                            to GPIO 48-53, where nothing is connected:
 *                            those go to inputs and GPIO 34-39 to the
 *                            controller.  WL_ON is a line of the
 *                            firmware GPIO expander.
 *   Raspberry Pi Zero 2 W    GPIO 48-53 are the SD card and are never
 *                            touched.  WL_ON is SoC GPIO 41.  The chip
 *                            answers only when it is switched on while
 *                            GPIO 34-39 are inputs with pull-ups; the
 *                            lines go to the controller afterwards
 *                            (docs/boards.md, measured 2026-11-27).
 *                            The SD card is on the other controller
 *                            type, with its own interrupt line.
 *   Raspberry Pi 5 Model B   another SoC (BCM2712).  Started by UEFI
 *                            firmware with ACPI and no device tree, so
 *                            the board is known by its SMBIOS product
 *                            name.  The stock kernel attaches a generic
 *                            controller driver (sdhci_acpi) to the
 *                            Wi-Fi slot at 0x1001100000 and leaves an
 *                            idle mmc bus on it, as on the other
 *                            boards (read from a board, 2026-11-28);
 *                            pins and the power line stay with the
 *                            boot firmware.  Not run with the module
 *                            yet.
 *   Compute Module 5, 500    same SoC; nothing read from such a board,
 *                            so only the kernel's SDIO bus (bus
 *                            "sdiob") is offered.
 *
 * Three fields (cardIntrOn, f2BlockOn, busHsOn) say which performance
 * switches the board turns on when hw.cywfm.card_intr, f2_block or
 * bus_hs is left at -1 (CYWFM_TUNE_BOARD).  Turning one off for a board
 * is one line in cywfmBoards[].  cywfmBoardTune() resolves a tunable.
 * Today only the Pi 4 entry sets one, cardIntrOn.
 *
 * sharedIrq says that the Wi-Fi controller shares its interrupt line
 * with the SD card's controller (BCM2711): there the module must not
 * poll without the status filter of cywfm_irqfix.c.
 */

#ifndef _CYWFM_BOARD_H_
#define	_CYWFM_BOARD_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

/* Value of a tunable that leaves the choice to the board profile. */
#define	CYWFM_TUNE_BOARD	(-1)

/* A firmware choice of one board for one chip number and revision set. */
struct cywfmBoardFw {
	uint16_t	chipId;
	uint32_t	revMask;	/* bit n = chip revision n */
	const char	*fwBase;	/* file base name */
	bool		hasClm;		/* a regulatory file comes with it */
};

struct cywfmBoard {
	const char	*compatible;	/* device tree name, NULL: any other */
	const char	*name;
	bool		freeCardPins;	/* GPIO 48-53 to inputs at load */
	bool		pullUpStart;	/* power up on pulled-up inputs */
	bool		sharedIrq;	/* interrupt shared with the SD card */
	int		wlOnSocPin;	/* SoC GPIO of WL_ON, -1: expander */
	bool		sdiobOnly;	/* no route on the classic MMC stack */
	const struct cywfmBoardFw *fw;	/* overrides of the chip table */
	size_t		numFw;
	/* Boards started without a device tree (UEFI with ACPI). */
	const char	*product;	/* SMBIOS system product, or NULL */
	const char	*hostDriver;	/* controller driver, NULL: sdhci_bcm
					   at the device tree node */
	uint64_t	hostMemStart;	/* its register address */
	bool		fwPins;		/* pins and power line stay with the
					   boot firmware: touch none */
	/*
	 * WL_ON as a pin of the SoC's GIO block, which the module may
	 * drive only with hw.cywfm.pi5_wl_on (cywfm_gio.c); gioBase 0:
	 * none, and gioWlOnPin is not used.
	 */
	uint64_t	gioBase;	/* physical address of GIO bank 0 */
	int		gioWlOnPin;
	/* What -1 (CYWFM_TUNE_BOARD) of each switch means on this board. */
	bool		cardIntrOn;	/* hw.cywfm.card_intr -1 means on */
	bool		f2BlockOn;	/* hw.cywfm.f2_block -1 means on */
	bool		busHsOn;	/* hw.cywfm.bus_hs -1 means on */
};

const struct cywfmBoard *cywfmBoardFind(const char *compatible);
const char *cywfmBoardByProduct(const char *product);
bool	cywfmBoardTune(int tunable, bool boardOn);
const struct cywfmBoardFw *cywfmBoardFwFind(const struct cywfmBoard *board,
	    uint16_t chipId, uint8_t rev);

#endif /* _CYWFM_BOARD_H_ */
