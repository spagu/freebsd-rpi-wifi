/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_sdio.c and driver/cywfm_cccr.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_sdio.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testCmd52Arg(void)
{
	uint32_t arg;

	/* Read of function 0, register 0x09: only the address field. */
	CHECK(cywfmCmd52Arg(false, 0, 0x09, 0xaa, &arg));
	CHECK(arg == (0x09u << 9));

	/* Write 0x08 to function 0, register 0x06 (I/O reset). */
	CHECK(cywfmCmd52Arg(true, 0, 0x06, 0x08, &arg));
	CHECK(arg == (0x80000000u | (0x06u << 9) | 0x08u));

	/* Highest function and address. */
	CHECK(cywfmCmd52Arg(false, 7, 0x1ffff, 0, &arg));
	CHECK(arg == ((7u << 28) | (0x1ffffu << 9)));

	CHECK(!cywfmCmd52Arg(false, 8, 0, 0, &arg));
	CHECK(!cywfmCmd52Arg(false, 0, 0x20000, 0, &arg));
}

static void
testCmd53Arg(void)
{
	uint32_t arg;

	/* Byte-mode read, 4 bytes, fixed address. */
	CHECK(cywfmCmd53Arg(false, 1, 0x1000, false, false, 4, &arg));
	CHECK(arg == ((1u << 28) | (0x1000u << 9) | 4u));

	/* Block-mode write, incrementing address, 2 blocks. */
	CHECK(cywfmCmd53Arg(true, 2, 0x8000, true, true, 2, &arg));
	CHECK(arg == (0x80000000u | (2u << 28) | (1u << 27) | (1u << 26) |
	    (0x8000u << 9) | 2u));

	/* 512 bytes is encoded as a zero count. */
	CHECK(cywfmCmd53Arg(false, 1, 0, false, true, 512, &arg));
	CHECK((arg & 0x1ff) == 0);

	CHECK(cywfmCmd53Arg(false, 1, 0, true, true, 511, &arg));
	CHECK((arg & 0x1ff) == 511);

	CHECK(!cywfmCmd53Arg(false, 1, 0, false, true, 0, &arg));
	CHECK(!cywfmCmd53Arg(false, 1, 0, false, true, 513, &arg));
	CHECK(!cywfmCmd53Arg(false, 1, 0, true, true, 512, &arg));
	CHECK(!cywfmCmd53Arg(false, 8, 0, false, true, 1, &arg));
	CHECK(!cywfmCmd53Arg(false, 1, 0x20000, false, true, 1, &arg));
}

/* Walk a run through cywfmCmd53Next() as cywfmF2Rw() does. */
static size_t
cmd53Walk(size_t len, uint32_t blockSize, uint32_t maxBlocks,
    struct cywfmCmd53Piece *pieces, size_t maxPieces)
{
	size_t n;

	for (n = 0; len > 0 && n < maxPieces; n++) {
		if (!cywfmCmd53Next(len, blockSize, maxBlocks, &pieces[n]))
			break;
		len -= pieces[n].len;
	}
	return (len == 0 ? n : 0);
}

static void
testCmd53Next(void)
{
	struct cywfmCmd53Piece p[80];
	size_t n, i, total;

	/* Nothing to move, no block size. */
	CHECK(!cywfmCmd53Next(0, 512, 64, &p[0]));
	CHECK(!cywfmCmd53Next(12, 0, 64, &p[0]));

	/* Byte mode only (maxBlocks 0): pieces of one block, as before. */
	n = cmd53Walk(1500, 512, 0, p, 80);
	CHECK(n == 3);
	CHECK(!p[0].blockMode && p[0].len == 512 && p[0].count == 512);
	CHECK(!p[1].blockMode && p[1].len == 512);
	CHECK(!p[2].blockMode && p[2].len == 476 && p[2].count == 476);

	/* Up to one block stays in byte mode with block mode on. */
	n = cmd53Walk(12, 512, 64, p, 80);
	CHECK(n == 1 && !p[0].blockMode && p[0].len == 12);
	n = cmd53Walk(512, 512, 64, p, 80);
	CHECK(n == 1 && !p[0].blockMode && p[0].len == 512);

	/* Whole blocks in block mode, the rest in byte mode. */
	n = cmd53Walk(1488, 512, 64, p, 80);
	CHECK(n == 2);
	CHECK(p[0].blockMode && p[0].count == 2 && p[0].len == 1024);
	CHECK(!p[1].blockMode && p[1].len == 464 && p[1].count == 464);

	/* A transmit frame padded to blocks is one command. */
	n = cmd53Walk(1536, 512, 64, p, 80);
	CHECK(n == 1 && p[0].blockMode && p[0].count == 3);

	/* A 32 KB aggregate is one command of 64 blocks. */
	n = cmd53Walk(32768, 512, 64, p, 80);
	CHECK(n == 1 && p[0].blockMode && p[0].count == 64);

	/* Above the cap: another block-mode command, then bytes. */
	n = cmd53Walk(33000, 512, 64, p, 80);
	CHECK(n == 2);
	CHECK(p[0].blockMode && p[0].count == 64);
	CHECK(!p[1].blockMode && p[1].len == 232);
	n = cmd53Walk(70000, 512, 64, p, 80);
	CHECK(n == 4 && p[1].blockMode && p[1].count == 64 &&
	    p[2].blockMode && p[2].count == 8 && !p[3].blockMode &&
	    p[3].len == 368);

	/* The 9-bit block count caps a larger maxBlocks at 511. */
	n = cmd53Walk(600 * 512, 512, 1000, p, 80);
	CHECK(n == 2 && p[0].count == 511 && p[1].blockMode &&
	    p[1].count == 89);

	/* Blocks of 64 (function 1): byte pieces of 64, blocks of 64. */
	n = cmd53Walk(100, 64, 0, p, 80);
	CHECK(n == 2 && p[0].len == 64 && p[1].len == 36);
	n = cmd53Walk(200, 64, 8, p, 80);
	CHECK(n == 2 && p[0].blockMode && p[0].count == 3 &&
	    p[0].len == 192 && !p[1].blockMode && p[1].len == 8);

	/* A block above 512: byte pieces of 512 until a block fits. */
	n = cmd53Walk(700, 600, 4, p, 80);
	CHECK(n == 2 && p[0].blockMode && p[0].len == 600 &&
	    !p[1].blockMode && p[1].len == 100);
	n = cmd53Walk(550, 600, 4, p, 80);
	CHECK(n == 2 && !p[0].blockMode && p[0].len == 512 &&
	    p[1].len == 38);

	/* Every walk covers the run exactly. */
	for (i = 1; i <= 2100; i += 7) {
		n = cmd53Walk(i, 512, 64, p, 80);
		total = 0;
		while (n > 0)
			total += p[--n].len;
		CHECK(total == i);
	}
}

static void
testR4Decode(void)
{
	struct cywfmR4 r4;

	/* Ready, 2 functions, no memory, 3.2-3.4 V. */
	cywfmR4Decode(0xa0300000u, &r4);
	CHECK(r4.ready);
	CHECK(r4.numFuncs == 2);
	CHECK(!r4.memPresent);
	CHECK(r4.ocr == 0x300000u);

	/* Busy, 7 functions, memory present. */
	cywfmR4Decode(0x78ffffffu, &r4);
	CHECK(!r4.ready);
	CHECK(r4.numFuncs == 7);
	CHECK(r4.memPresent);
	CHECK(r4.ocr == 0xffffffu);
}

static void
testR5Check(void)
{
	uint8_t data;

	CHECK(cywfmR5Check(0x00001043u, &data) == CYWFM_OK);
	CHECK(data == 0x43);
	CHECK(cywfmR5Check(0x00008000u, &data) == CYWFM_ERR_CRC);
	CHECK(cywfmR5Check(0x00004000u, &data) == CYWFM_ERR_ILLEGAL);
	CHECK(cywfmR5Check(0x00000200u, &data) == CYWFM_ERR_FUNCTION);
	CHECK(cywfmR5Check(0x00000100u, &data) == CYWFM_ERR_RANGE);
	CHECK(cywfmR5Check(0x00000800u, &data) == CYWFM_ERR_GENERAL);
	/* Several flags: the first in the documented order wins. */
	CHECK(cywfmR5Check(0x0000cb00u, &data) == CYWFM_ERR_CRC);
}

static void
testR6AndOcr(void)
{

	CHECK(cywfmR6Rca(0x12340000u) == 0x1234);
	CHECK(cywfmR6Rca(0x0001ffffu) == 0x0001);
	CHECK(cywfmOcrSelect(0x00ff8000u, 0xa0300000u) == 0x300000u);
	CHECK(cywfmOcrSelect(0x00000080u, 0x00300000u) == 0);
}

static void
testCisParse(void)
{
	struct cywfmCisInfo info;
	/* Null tuple, a foreign tuple, then the manufacturer tuple. */
	static const uint8_t good[] = {
		0x00, 0x21, 0x02, 0x0c, 0x00,
		0x20, 0x04, 0xd0, 0x02, 0x45, 0x43, 0xff
	};
	static const uint8_t noManfid[] = { 0x21, 0x02, 0x0c, 0x00, 0xff };
	static const uint8_t shortManfid[] = {
		0x20, 0x02, 0xd0, 0x02, 0xff
	};
	static const uint8_t cutLink[] = { 0x21 };
	static const uint8_t cutBody[] = { 0x20, 0x04, 0xd0, 0x02 };
	static const uint8_t noEnd[] = { 0x21, 0x01, 0x00 };
	static const uint8_t nulls[] = { 0x00, 0x00 };

	memset(&info, 0, sizeof(info));
	CHECK(cywfmCisParse(good, sizeof(good), &info) == CYWFM_OK);
	CHECK(info.vendor == 0x02d0);
	CHECK(info.device == 0x4345);

	CHECK(cywfmCisParse(noManfid, sizeof(noManfid), &info) ==
	    CYWFM_ERR_NOTFOUND);
	/* A manufacturer tuple too short to hold both IDs is skipped. */
	CHECK(cywfmCisParse(shortManfid, sizeof(shortManfid), &info) ==
	    CYWFM_ERR_NOTFOUND);
	CHECK(cywfmCisParse(cutLink, sizeof(cutLink), &info) ==
	    CYWFM_ERR_TRUNCATED);
	CHECK(cywfmCisParse(cutBody, sizeof(cutBody), &info) ==
	    CYWFM_ERR_TRUNCATED);
	CHECK(cywfmCisParse(noEnd, sizeof(noEnd), &info) ==
	    CYWFM_ERR_TRUNCATED);
	CHECK(cywfmCisParse(nulls, sizeof(nulls), &info) ==
	    CYWFM_ERR_TRUNCATED);
	CHECK(cywfmCisParse(good, 0, &info) == CYWFM_ERR_TRUNCATED);
}

static void
testBusIf(void)
{
	uint8_t value;

	/* 1 to 4 bits; card-detect disable (bit 7) is kept. */
	CHECK(cywfmBusIfValue(0x80, 4, &value));
	CHECK(value == 0x82);
	/* 4 to 1 bit; a stray 8-bit code is cleared too. */
	CHECK(cywfmBusIfValue(0x83, 1, &value));
	CHECK(value == 0x80);
	value = 0x55;
	CHECK(!cywfmBusIfValue(0x00, 8, &value));
	CHECK(value == 0x55);

	CHECK(cywfmCard4Bit(0x00));		/* full-speed card */
	CHECK(cywfmCard4Bit(0x13));
	CHECK(!cywfmCard4Bit(0x40));		/* low speed, 1 bit only */
	CHECK(cywfmCard4Bit(0xc0));		/* low speed with 4 bits */

	CHECK(cywfmCardMultiBlock(0x02));	/* SMB */
	CHECK(cywfmCardMultiBlock(0x13));
	CHECK(!cywfmCardMultiBlock(0xfd));
}

static void
testBlockSizeAddr(void)
{
	uint32_t addr;

	CHECK(cywfmBlockSizeAddr(0, &addr));
	CHECK(addr == 0x10);
	CHECK(cywfmBlockSizeAddr(1, &addr));
	CHECK(addr == 0x110);
	CHECK(cywfmBlockSizeAddr(7, &addr));
	CHECK(addr == 0x710);
	CHECK(!cywfmBlockSizeAddr(8, &addr));
}

static void
testClockSelect(void)
{

	/* Host at 250 MHz: 25 MHz as asked, 50 MHz capped. */
	CHECK(cywfmClockSelect(25000000, 250000000, false) == 25000000);
	CHECK(cywfmClockSelect(50000000, 250000000, false) == 25000000);
	/* A slow host caps the clock. */
	CHECK(cywfmClockSelect(25000000, 20000000, false) == 20000000);
	/* Never below the identification clock. */
	CHECK(cywfmClockSelect(0, 250000000, false) == 400000);
	CHECK(cywfmClockSelect(1000000, 250000000, false) == 1000000);
	/* High speed: up to 50 MHz, no more, and the host still caps. */
	CHECK(cywfmClockSelect(50000000, 250000000, true) == 50000000);
	CHECK(cywfmClockSelect(100000000, 200000000, true) == 50000000);
	CHECK(cywfmClockSelect(50000000, 41666666, true) == 41666666);
	CHECK(cywfmClockSelect(0, 250000000, true) == 400000);
}

static void
testStatusName(void)
{
	int status;

	for (status = CYWFM_OK; status <= CYWFM_ERR_NOTFOUND; status++)
		CHECK(strcmp(cywfmStatusName(status), "unknown") != 0);
	CHECK(strcmp(cywfmStatusName(CYWFM_OK), "ok") == 0);
	CHECK(strcmp(cywfmStatusName((enum cywfmStatus)99), "unknown") == 0);
}

int
main(void)
{

	testCmd52Arg();
	testCmd53Arg();
	testCmd53Next();
	testR4Decode();
	testR5Check();
	testR6AndOcr();
	testCisParse();
	testBusIf();
	testBlockSizeAddr();
	testClockSelect();
	testStatusName();
	if (failures != 0) {
		printf("%d check(s) failed\n", failures);
		return (1);
	}
	printf("all checks passed\n");
	return (0);
}
