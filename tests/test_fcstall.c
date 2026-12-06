/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_fcstall.c. */

#include <stdio.h>

#include "cywfm_fcstall.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	BIT	0x04		/* precedence 2: priority 0 */

/* The stalled state of the Pi 4 capture at nowMs. */
static struct cywfmFcStallIn
stalled(uint64_t nowMs)
{
	struct cywfmFcStallIn in = {
		.nowMs = nowMs, .boundMs = 10000, .fcMask = 0xff,
		.dataBit = BIT, .staRun = true, .queued = 128,
	};

	return (in);
}

/* The capture: fires once, bound ms after the stop, never again. */
static void
testFires(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	cywfmFcStallReset(&s);
	in = stalled(1000);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.armed && s.sinceMs == 1000);
	CHECK(cywfmFcStallHeldMs(&s, 1000) == 0);
	in.nowMs = 10999;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(cywfmFcStallHeldMs(&s, 10999) == 9999);
	in.nowMs = 11000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	CHECK(s.fired);
	in.nowMs = 50000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 1800000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
}

/* Each condition disarms it, and the count starts again after. */
static void
testDisarm(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in, off;
	int i;

	for (i = 0; i < 5; i++) {
		cywfmFcStallReset(&s);
		in = stalled(0);
		CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
		off = stalled(9000);
		if (i == 0)
			off.boundMs = 0;	/* guard off */
		else if (i == 1)
			off.staRun = false;	/* link down, AP, join */
		else if (i == 2)
			off.queued = 0;		/* idle link */
		else if (i == 3)
			off.fcMask = 0;		/* flow started */
		else
			off.fcMask = 0xfb;	/* other precedences only */
		CHECK(cywfmFcStallStep(&s, &off) == CYWFM_FC_STALL_NONE);
		CHECK(!s.armed && !s.fired);
		CHECK(cywfmFcStallHeldMs(&s, 9000) == 0);
		in.nowMs = 10000;
		/* armed again */
		CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
		in.nowMs = 19999;
		CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
		in.nowMs = 20000;
		CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	}
}

/* A new stall after a recovery fires again; a clock going back holds. */
static void
testAgain(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	cywfmFcStallReset(&s);
	in = stalled(0);
	(void)cywfmFcStallStep(&s, &in);
	in.nowMs = 10000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	in.staRun = false;		/* the re-join left RUN */
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in = stalled(30000);		/* stalled again after the join */
	in.portOpen = true;		/* the join opened the port */
	in.rxPackets = 1;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 20000;		/* earlier than sinceMs */
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(cywfmFcStallHeldMs(&s, 20000) == 0);
	in.nowMs = 40000;
	in.rxPackets = 2;		/* a frame came in: the flow was freed */
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
}

/* A short bound: 1 ms is the smallest that waits at all. */
static void
testShortBound(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	cywfmFcStallReset(&s);
	in = stalled(5);
	in.boundMs = 1;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);	/* same ms */
	in.nowMs = 6;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
}

/* A stalled state at nowMs, with the port open and rx frames counted. */
static struct cywfmFcStallIn
stalledOpen(uint64_t nowMs, uint64_t rx)
{
	struct cywfmFcStallIn in = stalled(nowMs);

	in.portOpen = true;
	in.rxPackets = rx;
	return (in);
}

/* Fire once, then the re-join: the station leaves RUN and comes back. */
static void
fireAndRejoin(struct cywfmFcStall *s)
{
	struct cywfmFcStallIn in;

	cywfmFcStallReset(s);
	in = stalled(0);
	CHECK(cywfmFcStallStep(s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 10000;
	CHECK(cywfmFcStallStep(s, &in) == CYWFM_FC_STALL_REJOIN);
	CHECK(s->rejoined && !s->marked);
	in.staRun = false;		/* the re-join leaves RUN */
	in.queued = 0;
	CHECK(cywfmFcStallStep(s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(!s->armed && !s->fired && s->rejoined);
}

/* 1: no frame after the port opened: the second firing gives up. */
static void
testGiveUp(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 7);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.marked && s.rxMark == 7 && s.rejoined);
	in.nowMs = 29999;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 30000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_GIVE_UP);
	/* 8: not again in the same armed period. */
	in.nowMs = 90000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 900000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
}

/* 2: a frame frees the flow; the next stall re-joins, the third gives up. */
static void
testFrameFrees(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 7);
	in.fcMask = 0;			/* flow open, data goes */
	in.queued = 0;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.marked);
	in.rxPackets = 8;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(!s.rejoined && !s.marked);
	/* The second stall: a re-join again, as the first. */
	in = stalledOpen(30000, 8);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 40000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	in.staRun = false;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	/* The third, with no frame after the port opened. */
	in = stalledOpen(50000, 8);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 60000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_GIVE_UP);
}

/* 3: frames while the port is closed (the join's EAPOL) do not count. */
static void
testClosedPortFrames(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalled(20000);
	in.portOpen = false;
	in.rxPackets = 4;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(!s.marked);
	in.rxPackets = 6;		/* EAPOL, still closed */
	in.nowMs = 21000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(!s.marked && s.rejoined);
	in.portOpen = true;		/* opens: the mark is taken here */
	in.nowMs = 22000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.marked && s.rxMark == 6);
	in.nowMs = 32000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_GIVE_UP);
}

/* 4: the port never opens: the second firing gives up. */
static void
testPortNeverOpens(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalled(20000);
	in.rxPackets = 3;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.rxPackets = 9;		/* the port is closed: not a frame */
	in.nowMs = 30000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_GIVE_UP);
	CHECK(!s.marked);
}

/* 5: the mark is taken once; 6: it survives, and Reset clears it. */
static void
testMarkOnce(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 5);
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.marked && s.rxMark == 5);
	in.nowMs = 21000;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.rxMark == 5 && s.marked);
	/* The station leaves RUN and the hold ends: the memory stays. */
	in.staRun = false;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(!s.armed && s.rejoined && s.marked && s.rxMark == 5);
	cywfmFcStallReset(&s);
	CHECK(!s.armed && !s.fired && !s.rejoined && !s.marked &&
	    s.rxMark == 0 && s.sinceMs == 0);
}

/* 7: the guard off never answers; 9: no re-join, no give up. */
static void
testOffAndFirst(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 7);
	in.boundMs = 0;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 9999999;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.marked);		/* the memory still follows the frames */

	cywfmFcStallReset(&s);
	in = stalledOpen(0, 7);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 10000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	in.nowMs = 1800000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
}

/* 10: a mask released for the release time ends the memory, no frame in. */
static void
testMaskReleased(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 5);
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.marked && s.rejoined);
	in.fcMask = 0;			/* released; same rx_packets */
	in.nowMs = 21000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.marked && s.rejoined && s.releasing && s.releaseMs == 21000);
	in.nowMs = 21000 + CYWFM_FC_STALL_RELEASE_MS - 1;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.marked && s.rejoined);
	in.nowMs = 21000 + CYWFM_FC_STALL_RELEASE_MS;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(!s.marked && !s.rejoined && !s.releasing);
	/* A later hold is a first stall again: REJOIN, not GIVE_UP. */
	in = stalledOpen(30000, 5);
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 40000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	/* Not marked yet: a released mask changes nothing. */
	fireAndRejoin(&s);
	in = stalled(20000);
	in.fcMask = 0;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.rejoined && !s.marked && !s.releasing);
}

/*
 * 11: a mask that lets go for one round and holds again keeps the
 * memory: the next firing gives up, not one more re-join.
 */
static void
testFlicker(void)
{
	struct cywfmFcStall s;
	struct cywfmFcStallIn in;

	fireAndRejoin(&s);
	in = stalledOpen(20000, 5);
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.marked);
	in.fcMask = 0;			/* one round released */
	in.nowMs = 20010;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.releasing);
	in.fcMask = 0xff;		/* held again */
	in.nowMs = 20020;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	CHECK(s.rejoined && s.marked && !s.releasing);
	/* The bit clear again later times the release from the new round. */
	in.fcMask = 0;
	in.nowMs = 20030;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.releasing && s.releaseMs == 20030);
	in.fcMask = 0xff;
	in.nowMs = 20040;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 20040 + 9999;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_NONE);
	in.nowMs = 20040 + 10000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_GIVE_UP);
	/* A frame while releasing still ends the memory at once. */
	fireAndRejoin(&s);
	in = stalledOpen(20000, 5);
	(void)cywfmFcStallStep(&s, &in);
	in.fcMask = 0;
	in.nowMs = 20010;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.releasing);
	in.rxPackets = 6;
	in.nowMs = 20020;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(!s.rejoined && !s.marked && !s.releasing);
	/* An uptime before releaseMs releases nothing. */
	fireAndRejoin(&s);
	in = stalledOpen(20000, 5);
	(void)cywfmFcStallStep(&s, &in);
	in.fcMask = 0;
	in.nowMs = 20010;
	(void)cywfmFcStallStep(&s, &in);
	in.nowMs = 20000;
	(void)cywfmFcStallStep(&s, &in);
	CHECK(s.rejoined && s.releasing);
	/* The re-join clears a release in progress. */
	s.releasing = true;
	s.rejoined = false;
	in = stalled(30000);
	(void)cywfmFcStallStep(&s, &in);
	in.nowMs = 40000;
	CHECK(cywfmFcStallStep(&s, &in) == CYWFM_FC_STALL_REJOIN);
	CHECK(!s.releasing);
}

int
main(void)
{

	testFires();
	testDisarm();
	testAgain();
	testShortBound();
	testGiveUp();
	testFrameFrees();
	testClosedPortFrames();
	testPortNeverOpens();
	testMarkOnce();
	testOffAndFirst();
	testMaskReleased();
	testFlicker();
	if (failures != 0) {
		printf("test_fcstall: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_fcstall: all passed\n");
	return (0);
}
