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

	/* Full: a fifth control frame ahead gives up what is missing. */
	t.next = 0;
	for (s = 2; s <= 8; s += 2)
		CHECK(notedOn(&t, s, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.moreCount == CYWFM_SDPCM_SEQ_MORE);
	CHECK(notedOn(&t, 10, CTL, CYWFM_SDPCM_SEQ_LOST, 6));
	CHECK(t.next == 11 && !t.earlySet && t.moreCount == 0);
	CHECK(notedOn(&t, 1, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
}

int
sdpcmseq2Run(void)
{
	unsigned i;

	for (i = 0; i < sizeof(seqCases) / sizeof(seqCases[0]); i++)
		testCase(&seqCases[i]);
	testTable();
	return (failures);
}
