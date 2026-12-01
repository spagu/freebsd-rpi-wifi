/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlapcfg.c (the second interface's plans), linked into
 * test_wlapcfg (one binary, so that gcov counts the file once): the plans of bsscfg
 * 0 (one access point alone) stay byte for byte those written to
 * fixtures/wlapcfg-primary.inc before the second interface's plans
 * were added, with no step marked per BSS; the start and stop plans of
 * a second interface: no DOWN, apsta or SET_REGULATORY,
 * security as per-BSS variables, the stop by the empty SET_SSID alone.
 */

#include <stdio.h>
#include <string.h>

#include "wlapcfg_cases.h"

int	wlapcfg2Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const char *const golden[WLAPCFG_CASES] = {
#include "fixtures/wlapcfg-primary.inc"
};

#define	C	CYWFM_WL_AP_OP_CMD
#define	V	CYWFM_WL_AP_OP_VAR
#define	SSID	CYWFM_WL_AP_OP_SSID
#define	KEYS	CYWFM_WL_AP_OP_KEYS
#define	WAIT	CYWFM_WL_AP_OP_WAIT

struct exp {
	enum cywfmWlApOp op;
	uint32_t	cmd;
	const char	*name;
	uint32_t	val;
	bool		soft;
	bool		bss;
};

/* plan must hold exactly the n steps of e. */
static void
expect(const struct cywfmWlApPlan *plan, const struct exp *e, size_t n,
    int line)
{
	const struct cywfmWlApStep *s;
	size_t i;

	if (plan->n != n) {
		printf("FAIL line %d: %zu steps, want %zu\n", line, plan->n, n);
		failures++;
		return;
	}
	for (i = 0; i < n; i++) {
		s = &plan->step[i];
		if (s->op != e[i].op || s->cmd != e[i].cmd ||
		    s->val != e[i].val || s->soft != e[i].soft ||
		    s->bss != e[i].bss ||
		    (e[i].name == NULL) != (s->name == NULL) ||
		    (s->name != NULL && strcmp(s->name, e[i].name) != 0)) {
			printf("FAIL line %d: step %zu\n", line, i);
			failures++;
		}
	}
}

#define	EXPECT(plan, e)	expect(plan, e, sizeof(e) / sizeof(e[0]), __LINE__)

/* Every case gives the text of before, and no step is marked per BSS. */
static void
testPrimaryUnchanged(void)
{
	struct cywfmWlApPlan plan;
	char text[4096];
	unsigned n;
	size_t i;

	for (n = 0; n < WLAPCFG_CASES; n++) {
		CHECK(casesPlan(n, &plan) == CYWFM_WL_OK);
		(void)casesText(&plan, text, sizeof(text));
		if (strcmp(text, golden[n]) != 0) {
			printf("FAIL case %u differs from the fixture:\n%s", n,
			    text);
			failures++;
		}
		for (i = 0; i < plan.n; i++)
			CHECK(!plan.step[i].bss);
	}
}

/* Case 1 (hidden, isolated, SET_REGULATORY 0) on a second interface. */
static const struct exp openSecond[] = {
	{ V, 0, "mpc", 0, true, false }, { V, 0, "arp_ol", 0, true, false },
	{ V, 0, "arpoe", 0, true, false }, { V, 0, "ndoe", 0, true, false },
	{ C, 20, NULL, 1, false, false }, { C, 118, NULL, 1, false, false },
	{ V, 0, "chanspec", 0x100b, false, false },
	{ C, 2, NULL, 1, false, false },
	{ V, 0, "auth", 0, false, true }, { V, 0, "wsec", 0, false, true },
	{ V, 0, "mfp", 0, true, true }, { V, 0, "wpa_auth", 0, false, true },
	{ SSID, 26, NULL, 0, false, false },
	{ V, 0, "closednet", 1, false, false },
	{ V, 0, "ap_isolate", 1, false, false }
};

/* Case 4 (WPA2-PSK) on a second interface: the security part. */
static const struct exp wpa2Second[] = {
	{ C, 2, NULL, 1, false, false },
	{ V, 0, "wme_bss_disable", 0, false, false },
	{ V, 0, "auth", 0, false, true }, { V, 0, "wsec", 4, false, true },
	{ V, 0, "mfp", 0, false, true }, { V, 0, "wpa_auth", 0x80, false, true },
	{ KEYS, 0, NULL, 0, false, true }, { SSID, 26, NULL, 0, false, false }
};

/* Case 2 (WEP, shared key) on a second interface: keys and primary. */
static const struct exp wepSecond[] = {
	{ V, 0, "wpa_auth", 0, false, true }, { KEYS, 0, NULL, 0, false, true },
	{ C, 236, NULL, 2, true, false }, { SSID, 26, NULL, 0, false, false }
};

static void
testStartSecond(void)
{
	struct cywfmWlApPlan plan, part;
	struct cywfmWlApBss b;

	casesBss(1, &b);
	b.secondary = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, openSecond);
	casesBss(4, &b);
	b.secondary = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	CHECK(plan.n == 17 && plan.step[7].cmd == 2);
	memset(&part, 0, sizeof(part));
	memcpy(part.step, plan.step + 7, 8 * sizeof(plan.step[0]));
	part.n = 8;
	EXPECT(&part, wpa2Second);
	casesBss(2, &b);
	b.secondary = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	CHECK(plan.n == 17);
	memset(&part, 0, sizeof(part));
	memcpy(part.step, plan.step + 11, 4 * sizeof(plan.step[0]));
	part.n = 4;
	EXPECT(&part, wepSecond);
	CHECK(plan.ssidParams[36] == 0xff);
}

static const struct exp stopSecondBare[] = {
	{ WAIT, 0, NULL, 400, true, false }, { SSID, 26, NULL, 0, true, false }
};

static const struct exp stopSecondFull[] = {
	{ WAIT, 0, NULL, 400, true, false }, { SSID, 26, NULL, 0, true, false },
	{ V, 0, "mpc", 1, true, false },
	{ V, 0, "arp_ol", 9, true, false }, { V, 0, "arpoe", 1, true, false },
	{ V, 0, "ndoe", 1, true, false }, { V, 0, "mfp", 1, true, true },
	{ V, 0, "wme_bss_disable", 0, true, false }
};

static void
testStopSecond(void)
{
	struct cywfmWlApSaved s = { -1, -1, -1, -1, -1, -1 };
	struct cywfmWlApPlan plan;
	size_t i;
	int zero = 1;

	CHECK(cywfmWlApConfigStopSecond(&s, false, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, stopSecondBare);
	for (i = 0; i < sizeof(plan.ssidParams); i++)
		zero &= plan.ssidParams[i] == 0;
	CHECK(zero);
	s = (struct cywfmWlApSaved){ 9, 1, 1, 1, 0, 0 };
	CHECK(cywfmWlApConfigStopSecond(&s, true, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, stopSecondFull);
}

/* The tests of this file; called from main() of test_wlapcfg.c. */
int
wlapcfg2Run(void)
{

	testPrimaryUnchanged();
	testStartSecond();
	testStopSecond();
	return (failures);
}
