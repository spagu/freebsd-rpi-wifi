/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Writes fixtures/wlapcfg-primary.inc: the plans of wlapcfg_cases.h as C
 * string literals.  Run once against cywfm_wlapcfg.c as it was before
 * the second interface was added (`make wlapcfg-golden` at that commit); the file is kept,
 * and tests/test_wlapcfg2.c compares the current plans with it.
 */

#include "wlapcfg_cases.h"

int
main(void)
{
	struct cywfmWlApPlan plan;
	char text[4096];
	unsigned n;
	size_t i;

	printf("/* Written by tests/wlapcfg_golden.c before the second interface. */\n");
	for (n = 0; n < WLAPCFG_CASES; n++) {
		printf("/* case %u: result %d */\n\"", n,
		    (int)casesPlan(n, &plan));
		(void)casesText(&plan, text, sizeof(text));
		for (i = 0; text[i] != '\0'; i++) {
			if (text[i] == '\n')
				printf("\\n\"\n%s", text[i + 1] != '\0' ? "\"" : "");
			else
				putchar(text[i]);
		}
		printf(",\n");
	}
	return (0);
}
