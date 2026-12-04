/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlburst.c: the probe burst of
 * hw.cywfm.join_seq_burst before the first join after a load.  When it
 * runs (switch, first join, a scan already running, no channel), the
 * probe count drawn from the random value (every value 1 to the
 * maximum reached, nothing outside), the active time and the bounded
 * wait; each step of the wait (end, interface gone, timeout, the order
 * of the three), whether the firmware scan must be stopped, and every
 * outcome's name.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlburst.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static struct cywfmWlBurstIn
wanted(void)
{
	struct cywfmWlBurstIn in = {
		.on = true, .first = true, .scanBusy = false, .chan = 11,
		.rnd = 0,
	};

	return (in);
}

/* Each reason not to burst, in the order the rule checks them. */
static void
testSkip(void)
{
	struct cywfmWlBurstPlan plan;
	struct cywfmWlBurstIn in;

	in = wanted();
	in.on = false;
	memset(&plan, 0x55, sizeof(plan));
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_OFF);
	CHECK(plan.probes == 0 && plan.activeMs == 0 && plan.waitMs == 0);
	/* Off wins over everything else. */
	in.first = false;
	in.scanBusy = true;
	in.chan = 0;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_OFF);

	in = wanted();
	in.first = false;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_NOT_FIRST);
	in.scanBusy = true;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_NOT_FIRST);

	in = wanted();
	in.scanBusy = true;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_SCAN_BUSY);
	in.chan = 0;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_SCAN_BUSY);

	in = wanted();
	in.chan = 0;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_NO_CHAN);
	CHECK(plan.probes == 0 && plan.waitMs == 0);
}

/* The count follows the random value; every count 1..max, no other. */
static void
testPlan(void)
{
	struct cywfmWlBurstPlan plan;
	struct cywfmWlBurstIn in;
	unsigned seen[CYWFM_WL_BURST_PROBES_MAX + 1];
	uint32_t r;
	unsigned n;

	memset(seen, 0, sizeof(seen));
	in = wanted();
	for (r = 0; r < 4 * CYWFM_WL_BURST_PROBES_MAX; r++) {
		in.rnd = r;
		CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_GO);
		CHECK(plan.probes >= 1 &&
		    plan.probes <= CYWFM_WL_BURST_PROBES_MAX);
		CHECK(plan.activeMs == plan.probes * CYWFM_WL_BURST_PROBE_MS);
		CHECK(plan.waitMs == plan.activeMs + CYWFM_WL_BURST_MARGIN_MS);
		if (plan.probes <= CYWFM_WL_BURST_PROBES_MAX)
			seen[plan.probes]++;
	}
	CHECK(seen[0] == 0);
	for (n = 1; n <= CYWFM_WL_BURST_PROBES_MAX; n++)
		CHECK(seen[n] == 4);

	/* The edges of the random value. */
	in.rnd = 0;
	(void)cywfmWlBurstWant(&in, &plan);
	CHECK(plan.probes == 1);
	in.rnd = 0xffffffffu;
	(void)cywfmWlBurstWant(&in, &plan);
	CHECK(plan.probes == CYWFM_WL_BURST_PROBES_MAX);
	/* The longest wait stays bounded. */
	CHECK(plan.waitMs == CYWFM_WL_BURST_WAIT_MAX_MS);
	CHECK(CYWFM_WL_BURST_WAIT_MAX_MS <= 1000);

	/* A 5 GHz channel number is as good as any. */
	in.chan = 36;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_GO);
}

/* One step of the wait. */
static void
testStep(void)
{

	CHECK(cywfmWlBurstStep(false, false, 0, 500) == CYWFM_WL_BURST_WAIT);
	CHECK(cywfmWlBurstStep(false, false, 499, 500) ==
	    CYWFM_WL_BURST_WAIT);
	CHECK(cywfmWlBurstStep(false, false, 500, 500) ==
	    CYWFM_WL_BURST_TIMEOUT);
	CHECK(cywfmWlBurstStep(false, false, 90000, 500) ==
	    CYWFM_WL_BURST_TIMEOUT);
	CHECK(cywfmWlBurstStep(true, false, 10, 500) == CYWFM_WL_BURST_ENDED);
	CHECK(cywfmWlBurstStep(false, true, 10, 500) == CYWFM_WL_BURST_GONE);
	/* The end counts first, then the interface, then the time. */
	CHECK(cywfmWlBurstStep(true, true, 900, 500) == CYWFM_WL_BURST_ENDED);
	CHECK(cywfmWlBurstStep(false, true, 900, 500) == CYWFM_WL_BURST_GONE);
	/* A zero wait ends at once. */
	CHECK(cywfmWlBurstStep(false, false, 0, 0) == CYWFM_WL_BURST_TIMEOUT);
}

/* Only a scan the wait left running is stopped. */
static void
testAbort(void)
{

	CHECK(cywfmWlBurstAbort(CYWFM_WL_BURST_TIMEOUT));
	CHECK(cywfmWlBurstAbort(CYWFM_WL_BURST_GONE));
	CHECK(!cywfmWlBurstAbort(CYWFM_WL_BURST_ENDED));
	CHECK(!cywfmWlBurstAbort(CYWFM_WL_BURST_WAIT));
	CHECK(!cywfmWlBurstAbort(CYWFM_WL_BURST_GO));
	CHECK(!cywfmWlBurstAbort(CYWFM_WL_BURST_OFF));
	CHECK(!cywfmWlBurstAbort(CYWFM_WL_BURST_START_FAILED));
}

/* A line per burst names its outcome; only a burst asked for logs. */
static void
testNames(void)
{

	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_OFF), "off") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_NOT_FIRST),
	    "not the first join") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_SCAN_BUSY),
	    "a scan is running") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_NO_CHAN),
	    "no channel") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_GO), "go") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_WAIT), "waiting") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_ENDED), "ended") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_TIMEOUT),
	    "timed out") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_GONE),
	    "interface gone") == 0);
	CHECK(strcmp(cywfmWlBurstName(CYWFM_WL_BURST_START_FAILED),
	    "not started") == 0);
	CHECK(strcmp(cywfmWlBurstName((enum cywfmWlBurst)99), "unknown") ==
	    0);

	CHECK(!cywfmWlBurstLogged(CYWFM_WL_BURST_OFF));
	CHECK(!cywfmWlBurstLogged(CYWFM_WL_BURST_NOT_FIRST));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_SCAN_BUSY));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_NO_CHAN));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_ENDED));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_TIMEOUT));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_GONE));
	CHECK(cywfmWlBurstLogged(CYWFM_WL_BURST_START_FAILED));
}

/* Which scan an end event or a timeout may end. */
static void
testOwner(void)
{

	CHECK(!cywfmWlScanOwns(0, true, 0));
	CHECK(!cywfmWlScanOwns(0, false, 0));
	CHECK(cywfmWlScanOwns(7, true, 7));
	CHECK(!cywfmWlScanOwns(7, true, 6));
	CHECK(cywfmWlScanOwns(0x10000, true, 0));	/* wrapped to 0 */
	CHECK(cywfmWlScanOwns(0x10007, true, 7));	/* low 16 bits */
	CHECK(!cywfmWlScanOwns(0x10007, true, 0x1));
	CHECK(cywfmWlScanOwns(7, false, 0));	/* unreadable: the running one */
	CHECK(!cywfmWlScanTimeoutOwns(0, 0));
	CHECK(!cywfmWlScanTimeoutOwns(0, 5));
	CHECK(cywfmWlScanTimeoutOwns(5, 5));
	CHECK(!cywfmWlScanTimeoutOwns(6, 5));	/* a burst took the flag */
}

/*
 * A load played through: the first join bursts, the join after it
 * does not, whatever the first one's outcome.
 */
static void
testLoad(void)
{
	struct cywfmWlBurstPlan plan;
	struct cywfmWlBurstIn in;
	enum cywfmWlBurst step;
	uint32_t ms;

	in = wanted();
	in.rnd = 6;			/* 7 probes */
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_GO);
	CHECK(plan.probes == 7);
	for (ms = 0, step = CYWFM_WL_BURST_WAIT; step == CYWFM_WL_BURST_WAIT;
	    ms += CYWFM_WL_BURST_POLL_MS)
		step = cywfmWlBurstStep(ms >= 150, false, ms, plan.waitMs);
	CHECK(step == CYWFM_WL_BURST_ENDED && ms == 160);
	/* No end event at all: bounded. */
	for (ms = 0, step = CYWFM_WL_BURST_WAIT; step == CYWFM_WL_BURST_WAIT;
	    ms += CYWFM_WL_BURST_POLL_MS)
		step = cywfmWlBurstStep(false, false, ms, plan.waitMs);
	CHECK(step == CYWFM_WL_BURST_TIMEOUT &&
	    ms == plan.waitMs + CYWFM_WL_BURST_POLL_MS);
	in.first = false;
	CHECK(cywfmWlBurstWant(&in, &plan) == CYWFM_WL_BURST_NOT_FIRST);
}

int
main(void)
{

	testSkip();
	testPlan();
	testStep();
	testAbort();
	testNames();
	testOwner();
	testLoad();
	if (failures != 0) {
		printf("test_wlburst: %d failures\n", failures);
		return (1);
	}
	printf("test_wlburst: all passed\n");
	return (0);
}
