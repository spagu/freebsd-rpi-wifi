/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Chip-side helpers.  See cywfm_chip.h.  Values read from the chip are
 * untrusted: decoding never indexes anything with them.
 */

#include "cywfm_chip.h"

/* Window register contents: address bit 15 and bits 16-31. */
#define	WINDOW_MASK		(~(uint32_t)(CYWFM_BP_WINDOW_SIZE - 1))
#define	WINDOW_LOW(w)		(((w) >> 8) & 0x80)
#define	WINDOW_MID(w)		(((w) >> 16) & 0xff)
#define	WINDOW_HIGH(w)		(((w) >> 24) & 0xff)

/* Fields of the chip ID register. */
#define	CHIPID_ID(r)		((r) & 0xffff)
#define	CHIPID_REV(r)		(((r) >> 16) & 0xf)
#define	CHIPID_PACKAGE(r)	(((r) >> 20) & 0xf)
#define	CHIPID_CORES(r)		(((r) >> 24) & 0xf)
#define	CHIPID_TYPE(r)		(((r) >> 28) & 0xf)

/*
 * Chips the module recognises.  The Raspberry Pi 4's CYW43455 reports
 * card ID 0xa9a6, which public SDIO ID tables list for the CYW43430; its
 * chip ID register reads 0x4345 rev 6 (docs/hardware.md, Finding 3,
 * verified 2026-11-26).  The chip ID register, not the CIS, decides
 * which chip is present.
 *
 * Chip number 0x4345 is two chips told apart by revision, as in OpenBSD
 * bwfm(4) and Linux brcmfmac: revision 9 is the CYW43456 (Raspberry Pi
 * 400), every other revision the CYW43455.  They take different
 * firmware files.  The CYW43456 has not been run with this module; its
 * card ID is not known here, so it has no CIS entry.
 *
 * The RAM of the Cortex-R4 of both starts at backplane address
 * 0x198000, as in bwfm(4) and brcmfmac; its size is read from the core.
 * The firmware files carry the base names the Linux brcmfmac driver
 * uses, so files installed for Linux are found under the same names.
 *
 * Chip number 43430 (0xa9a6, which is also its card ID) has an ARM
 * Cortex-M3 and a separate memory core; its RAM starts at backplane
 * address 0.  Revision 1 is the CYW43438 of the Raspberry Pi 3 Model B
 * and Zero W, and also the 43436s of the Zero 2 W, which takes other
 * files: that choice belongs to the board (cywfm_board.c).  Revision 1
 * has run on the Zero 2 W with the 43436s files and on the Pi 3 Model B
 * with the 43436s code file under the 43430 name; later revisions have
 * not run.
 */
#define	CYW4345_RAM	0x198000u
#define	CYW43455_FW	"brcmfmac43455-sdio"
#define	CYW43456_FW	"brcmfmac43456-sdio"
#define	CYW43456_REVS	(1u << 9)
#define	CYW43455_REVS	(~CYW43456_REVS)
#define	BCM43430_RAM	0u
#define	BCM43430_FW	"brcmfmac43430-sdio"
#define	BCM43430B0_FW	"brcmfmac43430b0-sdio"
#define	BCM43430_REVS	(1u << 1)
#define	BCM43430B0_REVS	(~(uint32_t)3)
#define	MAX_REV		31

/*
 * Monitor frame format (cywfm_chip.h): measured for the CYW43455 (run
 * mon3) and the BCM43430 revision 1 as the 43436s (runs zm1, zm2).  The
 * CYW43456 and the BCM43430B0 take the format of their family, never run.
 */
static const struct cywfmChipInfo cywfmChips[] = {
	{ 0x4345, 0x4345, CYW43455_REVS, CYW4345_RAM, "CYW43455",
	    CYW43455_FW, true, CYWFM_MON_FMT_RXSTS },
	{ 0xa9bf, 0x4345, CYW43455_REVS, CYW4345_RAM, "CYW43455",
	    CYW43455_FW, true, CYWFM_MON_FMT_RXSTS },
	{ 0xa9a6, 0x4345, CYW43455_REVS, CYW4345_RAM, "CYW43455",
	    CYW43455_FW, true, CYWFM_MON_FMT_RXSTS },
	{ 0, 0x4345, CYW43456_REVS, CYW4345_RAM, "CYW43456",
	    CYW43456_FW, false, CYWFM_MON_FMT_RXSTS },
	{ CYWFM_CHIP_43430, CYWFM_CHIP_43430, BCM43430_REVS, BCM43430_RAM,
	    "BCM43430", BCM43430_FW, true, CYWFM_MON_FMT_BARE },
	{ CYWFM_CHIP_43430, CYWFM_CHIP_43430, BCM43430B0_REVS, BCM43430_RAM,
	    "BCM43430B0", BCM43430B0_FW, false, CYWFM_MON_FMT_BARE },
};

#define	NUM_CHIPS	(sizeof(cywfmChips) / sizeof(cywfmChips[0]))

/* Base of the 32 KB backplane window that contains addr. */
uint32_t
cywfmBpWindow(uint32_t addr)
{

	return (addr & WINDOW_MASK);
}

/* Bytes for the low, middle and high window registers, in that order. */
void
cywfmBpWindowRegs(uint32_t window, uint8_t regs[3])
{

	regs[0] = WINDOW_LOW(window);
	regs[1] = WINDOW_MID(window);
	regs[2] = WINDOW_HIGH(window);
}

/*
 * Function 1 address of a 32-bit access to backplane address addr,
 * once the window holds it.  Registers are 32 bits wide and aligned, so
 * an unaligned address is refused.
 */
bool
cywfmBpAddr(uint32_t addr, uint32_t *f1Addr)
{

	if ((addr & 3) != 0)
		return (false);
	*f1Addr = (addr & (CYWFM_BP_WINDOW_SIZE - 1)) | CYWFM_BP_ACCESS_32;
	return (true);
}

/*
 * The chip latches a clock request it accepts; the two status bits may
 * already be set by the time the register is read back.
 */
bool
cywfmClkReqAccepted(uint8_t request, uint8_t readBack)
{

	return ((readBack & ~(CYWFM_CLK_ALP_AVAIL | CYWFM_CLK_HT_AVAIL)) ==
	    request);
}

/* True once the ALP clock runs. */
bool
cywfmClkAlpUp(uint8_t csr)
{

	return ((csr & CYWFM_CLK_ALP_AVAIL) != 0);
}

/* True once the chip holds "keep SDIO on" and reports itself on. */
bool
cywfmSleepAwake(uint8_t csr)
{

	return ((csr & (CYWFM_SLEEP_KSO | CYWFM_SLEEP_DEVON)) ==
	    (CYWFM_SLEEP_KSO | CYWFM_SLEEP_DEVON));
}

/* True once the HT clock runs. */
bool
cywfmClkHtUp(uint8_t csr)
{

	return ((csr & CYWFM_CLK_HT_AVAIL) != 0);
}

/*
 * Bytes of a memory transfer of left bytes at addr that one command can
 * move: at most max, and never past the end of the window holding addr.
 */
size_t
cywfmBpChunk(uint32_t addr, size_t left, size_t max)
{
	size_t toEnd;

	toEnd = CYWFM_BP_WINDOW_SIZE - (addr & (CYWFM_BP_WINDOW_SIZE - 1));
	if (left > toEnd)
		left = toEnd;
	return (left < max ? left : max);
}

void
cywfmChipIdDecode(uint32_t reg, struct cywfmChipId *chip)
{

	chip->id = CHIPID_ID(reg);
	chip->rev = CHIPID_REV(reg);
	chip->package = CHIPID_PACKAGE(reg);
	chip->numCores = CHIPID_CORES(reg);
	chip->busType = CHIPID_TYPE(reg);
}

/* Known chip with this CIS card ID, or NULL. */
const struct cywfmChipInfo *
cywfmChipBySdioDevice(uint16_t sdioDevice)
{
	size_t i;

	if (sdioDevice == 0)
		return (NULL);
	for (i = 0; i < NUM_CHIPS; i++)
		if (cywfmChips[i].sdioDevice == sdioDevice)
			return (&cywfmChips[i]);
	return (NULL);
}

/* True when the table lists this card ID for this chip number. */
bool
cywfmChipSdioMatches(uint16_t sdioDevice, uint16_t chipId)
{
	size_t i;

	for (i = 0; i < NUM_CHIPS; i++)
		if (sdioDevice != 0 && cywfmChips[i].sdioDevice == sdioDevice &&
		    cywfmChips[i].chipId == chipId)
			return (true);
	return (false);
}

/* Known chip with this chip number at this revision, or NULL. */
const struct cywfmChipInfo *
cywfmChipById(uint16_t chipId, uint8_t rev)
{
	size_t i;

	if (rev > MAX_REV)
		return (NULL);
	for (i = 0; i < NUM_CHIPS; i++)
		if (cywfmChips[i].chipId == chipId &&
		    (cywfmChips[i].revMask & (1u << rev)) != 0)
			return (&cywfmChips[i]);
	return (NULL);
}
