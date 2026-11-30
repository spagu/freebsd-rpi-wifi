/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_wlaplive.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlaplive.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* hidessid on a running BSS with the switch on: handled live. */
static struct cywfmWlApLiveIn
running(void)
{
	struct cywfmWlApLiveIn in = {
		.req = CYWFM_WL_RESET_HIDESSID, .enabled = true,
		.vapRun = true, .bssUp = true, .hidden = true,
	};

	return (in);
}

/* The step is closednet 1 or 0, plain, hard, and overwrites old bytes. */
static void
testStep(void)
{
	struct cywfmWlApLiveIn in = running();
	struct cywfmWlApStep step;

	memset(&step, 0xa5, sizeof(step));
	CHECK(cywfmWlApLive(&in, &step));
	CHECK(step.op == CYWFM_WL_AP_OP_VAR);
	CHECK(strcmp(step.name, "closednet") == 0);
	CHECK(step.val == 1);
	CHECK(step.cmd == 0 && !step.soft && !step.bss);
	in.hidden = false;
	memset(&step, 0xa5, sizeof(step));
	CHECK(cywfmWlApLive(&in, &step));
	CHECK(step.val == 0 && strcmp(step.name, "closednet") == 0);
}

/* Each other request, state or a switch that is off: the default. */
static void
testDefault(void)
{
	struct cywfmWlApLiveIn in;
	struct cywfmWlApStep step;

	memset(&step, 0x5a, sizeof(step));
	in = running();
	in.req = CYWFM_WL_RESET_OTHER;
	CHECK(!cywfmWlApLive(&in, &step));
	in = running();
	in.enabled = false;
	CHECK(!cywfmWlApLive(&in, &step));
	in = running();
	in.vapRun = false;
	CHECK(!cywfmWlApLive(&in, &step));
	in = running();
	in.bssUp = false;
	CHECK(!cywfmWlApLive(&in, &step));
	/* A refusal leaves the step as it was. */
	CHECK(step.val == 0x5a5a5a5a);
}

int
main(void)
{

	testStep();
	testDefault();
	if (failures != 0) {
		printf("test_wlaplive: %d failures\n", failures);
		return (1);
	}
	printf("test_wlaplive: ok\n");
	return (0);
}
