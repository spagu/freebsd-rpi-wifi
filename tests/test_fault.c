/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_fault.c (docs/error-recovery.md). */

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_fault.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	NONE	CYWFM_FAULT_NONE

/* One round; returns the class, *detail is set to a marker first. */
static enum cywfmFaultClass
round1(struct cywfmFaultSm *sm, const struct cywfmFaultIn *in, int *detail)
{

	*detail = -12345;
	return (cywfmFaultStep(sm, in, detail));
}

/* 1: bus rounds in a row. */
static void
testBus(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in, good;
	int d, i;

	memset(&good, 0, sizeof(good));
	cywfmFaultReset(&sm);
	in = good;
	for (i = 1; i < CYWFM_FAULT_BUS_ROUNDS; i++) {
		in.pollError = 50 + i;
		CHECK(round1(&sm, &in, &d) == NONE && d == 0);
	}
	CHECK(sm.busRounds == 9);
	in.pollError = 60;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_BUS && d == 60);

	/* A good round in between starts the count again. */
	cywfmFaultReset(&sm);
	in.pollError = 5;
	for (i = 0; i < 9; i++)
		CHECK(round1(&sm, &in, &d) == NONE);
	CHECK(round1(&sm, &good, &d) == NONE && sm.busRounds == 0);
	for (i = 0; i < 9; i++)
		CHECK(round1(&sm, &in, &d) == NONE);
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_BUS && d == 5);
}

/* 2: the order of the classes when several are reached in one round. */
static void
testOrder(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d;

	/* STUCK ahead of everything, an injected class included. */
	cywfmFaultReset(&sm);
	sm.busRounds = 9;
	memset(&in, 0, sizeof(in));
	in.pollError = 5;
	in.fwHalted = true;
	in.stuck = true;
	in.fcStallMs = 500;
	in.inject = CYWFM_FAULT_BUS;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STUCK && d == 0);
	/* then the injected class */
	in.stuck = false;
	in.inject = CYWFM_FAULT_SILENT;
	sm.busRounds = 9;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT && d == 0);
	/* then TRAP */
	in.inject = NONE;
	sm.busRounds = 9;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_TRAP && d == 0);
	/* then BUS */
	in.fwHalted = false;
	sm.busRounds = 9;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_BUS && d == 5);

	/* FRAMES, SILENT and STALL in one round. */
	cywfmFaultReset(&sm);
	sm.frameRounds = 9;
	sm.silentTimeouts = 2;
	memset(&in, 0, sizeof(in));
	in.framesRefused = 1;
	in.ctlTimeouts = 1;
	in.fcStallMs = 700;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_FRAMES && d == 0);
	/* the same round without the refused frame: SILENT */
	cywfmFaultReset(&sm);
	sm.silentTimeouts = 2;
	in.framesRefused = 0;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT && d == 0);
	/* without the timeout: STALL, with its milliseconds */
	cywfmFaultReset(&sm);
	in.ctlTimeouts = 0;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == 700);
}

/* 3: a halted firmware is a trap at once. */
static void
testTrap(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d;

	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	CHECK(round1(&sm, &in, &d) == NONE);
	in.fwHalted = true;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_TRAP && d == 0);
}

/* 4: commands without an answer and no frame since. */
static void
testSilent(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d;

	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	/* Three timeouts, nothing taken. */
	in.ctlTimeouts = 1;
	CHECK(round1(&sm, &in, &d) == NONE);
	CHECK(round1(&sm, &in, &d) == NONE);	/* no new timeout */
	in.ctlTimeouts = 2;
	CHECK(round1(&sm, &in, &d) == NONE);
	in.ctlTimeouts = 3;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT && d == 0);

	/* A frame taken between them starts the count again. */
	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	in.ctlTimeouts = 1;
	CHECK(round1(&sm, &in, &d) == NONE);
	in.framesTaken = 1;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 0);
	in.ctlTimeouts = 2;
	CHECK(round1(&sm, &in, &d) == NONE);
	in.ctlTimeouts = 3;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 2);
	in.ctlTimeouts = 4;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT);

	/* Two timeouts in one round count as two. */
	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	in.ctlTimeouts = 2;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 2);
	in.ctlTimeouts = 3;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT);
	/* Three in one round fire at once. */
	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	in.ctlTimeouts = 3;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT);

	/* A late answer: frames and timeouts up in the same round. */
	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	in.ctlTimeouts = 1;
	in.framesTaken = 1;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 0);
	in.ctlTimeouts = 4;		/* three timeouts, one frame */
	in.framesTaken = 2;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 0);
}

/* 5: frames refused and none taken. */
static void
testFrames(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in, good;
	int d, i;

	memset(&good, 0, sizeof(good));
	cywfmFaultReset(&sm);
	in = good;
	for (i = 1; i < CYWFM_FAULT_FRAME_ROUNDS; i++) {
		in.framesRefused = i;
		CHECK(round1(&sm, &in, &d) == NONE);
	}
	in.framesRefused = CYWFM_FAULT_FRAME_ROUNDS;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_FRAMES && d == 0);

	/* One valid frame starts the count again. */
	cywfmFaultReset(&sm);
	in = good;
	for (i = 1; i <= 9; i++) {
		in.framesRefused = i;
		CHECK(round1(&sm, &in, &d) == NONE);
	}
	in.framesRefused = 10;
	in.framesTaken = 1;
	CHECK(round1(&sm, &in, &d) == NONE && sm.frameRounds == 0);
	for (i = 11; i <= 19; i++) {
		in.framesRefused = i;
		CHECK(round1(&sm, &in, &d) == NONE);
	}
	in.framesRefused = 20;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_FRAMES);

	/* A round with nothing refused breaks the row. */
	cywfmFaultReset(&sm);
	in = good;
	for (i = 1; i <= 9; i++) {
		in.framesRefused = i;
		(void)round1(&sm, &in, &d);
	}
	CHECK(round1(&sm, &in, &d) == NONE && sm.frameRounds == 0);

	/* A failed round (bus error) is not a refused round. */
	cywfmFaultReset(&sm);
	in = good;
	for (i = 1; i <= 9; i++) {
		in.framesRefused = i;
		(void)round1(&sm, &in, &d);
	}
	in.framesRefused = 10;
	in.pollError = 5;
	CHECK(round1(&sm, &in, &d) == NONE && sm.frameRounds == 0 &&
	    sm.busRounds == 1);
	in.pollError = 0;
	in.framesRefused = 11;
	CHECK(round1(&sm, &in, &d) == NONE && sm.frameRounds == 1);
}

/* 6: the stall verdict of the guard. */
static void
testStall(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d;

	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	CHECK(round1(&sm, &in, &d) == NONE && d == 0);
	in.fcStallMs = 20000;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == 20000);
	in.fcStallMs = 1;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == 1);
	in.fcStallMs = (unsigned int)INT_MAX;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == INT_MAX);
	in.fcStallMs = (unsigned int)INT_MAX + 1;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == INT_MAX);
	in.fcStallMs = UINT_MAX;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_STALL && d == INT_MAX);
}

/* 7: an injected class comes at once; a value out of range is none. */
static void
testInject(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d, c;

	cywfmFaultReset(&sm);
	memset(&in, 0, sizeof(in));
	for (c = CYWFM_FAULT_BUS; c <= CYWFM_FAULT_STALL; c++) {
		in.inject = (enum cywfmFaultClass)c;
		CHECK(round1(&sm, &in, &d) == (enum cywfmFaultClass)c &&
		    d == 0);
	}
	in.inject = (enum cywfmFaultClass)(CYWFM_FAULT_STALL + 1);
	CHECK(round1(&sm, &in, &d) == NONE && d == 0);
	in.inject = (enum cywfmFaultClass)-1;
	CHECK(round1(&sm, &in, &d) == NONE && d == 0);
	in.inject = (enum cywfmFaultClass)100;
	CHECK(round1(&sm, &in, &d) == NONE);
	/* ... and the real classes still work in the same round */
	in.fwHalted = true;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_TRAP);
}

/* 8: totals that wrap at UINT_MAX are compared by difference. */
static void
testWrap(void)
{
	struct cywfmFaultSm sm;
	struct cywfmFaultIn in;
	int d;
	unsigned int i;

	/* Three timeouts across the wrap. */
	cywfmFaultReset(&sm);
	sm.lastTimeouts = UINT_MAX - 1;
	memset(&in, 0, sizeof(in));
	in.ctlTimeouts = 1;
	CHECK(round1(&sm, &in, &d) == CYWFM_FAULT_SILENT);
	/* One frame taken across the wrap. */
	cywfmFaultReset(&sm);
	sm.lastTaken = UINT_MAX;
	sm.lastTimeouts = UINT_MAX - 1;
	in.framesTaken = 0;
	CHECK(round1(&sm, &in, &d) == NONE && sm.silentTimeouts == 0);
	CHECK(sm.lastTaken == 0 && sm.lastTimeouts == 1);
	/* Refused frames across the wrap, ten rounds. */
	cywfmFaultReset(&sm);
	sm.lastRefused = UINT_MAX - 4;
	memset(&in, 0, sizeof(in));
	in.framesRefused = UINT_MAX - 4;
	(void)round1(&sm, &in, &d);
	CHECK(sm.frameRounds == 0);
	for (i = 1; i <= CYWFM_FAULT_FRAME_ROUNDS; i++) {
		in.framesRefused = UINT_MAX - 4 + i;	/* wraps to 5 */
		CHECK(round1(&sm, &in, &d) == (i < CYWFM_FAULT_FRAME_ROUNDS ?
		    NONE : CYWFM_FAULT_FRAMES));
	}
	CHECK(in.framesRefused == 5);
}

static struct cywfmFaultCtx
ctx(bool armed, bool cold, bool warmReset, unsigned int max, unsigned int n)
{
	struct cywfmFaultCtx c;

	c.armed = armed;
	c.coldStart = cold;
	c.warmReset = warmReset;
	c.recoverMax = max;
	c.restarts = n;
	return (c);
}

/* 9: the action. */
static void
testDecide(void)
{
	struct cywfmFaultCtx c;
	int k;

	c = ctx(true, true, false, 2, 0);
	CHECK(cywfmFaultDecide(NONE, &c) == CYWFM_FAULT_GO_ON);
	c = ctx(false, false, false, 0, 0);
	CHECK(cywfmFaultDecide(NONE, &c) == CYWFM_FAULT_GO_ON);
	/* Not armed: a note, for every class, whatever else is set. */
	c = ctx(false, true, false, 5, 0);
	for (k = CYWFM_FAULT_BUS; k <= CYWFM_FAULT_STALL; k++)
		CHECK(cywfmFaultDecide((enum cywfmFaultClass)k, &c) ==
		    CYWFM_FAULT_NOTE);
	/* stuck is held, never restarted. */
	c = ctx(true, true, false, 5, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_STUCK, &c) == CYWFM_FAULT_HOLD);
	c = ctx(true, true, false, 0, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_STUCK, &c) == CYWFM_FAULT_HOLD);

	/* recoverMax 0, or the count at the limit: down. */
	c = ctx(true, true, false, 0, 0);
	for (k = CYWFM_FAULT_BUS; k <= CYWFM_FAULT_STALL; k++)
		if (k != CYWFM_FAULT_STUCK)
			CHECK(cywfmFaultDecide((enum cywfmFaultClass)k, &c) ==
			    CYWFM_FAULT_DOWN);
	c = ctx(true, true, false, 2, 2);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_DOWN);
	c = ctx(true, true, false, 2, 3);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_DOWN);
	c = ctx(true, true, false, 2, 1);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_RESTART);

	/* bus and frames restart only a chip that is power-cycled. */
	c = ctx(true, true, false, 1, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_BUS, &c) == CYWFM_FAULT_RESTART);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_FRAMES, &c) ==
	    CYWFM_FAULT_RESTART);
	c = ctx(true, false, false, 1, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_BUS, &c) == CYWFM_FAULT_DOWN);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_FRAMES, &c) == CYWFM_FAULT_DOWN);
	/* a warm chip is restarted for the rest, unless warmReset */
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_RESTART);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_SILENT, &c) ==
	    CYWFM_FAULT_RESTART);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_STALL, &c) == CYWFM_FAULT_RESTART);
	c = ctx(true, false, true, 1, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_DOWN);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_SILENT, &c) == CYWFM_FAULT_DOWN);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_STALL, &c) == CYWFM_FAULT_DOWN);
	/* warmReset does not matter on a cold chip */
	c = ctx(true, true, true, 1, 0);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_RESTART);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_BUS, &c) == CYWFM_FAULT_RESTART);

	/* recoverMax above the cap is capped. */
	c = ctx(true, true, false, 99, CYWFM_FAULT_RECOVER_MAX - 1);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_RESTART);
	c = ctx(true, true, false, 99, CYWFM_FAULT_RECOVER_MAX);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_DOWN);
	c = ctx(true, true, false, UINT_MAX, CYWFM_FAULT_RECOVER_MAX);
	CHECK(cywfmFaultDecide(CYWFM_FAULT_TRAP, &c) == CYWFM_FAULT_DOWN);
}

static const char *
text(size_t len, enum cywfmFaultClass c, int detail,
    const struct cywfmTrapRec *tr, enum cywfmFaultAction a,
    const struct cywfmFaultCtx *cx)
{
	static char buf[512];

	memset(buf, 'x', sizeof(buf));
	cywfmFaultText(buf, len, c, detail, tr, a, cx);
	return (buf);
}

/* 10: the text. */
static void
testText(void)
{
	struct cywfmFaultCtx c = ctx(true, true, false, 2, 0);
	struct cywfmTrapRec rec, assertOnly, both, empty;
	const char *t;
	char buf[8];

	memset(&rec, 0, sizeof(rec));
	rec.trap = true;
	rec.type = 0x1;
	rec.epc = 0x2000;
	rec.pc = 0xdeadbeefu;
	memset(&assertOnly, 0, sizeof(assertOnly));
	assertOnly.assert = true;
	assertOnly.assertLine = 77;
	both = rec;
	both.assert = true;
	both.assertLine = 4294967295u;
	memset(&empty, 0, sizeof(empty));
	empty.type = 9;			/* not read: trap is false */
	empty.assertLine = 9;

	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0x40012,
	    &rec, CYWFM_FAULT_DOWN, &c),
	    "trap: mailbox 0x40012, type 0x1 epc 0x2000 pc 0xdeadbeef; down")
	    == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0x40012,
	    &assertOnly, CYWFM_FAULT_DOWN, &c),
	    "trap: mailbox 0x40012, assert line 77; down") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0x40012,
	    &both, CYWFM_FAULT_DOWN, &c),
	    "trap: mailbox 0x40012, type 0x1 epc 0x2000 pc 0xdeadbeef, "
	    "assert line 4294967295; down") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0x40012,
	    NULL, CYWFM_FAULT_DOWN, &c), "trap: mailbox 0x40012; down") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0x40012,
	    &empty, CYWFM_FAULT_DOWN, &c), "trap: mailbox 0x40012; down") ==
	    0);
	/* No mailbox word (injected): no number. */
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, 0, NULL,
	    CYWFM_FAULT_DOWN, &c), "trap: firmware halted; down") == 0);

	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_SILENT, 0, NULL,
	    CYWFM_FAULT_RESTART, &c),
	    "silent: 3 commands without an answer; restart 1 of 2") == 0);
	c = ctx(true, true, false, 2, 1);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_BUS, 60, NULL,
	    CYWFM_FAULT_RESTART, &c),
	    "bus: 10 failed polls, error 60; restart 2 of 2") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_BUS, 60, NULL,
	    CYWFM_FAULT_DOWN, &c), "bus: 10 failed polls, error 60; down") ==
	    0);
	/* The limit is capped as the decision caps it. */
	c = ctx(true, true, false, 99, 9);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_FRAMES, 0, NULL,
	    CYWFM_FAULT_RESTART, &c),
	    "frames: 10 polls with refused frames and none valid; "
	    "restart 10 of 10") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_STALL, 20000,
	    NULL, CYWFM_FAULT_DOWN, &c),
	    "stall: held 20000 ms after a re-join, no frame since; down") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_STUCK, 0, NULL,
	    CYWFM_FAULT_HOLD, &c),
	    "stuck: a request is still in the controller; restart the board")
	    == 0);
	/* Before net80211, and no action yet. */
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_BUS, 5, NULL,
	    CYWFM_FAULT_NOTE, &c),
	    "bus: 10 failed polls, error 5; during the bring-up") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_SILENT, 0, NULL,
	    CYWFM_FAULT_GO_ON, &c),
	    "silent: 3 commands without an answer") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_NONE, 0, NULL,
	    CYWFM_FAULT_GO_ON, &c), "none") == 0);
	/* An action out of range adds nothing. */
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_BUS, 5, NULL,
	    (enum cywfmFaultAction)77, &c),
	    "bus: 10 failed polls, error 5") == 0);
	CHECK(strcmp(text(CYWFM_FAULT_TEXT_LEN,
	    (enum cywfmFaultClass)42, 0, NULL, CYWFM_FAULT_DOWN, &c),
	    "unknown; down") == 0);

	/* The longest record form fits, with room for " failed after ram". */
	rec.type = rec.epc = rec.pc = 0xffffffffu;
	t = text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_TRAP, (int)0xffffffffu,
	    &rec, CYWFM_FAULT_RESTART, &c);
	CHECK(strlen(t) == 88 && strlen(t) + 24 <= CYWFM_FAULT_TEXT_LEN);

	/* Truncation: at len - 1, NUL-terminated, nothing past len. */
	t = text(20, CYWFM_FAULT_TRAP, 0x40012, &rec, CYWFM_FAULT_DOWN, &c);
	CHECK(strlen(t) == 19 && strncmp(t, "trap: mailbox 0x400", 19) == 0);
	CHECK(t[20] == 'x');
	t = text(2, CYWFM_FAULT_BUS, 5, NULL, CYWFM_FAULT_DOWN, &c);
	CHECK(strcmp(t, "b") == 0 && t[2] == 'x');
	t = text(1, CYWFM_FAULT_BUS, 5, NULL, CYWFM_FAULT_DOWN, &c);
	CHECK(t[0] == '\0' && t[1] == 'x');
	t = text(0, CYWFM_FAULT_BUS, 5, NULL, CYWFM_FAULT_DOWN, &c);
	CHECK(t[0] == 'x');
	/* Exactly as long as the text, and one more. */
	CHECK(strlen(text(CYWFM_FAULT_TEXT_LEN, CYWFM_FAULT_BUS, 5, NULL,
	    CYWFM_FAULT_DOWN, &c)) == 35);
	t = text(36, CYWFM_FAULT_BUS, 5, NULL, CYWFM_FAULT_DOWN, &c);
	CHECK(strlen(t) == 35 && t[36] == 'x');
	t = text(35, CYWFM_FAULT_BUS, 5, NULL, CYWFM_FAULT_DOWN, &c);
	CHECK(strlen(t) == 34);
	memset(buf, 'y', sizeof(buf));
	cywfmFaultText(buf, sizeof(buf), CYWFM_FAULT_TRAP, 1, NULL,
	    CYWFM_FAULT_DOWN, &c);
	CHECK(strcmp(buf, "trap: m") == 0);
}

/* 11: the names. */
static void
testName(void)
{

	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_NONE), "none") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_BUS), "bus") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_FRAMES), "frames") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_STUCK), "stuck") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_TRAP), "trap") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_SILENT), "silent") == 0);
	CHECK(strcmp(cywfmFaultName(CYWFM_FAULT_STALL), "stall") == 0);
	CHECK(strcmp(cywfmFaultName((enum cywfmFaultClass)99), "unknown") ==
	    0);
	CHECK(strcmp(cywfmFaultName((enum cywfmFaultClass)-1), "unknown") ==
	    0);
}

/* Reset clears everything. */
static void
testReset(void)
{
	struct cywfmFaultSm sm;

	memset(&sm, 0xff, sizeof(sm));
	cywfmFaultReset(&sm);
	CHECK(sm.busRounds == 0 && sm.frameRounds == 0 &&
	    sm.silentTimeouts == 0 && sm.lastTimeouts == 0 &&
	    sm.lastTaken == 0 && sm.lastRefused == 0 && sm.lastError == 0);
}

int
main(void)
{

	testReset();
	testBus();
	testOrder();
	testTrap();
	testSilent();
	testFrames();
	testStall();
	testInject();
	testWrap();
	testDecide();
	testText();
	testName();
	if (failures != 0) {
		printf("test_fault: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_fault: all passed\n");
	return (0);
}
