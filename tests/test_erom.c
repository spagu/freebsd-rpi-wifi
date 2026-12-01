/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_erom.c: the EROM captured from the
 * Raspberry Pi 4's CYW43455 and hand-built tables for the corner cases.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_erom.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	NWORDS(a)	(sizeof(a) / sizeof((a)[0]))

/* Descriptor encoders. */
#define	COMP1(des, part)	(((uint32_t)(des) << 20) | ((part) << 8) | 0x01)
#define	COMP2(rev, nsw, nmw)	(((uint32_t)(rev) << 24) | ((nsw) << 19) | \
				    ((nmw) << 14) | 0x01)
#define	MPORT			0x00000003u
#define	ADDR(base, type, size)	((base) | ((type) << 6) | ((size) << 4) | 0x05)
#define	WIDE			0x08u
#define	END			0x0000000fu
#define	SLAVE			0
#define	BRIDGE			1
#define	SWRAP			2
#define	MWRAP			3
#define	SZ4K			0
#define	SZ8K			1
#define	SZ16K			2
#define	SZDESC			3
#define	BRCM			CYWFM_DESIGNER_BRCM

static const uint32_t cyw43455Erom[] = {
#include "fixtures/cyw43455-erom.inc"
};

static const uint32_t bcm43430Erom[] = {
#include "fixtures/bcm43430-erom.inc"
};

static bool
coreIs(const struct cywfmCore *c, uint16_t des, uint16_t id, uint8_t rev,
    uint32_t base, uint32_t wrap)
{

	return (c->designer == des && c->id == id && c->rev == rev &&
	    c->base == base && c->wrap == wrap);
}

/* The table read from the chip: five Broadcom cores and two ARM parts. */
static void
testCapture(void)
{
	struct cywfmCore cores[CYWFM_MAX_CORES];
	int n;

	n = cywfmEromParse(cyw43455Erom, NWORDS(cyw43455Erom), cores,
	    CYWFM_MAX_CORES);
	CHECK(n == 7);
	CHECK(coreIs(&cores[0], BRCM, 0x800, 51, 0x18000000u, 0x18100000u));
	CHECK(coreIs(&cores[1], BRCM, 0x812, 54, 0x18001000u, 0x18101000u));
	CHECK(coreIs(&cores[2], BRCM, 0x83e, 9, 0x18002000u, 0x18102000u));
	CHECK(coreIs(&cores[3], BRCM, 0x83c, 14, 0x18003000u, 0x18103000u));
	CHECK(coreIs(&cores[4], BRCM, 0x829, 21, 0x18004000u, 0x18104000u));
	CHECK(coreIs(&cores[5], 0x43b, 0x135, 0, 0, 0x18107000u));
	CHECK(coreIs(&cores[6], 0x43b, 0x240, 0, 0, 0));

	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_ARM_CR4) == &cores[2]);
	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_SDIO_DEV) == &cores[4]);
	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_SOCRAM) == NULL);

	/* The word before the end marker has the end type: not the end. */
	CHECK(!cywfmEromIsEnd(0x7fffffffu));
	CHECK(cywfmEromIsEnd(END));
	CHECK(cywfmEromParse(cyw43455Erom, 84, cores, CYWFM_MAX_CORES) ==
	    CYWFM_EROM_NO_END);
	/* Cut at the first core: the table has no end. */
	CHECK(cywfmEromParse(cyw43455Erom, 7, cores, CYWFM_MAX_CORES) ==
	    CYWFM_EROM_NO_END);
	CHECK(cywfmEromParse(cyw43455Erom, NWORDS(cyw43455Erom), cores, 4) ==
	    CYWFM_EROM_TOO_MANY);
}

/*
 * The table of the Zero 2 W chip: a Cortex-M3 with a separate memory
 * core, no Cortex-R4.
 */
static void
testCapture43430(void)
{
	struct cywfmCore cores[CYWFM_MAX_CORES];
	int n;

	n = cywfmEromParse(bcm43430Erom, NWORDS(bcm43430Erom), cores,
	    CYWFM_MAX_CORES);
	CHECK(n == 7);
	CHECK(coreIs(&cores[0], BRCM, 0x800, 49, 0x18000000u, 0x18100000u));
	CHECK(coreIs(&cores[1], BRCM, 0x812, 39, 0x18001000u, 0x18101000u));
	CHECK(coreIs(&cores[2], BRCM, 0x829, 21, 0x18002000u, 0x18102000u));
	CHECK(coreIs(&cores[3], BRCM, 0x82a, 9, 0x18003000u, 0x18103000u));
	CHECK(coreIs(&cores[4], BRCM, 0x80e, 22, 0x18004000u, 0x18104000u));
	CHECK(coreIs(&cores[5], 0x43b, 0x135, 0, 0, 0x18105000u));
	CHECK(coreIs(&cores[6], 0x43b, 0x240, 0, 0, 0x18106000u));

	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_ARM_CM3) == &cores[3]);
	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_SOCRAM) == &cores[4]);
	CHECK(cywfmCoreFind(cores, n, CYWFM_CORE_ARM_CR4) == NULL);
}

/* Table-level errors and skipped descriptors. */
static void
testStructure(void)
{
	static const uint32_t empty[] = { END };
	static const uint32_t junk[] = {
		0, ADDR(0x18000000u, SLAVE, SZ4K), MPORT, END
	};
	static const uint32_t unpaired[] = {
		COMP1(BRCM, 0x800), ADDR(0x18000000u, SLAVE, SZ4K), END
	};
	static const uint32_t lastComp[] = { COMP1(BRCM, 0x800) };
	struct cywfmCore cores[2];

	CHECK(cywfmEromParse(empty, 0, cores, 2) == CYWFM_EROM_NO_END);
	CHECK(cywfmEromParse(empty, 1, cores, 2) == 0);
	CHECK(cywfmEromParse(junk, NWORDS(junk), cores, 2) == 0);
	CHECK(cywfmEromParse(unpaired, NWORDS(unpaired), cores, 2) ==
	    CYWFM_EROM_BAD_COMP);
	CHECK(cywfmEromParse(lastComp, 1, cores, 2) == CYWFM_EROM_NO_END);
}

/* Which cores are listed, and with which regions. */
static void
testRegions(void)
{
	static const uint32_t t[] = {
		/* 0: no wrappers, not PMU or GCI: skipped. */
		COMP1(BRCM, 0x812), COMP2(1, 0, 0),
		ADDR(0x18001000u, SLAVE, SZ4K),
		/* 1: PMU without wrappers, slave only: listed, wrap 0. */
		COMP1(BRCM, CYWFM_CORE_PMU), COMP2(2, 0, 0),
		ADDR(0x18012000u, SLAVE, SZ4K),
		/* 2: GCI without wrappers or addresses: not listed. */
		COMP1(BRCM, CYWFM_CORE_GCI), COMP2(3, 0, 0),
		/* 3: slave-only core: slave wrapper, master wrapper ignored. */
		COMP1(BRCM, 0x829), COMP2(4, 1, 0),
		ADDR(0x18004000u, SLAVE, SZ8K),
		ADDR(0x18104000u, MWRAP, SZ4K),
		ADDR(0x18005000u, SLAVE, SZ4K),
		ADDR(0x18105000u, SWRAP, SZ4K),
		/* 4: master port; wide address, size words, 16K region. */
		COMP1(BRCM, 0x83e), COMP2(5, 0, 1), MPORT, MPORT,
		ADDR(0x00000000u, SLAVE, SZDESC) | WIDE, 0x1, 0x00010000u | WIDE,
		0x1, ADDR(0x00100000u, SLAVE, SZDESC), 0x00080000u,
		ADDR(0x18010000u, SLAVE, SZ16K),
		ADDR(0x18100000u, BRIDGE, SZ4K),
		ADDR(0x18002000u, SLAVE, SZ4K),
		ADDR(0x18102000u, MWRAP, SZ4K),
		/* 5: wrapper first, a second wrapper does not replace it. */
		COMP1(BRCM, 0x80e), COMP2(7, 1, 0),
		ADDR(0x18106000u, SWRAP, SZ4K),
		ADDR(0x18107000u, SWRAP, SZ4K),
		ADDR(0x18006000u, SLAVE, SZ4K),
		/* 6: neither master port nor address after the components. */
		COMP1(BRCM, 0x800), COMP2(6, 0, 1), END
	};
	struct cywfmCore cores[4];
	int n;

	n = cywfmEromParse(t, NWORDS(t), cores, 4);
	CHECK(n == 4);
	CHECK(coreIs(&cores[3], BRCM, 0x80e, 7, 0x18006000u, 0x18106000u));
	CHECK(coreIs(&cores[0], BRCM, CYWFM_CORE_PMU, 2, 0x18012000u, 0));
	CHECK(coreIs(&cores[1], BRCM, 0x829, 4, 0x18004000u, 0x18105000u));
	CHECK(coreIs(&cores[2], BRCM, 0x83e, 5, 0x18002000u, 0x18102000u));
}

/* Tables that end inside a core's region list. */
static void
testRegionEnds(void)
{
	static const uint32_t gciAtEnd[] = {
		COMP1(BRCM, CYWFM_CORE_GCI), COMP2(1, 0, 0)
	};
	static const uint32_t endInRegions[] = {
		COMP1(BRCM, 0x800), COMP2(1, 0, 1), MPORT,
		ADDR(0x18000000u, SLAVE, SZ4K), END
	};
	static const uint32_t cutInRegions[] = {
		COMP1(BRCM, 0x800), COMP2(1, 0, 1), MPORT,
		ADDR(0x18000000u, SLAVE, SZ4K), MPORT
	};
	static const uint32_t cutAtSize[] = {
		COMP1(BRCM, 0x800), COMP2(1, 0, 1), MPORT,
		ADDR(0x18000000u, SLAVE, SZDESC)
	};
	struct cywfmCore cores[2];

	CHECK(cywfmEromParse(gciAtEnd, NWORDS(gciAtEnd), cores, 2) ==
	    CYWFM_EROM_NO_END);
	CHECK(cywfmEromParse(endInRegions, NWORDS(endInRegions), cores, 2) ==
	    0);
	CHECK(cywfmEromParse(cutInRegions, NWORDS(cutInRegions), cores, 2) ==
	    CYWFM_EROM_NO_END);
	CHECK(cywfmEromParse(cutAtSize, NWORDS(cutAtSize), cores, 2) ==
	    CYWFM_EROM_NO_END);
}

/* A core that announces wrappers must have both regions to be usable. */
static void
testUsable(void)
{
	static const uint32_t noWrap[] = {
		/* Wrappers announced, next component before any address. */
		COMP1(BRCM, 0x829), COMP2(1, 1, 0),
		ADDR(0x18002000u, SLAVE, SZ4K),
		COMP1(BRCM, 0x800), COMP2(1, 0, 1), MPORT,
		ADDR(0x18000000u, SLAVE, SZ4K),
		ADDR(0x18100000u, MWRAP, SZ4K), END
	};
	static const uint32_t noSlave[] = {
		/* Required core with a wrapper only. */
		COMP1(BRCM, 0x812), COMP2(1, 1, 0),
		ADDR(0x18101000u, SWRAP, SZ4K),
		COMP1(BRCM, 0x800), COMP2(1, 0, 1), MPORT,
		ADDR(0x18000000u, SLAVE, SZ4K),
		ADDR(0x18100000u, MWRAP, SZ4K), END
	};
	struct cywfmCore cores[CYWFM_MAX_CORES];
	int n;
	size_t i;

	n = cywfmEromParse(noWrap, NWORDS(noWrap), cores, CYWFM_MAX_CORES);
	CHECK(n == 2);
	CHECK(coreIs(&cores[0], BRCM, 0x829, 1, 0x18002000u, 0));
	CHECK(!cywfmCoreUsable(&cores[0]));
	CHECK(cywfmCoreUsable(&cores[1]));
	n = cywfmEromParse(noSlave, NWORDS(noSlave), cores, CYWFM_MAX_CORES);
	CHECK(n == 2);
	CHECK(coreIs(&cores[0], BRCM, 0x812, 1, 0, 0x18101000u));
	CHECK(!cywfmCoreUsable(&cores[0]));
	CHECK(!cywfmCoreUsable(NULL));

	/* Every core the driver uses on the two real chips is usable. */
	n = cywfmEromParse(cyw43455Erom, NWORDS(cyw43455Erom), cores,
	    CYWFM_MAX_CORES);
	for (i = 0; i < 5; i++)
		CHECK(cywfmCoreUsable(&cores[i]));
	n = cywfmEromParse(bcm43430Erom, NWORDS(bcm43430Erom), cores,
	    CYWFM_MAX_CORES);
	for (i = 0; i < 5; i++)
		CHECK(cywfmCoreUsable(&cores[i]));
}

static void
testNames(void)
{
	struct cywfmCore c = { .designer = BRCM, .id = CYWFM_CORE_ARM_CR4 };

	CHECK(strcmp(cywfmCoreName(&c), "arm-cr4") == 0);
	c.id = CYWFM_CORE_CHIPCOMMON;
	CHECK(strcmp(cywfmCoreName(&c), "chipcommon") == 0);
	c.id = 0x8ff;
	CHECK(strcmp(cywfmCoreName(&c), "unknown") == 0);
	c.designer = 0x43b;
	c.id = CYWFM_CORE_ARM_CR4;
	CHECK(strcmp(cywfmCoreName(&c), "other") == 0);
	/* Another designer's part with a Broadcom ID is not found. */
	CHECK(cywfmCoreFind(&c, 1, CYWFM_CORE_ARM_CR4) == NULL);
}

static void
testCoreState(void)
{

	/* Values read from the Cortex-R4 of the CYW43455. */
	CHECK(cywfmCoreIsUp(0x21, 0));
	CHECK(cywfmCr4IsHalted(0x21, 0));
	CHECK(cywfmCoreIsUp(0x01, 0));
	CHECK(!cywfmCr4IsHalted(0x01, 0));
	/* Clock off, clocks forced, or in reset. */
	CHECK(!cywfmCoreIsUp(0x20, 0));
	CHECK(!cywfmCoreIsUp(0x23, 0));
	CHECK(!cywfmCoreIsUp(0x21, CYWFM_RESET_CTL_RESET));
	CHECK(!cywfmCr4IsHalted(0x23, 0));

	/* 8 banks of 100 KB: 800 KB as measured on the CYW43455. */
	CHECK(cywfmCr4NumBanks(0x00000044) == 8);
	CHECK(cywfmCr4NumBanks(0xffffff00) == 0);
	CHECK(cywfmCr4NumBanks(0xff) == 30);
	CHECK(cywfmCr4BankBytes(11) == 12 * 8192);
	CHECK(cywfmCr4BankBytes(0) == 8192);
	CHECK(cywfmCr4BankBytes(0xffffffc0u) == 8192);
	CHECK(cywfmCr4BankBytes(0x3f) == 64 * 8192);
}

/* The memory core that goes with a Cortex-M3. */
static void
testSocram(void)
{

	/* Revision 22, as on the Zero 2 W's chip: banks, 4-bit count. */
	CHECK(cywfmSocramHasBanks(22));
	CHECK(cywfmSocramNumBanks(0x00000040, 22) == 4);
	CHECK(cywfmSocramNumBanks(0xffffff0f, 22) == 0);
	CHECK(cywfmSocramNumBanks(0x000001f0, 22) == 15);
	/* From revision 23 the count has one more bit. */
	CHECK(cywfmSocramNumBanks(0x000001f0, 23) == 31);
	CHECK(cywfmSocramNumBanks(0x00000100, 23) == 16);
	/* The old layout has no bank registers. */
	CHECK(!cywfmSocramHasBanks(4));
	CHECK(!cywfmSocramHasBanks(7));
	CHECK(cywfmSocramHasBanks(8));
	CHECK(!cywfmSocramHasBanks(12));
	CHECK(cywfmSocramHasBanks(13));
	CHECK(cywfmSocramNumBanks(0x000000f0, 7) == 0);
	CHECK(cywfmSocramNumBanks(0x000000f0, 12) == 0);

	/* A bank is (field + 1) units of 8 KB, field 7 bits wide. */
	CHECK(cywfmSocramBankBytes(0) == 8192);
	CHECK(cywfmSocramBankBytes(15) == 16 * 8192);
	CHECK(cywfmSocramBankBytes(0x7f) == 128 * 8192);
	CHECK(cywfmSocramBankBytes(0xffffff80u) == 8192);
	CHECK(cywfmSocramBankBytes(0x0001000f) == 16 * 8192);
}

int
main(void)
{

	testCapture();
	testCapture43430();
	testStructure();
	testRegions();
	testRegionEnds();
	testUsable();
	testNames();
	testCoreState();
	testSocram();
	if (failures != 0) {
		printf("%d check(s) failed\n", failures);
		return (1);
	}
	printf("all checks passed\n");
	return (0);
}
