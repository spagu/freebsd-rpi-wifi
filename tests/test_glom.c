/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_glom.c: descriptor table, superframe
 * headers, read length and the split into subframes, valid and hostile.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_glom.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	BLOCK		512
#define	SUPER_ROOM	(CYWFM_GLOM_MAX_SUPER + 8)

/* Both headers of a frame at p: length, its complement and the rest. */
static void
hdrAt(uint8_t *p, uint16_t len, uint8_t seq, uint8_t chan, uint8_t dataOff,
    uint8_t window)
{

	memset(p, 0, CYWFM_SDPCM_HDR_LEN);
	p[0] = (uint8_t)len;
	p[1] = (uint8_t)(len >> 8);
	p[2] = (uint8_t)~len;
	p[3] = (uint8_t)(~len >> 8);
	p[4] = seq;
	p[5] = chan;
	p[7] = dataOff;
	p[8] = 0x01;		/* flow control */
	p[9] = window;
}

static void
put16(uint8_t *table, unsigned i, uint16_t v)
{

	table[2 * i] = (uint8_t)v;
	table[2 * i + 1] = (uint8_t)(v >> 8);
}

/*
 * An aggregate as the chip would send it: n subframes with payloads of
 * pay[i] bytes on channel chan[i], each padded to a multiple of align,
 * seq numbers from seq.  Writes the table into table (returns its
 * length) and the superframe into buf, its length into *superLen.
 */
static size_t
aggregate(uint8_t *table, uint8_t *buf, unsigned n, const uint16_t *pay,
    const uint8_t *chan, unsigned align, uint8_t seq, size_t *superLen)
{
	size_t off, slot, frame;
	unsigned i;

	memset(buf, 0xee, SUPER_ROOM);
	off = CYWFM_SDPCM_HDR_LEN;
	for (i = 0; i < n; i++) {
		frame = CYWFM_SDPCM_HDR_LEN + pay[i];
		slot = (frame + align - 1) / align * align;
		hdrAt(buf + off, (uint16_t)frame, (uint8_t)(seq + i), chan[i],
		    CYWFM_SDPCM_HDR_LEN, 0);
		memset(buf + off + CYWFM_SDPCM_HDR_LEN, (int)(0x10 + i),
		    pay[i]);
		put16(table, i, (uint16_t)(i == 0 ? slot + CYWFM_SDPCM_HDR_LEN :
		    slot));
		off += slot;
	}
	hdrAt(buf, (uint16_t)off, seq, CYWFM_SDPCM_CHAN_GLOM,
	    CYWFM_SDPCM_HDR_LEN, 42);
	*superLen = off;
	return (2 * (size_t)n);
}

static void
testDesc(void)
{
	struct cywfmGlomDesc desc;
	uint8_t table[2 * (CYWFM_GLOM_MAX_SUB + 1)];
	unsigned i;

	put16(table, 0, 100);
	put16(table, 1, 60);
	put16(table, 2, 13);	/* not a word multiple: taken */
	CHECK(cywfmGlomDescParse(table, 6, &desc) == CYWFM_GLOM_OK);
	CHECK(desc.count == 3 && desc.total == 173);
	CHECK(desc.subLen[0] == 100 && desc.subLen[2] == 13);

	/* Zero length, odd length (a misaligned table). */
	CHECK(cywfmGlomDescParse(table, 0, &desc) == CYWFM_GLOM_DESC_EMPTY);
	CHECK(cywfmGlomDescParse(table, 5, &desc) == CYWFM_GLOM_DESC_ODD);

	/* The limit of subframes, and one more. */
	for (i = 0; i <= CYWFM_GLOM_MAX_SUB; i++)
		put16(table, i, 24);
	CHECK(cywfmGlomDescParse(table, 2 * CYWFM_GLOM_MAX_SUB, &desc) ==
	    CYWFM_GLOM_OK);
	CHECK(desc.count == CYWFM_GLOM_MAX_SUB &&
	    desc.total == 24 * CYWFM_GLOM_MAX_SUB);
	CHECK(cywfmGlomDescParse(table, sizeof(table), &desc) ==
	    CYWFM_GLOM_TOO_MANY);

	/* The first entry needs both header pairs, the others one. */
	put16(table, 0, 23);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_SUB_SHORT);
	put16(table, 0, 24);
	put16(table, 1, 11);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_SUB_SHORT);
	put16(table, 1, 12);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_OK);
	put16(table, 1, 0);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_SUB_SHORT);

	/* Oversized: the sum above the buffer, the limit itself. */
	put16(table, 0, 0xffff);
	put16(table, 1, 0xffff);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_TOO_LONG);
	put16(table, 0, CYWFM_GLOM_MAX_SUPER - 1000);
	put16(table, 1, 1000);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_OK);
	put16(table, 1, 1001);
	CHECK(cywfmGlomDescParse(table, 4, &desc) == CYWFM_GLOM_TOO_LONG);
}

static void
testSuper(void)
{
	static uint8_t buf[SUPER_ROOM];
	static const uint16_t pay[] = { 40, 30 };
	static const uint8_t chan[] = { CYWFM_SDPCM_CHAN_DATA,
	    CYWFM_SDPCM_CHAN_EVENT };
	struct cywfmSdpcmHdr hdr;
	struct cywfmGlomDesc desc;
	uint8_t table[8];
	size_t len, superLen;

	len = aggregate(table, buf, 2, pay, chan, 4, 9, &superLen);
	CHECK(cywfmGlomDescParse(table, len, &desc) == CYWFM_GLOM_OK);
	CHECK(desc.total == superLen && superLen == 12 + 52 + 44);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) == CYWFM_GLOM_OK);
	CHECK(hdr.len == superLen && hdr.seq == 9 && hdr.window == 42 &&
	    hdr.fcMask == 0x01);

	/* Truncated headers, no frame, a wrong complement. */
	CHECK(cywfmGlomSuper(&desc, buf, 11, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_HDR);
	memset(buf, 0, 4);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_MISSING);
	hdrAt(buf, (uint16_t)superLen, 9, CYWFM_SDPCM_CHAN_GLOM, 12, 42);
	buf[2] ^= 1;
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_HDR);

	/* Oversized: above the superframe buffer. */
	hdrAt(buf, CYWFM_GLOM_MAX_SUPER + 4, 9, CYWFM_SDPCM_CHAN_GLOM, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_HDR);

	/* Wrong channel, a second descriptor. */
	hdrAt(buf, (uint16_t)superLen, 9, CYWFM_SDPCM_CHAN_DATA, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_CHAN);
	hdrAt(buf, (uint16_t)superLen, 9,
	    CYWFM_SDPCM_CHAN_GLOM | CYWFM_SDPCM_GLOM_DESC, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_CHAN);

	/* Length: equal in whole blocks only. */
	hdrAt(buf, 500, 9, CYWFM_SDPCM_CHAN_GLOM, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) == CYWFM_GLOM_OK);
	hdrAt(buf, 513, 9, CYWFM_SDPCM_CHAN_GLOM, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_LEN);
	hdrAt(buf, (uint16_t)superLen, 9, CYWFM_SDPCM_CHAN_GLOM, 12, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, 0, &hdr) ==
	    CYWFM_GLOM_SUPER_LEN);

	/* Data offset: the first subframe's headers must fit after it. */
	hdrAt(buf, (uint16_t)superLen, 9, CYWFM_SDPCM_CHAN_GLOM, 52, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) == CYWFM_GLOM_OK);
	hdrAt(buf, (uint16_t)superLen, 9, CYWFM_SDPCM_CHAN_GLOM, 53, 0);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) ==
	    CYWFM_GLOM_SUPER_OFFSET);
}

static void
testReadLen(void)
{
	struct cywfmSdpcmHdr hdr;
	struct cywfmGlomDesc desc;

	memset(&hdr, 0, sizeof(hdr));
	memset(&desc, 0, sizeof(desc));
	desc.total = 501;
	hdr.len = 400;
	CHECK(cywfmGlomReadLen(&desc, &hdr) == 504);
	hdr.len = 510;
	CHECK(cywfmGlomReadLen(&desc, &hdr) == 512);
	desc.total = CYWFM_GLOM_MAX_SUPER;
	hdr.len = CYWFM_GLOM_MAX_SUPER - 3;
	CHECK(cywfmGlomReadLen(&desc, &hdr) == CYWFM_GLOM_MAX_SUPER);
}

/* Table and superframe of the three subframes most tests start from. */
static void
three(uint8_t *buf, struct cywfmGlomDesc *desc, struct cywfmSdpcmHdr *hdr,
    unsigned align)
{
	static const uint16_t pay[] = { 61, 30, 0 };
	static const uint8_t chan[] = { CYWFM_SDPCM_CHAN_DATA,
	    CYWFM_SDPCM_CHAN_EVENT, CYWFM_SDPCM_CHAN_DATA };
	uint8_t table[8];
	size_t len, superLen;

	len = aggregate(table, buf, 3, pay, chan, align, 200, &superLen);
	CHECK(cywfmGlomDescParse(table, len, desc) == CYWFM_GLOM_OK);
	CHECK(cywfmGlomSuper(desc, buf, 12, BLOCK, hdr) == CYWFM_GLOM_OK);
}

static void
testSplitValid(void)
{
	static uint8_t room[SUPER_ROOM + 1];
	struct cywfmGlomSub subs[CYWFM_GLOM_MAX_SUB];
	struct cywfmSdpcmHdr hdr;
	struct cywfmGlomDesc desc;
	uint8_t *buf;
	unsigned align, pass;

	/* Word-aligned slots, then odd slots in an odd buffer address. */
	for (pass = 0; pass < 2; pass++) {
		align = pass == 0 ? 4 : 1;
		buf = room + (align == 1);
		three(buf, &desc, &hdr, align);
		CHECK(cywfmGlomSplit(&desc, &hdr, buf,
		    cywfmGlomReadLen(&desc, &hdr), subs) == CYWFM_GLOM_OK);
		CHECK(subs[0].hdr.seq == 200 && subs[1].hdr.seq == 201 &&
		    subs[2].hdr.seq == 202);
		CHECK(subs[0].hdr.chan == CYWFM_SDPCM_CHAN_DATA &&
		    subs[1].hdr.chan == CYWFM_SDPCM_CHAN_EVENT);
		CHECK(subs[0].off == 24 && subs[0].len == 61);
		CHECK(buf[subs[0].off] == 0x10 &&
		    buf[subs[0].off + 60] == 0x10);
		CHECK(subs[1].off == (size_t)desc.subLen[0] + 12 &&
		    subs[1].len == 30);
		CHECK(buf[subs[1].off] == 0x11 &&
		    buf[subs[1].off + 29] == 0x11);
		CHECK(subs[2].len == 0);	/* headers only */
	}
}

static void
testSplitMax(void)
{
	static uint8_t buf[SUPER_ROOM];
	struct cywfmGlomSub subs[CYWFM_GLOM_MAX_SUB];
	uint16_t pay[CYWFM_GLOM_MAX_SUB];
	uint8_t chan[CYWFM_GLOM_MAX_SUB];
	uint8_t table[2 * CYWFM_GLOM_MAX_SUB];
	struct cywfmSdpcmHdr hdr;
	struct cywfmGlomDesc desc;
	size_t len, superLen;
	unsigned i;

	/* 32 full-size data frames: 32 * 1012 + 12 bytes. */
	for (i = 0; i < CYWFM_GLOM_MAX_SUB; i++) {
		pay[i] = 1000;
		chan[i] = CYWFM_SDPCM_CHAN_DATA;
	}
	len = aggregate(table, buf, CYWFM_GLOM_MAX_SUB, pay, chan, 4, 250,
	    &superLen);
	CHECK(cywfmGlomDescParse(table, len, &desc) == CYWFM_GLOM_OK);
	CHECK(cywfmGlomSuper(&desc, buf, 12, BLOCK, &hdr) == CYWFM_GLOM_OK);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, cywfmGlomReadLen(&desc, &hdr),
	    subs) == CYWFM_GLOM_OK);
	CHECK(subs[31].hdr.seq == (uint8_t)(250 + 31));	/* wraps at 256 */
	CHECK(subs[31].off + subs[31].len == superLen);
}

static void
testSplitHostile(void)
{
	static uint8_t buf[SUPER_ROOM];
	struct cywfmGlomSub subs[CYWFM_GLOM_MAX_SUB];
	struct cywfmSdpcmHdr hdr;
	struct cywfmGlomDesc desc;
	size_t next, readLen;

	/* Truncated: the buffer ends inside the last subframe. */
	three(buf, &desc, &hdr, 4);
	readLen = cywfmGlomReadLen(&desc, &hdr);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen - 4, subs) ==
	    CYWFM_GLOM_TRUNCATED);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, 12, subs) ==
	    CYWFM_GLOM_TRUNCATED);

	/* A subframe whose length complement is wrong. */
	next = desc.subLen[0];
	buf[next + 2] ^= 0x40;
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_HDR);

	/* A zero-length subframe header in the middle. */
	memset(buf + next, 0, 4);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_HDR);

	/* Longer than its table entry, though inside the superframe. */
	three(buf, &desc, &hdr, 4);
	hdrAt(buf + next, (uint16_t)(desc.subLen[1] + 4), 201,
	    CYWFM_SDPCM_CHAN_EVENT, 12, 0);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_LONG);

	/* Control or glom inside an aggregate. */
	hdrAt(buf + next, 42, 201, CYWFM_SDPCM_CHAN_CONTROL, 12, 0);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_CHAN);
	hdrAt(buf + next, 42, 201, CYWFM_SDPCM_CHAN_GLOM, 12, 0);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_CHAN);

	/* A data offset outside the subframe. */
	hdrAt(buf + next, 42, 201, CYWFM_SDPCM_CHAN_EVENT, 43, 0);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_HDR);

	/* A superframe data offset the caller did not check. */
	three(buf, &desc, &hdr, 4);
	hdr.dataOff = (uint8_t)(desc.subLen[0] - 11);
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_SHORT);
	hdr.dataOff = 255;
	CHECK(cywfmGlomSplit(&desc, &hdr, buf, readLen, subs) ==
	    CYWFM_GLOM_SUB_SHORT);
}

static void
testNames(void)
{
	int r;

	CHECK(strcmp(cywfmGlomResultName(CYWFM_GLOM_OK), "ok") == 0);
	for (r = CYWFM_GLOM_DESC_EMPTY; r <= CYWFM_GLOM_SUB_CHAN; r++)
		CHECK(strlen(cywfmGlomResultName((enum cywfmGlomResult)r)) >
		    4);
	CHECK(strstr(cywfmGlomResultName(CYWFM_GLOM_TOO_MANY), "limit") !=
	    NULL);
	CHECK(strcmp(cywfmGlomResultName((enum cywfmGlomResult)99),
	    "unknown result") == 0);
}

int
main(void)
{

	testDesc();
	testSuper();
	testReadLen();
	testSplitValid();
	testSplitMax();
	testSplitHostile();
	testNames();
	if (failures != 0) {
		printf("test_glom: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_glom: all passed\n");
	return (0);
}
