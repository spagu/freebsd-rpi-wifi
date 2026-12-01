/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_sdpcmseq.c, linked into test_sdpcmseq
 * (one binary, so that gcov counts the file once): the sequences of
 * sdpcmseq_cases.h, counted as the receive path counts them, and the
 * bounds of the table of early numbers.
 */

#include <stdio.h>
#include <string.h>

#include "sdpcmseq_cases.h"

bool	notedOn(struct cywfmSdpcmSeq *track, uint8_t seq, uint8_t chan,
	    enum cywfmSdpcmOrder want, unsigned wantLost);
int	sdpcmseq2Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	CTL	CYWFM_SDPCM_CHAN_CONTROL
#define	DAT	CYWFM_SDPCM_CHAN_DATA

/* Run one case from a clean tracker, counting as cywfm_rxseq.c does. */
static void
testCase(const struct seqCase *c)
{
	struct cywfmSdpcmSeq t;
	enum cywfmSdpcmOrder order;
	unsigned i, lost, early = 0, lostSum = 0, back = 0, shared = 0;

	memset(&t, 0, sizeof(t));
	t.next = c->start;
	for (i = 0; i < c->count; i++) {
		order = cywfmSdpcmSeqNote(&t, c->frames[i].seq,
		    c->frames[i].chan, &lost);
		lostSum += lost;
		early += order == CYWFM_SDPCM_SEQ_EARLY;
		back += order == CYWFM_SDPCM_SEQ_BACK;
		shared += order == CYWFM_SDPCM_SEQ_SHARED;
	}
	if (early != c->early || lostSum != c->lost || back != c->back ||
	    shared != c->shared) {
		printf("FAIL %s: early %u lost %u back %u shared %u, want "
		    "%u %u %u %u\n", c->name, early, lostSum, back, shared,
		    c->early, c->lost, c->back, c->shared);
		failures++;
	}
	/* Every case ends with nothing held, as the next one starts. */
	CHECK(!t.earlySet && t.moreCount == 0);
}

/* The table of early numbers: order of its entries, bound, give-up. */
static void
testTable(void)
{
	struct cywfmSdpcmSeq t;
	uint8_t s;

	/* A nearer control frame after a farther one: both stepped over
	   in one note. */
	memset(&t, 0, sizeof(t));
	t.next = 100;
	CHECK(notedOn(&t, 105, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 104, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.early == 104 && t.moreCount == 1 && t.more[0] == 105);
	for (s = 100; s < 104; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 106 && !t.earlySet && t.passed == 105);
	CHECK(notedOn(&t, 106, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* Three held: the nearest of the others follows each step. */
	t.next = 100;
	CHECK(notedOn(&t, 110, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 120, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 115, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 120, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	for (s = 100; s < 110; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 111 && t.early == 115 && t.moreCount == 1);
	for (s = 111; s < 115; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 116 && t.early == 120 && t.moreCount == 0);
	for (s = 116; s < 120; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 121 && !t.earlySet);

	/* The same with the others in order: the first one follows. */
	t.next = 100;
	CHECK(notedOn(&t, 110, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 115, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 120, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	for (s = 100; s < 110; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 111 && t.early == 115 && t.more[0] == 120);
	CHECK(notedOn(&t, 125, DAT, CYWFM_SDPCM_SEQ_LOST, 12));
	CHECK(t.next == 126 && !t.earlySet);

	/* A data frame ahead gives up the held numbers before it and keeps
	   the ones after it. */
	t.next = 0;
	CHECK(notedOn(&t, 5, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 9, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 20, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 12, DAT, CYWFM_SDPCM_SEQ_LOST, 10));
	CHECK(t.next == 13 && t.early == 20 && t.moreCount == 0);
	for (s = 13; s < 20; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 21 && !t.earlySet);

	/* Full: a control frame ahead of a full table is an overflow, not a
	   loss; the held numbers before it are given up, the others of
	   its window come late and are ok. */
	t.next = 0;
	for (s = 2; s <= 2 * (CYWFM_SDPCM_SEQ_MORE + 1); s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.moreCount == CYWFM_SDPCM_SEQ_MORE);
	CHECK(notedOn(&t, 40, CTL, CYWFM_SDPCM_SEQ_OVERFLOW, 0));
	CHECK(t.next == 41 && !t.earlySet && t.moreCount == 0);
	CHECK(t.lateLo == 0 && t.lateSpan == 40 && t.lateLeft == 40 - 16);
	CHECK(notedOn(&t, 1, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.lateLeft == 40 - 17 && t.next == 41);
	CHECK(notedOn(&t, 41, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 45, DAT, CYWFM_SDPCM_SEQ_EARLY, 0));

	/* A data frame ahead of a full table is still a loss. */
	memset(&t, 0, sizeof(t));
	for (s = 2; s <= 2 * (CYWFM_SDPCM_SEQ_MORE + 1); s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 40, DAT, CYWFM_SDPCM_SEQ_LOST, 40 - 16));
	CHECK(t.next == 41 && t.lateLeft == 0);
	CHECK(notedOn(&t, 3, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
}

/* The measured pattern: five control answers pass one aggregate whose
   descriptor and subframes took the numbers between them. */
static void
testPassing(void)
{
	struct cywfmSdpcmSeq t;
	static const uint8_t ctl[] = { 231, 233, 235, 237, 239 };
	static const uint8_t rest[] = { 228, 229, 230, 232, 234, 236, 238 };
	unsigned i;

	memset(&t, 0, sizeof(t));
	t.next = 225;
	CHECK(notedOn(&t, 225, CYWFM_SDPCM_CHAN_GLOM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 226, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 227, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	for (i = 0; i < sizeof(ctl); i++)
		CHECK(notedOn(&t, ctl[i], CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.moreCount == 4);
	CHECK(notedOn(&t, rest[0], CYWFM_SDPCM_CHAN_GLOM,
	    CYWFM_SDPCM_SEQ_OK, 0));
	for (i = 1; i < sizeof(rest); i++)
		CHECK(notedOn(&t, rest[i], DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 240 && !t.earlySet && t.moreCount == 0);
	CHECK(t.lateLeft == 0);
}

/* The same across the wrap from 255 to 0, and with an overflow. */
static void
testWrap(void)
{
	struct cywfmSdpcmSeq t;
	uint8_t s;

	memset(&t, 0, sizeof(t));
	t.next = 250;
	for (s = 252; s != (uint8_t)(252 + 2 * (CYWFM_SDPCM_SEQ_MORE + 1)); s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.moreCount == CYWFM_SDPCM_SEQ_MORE);
	for (s = 250; s < 252; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 253 && t.moreCount == CYWFM_SDPCM_SEQ_MORE - 1);

	memset(&t, 0, sizeof(t));
	t.next = 250;
	for (s = 252; s != (uint8_t)(252 + 2 * (CYWFM_SDPCM_SEQ_MORE + 1)); s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 30, CTL, CYWFM_SDPCM_SEQ_OVERFLOW, 0));
	CHECK(t.next == 31 && t.lateLo == 250 && t.lateSpan == 36 && t.lateLeft == 36 - 16);
	/* 251, 253 and 5 are before 30 and were not held: late. */
	CHECK(notedOn(&t, 251, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 253, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 5, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.lateLeft == 36 - 16 - 3);
	CHECK(notedOn(&t, 31, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	/* The window is dropped once the position has moved far past it. */
	t.next = (uint8_t)(t.lateLo + CYWFM_SDPCM_SEQ_LATE_AGE);
	CHECK(notedOn(&t, 251, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(t.lateLeft == 0);
}

/* A number that never comes is still lost, and a repeat is still back. */
static void
testRealLoss(void)
{
	struct cywfmSdpcmSeq t;
	uint8_t s;

	memset(&t, 0, sizeof(t));
	t.next = 10;
	CHECK(notedOn(&t, 10, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 12, DAT, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 13, DAT, CYWFM_SDPCM_SEQ_LOST, 1));
	CHECK(notedOn(&t, 13, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(notedOn(&t, 14, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	/* A frame outside the window of an overflow is still back. */
	memset(&t, 0, sizeof(t));
	t.next = 100;
	for (s = 102; s <= 102 + 2 * CYWFM_SDPCM_SEQ_MORE; s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 140, CTL, CYWFM_SDPCM_SEQ_OVERFLOW, 0));
	CHECK(notedOn(&t, 99, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(notedOn(&t, 100, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 100, DAT, CYWFM_SDPCM_SEQ_OK, 0));
}

int
sdpcmseq2Run(void)
{
	unsigned i;

	for (i = 0; i < sizeof(seqCases) / sizeof(seqCases[0]); i++)
		testCase(&seqCases[i]);
	testTable();
	testPassing();
	testWrap();
	testRealLoss();
	return (failures);
}
