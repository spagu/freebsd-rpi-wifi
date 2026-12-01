/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_bcdc.c. */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_bcdc.h"
#include "cywfm_sdpcm.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* An answer header as the firmware writes it. */
static void
answer(uint8_t *buf, uint32_t cmd, uint32_t len, uint32_t flags,
    int32_t status)
{

	cywfmBcdcPutLe32(buf, cmd);
	cywfmBcdcPutLe32(buf + 4, len);
	cywfmBcdcPutLe32(buf + 8, flags);
	cywfmBcdcPutLe32(buf + 12, (uint32_t)status);
}

static void
testLe32(void)
{
	uint8_t b[4];

	cywfmBcdcPutLe32(b, 0x12345678);
	CHECK(b[0] == 0x78 && b[1] == 0x56 && b[2] == 0x34 && b[3] == 0x12);
	CHECK(cywfmBcdcGetLe32(b) == 0x12345678);
	cywfmBcdcPutLe32(b, 0xfffffff7);
	CHECK(cywfmBcdcGetLe32(b) == 0xfffffff7);
}

static void
testBuild(void)
{
	static const uint8_t expect[20] = {
		0x01, 0x00, 0x00, 0x00,		/* get version */
		0x04, 0x00, 0x00, 0x00,		/* 4 bytes */
		0x00, 0x00, 0x01, 0x00,		/* request ID 1 */
		0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00
	};
	uint8_t buf[64], data[3] = { 'a', 'b', 'c' };
	size_t len;

	/* The probe of iteration 5, now from the codec. */
	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), CYWFM_BCDC_CMD_GET_VERSION,
	    false, 0, 1, NULL, 0, 4, &len) == CYWFM_BCDC_OK);
	CHECK(len == 20 && memcmp(buf, expect, 20) == 0);

	/* Set: flag bit 1, data, zero padding up to the buffer length. */
	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), CYWFM_BCDC_CMD_SET_VAR, true, 0,
	    0xbeef, data, 3, 8, &len) == CYWFM_BCDC_OK);
	CHECK(len == 24);
	CHECK(cywfmBcdcGetLe32(buf) == 263 && cywfmBcdcGetLe32(buf + 4) == 8);
	CHECK(cywfmBcdcGetLe32(buf + 8) == (0xbeefu << 16 | 2));
	CHECK(memcmp(buf + 16, "abc\0\0\0\0\0", 8) == 0 && buf[24] == 0xee);

	/* Exactly full, then one byte short. */
	CHECK(cywfmBcdcBuild(buf, 24, 1, false, 0, 1, data, 3, 8, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(cywfmBcdcBuild(buf, 23, 1, false, 0, 1, data, 3, 8, &len) ==
	    CYWFM_BCDC_NO_ROOM);
	/* Buffer length beyond the output, and data beyond the buffer. */
	CHECK(cywfmBcdcBuild(buf, 8, 1, false, 0, 1, NULL, 0, 9, &len) ==
	    CYWFM_BCDC_NO_ROOM);
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 1, false, 0, 1, data, 3, 2,
	    &len) == CYWFM_BCDC_BAD_LEN);
}

/*
 * the interface index in bits 12-15 of the flags.  Index 0 gives
 * the bytes of every command before the index existed (testBuild()); 15 is the last
 * one, 16 is refused.  Parsed back by cywfmBcdcParse().
 */
static void
testBuildIf(void)
{
	uint8_t buf[64], zero[64];
	struct cywfmBcdcHdr hdr;
	size_t len, dataLen;

	CHECK(cywfmBcdcBuild(zero, sizeof(zero), CYWFM_BCDC_CMD_SET_VAR, true,
	    0, 0x1234, (const uint8_t *)"mpc", 4, 8, &len) == CYWFM_BCDC_OK);
	CHECK(cywfmBcdcGetLe32(zero + 8) == (0x1234u << 16 | 2));
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), CYWFM_BCDC_CMD_SET_VAR, true,
	    1, 0x1234, (const uint8_t *)"mpc", 4, 8, &len) == CYWFM_BCDC_OK);
	CHECK(len == 24 && cywfmBcdcGetLe32(buf + 8) ==
	    (0x1234u << 16 | 1u << 12 | 2));
	/* Only the flags differ from index 0. */
	CHECK(memcmp(buf, zero, 8) == 0 && memcmp(buf + 12, zero + 12,
	    len - 12) == 0);
	CHECK(cywfmBcdcParse(buf, len, &hdr, &dataLen) == CYWFM_BCDC_OK &&
	    hdr.ifIdx == 1 && hdr.id == 0x1234);
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 1, false, CYWFM_BCDC_IF_MAX, 7,
	    NULL, 0, 4, &len) == CYWFM_BCDC_OK);
	CHECK(cywfmBcdcGetLe32(buf + 8) == (7u << 16 | 0xf000u));
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 1, false,
	    CYWFM_BCDC_IF_MAX + 1, 7, NULL, 0, 4, &len) == CYWFM_BCDC_BAD_IF);
}

/*
 * a buffer longer than a command carries goes out cut at 1518
 * bytes with its whole length announced; the limits of data and buffer.
 */
static void
testBuildLong(void)
{
	static uint8_t buf[CYWFM_BCDC_MSG_MAX + 64], data[1600];
	size_t len;

	memset(data, 'v', sizeof(data));
	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), CYWFM_BCDC_CMD_GET_VAR, false, 0,
	    9, (const uint8_t *)"counters", 9, CYWFM_BCDC_MSG_MAX, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(len == CYWFM_BCDC_TX_MAX);
	CHECK(cywfmBcdcGetLe32(buf + 4) == CYWFM_BCDC_MSG_MAX);
	CHECK(memcmp(buf + 16, "counters", 9) == 0);
	CHECK(buf[CYWFM_BCDC_TX_MAX - 1] == 0 &&
	    buf[CYWFM_BCDC_TX_MAX] == 0xee);
	/* A slot of exactly 1518 bytes takes it, one byte less does not. */
	CHECK(cywfmBcdcBuild(buf, CYWFM_BCDC_TX_MAX, 262, false, 0, 9, NULL, 0,
	    4000, &len) == CYWFM_BCDC_OK && len == CYWFM_BCDC_TX_MAX);
	CHECK(cywfmBcdcBuild(buf, CYWFM_BCDC_TX_MAX - 1, 262, false, 0, 9,
	    NULL, 0, 4000, &len) == CYWFM_BCDC_NO_ROOM);
	/* Buffer just below the cut: sent whole. */
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 262, false, 0, 9, NULL, 0,
	    CYWFM_BCDC_TX_MAX - 16, &len) == CYWFM_BCDC_OK &&
	    len == CYWFM_BCDC_TX_MAX);
	/* Data must fit what is sent; the buffer must fit 8192. */
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 263, true, 0, 9, data,
	    CYWFM_BCDC_TX_MAX - 16, CYWFM_BCDC_MSG_MAX, &len) ==
	    CYWFM_BCDC_OK && len == CYWFM_BCDC_TX_MAX);
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 263, true, 0, 9, data,
	    CYWFM_BCDC_TX_MAX - 15, CYWFM_BCDC_MSG_MAX, &len) ==
	    CYWFM_BCDC_BAD_LEN);
	CHECK(cywfmBcdcBuild(buf, sizeof(buf), 262, false, 0, 9, NULL, 0,
	    CYWFM_BCDC_MSG_MAX + 1, &len) == CYWFM_BCDC_BAD_LEN);
}

/* Buffers tried after "buffer too short", from the first one of fw_get. */
static void
testGrowLen(void)
{

	CHECK(cywfmBcdcGrowLen(448) == 896);
	CHECK(cywfmBcdcGrowLen(896) == 1792);
	CHECK(cywfmBcdcGrowLen(3584) == 7168);
	CHECK(cywfmBcdcGrowLen(7168) == CYWFM_BCDC_MSG_MAX);
	CHECK(cywfmBcdcGrowLen(CYWFM_BCDC_MSG_MAX / 2) == CYWFM_BCDC_MSG_MAX);
	CHECK(cywfmBcdcGrowLen(CYWFM_BCDC_MSG_MAX) == 0);
	CHECK(cywfmBcdcGrowLen(CYWFM_BCDC_MSG_MAX + 1) == 0);
	CHECK(cywfmBcdcGrowLen(0) == CYWFM_BCDC_MSG_MAX);
}

/*
 * A long control frame end to end, as cywfm_frame.c handles it: the
 * request of 1518 bytes in a frame of whole blocks, then an answer of
 * 8192 bytes parsed with the control limit and its buffer taken whole.
 * Anything but a control frame of that length is refused.
 */
static void
testLongFrame(void)
{
	static uint8_t tx[CYWFM_SDPCM_MAX_FRAME];
	static uint8_t rx[CYWFM_SDPCM_CTL_MAX_FRAME];
	uint8_t cmd[CYWFM_BCDC_TX_MAX];
	struct cywfmSdpcmHdr hdr;
	struct cywfmBcdcHdr bhdr;
	size_t cmdLen, frameLen, off, len, dataLen, i;

	CHECK(cywfmBcdcBuild(cmd, sizeof(cmd), CYWFM_BCDC_CMD_GET_VAR, false, 0,
	    0x77, (const uint8_t *)"counters", 9, CYWFM_BCDC_MSG_MAX,
	    &cmdLen) == CYWFM_BCDC_OK);
	CHECK(cywfmSdpcmBuild(tx, sizeof(tx), 5, CYWFM_SDPCM_CHAN_CONTROL,
	    cmd, cmdLen, &frameLen) == CYWFM_SDPCM_OK);
	CHECK(frameLen == 12 + CYWFM_BCDC_TX_MAX);
	CHECK(cywfmSdpcmXferLen(frameLen, 512) == 3 * 512);

	/* The answer: both headers, BCDC header, 8192 bytes of buffer. */
	frameLen = 12 + 16 + CYWFM_BCDC_MSG_MAX;
	memset(rx, 0, sizeof(rx));
	rx[0] = (uint8_t)frameLen;
	rx[1] = (uint8_t)(frameLen >> 8);
	rx[2] = (uint8_t)~frameLen;
	rx[3] = (uint8_t)(~frameLen >> 8);
	rx[4] = 9;
	rx[5] = CYWFM_SDPCM_CHAN_CONTROL;
	rx[7] = 12;
	rx[9] = 20;
	cywfmBcdcPutLe32(rx + 12, CYWFM_BCDC_CMD_GET_VAR);
	cywfmBcdcPutLe32(rx + 16, CYWFM_BCDC_MSG_MAX);
	cywfmBcdcPutLe32(rx + 20, 0x77u << 16);
	for (i = 0; i < CYWFM_BCDC_MSG_MAX; i++)
		rx[28 + i] = (uint8_t)i;
	CHECK(cywfmSdpcmParse(rx, 12, sizeof(rx), &hdr) == CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmXferLen(hdr.len, 0) <= sizeof(rx));
	CHECK(cywfmSdpcmPayload(&hdr, hdr.len, &off, &len) == CYWFM_SDPCM_OK);
	CHECK(off == 12 && len == 16 + CYWFM_BCDC_MSG_MAX);
	CHECK(cywfmBcdcParse(rx + off, len, &bhdr, &dataLen) ==
	    CYWFM_BCDC_OK);
	CHECK(cywfmBcdcMatch(&bhdr, 0x77) == CYWFM_BCDC_OK);
	CHECK(dataLen == CYWFM_BCDC_MSG_MAX);
	CHECK(rx[off + 16] == 0 && rx[off + 16 + 4095] == 0xff &&
	    rx[off + 16 + 8191] == 0xff);

	/* The same length on the event channel is refused. */
	rx[5] = CYWFM_SDPCM_CHAN_EVENT;
	CHECK(cywfmSdpcmParse(rx, 12, sizeof(rx), &hdr) == CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_LONG);
}

static void
testParse(void)
{
	struct cywfmBcdcHdr hdr;
	uint8_t buf[64];
	size_t dataLen;

	/* An answer with request ID 7, interface 2, error, status -23. */
	answer(buf, 262, 8, 7u << 16 | 2u << 12 | 1, -23);
	CHECK(cywfmBcdcParse(buf, 24, &hdr, &dataLen) == CYWFM_BCDC_OK);
	CHECK(hdr.cmd == 262 && hdr.len == 8 && hdr.id == 7);
	CHECK(hdr.ifIdx == 2 && hdr.status == -23 && dataLen == 8);

	/* Frame holds more than announced: the announced length counts. */
	CHECK(cywfmBcdcParse(buf, 40, &hdr, &dataLen) == CYWFM_BCDC_OK);
	CHECK(dataLen == 8);
	/* Short answer: frame ends before the announced buffer. */
	CHECK(cywfmBcdcParse(buf, 20, &hdr, &dataLen) == CYWFM_BCDC_OK);
	CHECK(dataLen == 4);
	/* Header only, and less than the header. */
	CHECK(cywfmBcdcParse(buf, 16, &hdr, &dataLen) == CYWFM_BCDC_OK);
	CHECK(dataLen == 0);
	CHECK(cywfmBcdcParse(buf, 15, &hdr, &dataLen) == CYWFM_BCDC_SHORT);
	CHECK(cywfmBcdcParse(buf, 0, &hdr, &dataLen) == CYWFM_BCDC_SHORT);
}

static void
testMatch(void)
{
	struct cywfmBcdcHdr hdr;
	uint8_t buf[20];
	size_t dataLen;

	memset(buf, 0, sizeof(buf));
	answer(buf, 262, 0, 5u << 16, 0);
	(void)cywfmBcdcParse(buf, 16, &hdr, &dataLen);
	CHECK(cywfmBcdcMatch(&hdr, 5) == CYWFM_BCDC_OK);
	/* Wrong ID, and a late answer to the request before. */
	CHECK(cywfmBcdcMatch(&hdr, 9) == CYWFM_BCDC_WRONG_ID);
	CHECK(cywfmBcdcMatch(&hdr, 6) == CYWFM_BCDC_WRONG_ID);
	/* The answer to a set as the firmware sends it: command 0. */
	answer(buf, 0, 4, 5u << 16 | CYWFM_BCDC_FLAG_SET, 0);
	(void)cywfmBcdcParse(buf, 20, &hdr, &dataLen);
	CHECK(cywfmBcdcMatch(&hdr, 5) == CYWFM_BCDC_OK);
	/* Request IDs wrap at 16 bits. */
	answer(buf, 1, 0, 0xffffu << 16, 0);
	(void)cywfmBcdcParse(buf, 16, &hdr, &dataLen);
	CHECK(cywfmBcdcMatch(&hdr, 0xffff) == CYWFM_BCDC_OK);
	CHECK(cywfmBcdcMatch(&hdr, 0) == CYWFM_BCDC_WRONG_ID);
}

static void
testErrno(void)
{
	struct cywfmBcdcHdr hdr;

	memset(&hdr, 0, sizeof(hdr));
	CHECK(cywfmBcdcErrno(&hdr) == 0);
	hdr.flags = CYWFM_BCDC_FLAG_ERROR;
	CHECK(cywfmBcdcErrno(&hdr) == EIO);
	hdr.status = -23;
	CHECK(cywfmBcdcErrno(&hdr) == EOPNOTSUPP);
	hdr.status = -1;
	CHECK(cywfmBcdcErrno(&hdr) == EIO);
	hdr.status = -2;
	CHECK(cywfmBcdcErrno(&hdr) == EINVAL);
	hdr.status = -14;
	CHECK(cywfmBcdcErrno(&hdr) == ENOBUFS);
	hdr.status = -25;
	CHECK(cywfmBcdcErrno(&hdr) == EAGAIN);
	hdr.status = -30;
	CHECK(cywfmBcdcErrno(&hdr) == ENOENT);
	/* Outside the table, either side. */
	hdr.status = -31;
	CHECK(cywfmBcdcErrno(&hdr) == EIO);
	hdr.status = 5;
	CHECK(cywfmBcdcErrno(&hdr) == EIO);

	CHECK(strcmp(cywfmBcdcStatusName(0), "ok") == 0);
	CHECK(strcmp(cywfmBcdcStatusName(-23), "unsupported") == 0);
	CHECK(strcmp(cywfmBcdcStatusName(-30), "not found") == 0);
	CHECK(strcmp(cywfmBcdcStatusName(-99), "unknown") == 0);
}

static void
testResultNames(void)
{
	int r;

	for (r = CYWFM_BCDC_OK; r <= CYWFM_BCDC_BAD_IF; r++)
		CHECK(strcmp(cywfmBcdcResultName((enum cywfmBcdcResult)r),
		    "unknown result") != 0);
	CHECK(strcmp(cywfmBcdcResultName((enum cywfmBcdcResult)99),
	    "unknown result") == 0);
}

static void
testVar(void)
{
	uint8_t buf[64], zero[4] = { 0, 0, 0, 0 };
	char longName[CYWFM_BCDC_NAME_MAX + 1];
	size_t len;

	CHECK(cywfmBcdcVar(buf, sizeof(buf), "bus:txglom", zero, 4, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(len == 15 && memcmp(buf, "bus:txglom\0\0\0\0\0", 15) == 0);
	CHECK(cywfmBcdcVar(buf, sizeof(buf), "ver", NULL, 0, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(len == 4 && memcmp(buf, "ver", 4) == 0);

	/* Room: name and NUL exactly, value one byte over. */
	CHECK(cywfmBcdcVar(buf, 4, "ver", NULL, 0, &len) == CYWFM_BCDC_OK);
	CHECK(cywfmBcdcVar(buf, 3, "ver", NULL, 0, &len) ==
	    CYWFM_BCDC_NO_ROOM);
	CHECK(cywfmBcdcVar(buf, 7, "ver", zero, 4, &len) ==
	    CYWFM_BCDC_NO_ROOM);

	/* Names: empty, blank, control byte, high byte, too long. */
	CHECK(cywfmBcdcVar(buf, sizeof(buf), "", NULL, 0, &len) ==
	    CYWFM_BCDC_BAD_NAME);
	CHECK(cywfmBcdcVar(buf, sizeof(buf), "a b", NULL, 0, &len) ==
	    CYWFM_BCDC_BAD_NAME);
	CHECK(cywfmBcdcVar(buf, sizeof(buf), "a\tb", NULL, 0, &len) ==
	    CYWFM_BCDC_BAD_NAME);
	CHECK(cywfmBcdcVar(buf, sizeof(buf), "a\x7f", NULL, 0, &len) ==
	    CYWFM_BCDC_BAD_NAME);
	memset(longName, 'x', sizeof(longName) - 1);
	longName[sizeof(longName) - 1] = '\0';
	CHECK(cywfmBcdcVar(buf, sizeof(buf), longName, NULL, 0, &len) ==
	    CYWFM_BCDC_BAD_NAME);
	longName[CYWFM_BCDC_NAME_MAX - 1] = '\0';
	CHECK(cywfmBcdcVar(buf, sizeof(buf), longName, NULL, 0, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(len == CYWFM_BCDC_NAME_MAX);
}

static void
testClmChunk(void)
{
	uint8_t buf[32], data[4] = { 'B', 'L', 'O', 'B' };
	size_t len;

	CHECK(cywfmBcdcClmChunk(buf, sizeof(buf), data, 4, true, false,
	    &len) == CYWFM_BCDC_OK);
	CHECK(len == 16 && buf[0] == 0x02 && buf[1] == 0x10);
	CHECK(buf[2] == 2 && buf[3] == 0 && cywfmBcdcGetLe32(buf + 4) == 4);
	CHECK(cywfmBcdcGetLe32(buf + 8) == 0 && memcmp(buf + 12, "BLOB", 4) ==
	    0);
	CHECK(cywfmBcdcClmChunk(buf, sizeof(buf), data, 4, false, false,
	    &len) == CYWFM_BCDC_OK);
	CHECK(buf[0] == 0x00 && buf[1] == 0x10);
	CHECK(cywfmBcdcClmChunk(buf, sizeof(buf), data, 4, false, true,
	    &len) == CYWFM_BCDC_OK);
	CHECK(buf[0] == 0x04 && buf[1] == 0x10);
	CHECK(cywfmBcdcClmChunk(buf, sizeof(buf), data, 4, true, true,
	    &len) == CYWFM_BCDC_OK);
	CHECK(buf[0] == 0x06 && buf[1] == 0x10);
	CHECK(cywfmBcdcClmChunk(buf, 12, NULL, 0, true, true, &len) ==
	    CYWFM_BCDC_OK);
	CHECK(len == 12 && cywfmBcdcGetLe32(buf + 4) == 0);

	CHECK(cywfmBcdcClmChunk(buf, 15, data, 4, true, false, &len) ==
	    CYWFM_BCDC_NO_ROOM);
	CHECK(cywfmBcdcClmChunk(buf, 11, NULL, 0, true, false, &len) ==
	    CYWFM_BCDC_NO_ROOM);
}

static void
testString(void)
{
	static const uint8_t ver[] =
	    "wl0: Oct  1 2025 version 7.45.286 (be70ab3 CY) FWID 01-1\n";
	static const uint8_t clm[] = "API: 12.2\nData: 9.10.39\n\n";
	static const uint8_t odd[] = { 'a', 0x01, 0xc3, ' ', '\r', '\n', 'b',
	    ' ', ' ' };
	char s[80];

	CHECK(cywfmBcdcString(s, sizeof(s), ver, sizeof(ver)) == 56);
	CHECK(strcmp(s, "wl0: Oct  1 2025 version 7.45.286 (be70ab3 CY) "
	    "FWID 01-1") == 0);
	CHECK(cywfmBcdcString(s, sizeof(s), clm, sizeof(clm)) == 24);
	CHECK(strcmp(s, "API: 12.2; Data: 9.10.39") == 0);
	/* Bytes outside ASCII, blank before a break, trailing blanks. */
	CHECK(cywfmBcdcString(s, sizeof(s), odd, sizeof(odd)) == 5);
	CHECK(strcmp(s, "a?? b") == 0);
	/* Leading break, no NUL within srcLen. */
	CHECK(cywfmBcdcString(s, sizeof(s), (const uint8_t *)"\nxy", 2) == 1);
	CHECK(strcmp(s, "x") == 0);

	/* Output limits: a break and a plain byte at the end of dst. */
	CHECK(cywfmBcdcString(s, 4, clm, sizeof(clm)) == 3);
	CHECK(strcmp(s, "API") == 0);
	CHECK(cywfmBcdcString(s, 11, clm, sizeof(clm)) == 9);
	CHECK(strcmp(s, "API: 12.2") == 0);
	CHECK(cywfmBcdcString(s, 12, clm, sizeof(clm)) == 9);
	CHECK(cywfmBcdcString(s, 1, clm, sizeof(clm)) == 0 && s[0] == '\0');
	s[0] = 'z';
	CHECK(cywfmBcdcString(s, 0, clm, sizeof(clm)) == 0 && s[0] == 'z');
	CHECK(cywfmBcdcString(s, sizeof(s), clm, 0) == 0 && s[0] == '\0');
}

int
main(void)
{

	testLe32();
	testBuild();
	testBuildIf();
	testBuildLong();
	testGrowLen();
	testLongFrame();
	testParse();
	testMatch();
	testErrno();
	testResultNames();
	testVar();
	testClmChunk();
	testString();
	if (failures != 0) {
		printf("test_bcdc: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_bcdc: all tests passed\n");
	return (0);
}
