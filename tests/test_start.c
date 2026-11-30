/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_start.c (start thread on sdiob, T29d;
 * detach during the file read, T29j; lifetime of the locks, T29i).
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_start.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testNext(void)
{

	CHECK(cywfmStartNext(false, false) == CYWFM_START_STEP_WAIT);
	CHECK(cywfmStartNext(false, true) == CYWFM_START_STEP_RUN);
	/* A detach ends the wait, with or without a root. */
	CHECK(cywfmStartNext(true, false) == CYWFM_START_STEP_CANCEL);
	CHECK(cywfmStartNext(true, true) == CYWFM_START_STEP_CANCEL);
}

static void
testOutcome(void)
{

	CHECK(cywfmStartOutcome(true, false, false) == CYWFM_START_DONE);
	CHECK(cywfmStartOutcome(false, false, false) == CYWFM_START_FAILED);
	CHECK(cywfmStartOutcome(false, true, false) == CYWFM_START_STOPPED);
	/* stop_after=net80211: every stage ran, still a stop. */
	CHECK(cywfmStartOutcome(true, true, false) == CYWFM_START_STOPPED);
	/* A detach outranks both. */
	CHECK(cywfmStartOutcome(false, false, true) == CYWFM_START_CANCELLED);
	CHECK(cywfmStartOutcome(false, true, true) == CYWFM_START_CANCELLED);
	CHECK(cywfmStartOutcome(true, true, true) == CYWFM_START_CANCELLED);
}

static void
testDetach(void)
{

	CHECK(cywfmDetachNext(false, false, 0, 60000, 5000) ==
	    CYWFM_DETACH_STOP);
	CHECK(cywfmDetachNext(false, false, 90000, 60000, 5000) ==
	    CYWFM_DETACH_STOP);
	CHECK(cywfmDetachNext(true, false, 0, 60000, 5000) ==
	    CYWFM_DETACH_WAIT);
	CHECK(cywfmDetachNext(true, false, 59900, 60000, 5000) ==
	    CYWFM_DETACH_WAIT);
	CHECK(cywfmDetachNext(true, false, 60000, 60000, 5000) ==
	    CYWFM_DETACH_BUSY);
	CHECK(cywfmDetachNext(true, false, 0, 0, 5000) == CYWFM_DETACH_BUSY);
}

/* T29j: a thread inside firmware_get() gets the shorter limit. */
static void
testDetachFiles(void)
{

	/* Gone, even while the flag still reads set: stop. */
	CHECK(cywfmDetachNext(false, true, 9000, 60000, 5000) ==
	    CYWFM_DETACH_STOP);
	CHECK(cywfmDetachNext(true, true, 0, 60000, 5000) ==
	    CYWFM_DETACH_WAIT);
	CHECK(cywfmDetachNext(true, true, 4900, 60000, 5000) ==
	    CYWFM_DETACH_WAIT);
	CHECK(cywfmDetachNext(true, true, 5000, 60000, 5000) ==
	    CYWFM_DETACH_BUSY_FILES);
	/* Counted from the start of the detach, not of the read. */
	CHECK(cywfmDetachNext(true, true, 30000, 60000, 5000) ==
	    CYWFM_DETACH_BUSY_FILES);
	/* Out of the read again: the long limit holds. */
	CHECK(cywfmDetachNext(true, false, 30000, 60000, 5000) ==
	    CYWFM_DETACH_WAIT);
	/* Both limits passed while reading: the cause named is the read. */
	CHECK(cywfmDetachNext(true, true, 60000, 60000, 5000) ==
	    CYWFM_DETACH_BUSY_FILES);
}

/* T29i: the lifetime of the locks and the gate's answer. */
static void
testLife(void)
{
	enum cywfmLife life = CYWFM_LIFE_NONE;

	CHECK(cywfmLifeErrno(life) == ENXIO);
	/* Before cywfmInit(): only INIT. */
	CHECK(!cywfmLifeNext(&life, CYWFM_LIFE_STOP));
	CHECK(life == CYWFM_LIFE_NONE);
	CHECK(!cywfmLifeNext(&life, CYWFM_LIFE_GONE));
	CHECK(life == CYWFM_LIFE_NONE);
	CHECK(cywfmLifeNext(&life, CYWFM_LIFE_INIT));
	CHECK(life == CYWFM_LIFE_UP);
	CHECK(cywfmLifeErrno(life) == 0);
	/* No second INIT, no GONE before STOP. */
	CHECK(!cywfmLifeNext(&life, CYWFM_LIFE_INIT));
	CHECK(!cywfmLifeNext(&life, CYWFM_LIFE_GONE));
	CHECK(life == CYWFM_LIFE_UP);
	CHECK(cywfmLifeNext(&life, CYWFM_LIFE_STOP));
	CHECK(life == CYWFM_LIFE_STOPPING);
	CHECK(cywfmLifeErrno(life) == ENXIO);
	/* cywfmStop() again after an EBUSY. */
	CHECK(cywfmLifeNext(&life, CYWFM_LIFE_STOP));
	CHECK(life == CYWFM_LIFE_STOPPING);
	CHECK(!cywfmLifeNext(&life, CYWFM_LIFE_INIT));
	CHECK(life == CYWFM_LIFE_STOPPING);
	CHECK(cywfmLifeNext(&life, CYWFM_LIFE_GONE));
	CHECK(life == CYWFM_LIFE_NONE);
	CHECK(cywfmLifeErrno(life) == ENXIO);
	/* A detach and a new attach: the cycle again. */
	CHECK(cywfmLifeNext(&life, CYWFM_LIFE_INIT));
	CHECK(life == CYWFM_LIFE_UP);
	CHECK(!cywfmLifeNext(&life, (enum cywfmLifeEvent)99));
	CHECK(life == CYWFM_LIFE_UP);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmStartStateName(CYWFM_START_NONE), "none") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_WAITING),
	    "waiting for root") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_RUNNING),
	    "running") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_DONE), "done") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_STOPPED),
	    "stopped") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_FAILED), "failed") == 0);
	CHECK(strcmp(cywfmStartStateName(CYWFM_START_CANCELLED),
	    "cancelled") == 0);
	CHECK(strcmp(cywfmStartStateName((enum cywfmStartState)99),
	    "unknown") == 0);
}

static void
testText(void)
{
	char buf[CYWFM_START_TEXT_LEN];
	char small[8];

	cywfmStartText(buf, sizeof(buf), CYWFM_START_FAILED, "chipid");
	CHECK(strcmp(buf, "failed after chipid") == 0);
	cywfmStartText(buf, sizeof(buf), CYWFM_START_STOPPED, "identified");
	CHECK(strcmp(buf, "stopped after identified") == 0);
	cywfmStartText(buf, sizeof(buf), CYWFM_START_CANCELLED, "loaded");
	CHECK(strcmp(buf, "cancelled after loaded") == 0);
	/* Running, waiting and done carry no stage: hw.cywfm.stage has it. */
	cywfmStartText(buf, sizeof(buf), CYWFM_START_RUNNING, "cores");
	CHECK(strcmp(buf, "running") == 0);
	cywfmStartText(buf, sizeof(buf), CYWFM_START_WAITING, "loaded");
	CHECK(strcmp(buf, "waiting for root") == 0);
	cywfmStartText(buf, sizeof(buf), CYWFM_START_DONE, "net80211");
	CHECK(strcmp(buf, "done") == 0);
	cywfmStartText(buf, sizeof(buf), CYWFM_START_NONE, "loaded");
	CHECK(strcmp(buf, "none") == 0);
	/* The longest text with the longest stage name fits. */
	cywfmStartText(buf, sizeof(buf), CYWFM_START_CANCELLED, "identified");
	CHECK(strlen(buf) < sizeof(buf) - 1);
	/* Cut, still terminated. */
	cywfmStartText(small, sizeof(small), CYWFM_START_FAILED, "chipid");
	CHECK(strcmp(small, "failed ") == 0);
}

int
main(void)
{

	testNext();
	testOutcome();
	testDetach();
	testDetachFiles();
	testLife();
	testNames();
	testText();
	if (failures != 0) {
		printf("test_start: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_start: all passed\n");
	return (0);
}
