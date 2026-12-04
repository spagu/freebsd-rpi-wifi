/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_state.c (text of hw.cywfm.chip_state). */

#include <stdio.h>
#include <string.h>

#include "cywfm_state.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* A value and a register that could not be read. */
static void
testAdd(void)
{
	char buf[64];

	buf[0] = '\0';
	cywfmStateAdd(buf, sizeof(buf), "sleepcsr", 0, 0x3);
	CHECK(strcmp(buf, " sleepcsr=0x3") == 0);
	cywfmStateAdd(buf, sizeof(buf), "clkcsr", 5, 0x77);
	CHECK(strcmp(buf, " sleepcsr=0x3 clkcsr=?") == 0);
	cywfmStateAdd(buf, sizeof(buf), "zero", 0, 0);
	CHECK(strcmp(buf, " sleepcsr=0x3 clkcsr=? zero=0") == 0);
}

/* A full buffer stays terminated; a field that does not fit is cut. */
static void
testAddFull(void)
{
	char buf[16];
	size_t used;

	buf[0] = '\0';
	cywfmStateAdd(buf, sizeof(buf), "aaaa", 0, 0x1);
	CHECK(strcmp(buf, " aaaa=0x1") == 0);
	cywfmStateAdd(buf, sizeof(buf), "bbbbbbbb", 0, 0xffffffff);
	used = strlen(buf);
	CHECK(used == sizeof(buf) - 1);
	CHECK(strncmp(buf, " aaaa=0x1 bbbbb", used) == 0);
	cywfmStateAdd(buf, sizeof(buf), "cc", 0, 0x2);
	CHECK(strlen(buf) == sizeof(buf) - 1);
	cywfmStateAdd(buf, sizeof(buf), "dd", 1, 0);
	CHECK(strlen(buf) == sizeof(buf) - 1);
	/* A buffer length of 0, or shorter than the text: nothing is added. */
	cywfmStateAdd(buf, 0, "ee", 0, 1);
	CHECK(strlen(buf) == sizeof(buf) - 1);
	cywfmStateAdd(buf, 4, "ff", 0, 1);
	CHECK(strlen(buf) == sizeof(buf) - 1);
}

/* The longest line the driver builds fits CYWFM_STATE_LEN. */
static void
testWorstCase(void)
{
	static const char *const names[] = {
		"sleepcsr", "clkcsr", "rfbc_lo", "rfbc_hi", "sd_corectl",
		"sd_intstatus", "sd_intmask", "sd_tosbdata", "sd_tohostdata",
		"cpu_ioctl", "cpu_reset", "d11_ioctl", "d11_reset", "sd_ioctl",
		"sd_reset", "cc_clkst", "pmu_status", "res_state",
		"res_pending", "fc_mask", "tx_seq", "tx_window", "fw_halted",
	};
	char buf[CYWFM_STATE_LEN];
	size_t i, n;

	/* The list below is the one of cywfmChipStateRead(). */
	n = sizeof(names) / sizeof(names[0]);
	CHECK(n == CYWFM_STATE_FIELDS);
	buf[0] = '\0';
	for (i = 0; i < n; i++)
		cywfmStateAdd(buf, sizeof(buf), names[i], 0,
		    i < CYWFM_STATE_F1_FIELDS ? 0xff : 0xffffffff);
	/* 457: 4 function 1 fields of 8 bit, 19 of 32 bit. */
	CHECK(strlen(buf) == 457);
	CHECK(strlen(buf) < sizeof(buf) - 1);
	CHECK(strstr(buf, " fw_halted=0xffffffff") != NULL);
}

/* The size probe reserves the whole buffer. */
static void
testProbe(void)
{
	char buf[CYWFM_STATE_LEN];
	size_t i;

	memset(buf, 'z', sizeof(buf));
	cywfmStateProbe(buf, sizeof(buf));
	CHECK(strlen(buf) == sizeof(buf) - 1);
	for (i = 0; i < sizeof(buf) - 1; i++)
		if (buf[i] != ' ')
			break;
	CHECK(i == sizeof(buf) - 1);
	memset(buf, 'z', sizeof(buf));
	cywfmStateProbe(buf, 1);
	CHECK(buf[0] == '\0');
	buf[0] = 'z';
	cywfmStateProbe(buf, 0);
	CHECK(buf[0] == 'z');
}

int
main(void)
{

	testAdd();
	testAddFull();
	testWorstCase();
	testProbe();
	if (failures != 0) {
		printf("%d failure(s)\n", failures);
		return (1);
	}
	printf("test_state: ok\n");
	return (0);
}
