/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * EROM parser and core register helpers.  See cywfm_erom.h.  The table
 * is read from the chip and untrusted: every read is bounds-checked and
 * a table without an end marker is refused.
 */

#include "cywfm_erom.h"

/* Descriptor type, bits 0-3; bit 0 marks a valid descriptor. */
#define	DESC_TYPE(w)		((w) & 0xf)
#define	DESC_COMPONENT		0x1
#define	DESC_MASTER_PORT	0x3
#define	DESC_ADDRESS		0x5
#define	DESC_WIDE		0x8	/* address or size has a high word */
#define	DESC_END		0xf

/* First component word. */
#define	COMP_DESIGNER(w)	(((w) >> 20) & 0xfff)
#define	COMP_PART(w)		(((w) >> 8) & 0xfff)

/* Second component word. */
#define	COMP_REV(w)		(((w) >> 24) & 0xff)
#define	COMP_SWRAPS(w)		(((w) >> 19) & 0x1f)
#define	COMP_MWRAPS(w)		(((w) >> 14) & 0x1f)

/* Address descriptor. */
#define	ADDR_BASE(w)		((w) & 0xfffff000u)
#define	ADDR_TYPE(w)		(((w) >> 6) & 0x3)
#define	ADDR_TYPE_SLAVE		0
#define	ADDR_TYPE_SWRAP		2	/* wrapper of a slave-only core */
#define	ADDR_TYPE_MWRAP		3	/* wrapper of a core with a master */
#define	ADDR_SIZE(w)		(((w) >> 4) & 0x3)
#define	ADDR_SIZE_4K		0
#define	ADDR_SIZE_8K		1
#define	ADDR_SIZE_DESC		3	/* size in the next descriptor */

/* Bank counts of the Cortex-R4 capability register, bank size field. */
#define	CR4_BANKS_A(cap)	((cap) & 0xf)
#define	CR4_BANKS_B(cap)	(((cap) >> 4) & 0xf)
#define	CR4_BANK_SIZE(info)	((info) & 0x3f)
#define	CR4_BANK_UNIT		8192

/* Memory core: bank count in COREINFO, bank size in BANKINFO. */
#define	SOCRAM_BANKS(info)	(((info) >> 4) & 0xf)
#define	SOCRAM_BANKS_WIDE(info)	(((info) >> 4) & 0x1f)
#define	SOCRAM_WIDE_COUNT_REV	23
#define	SOCRAM_OLD_LAYOUT_MAX	7
#define	SOCRAM_OLD_LAYOUT_REV	12
#define	SOCRAM_BANK_SIZE(info)	((info) & 0x7f)
#define	SOCRAM_BANK_UNIT	8192

struct eromCursor {
	const uint32_t	*words;
	size_t		num;
	size_t		pos;
};

static const struct {
	uint16_t	id;
	const char	*name;
} coreNames[] = {
	{ CYWFM_CORE_CHIPCOMMON,	"chipcommon" },
	{ CYWFM_CORE_SOCRAM,		"socram" },
	{ CYWFM_CORE_80211,		"80211" },
	{ CYWFM_CORE_PMU,		"pmu" },
	{ CYWFM_CORE_SDIO_DEV,		"sdio" },
	{ CYWFM_CORE_ARM_CM3,		"arm-cm3" },
	{ CYWFM_CORE_ARM_CR4,		"arm-cr4" },
	{ CYWFM_CORE_PCIE2,		"pcie2" },
	{ CYWFM_CORE_GCI,		"gci" },
};

#define	NUM_CORE_NAMES	(sizeof(coreNames) / sizeof(coreNames[0]))

/* Descriptor under the cursor; false past the end of the table. */
static bool
eromPeek(const struct eromCursor *c, uint32_t *w)
{

	if (c->pos >= c->num)
		return (false);
	*w = c->words[c->pos];
	return (true);
}

static bool
eromIsAddress(uint32_t w)
{

	return ((DESC_TYPE(w) & ~DESC_WIDE) == DESC_ADDRESS);
}

/*
 * Move the cursor past the next address descriptor of the current core
 * and return it in *w.  Returns false at the next component (the cursor
 * stays on it), at the end marker or at the end of the table.
 */
static bool
eromNextAddress(struct eromCursor *c, uint32_t *w)
{

	while (eromPeek(c, w)) {
		if (DESC_TYPE(*w) == DESC_END ||
		    DESC_TYPE(*w) == DESC_COMPONENT)
			return (false);
		c->pos++;
		if (eromIsAddress(*w))
			return (true);
	}
	return (false);
}

/*
 * Fill in the register and wrapper base of the core whose component
 * descriptors were just read: the first 4 KB or 8 KB slave region and
 * the first wrapper region of the matching kind.  Returns true when the
 * core is to be listed, which is also the case when its descriptors end
 * at the next component before both regions were found.
 */
static bool
eromRegions(struct eromCursor *c, struct cywfmCore *core)
{
	uint32_t w, size, wrapType;

	if (!eromPeek(c, &w))
		return (false);
	if (DESC_TYPE(w) == DESC_MASTER_PORT) {
		wrapType = ADDR_TYPE_MWRAP;
		c->pos++;
	} else if (eromIsAddress(w))
		wrapType = ADDR_TYPE_SWRAP;
	else
		return (false);

	while (core->base == 0 || core->wrap == 0) {
		if (!eromNextAddress(c, &w))
			return (eromPeek(c, &w) &&
			    DESC_TYPE(w) == DESC_COMPONENT);
		if ((w & DESC_WIDE) != 0)
			c->pos++;
		if (ADDR_SIZE(w) == ADDR_SIZE_DESC && eromPeek(c, &size)) {
			c->pos++;
			if ((size & DESC_WIDE) != 0)
				c->pos++;
		}
		if (ADDR_SIZE(w) != ADDR_SIZE_4K &&
		    ADDR_SIZE(w) != ADDR_SIZE_8K)
			continue;
		if (core->base == 0 && ADDR_TYPE(w) == ADDR_TYPE_SLAVE)
			core->base = ADDR_BASE(w);
		if (core->wrap == 0 && ADDR_TYPE(w) == wrapType)
			core->wrap = ADDR_BASE(w);
	}
	return (true);
}

/*
 * True for the word that ends the table.  Only the exact value counts:
 * the high word of a 64-bit size can have the end type in its low bits
 * (0x7fffffff in the CYW43455's EROM), so a reader that stops here
 * still needs cywfmEromParse() to confirm the end.
 */
bool
cywfmEromIsEnd(uint32_t word)
{

	return (word == DESC_END);
}

/*
 * Parse numWords descriptors into at most maxCores cores.  Cores without
 * wrappers are left out, except the PMU and GCI, which have none.
 * Returns the number of cores or a negative CYWFM_EROM_* code.
 */
int
cywfmEromParse(const uint32_t *words, size_t numWords,
    struct cywfmCore *cores, size_t maxCores)
{
	struct eromCursor c = { words, numWords, 0 };
	struct cywfmCore core;
	uint32_t w, w2;
	size_t n;

	n = 0;
	while (eromPeek(&c, &w)) {
		c.pos++;
		if (DESC_TYPE(w) == DESC_END)
			return ((int)n);
		if (DESC_TYPE(w) != DESC_COMPONENT)
			continue;
		if (!eromPeek(&c, &w2))
			break;
		if (DESC_TYPE(w2) != DESC_COMPONENT)
			return (CYWFM_EROM_BAD_COMP);
		c.pos++;
		core = (struct cywfmCore){
			.designer = COMP_DESIGNER(w),
			.id = COMP_PART(w),
			.rev = COMP_REV(w2),
		};
		if (COMP_MWRAPS(w2) + COMP_SWRAPS(w2) == 0 &&
		    core.id != CYWFM_CORE_PMU && core.id != CYWFM_CORE_GCI)
			continue;
		if (!eromRegions(&c, &core))
			continue;
		if (n == maxCores)
			return (CYWFM_EROM_TOO_MANY);
		cores[n++] = core;
	}
	return (CYWFM_EROM_NO_END);
}

/* First Broadcom core with this ID, or NULL. */
const struct cywfmCore *
cywfmCoreFind(const struct cywfmCore *cores, size_t numCores, uint16_t id)
{
	size_t i;

	for (i = 0; i < numCores; i++)
		if (cores[i].designer == CYWFM_DESIGNER_BRCM &&
		    cores[i].id == id)
			return (&cores[i]);
	return (NULL);
}

/*
 * A core whose registers and wrapper the driver touches needs both
 * regions: the EROM of a damaged or odd chip can list a core with
 * wrappers announced and none found, and the reset and state registers
 * would then be written at offset 0 of the backplane.
 */
bool
cywfmCoreUsable(const struct cywfmCore *core)
{

	return (core != NULL && core->base != 0 && core->wrap != 0);
}

/* Short name of a core for the log; parts of other designers are "other". */
const char *
cywfmCoreName(const struct cywfmCore *core)
{
	size_t i;

	if (core->designer != CYWFM_DESIGNER_BRCM)
		return ("other");
	for (i = 0; i < NUM_CORE_NAMES; i++)
		if (coreNames[i].id == core->id)
			return (coreNames[i].name);
	return ("unknown");
}

/* A core is up when its clock runs, clocks are not forced, and it is out of reset. */
bool
cywfmCoreIsUp(uint32_t ioctl, uint32_t resetCtl)
{

	return ((ioctl & (CYWFM_IOCTL_FGC | CYWFM_IOCTL_CLK)) ==
	    CYWFM_IOCTL_CLK && (resetCtl & CYWFM_RESET_CTL_RESET) == 0);
}

/* The state firmware download needs: Cortex-R4 up, its CPU halted. */
bool
cywfmCr4IsHalted(uint32_t ioctl, uint32_t resetCtl)
{

	return (cywfmCoreIsUp(ioctl, resetCtl) &&
	    (ioctl & CYWFM_IOCTL_CR4_HALT) != 0);
}

/* Number of RAM banks (A and B) of a Cortex-R4 core. */
unsigned int
cywfmCr4NumBanks(uint32_t cap)
{

	return (CR4_BANKS_A(cap) + CR4_BANKS_B(cap));
}

/* Size in bytes of the bank described by its BANKINFO register. */
uint32_t
cywfmCr4BankBytes(uint32_t bankInfo)
{

	return ((CR4_BANK_SIZE(bankInfo) + 1) * CR4_BANK_UNIT);
}

/*
 * Memory core revisions whose RAM is described bank by bank.  Revisions
 * up to 7 and revision 12 use an older layout that no supported chip
 * has.
 */
bool
cywfmSocramHasBanks(uint8_t rev)
{

	return (rev > SOCRAM_OLD_LAYOUT_MAX && rev != SOCRAM_OLD_LAYOUT_REV);
}

/* Number of RAM banks of a memory core; the count grew at revision 23. */
unsigned int
cywfmSocramNumBanks(uint32_t coreInfo, uint8_t rev)
{

	if (!cywfmSocramHasBanks(rev))
		return (0);
	if (rev >= SOCRAM_WIDE_COUNT_REV)
		return (SOCRAM_BANKS_WIDE(coreInfo));
	return (SOCRAM_BANKS(coreInfo));
}

/* Size in bytes of the memory core bank described by its BANKINFO. */
uint32_t
cywfmSocramBankBytes(uint32_t bankInfo)
{

	return ((SOCRAM_BANK_SIZE(bankInfo) + 1) * SOCRAM_BANK_UNIT);
}
