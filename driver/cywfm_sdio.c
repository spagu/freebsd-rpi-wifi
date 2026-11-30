/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * SDIO protocol helpers: command arguments and responses.  See
 * cywfm_sdio.h; the card register helpers are in cywfm_cccr.c.
 */

#include "cywfm_sdio.h"

/* CMD52/CMD53 argument fields. */
#define	ARG_WRITE	(1u << 31)
#define	ARG_FUNC(f)	((uint32_t)(f) << 28)
#define	ARG_BLOCK_MODE	(1u << 27)	/* CMD53 */
#define	ARG_INCR_ADDR	(1u << 26)	/* CMD53 */
#define	ARG_ADDR(a)	((uint32_t)(a) << 9)

/* CMD53 transfer limits: 9-bit count; 0 means 512 in byte mode. */
#define	CMD53_MAX_BYTES		512
#define	CMD53_MAX_BLOCKS	511

/* R4 fields. */
#define	R4_READY	(1u << 31)
#define	R4_NUM_FUNCS(r)	(((r) >> 28) & 0x7)
#define	R4_MEM_PRESENT	(1u << 27)
#define	R4_OCR_MASK	0x00ffffffu

/* R5 flag bits (response bits 15:8). */
#define	R5_FLAG_CRC	(1u << 15)
#define	R5_FLAG_ILLEGAL	(1u << 14)
#define	R5_FLAG_ERROR	(1u << 11)
#define	R5_FLAG_FUNCTION (1u << 9)
#define	R5_FLAG_RANGE	(1u << 8)

/*
 * Build the argument of CMD52 (IO_RW_DIRECT).  Returns false when the
 * function number or the register address does not fit its field.
 */
bool
cywfmCmd52Arg(bool write, uint8_t func, uint32_t addr, uint8_t data,
    uint32_t *arg)
{

	if (func > CYWFM_SDIO_MAX_FUNC || addr > CYWFM_SDIO_MAX_ADDR)
		return (false);
	*arg = ARG_FUNC(func) | ARG_ADDR(addr);
	if (write)
		*arg |= ARG_WRITE | data;
	return (true);
}

/*
 * Build the argument of CMD53 (IO_RW_EXTENDED).  count is bytes in byte
 * mode (1-512) and blocks in block mode (1-511).
 */
bool
cywfmCmd53Arg(bool write, uint8_t func, uint32_t addr, bool blockMode,
    bool incrAddr, uint32_t count, uint32_t *arg)
{
	uint32_t maxCount;

	maxCount = blockMode ? CMD53_MAX_BLOCKS : CMD53_MAX_BYTES;
	if (func > CYWFM_SDIO_MAX_FUNC || addr > CYWFM_SDIO_MAX_ADDR ||
	    count == 0 || count > maxCount)
		return (false);
	*arg = ARG_FUNC(func) | ARG_ADDR(addr) | (count & 0x1ff);
	if (write)
		*arg |= ARG_WRITE;
	if (blockMode)
		*arg |= ARG_BLOCK_MODE;
	if (incrAddr)
		*arg |= ARG_INCR_ADDR;
	return (true);
}

/*
 * Plan the next CMD53 of a run of left bytes on a function with blocks
 * of blockSize bytes.  maxBlocks caps a block-mode command; 0 keeps the
 * run in byte mode.  The rule is the one of the Linux SDIO core
 * (sdio_io_rw_ext_helper()): a run longer than one byte-mode command
 * moves its whole blocks in block mode, the rest in byte mode of at most
 * one block (and 512 bytes, the 9-bit count).  A run of up to 512 bytes
 * therefore stays in byte mode.  False when there is nothing to move or
 * no block size.
 */
bool
cywfmCmd53Next(size_t left, uint32_t blockSize, uint32_t maxBlocks,
    struct cywfmCmd53Piece *piece)
{
	size_t byteMax, blocks;

	if (left == 0 || blockSize == 0)
		return (false);
	byteMax = blockSize < CMD53_MAX_BYTES ? blockSize : CMD53_MAX_BYTES;
	if (maxBlocks > CMD53_MAX_BLOCKS)
		maxBlocks = CMD53_MAX_BLOCKS;
	blocks = left / blockSize;
	if (maxBlocks != 0 && left > byteMax && blocks != 0) {
		if (blocks > maxBlocks)
			blocks = maxBlocks;
		piece->blockMode = true;
		piece->count = (uint32_t)blocks;
		piece->len = blocks * blockSize;
		return (true);
	}
	piece->blockMode = false;
	piece->len = left < byteMax ? left : byteMax;
	piece->count = (uint32_t)piece->len;
	return (true);
}

/* Decode R4, the answer to CMD5. */
void
cywfmR4Decode(uint32_t resp, struct cywfmR4 *r4)
{

	r4->ready = (resp & R4_READY) != 0;
	r4->numFuncs = R4_NUM_FUNCS(resp);
	r4->memPresent = (resp & R4_MEM_PRESENT) != 0;
	r4->ocr = resp & R4_OCR_MASK;
}

/*
 * Check the flags of R5 (answer to CMD52/CMD53) and return the data
 * byte.  The most specific error wins.
 */
enum cywfmStatus
cywfmR5Check(uint32_t resp, uint8_t *data)
{

	*data = resp & 0xff;
	if (resp & R5_FLAG_CRC)
		return (CYWFM_ERR_CRC);
	if (resp & R5_FLAG_ILLEGAL)
		return (CYWFM_ERR_ILLEGAL);
	if (resp & R5_FLAG_FUNCTION)
		return (CYWFM_ERR_FUNCTION);
	if (resp & R5_FLAG_RANGE)
		return (CYWFM_ERR_RANGE);
	if (resp & R5_FLAG_ERROR)
		return (CYWFM_ERR_GENERAL);
	return (CYWFM_OK);
}

/* Relative card address from R6, the answer to CMD3. */
uint16_t
cywfmR6Rca(uint32_t resp)
{

	return (resp >> 16);
}

/* Voltage window both the host and the card support. */
uint32_t
cywfmOcrSelect(uint32_t hostOcr, uint32_t cardOcr)
{

	return (hostOcr & cardOcr & R4_OCR_MASK);
}

/* Short name of a status for log messages. */
const char *
cywfmStatusName(enum cywfmStatus status)
{

	switch (status) {
	case CYWFM_OK:
		return ("ok");
	case CYWFM_ERR_CRC:
		return ("crc error");
	case CYWFM_ERR_ILLEGAL:
		return ("illegal command");
	case CYWFM_ERR_GENERAL:
		return ("general error");
	case CYWFM_ERR_FUNCTION:
		return ("invalid function");
	case CYWFM_ERR_RANGE:
		return ("out of range");
	case CYWFM_ERR_TRUNCATED:
		return ("truncated");
	case CYWFM_ERR_NOTFOUND:
		return ("not found");
	}
	return ("unknown");
}
