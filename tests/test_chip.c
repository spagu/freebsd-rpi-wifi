/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_chip.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_chip.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testWindow(void)
{
	uint8_t regs[3];
	uint32_t f1;

	/* Chip ID register: window at the chip common base, offset 0. */
	CHECK(cywfmBpWindow(CYWFM_CHIPCOMMON_BASE) == 0x18000000u);
	cywfmBpWindowRegs(0x18000000u, regs);
	CHECK(regs[0] == 0x00 && regs[1] == 0x00 && regs[2] == 0x18);
	CHECK(cywfmBpAddr(0x18000000u, &f1));
	CHECK(f1 == 0x8000);

	/* Upper half of a 64 KB page: bit 15 goes to the low register. */
	CHECK(cywfmBpWindow(0x1800c0fcu) == 0x18008000u);
	cywfmBpWindowRegs(0x18008000u, regs);
	CHECK(regs[0] == 0x80 && regs[1] == 0x00 && regs[2] == 0x18);
	CHECK(cywfmBpAddr(0x1800c0fcu, &f1));
	CHECK(f1 == 0xc0fc);

	/* Middle byte. */
	CHECK(cywfmBpWindow(0x18103000u) == 0x18100000u);
	cywfmBpWindowRegs(0x18100000u, regs);
	CHECK(regs[0] == 0x00 && regs[1] == 0x10 && regs[2] == 0x18);
	CHECK(cywfmBpAddr(0x18103000u, &f1));
	CHECK(f1 == 0xb000);

	/* Top of the address space. */
	CHECK(cywfmBpWindow(0xfffffffcu) == 0xffff8000u);
	cywfmBpWindowRegs(0xffff8000u, regs);
	CHECK(regs[0] == 0x80 && regs[1] == 0xff && regs[2] == 0xff);
	CHECK(cywfmBpAddr(0xfffffffcu, &f1));
	CHECK(f1 == 0xfffc);

	/* Unaligned 32-bit access is refused and leaves the output alone. */
	f1 = 0x1234;
	CHECK(!cywfmBpAddr(0x18000002u, &f1));
	CHECK(!cywfmBpAddr(0x18000001u, &f1));
	CHECK(f1 == 0x1234);
}

static void
testClock(void)
{

	CHECK(CYWFM_CLK_INIT_REQ == 0x28);
	CHECK(CYWFM_CLK_ALP_FORCED == 0x21);
	/* Accepted, with or without the status bits already set. */
	CHECK(cywfmClkReqAccepted(0x28, 0x28));
	CHECK(cywfmClkReqAccepted(0x28, 0x68));
	CHECK(cywfmClkReqAccepted(0x28, 0xe8));
	/* Not latched, or other control bits set. */
	CHECK(!cywfmClkReqAccepted(0x28, 0x00));
	CHECK(!cywfmClkReqAccepted(0x28, 0x29));
	CHECK(!cywfmClkReqAccepted(0x28, 0xff));

	CHECK(cywfmSleepAwake(0x03));
	CHECK(cywfmSleepAwake(0xff));
	CHECK(!cywfmSleepAwake(0x01));
	CHECK(!cywfmSleepAwake(0x02));
	CHECK(!cywfmSleepAwake(0x00));

	CHECK(!cywfmClkAlpUp(0x28));
	CHECK(cywfmClkAlpUp(0x68));
	CHECK(!cywfmClkAlpUp(0x80));

	CHECK(CYWFM_CLK_HT_REQ == 0x10 && CYWFM_CLK_FORCE_HT == 0x02);
	CHECK(!cywfmClkHtUp(0x50));
	CHECK(cywfmClkHtUp(0x90));
	CHECK(cywfmClkHtUp(0xd2));
}

static void
testChunk(void)
{

	/* Limited by max. */
	CHECK(cywfmBpChunk(0x198000u, 616233, 512) == 512);
	/* Limited by what is left. */
	CHECK(cywfmBpChunk(0x198000u, 100, 512) == 100);
	CHECK(cywfmBpChunk(0x198000u, 0, 512) == 0);
	/* Limited by the end of the window. */
	CHECK(cywfmBpChunk(0x19ff00u, 616233, 512) == 0x100);
	CHECK(cywfmBpChunk(0x19fffcu, 616233, 512) == 4);
	CHECK(cywfmBpChunk(0x19fffcu, 2, 512) == 2);
	/* Window start: the whole window when max allows it. */
	CHECK(cywfmBpChunk(0x1a0000u, 0x10000, 0x10000) == 0x8000);
	/* NVRAM at the end of 800 KB of RAM at 0x198000. */
	CHECK(cywfmBpChunk(0x260000u - 1748, 1748, 512) == 512);
	CHECK(cywfmBpChunk(0xfffffffcu, 8, 512) == 4);
	/* SDIO core start values. */
	CHECK(CYWFM_SDIOD_HOSTINTS == 0x200000f0u);
	CHECK(CYWFM_SDIOD_MBOX_VERSION(CYWFM_SDPCM_PROT_VERSION) ==
	    0x00040000u);
}

static void
testChipIdDecode(void)
{
	struct cywfmChipId chip;

	/* AXI backplane, 7 cores, package 0, revision 6, chip 0x4345. */
	cywfmChipIdDecode(0x17064345u, &chip);
	CHECK(chip.id == 0x4345);
	CHECK(chip.rev == 6);
	CHECK(chip.package == 0);
	CHECK(chip.numCores == 7);
	CHECK(chip.busType == 1);

	/* Every field at a distinct value, all bits of each field used. */
	cywfmChipIdDecode(0xfa2fa9a6u, &chip);
	CHECK(chip.id == 0xa9a6);
	CHECK(chip.rev == 0xf);
	CHECK(chip.package == 2);
	CHECK(chip.numCores == 0xa);
	CHECK(chip.busType == 0xf);

	cywfmChipIdDecode(0, &chip);
	CHECK(chip.id == 0 && chip.rev == 0 && chip.package == 0 &&
	    chip.numCores == 0 && chip.busType == 0);
}

static void
testChipTable(void)
{
	const struct cywfmChipInfo *info;

	info = cywfmChipBySdioDevice(0x4345);
	CHECK(info != NULL && info->chipId == 0x4345);
	info = cywfmChipBySdioDevice(0xa9bf);
	CHECK(info != NULL && info->chipId == 0x4345 &&
	    strcmp(info->name, "CYW43455") == 0);
	info = cywfmChipBySdioDevice(0xa9a6);
	CHECK(info != NULL && info->chipId == 0x4345 &&
	    strcmp(info->name, "CYW43455") == 0);
	CHECK(cywfmChipBySdioDevice(0x1234) == NULL);

	/* A row without a card ID is not found through the CIS. */
	CHECK(cywfmChipBySdioDevice(0) == NULL);

	/* Revision 6 is the chip of the Raspberry Pi 4. */
	info = cywfmChipById(0x4345, 6);
	CHECK(info != NULL && strcmp(info->name, "CYW43455") == 0 &&
	    info->ramBase == 0x198000u && info->tested &&
	    strcmp(info->fwBase, "brcmfmac43455-sdio") == 0 &&
	    info->monFmt == CYWFM_MON_FMT_RXSTS);
	/* Revision 9 alone is the CYW43456, with firmware of its own. */
	info = cywfmChipById(0x4345, 9);
	CHECK(info != NULL && strcmp(info->name, "CYW43456") == 0 &&
	    info->ramBase == 0x198000u && !info->tested &&
	    strcmp(info->fwBase, "brcmfmac43456-sdio") == 0 &&
	    info->monFmt == CYWFM_MON_FMT_RXSTS);
	info = cywfmChipById(0x4345, 8);
	CHECK(info != NULL && strcmp(info->name, "CYW43455") == 0);
	info = cywfmChipById(0x4345, 10);
	CHECK(info != NULL && strcmp(info->name, "CYW43455") == 0);
	info = cywfmChipById(0x4345, 0);
	CHECK(info != NULL && strcmp(info->name, "CYW43455") == 0);
	info = cywfmChipById(0x4345, 31);
	CHECK(info != NULL && strcmp(info->name, "CYW43455") == 0);
	/* A revision the mask cannot hold is no chip, not a shift fault. */
	CHECK(cywfmChipById(0x4345, 32) == NULL);
	CHECK(cywfmChipById(0x4345, 255) == NULL);
	CHECK(cywfmChipById(0xa9bf, 6) == NULL);
}

/* Chip number 43430: the chip of the Zero 2 W, read as 0x1541a9a6. */
static void
testChip43430(void)
{
	const struct cywfmChipInfo *info;
	struct cywfmChipId chip;

	cywfmChipIdDecode(0x1541a9a6u, &chip);
	CHECK(chip.id == CYWFM_CHIP_43430 && chip.rev == 1 &&
	    chip.package == 4 && chip.numCores == 5 && chip.busType == 1);
	info = cywfmChipById(chip.id, chip.rev);
	CHECK(info != NULL && strcmp(info->name, "BCM43430") == 0 &&
	    info->ramBase == 0 && info->tested &&
	    strcmp(info->fwBase, "brcmfmac43430-sdio") == 0 &&
	    info->monFmt == CYWFM_MON_FMT_BARE);
	/* Revision 0 has files of its own that the module does not know. */
	CHECK(cywfmChipById(CYWFM_CHIP_43430, 0) == NULL);
	info = cywfmChipById(CYWFM_CHIP_43430, 2);
	CHECK(info != NULL && strcmp(info->name, "BCM43430B0") == 0 &&
	    info->ramBase == 0 && !info->tested &&
	    strcmp(info->fwBase, "brcmfmac43430b0-sdio") == 0 &&
	    info->monFmt == CYWFM_MON_FMT_BARE);
	info = cywfmChipById(CYWFM_CHIP_43430, 6);
	CHECK(info != NULL && strcmp(info->name, "BCM43430B0") == 0);

	/* Card ID 0xa9a6 belongs to two chip numbers. */
	CHECK(cywfmChipSdioMatches(0xa9a6, 0x4345));
	CHECK(cywfmChipSdioMatches(0xa9a6, CYWFM_CHIP_43430));
	CHECK(cywfmChipSdioMatches(0xa9bf, 0x4345));
	CHECK(!cywfmChipSdioMatches(0xa9bf, CYWFM_CHIP_43430));
	CHECK(!cywfmChipSdioMatches(0x1234, 0x4345));
	/* The CYW43456 row has no card ID; 0 never matches it. */
	CHECK(!cywfmChipSdioMatches(0, 0x4345));
}

int
main(void)
{

	testWindow();
	testClock();
	testChunk();
	testChipIdDecode();
	testChipTable();
	testChip43430();
	if (failures != 0) {
		printf("%d check(s) failed\n", failures);
		return (1);
	}
	printf("all checks passed\n");
	return (0);
}
