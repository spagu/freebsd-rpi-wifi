/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_sdpcmseq.c (receive order): the
 * sequences captured on the boards (glom_rx 1).  The sequences the
 * wire rules allow beyond them, and the candidates a board run must
 * confirm, are in test_sdpcmseq2.c, linked into the same binary; the
 * ring of the last frames (driver/cywfm_seqring.c) in test_sdpcmseq3.c.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_sdpcmseq.h"

bool	notedOn(struct cywfmSdpcmSeq *track, uint8_t seq, uint8_t chan,
	    enum cywfmSdpcmOrder want, unsigned wantLost);
int	sdpcmseq2Run(void);
int	sdpcmseq3Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testGap(void)
{

	/* Receive order: in order, skipped, seen before, around 256. */
	CHECK(cywfmSdpcmSeqGap(7, 7) == 0);
	CHECK(cywfmSdpcmSeqGap(7, 8) == 1);
	CHECK(cywfmSdpcmSeqGap(7, 6) == -1);
	CHECK(cywfmSdpcmSeqGap(0xff, 0x01) == 2);
	CHECK(cywfmSdpcmSeqGap(0x01, 0xff) == -2);
	CHECK(cywfmSdpcmSeqGap(0, 0x7f) == 127);
	CHECK(cywfmSdpcmSeqGap(0, 0x80) == -128);
}

/* Note one number on a channel; the order and the numbers given up. */
bool
notedOn(struct cywfmSdpcmSeq *track, uint8_t seq, uint8_t chan,
    enum cywfmSdpcmOrder want, unsigned wantLost)
{
	unsigned lost = 99;

	return (cywfmSdpcmSeqNote(track, seq, chan, &lost) == want &&
	    lost == wantLost);
}

/* The same on one channel, as the captured sequences were written. */
static bool
noted(struct cywfmSdpcmSeq *track, uint8_t seq, enum cywfmSdpcmOrder want,
    unsigned wantLost)
{

	return (notedOn(track, seq, CYWFM_SDPCM_CHAN_DATA, want, wantLost));
}

#define	CTL	CYWFM_SDPCM_CHAN_CONTROL
#define	EVT	CYWFM_SDPCM_CHAN_EVENT
#define	DAT	CYWFM_SDPCM_CHAN_DATA
#define	GLM	CYWFM_SDPCM_CHAN_GLOM

/*
 * Aggregated receive, as captured on the Pi 4 with glom_rx 1
 * (data/pi4-tm1-run.txt): a control frame passes an aggregate the
 * firmware is still filling and carries the number of its last subframe
 * before the control frame; the number after that never comes.
 */
static void
testOrderGlom(void)
{
	struct cywfmSdpcmSeq t;
	uint8_t s;

	/* Control 197 while 191 is due; aggregate: descriptor 191,
	   subframes 192 to 197; next aggregate: descriptor 199, 200. */
	memset(&t, 0, sizeof(t));
	t.next = 191;
	CHECK(notedOn(&t, 197, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 191, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	for (s = 192; s < 197; s++)
		CHECK(notedOn(&t, s, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 198 && !t.earlySet && t.earlyPassed);
	CHECK(notedOn(&t, 197, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(t.next == 199 && !t.earlyPassed);
	CHECK(notedOn(&t, 199, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 200, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* The hole inside one aggregate: control 90 while 85 is due;
	   descriptor 85, subframes 86 to 90, 92, 93. */
	t.next = 85;
	CHECK(notedOn(&t, 90, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	for (s = 85; s < 90; s++)
		CHECK(notedOn(&t, s, s == 85 ? GLM : DAT,
		    CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 90, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(notedOn(&t, 92, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 93, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* Two control frames in a row around an aggregate (164, 166):
	   the second is then simply in its turn. */
	t.next = 162;
	CHECK(notedOn(&t, 164, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 162, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 163, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 164, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(notedOn(&t, 166, CTL, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 167, GLM, CYWFM_SDPCM_SEQ_OK, 0));

	/* Aggregate after an early control frame: the
	   numbers before it, then the one after it; nothing shared. */
	t.next = 174;
	CHECK(notedOn(&t, 175, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 174, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 176, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 177, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* Across 256: control 2 while 254 is due, an event frame shares
	   it; 3 never comes. */
	t.next = 254;
	CHECK(notedOn(&t, 2, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 254, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 255, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 0, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 1, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 2, EVT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(t.next == 4);
	CHECK(notedOn(&t, 4, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* A frame really lost after a shared number is counted. */
	t.next = 57;
	CHECK(notedOn(&t, 59, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 57, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 58, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 59, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(notedOn(&t, 62, DAT, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 63, DAT, CYWFM_SDPCM_SEQ_LOST, 1));
	CHECK(t.next == 64 && !t.earlySet);

	/* A really lost subframe inside an aggregate, no control frame. */
	t.next = 10;
	CHECK(notedOn(&t, 10, GLM, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 11, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 13, DAT, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 14, DAT, CYWFM_SDPCM_SEQ_LOST, 1));
	CHECK(t.next == 15 && !t.earlySet);

	/* The early frame repeated on its own channel is a repeat. */
	t.next = 30;
	CHECK(notedOn(&t, 32, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 30, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 31, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 32, CTL, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(notedOn(&t, 33, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* A shared number repeated is a repeat; so is the number the
	   control frame is taken to hold. */
	t.next = 40;
	CHECK(notedOn(&t, 42, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 40, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 41, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 42, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(notedOn(&t, 42, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(notedOn(&t, 43, DAT, CYWFM_SDPCM_SEQ_BACK, 0));
	CHECK(notedOn(&t, 44, DAT, CYWFM_SDPCM_SEQ_OK, 0));

	/* Only the frame right after the step may share the number. */
	t.next = 70;
	CHECK(notedOn(&t, 71, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 70, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 72, DAT, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(notedOn(&t, 71, DAT, CYWFM_SDPCM_SEQ_BACK, 0));

	/* The step after lost frames passes the number on as well. */
	t.next = 20;
	CHECK(notedOn(&t, 23, CTL, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(notedOn(&t, 22, DAT, CYWFM_SDPCM_SEQ_LOST, 2));
	CHECK(notedOn(&t, 23, DAT, CYWFM_SDPCM_SEQ_SHARED, 0));
	CHECK(t.next == 25);

	CHECK(strstr(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_SHARED), "shared") !=
	    NULL);
}

static void
testOrder(void)
{
	struct cywfmSdpcmSeq t;

	/* As captured on the Pi Zero 2 W: a control frame numbered 203
	   passes the data frames 200 to 202; nothing is lost. */
	memset(&t, 0, sizeof(t));
	t.next = 199;
	CHECK(noted(&t, 199, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 203, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(t.next == 200);
	CHECK(noted(&t, 203, CYWFM_SDPCM_SEQ_BACK, 0));	/* twice */
	CHECK(noted(&t, 200, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 201, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 202, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 204 && !t.earlySet);
	CHECK(noted(&t, 204, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 204, CYWFM_SDPCM_SEQ_BACK, 0));	/* a number again */
	CHECK(t.next == 205);

	/* The same around 256. */
	t.next = 0xfe;
	CHECK(noted(&t, 0x01, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(noted(&t, 0xfe, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 0xff, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(noted(&t, 0x00, CYWFM_SDPCM_SEQ_OK, 0));
	CHECK(t.next == 0x02 && !t.earlySet);

	/* Lost: 10 and 11 never come; 12 was held as early. */
	t.next = 10;
	CHECK(noted(&t, 12, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(noted(&t, 13, CYWFM_SDPCM_SEQ_LOST, 2));
	CHECK(t.next == 14 && !t.earlySet);

	/* Lost around the held one: 20, 21, 22 and 24, with 23 held. */
	t.next = 20;
	CHECK(noted(&t, 23, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(noted(&t, 25, CYWFM_SDPCM_SEQ_LOST, 4));
	CHECK(t.next == 26 && !t.earlySet);

	/* Lost before the held one, which is next in turn: stepped over. */
	t.next = 30;
	CHECK(noted(&t, 33, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(noted(&t, 32, CYWFM_SDPCM_SEQ_LOST, 2));
	CHECK(t.next == 34 && !t.earlySet);

	/* Lost well before the held one: it stays held. */
	t.next = 40;
	CHECK(noted(&t, 50, CYWFM_SDPCM_SEQ_EARLY, 0));
	CHECK(noted(&t, 42, CYWFM_SDPCM_SEQ_LOST, 2));
	CHECK(t.next == 43 && t.earlySet && t.early == 50);

	CHECK(strcmp(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_OK), "in order") ==
	    0);
	CHECK(strcmp(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_EARLY), "early") ==
	    0);
	CHECK(strstr(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_LOST), "lost") !=
	    NULL);
	CHECK(strstr(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_OVERFLOW), "held") !=
	    NULL);
	CHECK(strstr(cywfmSdpcmOrderName(CYWFM_SDPCM_SEQ_BACK), "before") !=
	    NULL);
	CHECK(strcmp(cywfmSdpcmOrderName((enum cywfmSdpcmOrder)99),
	    "unknown") == 0);
}

int
main(void)
{

	testGap();
	testOrder();
	testOrderGlom();
	failures += sdpcmseq2Run();
	failures += sdpcmseq3Run();
	if (failures != 0) {
		printf("test_sdpcmseq: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_sdpcmseq: all passed\n");
	return (0);
}
