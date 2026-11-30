/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wldfs.c (T53): the "dfs_status"
 * answer and every step of a start on a radar channel.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wldfs.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testStatus(void)
{
	static const uint8_t ism[12] = { 2, 0, 0, 0, 0x3c, 0, 0, 0,
	    0x34, 0xd0, 0, 0 };
	uint8_t bad[12];
	struct cywfmWlDfsStatus st;

	CHECK(cywfmWlDfsStatus(ism, sizeof(ism), &st) == CYWFM_WL_OK);
	CHECK(st.state == 2 && st.duration == 60 && st.chanspec == 0xd034);
	CHECK(cywfmWlDfsStatus(ism, 11, &st) == CYWFM_WL_SHORT);
	memcpy(bad, ism, sizeof(bad));
	bad[0] = 7;
	CHECK(cywfmWlDfsStatus(bad, sizeof(bad), &st) ==
	    CYWFM_WL_BAD_VERSION);
	bad[0] = 6;
	CHECK(cywfmWlDfsStatus(bad, sizeof(bad), &st) == CYWFM_WL_OK);
	/* One read: only "unsupported" is NONE; every failure is UNREAD. */
	CHECK(cywfmWlDfsFwState(true, false, ism, sizeof(ism)) == 2);
	CHECK(cywfmWlDfsFwState(true, false, ism, 11) == CYWFM_WL_DFS_UNREAD);
	CHECK(cywfmWlDfsFwState(false, true, NULL, 0) == CYWFM_WL_DFS_NONE);
	CHECK(cywfmWlDfsFwState(false, false, NULL, 0) ==
	    CYWFM_WL_DFS_UNREAD);
	memset(bad, 0xff, 4);
	CHECK(cywfmWlDfsFwState(true, false, bad, sizeof(bad)) ==
	    CYWFM_WL_DFS_UNKNOWN);
}

/* One step from state s; *out the state after it. */
static enum cywfmWlDfsAct
step(enum cywfmWlDfsState s, int fw, bool first, unsigned el, unsigned lim,
    enum cywfmWlDfsState *out)
{
	enum cywfmWlDfsAct act;

	act = cywfmWlDfsStep(&s, fw, first, el, lim);
	*out = s;
	return (act);
}

static void
testCac(void)
{
	enum cywfmWlDfsState c = CYWFM_WL_DFSST_CAC, o;

	CHECK(step(c, 2, true, 0, 660, &o) == CYWFM_WL_DFSACT_OPEN &&
	    o == CYWFM_WL_DFSST_SERVICE);
	CHECK(step(c, 1, true, 0, 660, &o) == CYWFM_WL_DFSACT_KEEP &&
	    o == c);
	CHECK(step(c, 4, false, 30, 660, &o) == CYWFM_WL_DFSACT_KEEP);
	/* No status at all: nothing to follow, open at once. */
	CHECK(step(c, -1, true, 0, 660, &o) == CYWFM_WL_DFSACT_OPEN &&
	    o == CYWFM_WL_DFSST_SERVICE);
	CHECK(step(c, -1, false, 10, 660, &o) == CYWFM_WL_DFSACT_KEEP &&
	    o == c);
	/* Not read (timeout, error, short): the gate stays closed. */
	CHECK(step(c, CYWFM_WL_DFS_UNREAD, true, 0, 660, &o) ==
	    CYWFM_WL_DFSACT_KEEP && o == c);
	CHECK(step(c, CYWFM_WL_DFS_UNREAD, false, 660, 660, &o) ==
	    CYWFM_WL_DFSACT_STOP && o == CYWFM_WL_DFSST_STOPPED);
	CHECK(step(c, CYWFM_WL_DFS_UNKNOWN, false, 10, 660, &o) ==
	    CYWFM_WL_DFSACT_STOP);
	/* Idle: wait the grace, then open. */
	CHECK(step(c, 0, true, 0, 660, &o) == CYWFM_WL_DFSACT_KEEP);
	CHECK(step(c, 0, false, 5, 660, &o) == CYWFM_WL_DFSACT_OPEN &&
	    o == CYWFM_WL_DFSST_SERVICE);
	/* CSA, out of channel, unknown: stop. */
	CHECK(step(c, 3, false, 10, 660, &o) == CYWFM_WL_DFSACT_STOP &&
	    o == CYWFM_WL_DFSST_STOPPED);
	CHECK(step(c, 5, false, 10, 660, &o) == CYWFM_WL_DFSACT_STOP);
	CHECK(step(c, 9, false, 10, 660, &o) == CYWFM_WL_DFSACT_STOP);
	/* The limit; 0: none. */
	CHECK(step(c, 1, false, 660, 660, &o) == CYWFM_WL_DFSACT_STOP &&
	    o == CYWFM_WL_DFSST_STOPPED);
	CHECK(step(c, 1, false, 9999, 0, &o) == CYWFM_WL_DFSACT_KEEP);
	CHECK(step(c, 2, false, 700, 660, &o) == CYWFM_WL_DFSACT_OPEN);
}

static void
testService(void)
{
	enum cywfmWlDfsState s = CYWFM_WL_DFSST_SERVICE, o;

	CHECK(step(s, 2, false, 100, 660, &o) == CYWFM_WL_DFSACT_KEEP &&
	    o == s);
	CHECK(step(s, 0, false, 100, 660, &o) == CYWFM_WL_DFSACT_KEEP);
	CHECK(step(s, -1, false, 100, 660, &o) == CYWFM_WL_DFSACT_KEEP);
	CHECK(step(s, CYWFM_WL_DFS_UNREAD, false, 100, 660, &o) ==
	    CYWFM_WL_DFSACT_KEEP && o == s);
	CHECK(step(s, 3, false, 100, 660, &o) == CYWFM_WL_DFSACT_STOP &&
	    o == CYWFM_WL_DFSST_STOPPED);
	CHECK(step(s, 4, false, 100, 660, &o) == CYWFM_WL_DFSACT_STOP);
	CHECK(step(CYWFM_WL_DFSST_NONE, 3, false, 1, 1, &o) ==
	    CYWFM_WL_DFSACT_KEEP && o == CYWFM_WL_DFSST_NONE);
	CHECK(step(CYWFM_WL_DFSST_STOPPED, 2, false, 1, 1, &o) ==
	    CYWFM_WL_DFSACT_KEEP && o == CYWFM_WL_DFSST_STOPPED);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmWlDfsStateName(CYWFM_WL_DFSST_NONE), "none") == 0);
	CHECK(strcmp(cywfmWlDfsStateName(CYWFM_WL_DFSST_CAC), "cac") == 0);
	CHECK(strcmp(cywfmWlDfsStateName(CYWFM_WL_DFSST_SERVICE),
	    "service") == 0);
	CHECK(strcmp(cywfmWlDfsStateName(CYWFM_WL_DFSST_STOPPED),
	    "stopped") == 0);
	CHECK(strcmp(cywfmWlDfsStateName((enum cywfmWlDfsState)9),
	    "unknown") == 0);
}

int
main(void)
{

	testStatus();
	testCac();
	testService();
	testNames();
	if (failures != 0) {
		printf("test_wldfs: %d failures\n", failures);
		return (1);
	}
	printf("test_wldfs: ok\n");
	return (0);
}
