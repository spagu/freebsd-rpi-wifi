/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * SDIO helpers for the card's own registers: the common CIS, the bus
 * interface control register, block size registers and the bus clock.
 * Declared in cywfm_sdio.h.  Everything a card sends is treated as
 * untrusted: lengths are checked against the buffer before any byte is
 * read.
 */

#include "cywfm_sdio.h"

/* Bus interface control: bus width field and its two codes. */
#define	BUS_IF_WIDTH_MASK	0x03
#define	BUS_IF_WIDTH_1		0x00
#define	BUS_IF_WIDTH_4		0x02

/*
 * Block size registers: two bytes at 0x10 of the CCCR (function 0) and
 * of the function basic register block of function f at 0x100 * f.
 */
#define	FBR_SIZE		0x100
#define	FBR_BLOCK_SIZE		0x10

/*
 * Walk a CIS tuple chain and return the manufacturer tuple.  A tuple is
 * a code byte, a link byte (body length) and the body; a null tuple is a
 * single byte and the end tuple terminates the chain.
 */
enum cywfmStatus
cywfmCisParse(const uint8_t *buf, size_t len, struct cywfmCisInfo *info)
{
	size_t pos;
	uint8_t code, link;

	pos = 0;
	while (pos < len) {
		code = buf[pos];
		if (code == CYWFM_CISTPL_END)
			return (CYWFM_ERR_NOTFOUND);
		if (code == CYWFM_CISTPL_NULL) {
			pos++;
			continue;
		}
		if (len - pos < 2)
			return (CYWFM_ERR_TRUNCATED);
		link = buf[pos + 1];
		if (len - pos - 2 < link)
			return (CYWFM_ERR_TRUNCATED);
		if (code == CYWFM_CISTPL_MANFID && link >= 4) {
			info->vendor = buf[pos + 2] | (buf[pos + 3] << 8);
			info->device = buf[pos + 4] | (buf[pos + 5] << 8);
			return (CYWFM_OK);
		}
		pos += 2 + (size_t)link;
	}
	return (CYWFM_ERR_TRUNCATED);
}

/*
 * Value to write to the bus interface control register for a bus of
 * width bits (1 or 4).  The other bits of the register (card-detect
 * pull-up, interrupt behaviour) keep their current value.
 */
bool
cywfmBusIfValue(uint8_t current, unsigned width, uint8_t *value)
{
	uint8_t code;

	if (width == 1)
		code = BUS_IF_WIDTH_1;
	else if (width == 4)
		code = BUS_IF_WIDTH_4;
	else
		return (false);
	*value = (current & ~BUS_IF_WIDTH_MASK) | code;
	return (true);
}

/*
 * A full-speed card always supports the 4-bit bus; a low-speed card
 * only when it says so.
 */
bool
cywfmCard4Bit(uint8_t cardCap)
{

	return ((cardCap & CYWFM_CCCR_CARD_CAP_LSC) == 0 ||
	    (cardCap & CYWFM_CCCR_CARD_CAP_4BLS) != 0);
}

/* The card takes CMD53 in block mode (SMB, multi-block). */
bool
cywfmCardMultiBlock(uint8_t cardCap)
{

	return ((cardCap & CYWFM_CCCR_CARD_CAP_SMB) != 0);
}

/* Address of the first (low) byte of the block size of a function. */
bool
cywfmBlockSizeAddr(uint8_t func, uint32_t *addr)
{

	if (func > CYWFM_SDIO_MAX_FUNC)
		return (false);
	*addr = (uint32_t)func * FBR_SIZE + FBR_BLOCK_SIZE;
	return (true);
}

/*
 * Bus clock to request: what was asked for, but no more than the host
 * can do and no more than the maximum of the timing in use (default
 * speed 25 MHz, high speed 50 MHz: hs says the card has been switched,
 * cywfm_hsbus.c); and no less than the identification clock.
 */
uint32_t
cywfmClockSelect(uint32_t want, uint32_t hostMax, bool hs)
{
	uint32_t clock, limit;

	limit = hs ? CYWFM_SDIO_HS_CLOCK : CYWFM_SDIO_DS_CLOCK;
	clock = want;
	if (clock > limit)
		clock = limit;
	if (clock > hostMax)
		clock = hostMax;
	if (clock < CYWFM_SDIO_ID_CLOCK)
		clock = CYWFM_SDIO_ID_CLOCK;
	return (clock);
}
