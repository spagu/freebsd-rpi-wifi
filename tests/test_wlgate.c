/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlgate.c: the ioctl gate of the
 * vaps.  An enter on an unknown key; open, enter, exit; two calls on
 * one slot and one on the other; close with no call and with two (an
 * enter refused, the last exit wakes the waiter); an exit on no call;
 * an open refused while calls are in progress; reopen after done;
 * slots out of range; the wait step before, at and after the log
 * point.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlgate.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static int keyA, keyB, keyC;

static void
testUnknown(void)
{
	struct cywfmWlGate g;

	memset(&g, 0, sizeof(g));
	CHECK(cywfmWlGateEnter(&g, &keyA) == -1);
	CHECK(cywfmWlGateEnter(&g, NULL) == -1);
	CHECK(cywfmWlGateOpen(&g, 0, &keyA));
	CHECK(cywfmWlGateEnter(&g, &keyC) == -1);
	CHECK(g.ent[0].calls == 0);
}

static void
testEnterExit(void)
{
	struct cywfmWlGate g;
	int s0, s1;

	memset(&g, 0, sizeof(g));
	CHECK(cywfmWlGateOpen(&g, 0, &keyA));
	CHECK(cywfmWlGateOpen(&g, 1, &keyB));
	s0 = cywfmWlGateEnter(&g, &keyA);
	CHECK(s0 == 0);
	CHECK(cywfmWlGateEnter(&g, &keyA) == 0);
	s1 = cywfmWlGateEnter(&g, &keyB);
	CHECK(s1 == 1);
	CHECK(g.ent[0].calls == 2);
	CHECK(g.ent[1].calls == 1);
	/* Open entries: nobody waits, no wake. */
	CHECK(!cywfmWlGateExit(&g, s0));
	CHECK(!cywfmWlGateExit(&g, s0));
	CHECK(!cywfmWlGateExit(&g, s1));
	CHECK(g.ent[0].calls == 0 && g.ent[1].calls == 0);
}

static void
testCloseIdle(void)
{
	struct cywfmWlGate g;

	memset(&g, 0, sizeof(g));
	CHECK(cywfmWlGateOpen(&g, 0, &keyA));
	CHECK(cywfmWlGateClose(&g, 0) == 0);
	CHECK(g.ent[0].key == NULL && g.ent[0].closing);
	CHECK(cywfmWlGateEnter(&g, &keyA) == -1);
	cywfmWlGateDone(&g, 0);
	CHECK(!g.ent[0].closing);
}

static void
testCloseBusy(void)
{
	struct cywfmWlGate g;
	int s;

	memset(&g, 0, sizeof(g));
	CHECK(cywfmWlGateOpen(&g, 1, &keyB));
	s = cywfmWlGateEnter(&g, &keyB);
	CHECK(cywfmWlGateEnter(&g, &keyB) == s);
	CHECK(cywfmWlGateClose(&g, 1) == 2);
	CHECK(cywfmWlGateEnter(&g, &keyB) == -1);
	CHECK(g.ent[1].calls == 2);
	CHECK(!cywfmWlGateExit(&g, s));		/* one still inside */
	CHECK(cywfmWlGateExit(&g, s));		/* last: wake the waiter */
	CHECK(g.ent[1].calls == 0);
	CHECK(!cywfmWlGateExit(&g, s));		/* nothing to lower */
	CHECK(g.ent[1].calls == 0);
	cywfmWlGateDone(&g, 1);
}

static void
testOpenRules(void)
{
	struct cywfmWlGate g;
	int s;

	memset(&g, 0, sizeof(g));
	CHECK(cywfmWlGateOpen(&g, 0, &keyA));
	s = cywfmWlGateEnter(&g, &keyA);
	CHECK(!cywfmWlGateOpen(&g, 0, &keyC));	/* calls in progress */
	CHECK(g.ent[0].key == &keyA);
	(void)cywfmWlGateClose(&g, 0);
	CHECK(cywfmWlGateExit(&g, s));
	cywfmWlGateDone(&g, 0);
	CHECK(cywfmWlGateOpen(&g, 0, &keyC));	/* reopened */
	CHECK(cywfmWlGateEnter(&g, &keyC) == 0);
	CHECK(cywfmWlGateEnter(&g, &keyA) == -1);
}

static void
testRange(void)
{
	struct cywfmWlGate g;

	memset(&g, 0, sizeof(g));
	CHECK(!cywfmWlGateOpen(&g, CYWFM_WL_GATE_SLOTS, &keyA));
	CHECK(!cywfmWlGateExit(&g, -1));
	CHECK(!cywfmWlGateExit(&g, CYWFM_WL_GATE_SLOTS));
	CHECK(cywfmWlGateClose(&g, CYWFM_WL_GATE_SLOTS) == 0);
	cywfmWlGateDone(&g, CYWFM_WL_GATE_SLOTS);
}

static void
testWaitStep(void)
{
	CHECK(cywfmWlGateWaitStep(0, 0, false) == CYWFM_WL_GATE_DONE);
	CHECK(cywfmWlGateWaitStep(0, 9000, true) == CYWFM_WL_GATE_DONE);
	CHECK(cywfmWlGateWaitStep(1, 0, false) == CYWFM_WL_GATE_WAIT);
	CHECK(cywfmWlGateWaitStep(1, CYWFM_WL_GATE_LOG_MS - 1, false) ==
	    CYWFM_WL_GATE_WAIT);
	CHECK(cywfmWlGateWaitStep(1, CYWFM_WL_GATE_LOG_MS, false) ==
	    CYWFM_WL_GATE_LOG);
	CHECK(cywfmWlGateWaitStep(2, CYWFM_WL_GATE_LOG_MS + 1, false) ==
	    CYWFM_WL_GATE_LOG);
	/* Logged once: the wait goes on with no bound. */
	CHECK(cywfmWlGateWaitStep(1, CYWFM_WL_GATE_LOG_MS, true) ==
	    CYWFM_WL_GATE_WAIT);
	CHECK(cywfmWlGateWaitStep(1, 600000, true) == CYWFM_WL_GATE_WAIT);
}

int
main(void)
{

	testUnknown();
	testEnterExit();
	testCloseIdle();
	testCloseBusy();
	testOpenRules();
	testRange();
	testWaitStep();
	if (failures != 0) {
		printf("test_wlgate: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlgate: all checks passed\n");
	return (0);
}
