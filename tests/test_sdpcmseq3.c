/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_seqring.c (the last frames the order
 * tracker saw), linked into test_sdpcmseq: the TM4 sequence as the
 * receive path adds it, the text of a ring that wrapped, a text cut
 * short.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_seqring.h"

int	sdpcmseq3Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Note a frame on the tracker and add it to the ring, as cywfm_rxseq.c. */
static void
noteAdd(struct cywfmSdpcmSeq *t, struct cywfmSeqRing *r, uint8_t seq,
    uint8_t chan, uint8_t sub, uint8_t subs)
{
	struct cywfmSeqRingEnt e = { seq, chan, sub, subs, 0, 0 };
	unsigned lost;

	e.order = (uint8_t)cywfmSdpcmSeqNote(t, seq, chan, &lost);
	e.lost = (uint8_t)(lost > 255 ? 255 : lost);
	cywfmSeqRingAdd(r, &e);
}

#define	CTL	CYWFM_SDPCM_CHAN_CONTROL
#define	DAT	CYWFM_SDPCM_CHAN_DATA
#define	GLM	CYWFM_SDPCM_CHAN_GLOM

static void
testTm4(void)
{
	struct cywfmSdpcmSeq t;
	struct cywfmSeqRing r;
	char buf[CYWFM_SEQ_RING_TEXT];

	memset(&t, 0, sizeof(t));
	memset(&r, 0, sizeof(r));
	t.next = 187;
	CHECK(cywfmSeqRingText(&r, buf, sizeof(buf)) == 0 && buf[0] == '\0');
	noteAdd(&t, &r, 190, CTL, 0, 0);
	noteAdd(&t, &r, 191, CTL, 0, 0);
	noteAdd(&t, &r, 187, GLM, 0, 0);
	noteAdd(&t, &r, 188, DAT, 1, 3);
	noteAdd(&t, &r, 189, DAT, 2, 3);
	noteAdd(&t, &r, 190, DAT, 3, 3);
	noteAdd(&t, &r, 193, GLM, 0, 0);
	CHECK(r.count == 7 && t.next == 194);
	cywfmSeqRingText(&r, buf, sizeof(buf));
	CHECK(strcmp(buf, "190 control early, 191 control early, 187 glom ok, "
	    "188 data 1/3 ok, 189 data 2/3 ok, 190 data 3/3 shared, "
	    "193 glom ok") == 0);

	/* Two more: the ring wraps, the oldest go; a loss shows its count. */
	noteAdd(&t, &r, 194, DAT, 1, 3);
	noteAdd(&t, &r, 196, DAT, 2, 3);
	noteAdd(&t, &r, 199, DAT, 3, 3);
	CHECK(r.count == CYWFM_SEQ_RING && r.head == 2);
	cywfmSeqRingText(&r, buf, sizeof(buf));
	CHECK(strcmp(buf, "187 glom ok, 188 data 1/3 ok, 189 data 2/3 ok, "
	    "190 data 3/3 shared, 193 glom ok, 194 data 1/3 ok, "
	    "196 data 2/3 early, 199 data 3/3 lost 3") == 0);

	/* Cut short: whole text up to the room, NUL at the end. */
	CHECK(cywfmSeqRingText(&r, buf, 10) == 9);
	CHECK(strcmp(buf, "187 glom ") == 0);
	CHECK(cywfmSeqRingText(&r, buf, 0) == 0);
	CHECK(strcmp(cywfmSeqRingOrder(CYWFM_SDPCM_SEQ_BACK), "back") == 0);
	CHECK(strcmp(cywfmSeqRingOrder(CYWFM_SDPCM_SEQ_OVERFLOW),
	    "overflow") == 0);
	CHECK(strcmp(cywfmSeqRingOrder(99), "?") == 0);
}

int
sdpcmseq3Run(void)
{

	testTm4();
	return (failures);
}
