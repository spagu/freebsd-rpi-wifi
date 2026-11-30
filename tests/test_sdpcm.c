/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_sdpcm.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_sdpcm.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Write the two headers of a received frame into buf. */
static void
frame(uint8_t *buf, uint16_t len, uint16_t check, uint8_t seq, uint8_t chan,
    uint8_t dataOff, uint8_t window)
{

	memset(buf, 0, 12);
	buf[0] = (uint8_t)len;
	buf[1] = (uint8_t)(len >> 8);
	buf[2] = (uint8_t)check;
	buf[3] = (uint8_t)(check >> 8);
	buf[4] = seq;
	buf[5] = chan;
	buf[6] = 3;		/* next length */
	buf[7] = dataOff;
	buf[8] = 0x5a;		/* flow control */
	buf[9] = window;
}

static void
testParseValid(void)
{
	struct cywfmSdpcmHdr hdr;
	uint8_t buf[64];
	size_t off, len;

	/* A control answer with 20 bytes of payload. */
	frame(buf, 32, (uint16_t)~32, 7, CYWFM_SDPCM_CHAN_CONTROL, 12, 9);
	CHECK(cywfmSdpcmParse(buf, sizeof(buf), CYWFM_SDPCM_MAX_FRAME,
	    &hdr) == CYWFM_SDPCM_OK);
	CHECK(hdr.len == 32 && hdr.seq == 7 && hdr.chan == 0);
	CHECK(!hdr.glomDesc && hdr.nextLen == 3 && hdr.dataOff == 12);
	CHECK(hdr.fcMask == 0x5a && hdr.window == 9);
	CHECK(cywfmSdpcmPayload(&hdr, 32, &off, &len) == CYWFM_SDPCM_OK);
	CHECK(off == 12 && len == 20);

	/* Glom descriptor flag, event channel, padded data offset. */
	frame(buf, 40, (uint16_t)~40, 0, 0x80 | CYWFM_SDPCM_CHAN_EVENT, 16,
	    1);
	CHECK(cywfmSdpcmParse(buf, 12, CYWFM_SDPCM_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(hdr.chan == CYWFM_SDPCM_CHAN_EVENT && hdr.glomDesc);
	CHECK(cywfmSdpcmPayload(&hdr, 40, &off, &len) == CYWFM_SDPCM_OK);
	CHECK(off == 16 && len == 24);

	/* Headers only: a frame that carries a window and nothing else. */
	frame(buf, 12, (uint16_t)~12, 1, CYWFM_SDPCM_CHAN_CONTROL, 12, 5);
	CHECK(cywfmSdpcmParse(buf, 12, CYWFM_SDPCM_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmPayload(&hdr, 12, &off, &len) == CYWFM_SDPCM_OK);
	CHECK(off == 12 && len == 0);

	/* Exactly the limit is still valid; data offset at the frame end. */
	frame(buf, CYWFM_SDPCM_MAX_FRAME, (uint16_t)~CYWFM_SDPCM_MAX_FRAME, 2,
	    CYWFM_SDPCM_CHAN_DATA, 255, 5);
	CHECK(cywfmSdpcmParse(buf, 12, CYWFM_SDPCM_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(hdr.len == CYWFM_SDPCM_MAX_FRAME);
	frame(buf, 20, (uint16_t)~20, 2, CYWFM_SDPCM_CHAN_DATA, 20, 5);
	CHECK(cywfmSdpcmParse(buf, 12, CYWFM_SDPCM_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmPayload(&hdr, 20, &off, &len) == CYWFM_SDPCM_OK);
	CHECK(off == 20 && len == 0);
}

static void
testParseInvalid(void)
{
	struct cywfmSdpcmHdr hdr;
	uint8_t buf[16];
	size_t off = 99, len = 99;

	memset(&hdr, 0xee, sizeof(hdr));

	/* Fewer bytes than the two headers. */
	frame(buf, 32, (uint16_t)~32, 0, 0, 12, 1);
	CHECK(cywfmSdpcmParse(buf, 11, 2048, &hdr) == CYWFM_SDPCM_TRUNCATED);
	CHECK(cywfmSdpcmParse(buf, 0, 2048, &hdr) == CYWFM_SDPCM_TRUNCATED);

	/* Zero length and zero complement: nothing pending. */
	frame(buf, 0, 0, 0, 0, 0, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_EMPTY);

	/* Zero length with a complement that is not zero, and back. */
	frame(buf, 0, 0x1234, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_CHECK);
	frame(buf, 0, 0xffff, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_SHORT);
	frame(buf, 32, 0, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_CHECK);
	frame(buf, 32, (uint16_t)~33, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_CHECK);

	/* Length inside the headers. */
	frame(buf, 11, (uint16_t)~11, 0, 0, 11, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_SHORT);

	/* Length above the limit, including the largest 16-bit value. */
	frame(buf, 2049, (uint16_t)~2049, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_LONG);
	frame(buf, 0xffff, 0, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_LONG);

	/* Data offset inside the headers or past the frame. */
	frame(buf, 32, (uint16_t)~32, 0, 0, 0, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_OFFSET);
	frame(buf, 32, (uint16_t)~32, 0, 0, 11, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_OFFSET);
	frame(buf, 32, (uint16_t)~32, 0, 0, 33, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_BAD_OFFSET);

	/* Nothing was written on any failure. */
	CHECK(hdr.len == 0xeeee && hdr.dataOff == 0xee);

	/* A valid header whose frame is not all in the buffer. */
	frame(buf, 32, (uint16_t)~32, 0, 0, 12, 0);
	CHECK(cywfmSdpcmParse(buf, 12, 2048, &hdr) == CYWFM_SDPCM_OK);
	CHECK(cywfmSdpcmPayload(&hdr, 31, &off, &len) ==
	    CYWFM_SDPCM_TRUNCATED);
	CHECK(off == 99 && len == 99);
}

/* T43d: per-channel limits after a parse with the control limit. */
static void
testChanFits(void)
{
	struct cywfmSdpcmHdr hdr;
	uint8_t buf[12];

	memset(&hdr, 0, sizeof(hdr));
	hdr.chan = CYWFM_SDPCM_CHAN_CONTROL;
	hdr.len = CYWFM_SDPCM_CTL_MAX_FRAME;
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_OK);
	hdr.chan = CYWFM_SDPCM_CHAN_DATA;
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_LONG);
	hdr.len = CYWFM_SDPCM_MAX_FRAME;
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_OK);
	hdr.len = CYWFM_SDPCM_MAX_FRAME + 4;
	hdr.chan = CYWFM_SDPCM_CHAN_GLOM;
	CHECK(cywfmSdpcmChanFits(&hdr) == CYWFM_SDPCM_LONG);

	/* One word past the control limit: refused by the parse itself. */
	frame(buf, CYWFM_SDPCM_CTL_MAX_FRAME + 4,
	    (uint16_t)~(CYWFM_SDPCM_CTL_MAX_FRAME + 4), 1, 0, 12, 4);
	CHECK(cywfmSdpcmParse(buf, 12, CYWFM_SDPCM_CTL_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_LONG);
}

static void
testBuild(void)
{
	struct cywfmSdpcmHdr hdr;
	static uint8_t big[CYWFM_SDPCM_MAX_FRAME];
	uint8_t buf[CYWFM_SDPCM_MAX_FRAME + 16];
	const uint8_t payload[5] = { 1, 2, 3, 4, 5 };
	size_t len = 0, off, plen;

	memset(buf, 0xaa, sizeof(buf));
	CHECK(cywfmSdpcmBuild(buf, sizeof(buf), 0xfe, 0x10 | 2, payload, 5,
	    &len) == CYWFM_SDPCM_OK);
	CHECK(len == 17);
	CHECK(buf[0] == 17 && buf[1] == 0 && buf[2] == 0xee && buf[3] == 0xff);
	CHECK(buf[4] == 0xfe && buf[5] == 2 && buf[6] == 0 && buf[7] == 12);
	CHECK(buf[8] == 0 && buf[9] == 0 && buf[10] == 0 && buf[11] == 0);
	CHECK(memcmp(buf + 12, payload, 5) == 0 && buf[17] == 0xaa);

	/* What the codec builds, it parses. */
	CHECK(cywfmSdpcmParse(buf, len, CYWFM_SDPCM_MAX_FRAME, &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(hdr.len == 17 && hdr.seq == 0xfe && hdr.chan == 2);
	CHECK(cywfmSdpcmPayload(&hdr, len, &off, &plen) == CYWFM_SDPCM_OK);
	CHECK(off == 12 && plen == 5);

	/* A payload already in place after the headers stays as it is. */
	memcpy(buf + 12, payload, 5);
	CHECK(cywfmSdpcmBuild(buf, sizeof(buf), 1, 2, buf + 12, 5, &len) ==
	    CYWFM_SDPCM_OK);
	CHECK(len == 17 && memcmp(buf + 12, payload, 5) == 0);

	/* Headers only, and a buffer exactly as big as the frame. */
	CHECK(cywfmSdpcmBuild(buf, 12, 0, 0, NULL, 0, &len) ==
	    CYWFM_SDPCM_OK);
	CHECK(len == 12 && buf[0] == 12 && buf[2] == 0xf3);

	/* Largest payload; one byte more is refused. */
	CHECK(cywfmSdpcmBuild(buf, sizeof(buf), 0, 0, big,
	    CYWFM_SDPCM_MAX_FRAME - 12, &len) == CYWFM_SDPCM_OK);
	CHECK(len == CYWFM_SDPCM_MAX_FRAME);
	len = 7;
	CHECK(cywfmSdpcmBuild(buf, sizeof(buf), 0, 0, big,
	    CYWFM_SDPCM_MAX_FRAME - 11, &len) == CYWFM_SDPCM_LONG);
	CHECK(len == 7);

	/* Output buffer too small. */
	CHECK(cywfmSdpcmBuild(buf, 16, 0, 0, payload, 5, &len) ==
	    CYWFM_SDPCM_NO_ROOM);
	CHECK(cywfmSdpcmBuild(buf, 11, 0, 0, NULL, 0, &len) ==
	    CYWFM_SDPCM_NO_ROOM);
	CHECK(len == 7);
}

static void
testTxLen(void)
{

	CHECK(cywfmSdpcmXferLen(12, 512) == 12);
	CHECK(cywfmSdpcmXferLen(13, 512) == 16);
	CHECK(cywfmSdpcmXferLen(17, 512) == 20);
	CHECK(cywfmSdpcmXferLen(512, 512) == 512);
	CHECK(cywfmSdpcmXferLen(510, 512) == 512);
	CHECK(cywfmSdpcmXferLen(513, 512) == 1024);
	CHECK(cywfmSdpcmXferLen(1500, 512) == 1536);
	CHECK(cywfmSdpcmXferLen(2048, 512) == 2048);
	CHECK(cywfmSdpcmXferLen(0, 512) == 0);
	/* No block size: words only. */
	CHECK(cywfmSdpcmXferLen(1501, 0) == 1504);
}

static void
testCredit(void)
{

	/* Window ahead of the sequence: credit. */
	CHECK(cywfmSdpcmCanSend(0, 1));
	CHECK(cywfmSdpcmCanSend(0, 4));
	CHECK(cywfmSdpcmCanSend(0, 0x7f));
	/* Wrap around 256. */
	CHECK(cywfmSdpcmCanSend(0xfe, 0x02));
	CHECK(cywfmSdpcmCanSend(0xff, 0x00));
	/* Window used up, or behind the sequence. */
	CHECK(!cywfmSdpcmCanSend(5, 5));
	CHECK(!cywfmSdpcmCanSend(5, 4));
	CHECK(!cywfmSdpcmCanSend(0, 0x80));
	CHECK(!cywfmSdpcmCanSend(0x02, 0xfe));

	/* Plausible windows are kept, damaged ones become two credits. */
	CHECK(cywfmSdpcmWindow(10, 14) == 14);
	CHECK(cywfmSdpcmWindow(10, 10) == 10);
	CHECK(cywfmSdpcmWindow(10, 10 + 0x40) == 10 + 0x40);
	CHECK(cywfmSdpcmWindow(10, 10 + 0x41) == 12);
	CHECK(cywfmSdpcmWindow(10, 9) == 12);
	CHECK(cywfmSdpcmWindow(0xff, 0x3f) == 0x3f);
	CHECK(cywfmSdpcmWindow(0xff, 0x40) == 0x01);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmSdpcmChanName(0), "control") == 0);
	CHECK(strcmp(cywfmSdpcmChanName(1), "event") == 0);
	CHECK(strcmp(cywfmSdpcmChanName(2), "data") == 0);
	CHECK(strcmp(cywfmSdpcmChanName(3), "glom") == 0);
	CHECK(strcmp(cywfmSdpcmChanName(15), "test") == 0);
	CHECK(strcmp(cywfmSdpcmChanName(4), "unknown") == 0);

	CHECK(strcmp(cywfmSdpcmResultName(CYWFM_SDPCM_OK), "ok") == 0);
	CHECK(strcmp(cywfmSdpcmResultName(CYWFM_SDPCM_EMPTY), "no frame") ==
	    0);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_BAD_CHECK),
	    "complement") != NULL);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_SHORT), "below") !=
	    NULL);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_LONG), "above") !=
	    NULL);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_BAD_OFFSET),
	    "offset") != NULL);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_TRUNCATED),
	    "truncated") != NULL);
	CHECK(strstr(cywfmSdpcmResultName(CYWFM_SDPCM_NO_ROOM), "room") !=
	    NULL);
	CHECK(strcmp(cywfmSdpcmResultName((enum cywfmSdpcmResult)99),
	    "unknown result") == 0);
}

int
main(void)
{

	testParseValid();
	testParseInvalid();
	testChanFits();
	testBuild();
	testTxLen();
	testCredit();
	testNames();
	if (failures != 0) {
		printf("test_sdpcm: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_sdpcm: all passed\n");
	return (0);
}
