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
	CHECK(!cywfmFcStallStep(&s, &in));
	CHECK(s.armed && s.sinceMs == 1000);
	CHECK(cywfmFcStallHeldMs(&s, 1000) == 0);
	in.nowMs = 10999;
	CHECK(!cywfmFcStallStep(&s, &in));
	CHECK(cywfmFcStallHeldMs(&s, 10999) == 9999);
	in.nowMs = 11000;
	CHECK(cywfmFcStallStep(&s, &in));
	CHECK(s.fired);
	in.nowMs = 50000;
	CHECK(!cywfmFcStallStep(&s, &in));
	in.nowMs = 1800000;
	CHECK(!cywfmFcStallStep(&s, &in));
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
		CHECK(!cywfmFcStallStep(&s, &in));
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
		CHECK(!cywfmFcStallStep(&s, &off));
		CHECK(!s.armed && !s.fired);
		CHECK(cywfmFcStallHeldMs(&s, 9000) == 0);
		in.nowMs = 10000;
		CHECK(!cywfmFcStallStep(&s, &in));	/* armed again */
		in.nowMs = 19999;
		CHECK(!cywfmFcStallStep(&s, &in));
		in.nowMs = 20000;
		CHECK(cywfmFcStallStep(&s, &in));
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
	CHECK(cywfmFcStallStep(&s, &in));
	in.staRun = false;		/* the re-join left RUN */
	CHECK(!cywfmFcStallStep(&s, &in));
	in = stalled(30000);		/* stalled again after the join */
	CHECK(!cywfmFcStallStep(&s, &in));
	in.nowMs = 20000;		/* earlier than sinceMs */
	CHECK(!cywfmFcStallStep(&s, &in));
	CHECK(cywfmFcStallHeldMs(&s, 20000) == 0);
	in.nowMs = 40000;
	CHECK(cywfmFcStallStep(&s, &in));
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
	CHECK(!cywfmFcStallStep(&s, &in));
	CHECK(!cywfmFcStallStep(&s, &in));	/* same ms */
	in.nowMs = 6;
	CHECK(cywfmFcStallStep(&s, &in));
}

int
main(void)
{

	testFires();
	testDisarm();
	testAgain();
	testShortBound();
	if (failures != 0) {
		printf("test_fcstall: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_fcstall: all passed\n");
	return (0);
}
