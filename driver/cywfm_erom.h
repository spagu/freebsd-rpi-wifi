/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Core table of the chip, with no kernel dependencies: the parser of the
 * enumeration ROM (EROM), core IDs and names, the register layout of a
 * core's wrapper and the RAM bank registers of the ARM Cortex-R4 core
 * and of the memory core that goes with an ARM Cortex-M3.
 * cywfm_erom.[ch] is compiled into the kernel module and into the host
 * tests (tests/).
 *
 * On a chip with an AXI backplane (chip ID register, backplane type 1)
 * the chip common register at CYWFM_CC_EROMPTR holds the backplane
 * address of the EROM, a list of 32-bit descriptors.  Each core starts
 * with two component descriptors (designer, part number, revision,
 * number of wrappers), followed by master port and address descriptors;
 * the list ends with an end-of-table descriptor.  Every core has a
 * 4 KB register region and, for cores with ports, a wrapper (agent)
 * region with the reset and I/O control registers.  The layout is the
 * one read by OpenBSD bwfm(4) and FreeBSD bhnd(4); this parser is
 * written from that description, not copied.
 */

#ifndef _CYWFM_EROM_H_
#define	_CYWFM_EROM_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_CC_EROMPTR	0xfc	/* chip common: EROM address */
#define	CYWFM_EROM_MAX_WORDS	512	/* table read from the chip, at most */
#define	CYWFM_MAX_CORES		16

/* Parser results below zero. */
#define	CYWFM_EROM_NO_END	(-1)	/* table ends without end marker */
#define	CYWFM_EROM_BAD_COMP	(-2)	/* component descriptor not paired */
#define	CYWFM_EROM_TOO_MANY	(-3)	/* more than maxCores cores */

/* Designer of a component; parts of other designers keep other IDs. */
#define	CYWFM_DESIGNER_BRCM	0x4bf

/* Core IDs (part numbers) of the Broadcom designer. */
#define	CYWFM_CORE_CHIPCOMMON	0x800
#define	CYWFM_CORE_SOCRAM	0x80e
#define	CYWFM_CORE_80211	0x812
#define	CYWFM_CORE_PMU		0x827
#define	CYWFM_CORE_SDIO_DEV	0x829
#define	CYWFM_CORE_ARM_CM3	0x82a
#define	CYWFM_CORE_PCIE2	0x83c
#define	CYWFM_CORE_ARM_CR4	0x83e
#define	CYWFM_CORE_GCI		0x840

/* Wrapper (agent) registers, offsets from the wrapper base. */
#define	CYWFM_WRAP_IOCTL	0x408
#define	CYWFM_WRAP_RESET_CTL	0x800

#define	CYWFM_IOCTL_CLK		0x0001	/* core clock on */
#define	CYWFM_IOCTL_FGC		0x0002	/* force gated clocks on */
#define	CYWFM_IOCTL_CR4_HALT	0x0020	/* ARM Cortex-R4: CPU halted */
#define	CYWFM_IOCTL_D11_PHYCLK	0x0004	/* 802.11 core: PHY clock */
#define	CYWFM_IOCTL_D11_PHYRST	0x0008	/* 802.11 core: PHY in reset */
#define	CYWFM_RESET_CTL_RESET	0x0001	/* core held in reset */

/* ARM Cortex-R4 core registers, offsets from the core base. */
#define	CYWFM_CR4_CAP		0x04	/* bank counts */
#define	CYWFM_CR4_BANKIDX	0x40	/* bank selected for BANKINFO */
#define	CYWFM_CR4_BANKINFO	0x44	/* size of the selected bank */

/*
 * Memory core (SOCRAM) registers, offsets from the core base.  Chips
 * with an ARM Cortex-M3 keep their RAM there.
 */
#define	CYWFM_SOCRAM_COREINFO	0x00	/* bank count */
#define	CYWFM_SOCRAM_BANKIDX	0x10	/* bank selected for the two below */
#define	CYWFM_SOCRAM_BANKINFO	0x40	/* size of the selected bank */
#define	CYWFM_SOCRAM_BANKPDA	0x44	/* its power-down and remap bits */
#define	CYWFM_SOCRAM_REMAP_BANK	3	/* bank the 43430 remaps at reset */

/* A core found in the EROM. */
struct cywfmCore {
	uint16_t	designer;
	uint16_t	id;		/* part number */
	uint8_t		rev;
	uint32_t	base;		/* register region, 0 if none */
	uint32_t	wrap;		/* wrapper region, 0 if none */
};

bool	cywfmEromIsEnd(uint32_t word);
int	cywfmEromParse(const uint32_t *words, size_t numWords,
	    struct cywfmCore *cores, size_t maxCores);
const struct cywfmCore *cywfmCoreFind(const struct cywfmCore *cores,
	    size_t numCores, uint16_t id);
bool	cywfmCoreUsable(const struct cywfmCore *core);
const char *cywfmCoreName(const struct cywfmCore *core);
bool	cywfmCoreIsUp(uint32_t ioctl, uint32_t resetCtl);
bool	cywfmCr4IsHalted(uint32_t ioctl, uint32_t resetCtl);
unsigned int cywfmCr4NumBanks(uint32_t cap);
uint32_t cywfmCr4BankBytes(uint32_t bankInfo);
bool	cywfmSocramHasBanks(uint8_t rev);
unsigned int cywfmSocramNumBanks(uint32_t coreInfo, uint8_t rev);
uint32_t cywfmSocramBankBytes(uint32_t bankInfo);

#endif /* _CYWFM_EROM_H_ */
