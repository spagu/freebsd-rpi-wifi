/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Firmware files of the chip, with no kernel dependencies: their names
 * and the NVRAM text parser.  cywfm_fw.[ch] is compiled into the kernel
 * module and into the host tests (tests/).
 *
 * The chip needs three files, all fetched by tools/fetch-firmware.sh
 * into /boot/firmware, where firmware(9) reads them:
 *
 *   <base>[.<board>].bin       code the Cortex-R4 runs
 *   <base>[.<board>].clm_blob  regulatory data, sent after start-up
 *   <base>[.<board>].txt       NVRAM: board parameters as text
 *
 * <base> comes from the chip table (cywfm_chip.c), <board> is the first
 * "compatible" string of the device tree root; the module tries the
 * board-specific name first and the plain one second.
 *
 * The NVRAM text holds key=value lines.  The chip takes it packed: each
 * entry ends with a NUL byte, one more NUL ends the list, zero bytes pad
 * it to a multiple of 4, and a 32-bit little-endian trailer holds the
 * padded length in words in the low half and its complement in the high
 * half.  The trailer layout is the one OpenBSD bwfm(4) and Linux
 * brcmfmac write; this parser is written from that description.
 *
 * In the chip's RAM the code starts at the RAM base and the packed
 * NVRAM ends at the last byte of RAM, where the firmware looks for its
 * trailer.  The first 32-bit word of the code is the reset vector, which
 * the host writes to backplane address 0 before releasing the CPU.
 *
 * The last 32-bit word of RAM is the NVRAM trailer until the firmware
 * runs; the firmware then replaces it with the address of its shared
 * area, which says whether a trap record is there (Linux brcmfmac,
 * sdio.c: brcmf_sdio_readshared(), brcmf_sdio_trap_info()).  The
 * cywfmTrap*() functions below check and decode what the host read from
 * the chip.  Everything that comes from the chip is checked first: an
 * address must be 4-byte aligned and the whole area must lie inside
 * RAM, computed in 64 bits.  Nothing here reads the chip.
 */

#ifndef _CYWFM_FW_H_
#define	_CYWFM_FW_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

enum cywfmFwKind {
	CYWFM_FW_CODE,
	CYWFM_FW_CLM,
	CYWFM_FW_NVRAM,
	CYWFM_FW_NUM_KINDS
};

#define	CYWFM_FW_NAME_LEN	96	/* longest file name accepted */
#define	CYWFM_NVRAM_MAX_LINE	256	/* longest NVRAM line, bytes */

/* NVRAM parser results below zero. */
#define	CYWFM_NVRAM_EMPTY	(-1)	/* no entries */
#define	CYWFM_NVRAM_BAD_CHAR	(-2)	/* byte outside printable ASCII */
#define	CYWFM_NVRAM_LONG_LINE	(-3)	/* line over CYWFM_NVRAM_MAX_LINE */
#define	CYWFM_NVRAM_BAD_ENTRY	(-4)	/* not key=value */
#define	CYWFM_NVRAM_TOO_BIG	(-5)	/* output buffer too small */

/* Where the files go in the chip's RAM. */
struct cywfmFwLayout {
	uint32_t	codeAddr;	/* backplane address of the code */
	uint32_t	codeLen;	/* bytes of the file */
	uint32_t	codeXfer;	/* bytes written: codeLen rounded to 4 */
	uint32_t	nvramAddr;	/* backplane address of the NVRAM */
	uint32_t	nvramLen;
	uint32_t	resetVector;	/* first word of the code */
};

/* Layout results below zero. */
#define	CYWFM_LAYOUT_SHORT_CODE	(-1)	/* code shorter than one word */
#define	CYWFM_LAYOUT_BAD_NVRAM	(-2)	/* NVRAM empty or not whole words */
#define	CYWFM_LAYOUT_BAD_RAM	(-3)	/* RAM unaligned or past 4 GB */
#define	CYWFM_LAYOUT_NO_FIT	(-4)	/* code and NVRAM overlap */

/* Trap area of the firmware's shared area, little-endian words. */
#define	CYWFM_TRAP_SHARED_LEN	20	/* flags .. assert_line */
#define	CYWFM_TRAP_REC_LEN	80	/* type, epc, cpsr, spsr, r0..r15 */
#define	CYWFM_TRAP_SR_RESERVE	(64 * 1024)	/* 43430: pointer below it */
#define	CYWFM_SHARED_VERSION	3	/* highest version read */
#define	CYWFM_SHARED_VER_MASK	0xffu	/* version byte of the flags */
#define	CYWFM_TRAILER_HALF_MASK	0xffffu	/* half of the NVRAM trailer */
#define	CYWFM_SHARED_ASSERT	0x0200u
#define	CYWFM_SHARED_TRAP	0x0400u

/* Trap area results below zero. */
#define	CYWFM_TRAP_NO_POINTER	(-1)	/* 0, the NVRAM trailer, no candidate */
#define	CYWFM_TRAP_OUTSIDE	(-2)	/* unaligned, or the area leaves RAM */
#define	CYWFM_TRAP_VERSION	(-3)	/* shared area version above 3 */
#define	CYWFM_TRAP_NONE		(-4)	/* neither trap nor assert flagged */
#define	CYWFM_TRAP_SHORT	(-5)	/* fewer bytes than the layout */

struct cywfmTrapRec {
	bool		trap;		/* type, epc and pc were read */
	bool		assert;		/* the firmware flagged an assert */
	uint32_t	assertLine;
	uint32_t	type;		/* the firmware's own reason */
	uint32_t	epc;		/* where the exception was taken */
	uint32_t	pc;
};

bool	cywfmFwBoardValid(const char *board);
int	cywfmFwName(char *buf, size_t size, const char *base,
	    const char *board, enum cywfmFwKind kind);
size_t	cywfmNvramPackedMax(size_t srcLen);
int	cywfmNvramPack(const uint8_t *src, size_t srcLen, uint8_t *dst,
	    size_t dstSize, size_t *packedLen);
int	cywfmFwLayout(const uint8_t *code, size_t codeLen, size_t nvramLen,
	    uint32_t ramBase, uint32_t ramSize, struct cywfmFwLayout *lay);
int	cywfmTrapPointerAddr(uint32_t ramBase, uint32_t ramSize,
	    unsigned int n, uint32_t *addr);	/* candidate n: 0, 1 */
int	cywfmTrapSharedAddr(uint32_t word, uint32_t ramBase,
	    uint32_t ramSize, uint32_t *addr);
int	cywfmTrapShared(const uint8_t *buf, size_t len, uint32_t ramBase,
	    uint32_t ramSize, struct cywfmTrapRec *tr, uint32_t *trapAddr,
	    bool *hasTrap);
int	cywfmTrapRecord(const uint8_t *buf, size_t len,
	    struct cywfmTrapRec *tr);

#endif /* _CYWFM_FW_H_ */
