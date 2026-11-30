/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_srcap.c and driver/cywfm_sleep.c. */

#include <stdio.h>

#include "cywfm_chip.h"
#include "cywfm_sleep.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static void
testConstants(void)
{

	/* Values of Linux brcmfmac sdio.h, chipcommon.h; bwfmreg.h. */
	CHECK(CYWFM_F1_WAKEUPCTRL == 0x1001e);
	CHECK(CYWFM_F1_SLEEPCSR == 0x1001f);
	CHECK(CYWFM_CCCR_BRCM_CARDCAP == 0xf0);
	CHECK(CYWFM_CC_CAPS == 0x04 && CYWFM_CC_CAPS_EXT == 0xac);
	CHECK(CYWFM_PMU_CAPS == 0x604 && CYWFM_CC_SR_CTL1 == 0x508);
	CHECK(CYWFM_PMU_CHIPCTL_ADDR == 0x650);
	CHECK(CYWFM_PMU_CHIPCTL_DATA == 0x654);
	CHECK(CYWFM_CHIP_43430 == 43430 && CYWFM_CHIP_4345 == 17221);
}

static void
testProbe(void)
{
	unsigned rev;

	CHECK(cywfmSrProbeFor(CYWFM_CHIP_4345, 17) == CYWFM_SR_PROBE_CHIPCTL3);
	CHECK(cywfmSrProbeFor(CYWFM_CHIP_43430, 24) == CYWFM_SR_PROBE_SRCTL1);
	CHECK(cywfmSrProbeFor(CYWFM_CHIP_4345, 16) == CYWFM_SR_PROBE_NONE);
	CHECK(cywfmSrProbeFor(0x4339, 20) == CYWFM_SR_PROBE_NONE);

	rev = 99;
	CHECK(!cywfmSrPmuRev(0, 0x1234, &rev) && rev == 99);
	CHECK(cywfmSrPmuRev(CYWFM_CC_CAPS_PMU, 0x0c561c18, &rev) && rev == 0x18);

	CHECK(cywfmSrPmuOwnCore(35, CYWFM_CC_CAPS_EXT_AOB));
	CHECK(!cywfmSrPmuOwnCore(34, CYWFM_CC_CAPS_EXT_AOB));
	CHECK(!cywfmSrPmuOwnCore(51, 0));

	CHECK(cywfmSrCapable(CYWFM_SR_PROBE_CHIPCTL3, 0x04));
	CHECK(!cywfmSrCapable(CYWFM_SR_PROBE_CHIPCTL3, 0xfb));
	CHECK(cywfmSrCapable(CYWFM_SR_PROBE_SRCTL1, 1));
	CHECK(!cywfmSrCapable(CYWFM_SR_PROBE_SRCTL1, 0));
	CHECK(!cywfmSrCapable(CYWFM_SR_PROBE_NONE, 0xffffffffu));
}

static void
testEncoders(void)
{

	CHECK(cywfmSrWakeCtl(0x00) == 0x02);
	CHECK(cywfmSrWakeCtl(0x01) == 0x03);
	CHECK(cywfmSrCardCap() == 0x06);
	CHECK(cywfmSrClkCsr() == 0x02);
	CHECK(cywfmKsoValue(true) == 0x01 && cywfmKsoValue(false) == 0x00);
	CHECK(cywfmKsoCleared(0x02));	/* device-on may stay a while */
	CHECK(!cywfmKsoCleared(0x03));
	CHECK(cywfmSleepNeedsAlp(0xc0));	/* only the status bits */
	CHECK(!cywfmSleepNeedsAlp(0x02));
}

/* Off (hw.cywfm.bus_sleep 0): always poll, never sleep, poll_ms. */
static void
testOff(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, false, 50, 100, 0);
	CHECK(cywfmSleepSmBefore(&sm, 1000, false) == CYWFM_SLEEP_GO);
	CHECK(cywfmSleepSmAfter(&sm, 1000, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmWaitMs(&sm, 1000, 10) == 10);
	CHECK(sm.sleeps == 0 && sm.wakes == 0);
}

static void
testClamp(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 0, 0, 5);
	CHECK(sm.idleMs == 0 && sm.checkMs == 1 && sm.lastActive == 5);
	cywfmSleepSmInit(&sm, true, 20000, 20000, 0);
	CHECK(sm.idleMs == CYWFM_SLEEP_MS_MAX);
	CHECK(sm.checkMs == CYWFM_SLEEP_MS_MAX);
}

/* Idle, sleep, a look that finds nothing, host work, traffic. */
static void
testCycle(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 50, 100, 1000);
	CHECK(cywfmSleepSmBefore(&sm, 1010, false) == CYWFM_SLEEP_GO);
	CHECK(cywfmSleepSmAfter(&sm, 1010, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 1040, true) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 1089, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 1090, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 1090, true));
	CHECK(sm.asleep && sm.sleeps == 1);
	/* Asleep: After() is a no-op, the wait is the rest of the check. */
	CHECK(cywfmSleepSmAfter(&sm, 1095, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmWaitMs(&sm, 1100, 10) == 90);
	CHECK(cywfmSleepSmBefore(&sm, 1100, false) == CYWFM_SLEEP_SKIP);
	CHECK(cywfmSleepSmWaitMs(&sm, 1195, 10) == 0);

	/* The look: wake, nothing found, back to sleep at once. */
	CHECK(cywfmSleepSmBefore(&sm, 1190, false) == CYWFM_SLEEP_WAKE);
	CHECK(sm.checkWake);
	CHECK(!cywfmSleepSmWoke(&sm, 1193, true));
	CHECK(!sm.asleep && sm.wakes == 1 && sm.lastActive == 1040);
	CHECK(cywfmSleepSmAfter(&sm, 1194, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 1194, true));

	/* A look that finds frames stays awake for the idle time. */
	CHECK(cywfmSleepSmBefore(&sm, 1300, false) == CYWFM_SLEEP_WAKE);
	CHECK(!cywfmSleepSmWoke(&sm, 1302, true));
	CHECK(cywfmSleepSmAfter(&sm, 1303, true) == CYWFM_SLEEP_STAY);
	CHECK(!sm.checkWake && sm.lastActive == 1303);
	CHECK(cywfmSleepSmAfter(&sm, 1313, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 1353, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 1353, true));

	/* Host work wakes at once and restarts the idle time. */
	CHECK(cywfmSleepSmBefore(&sm, 1360, true) == CYWFM_SLEEP_WAKE);
	CHECK(!sm.checkWake);
	CHECK(!cywfmSleepSmWoke(&sm, 1362, true));
	CHECK(sm.lastActive == 1362);
	CHECK(cywfmSleepSmAfter(&sm, 1370, false) == CYWFM_SLEEP_STAY);
	CHECK(sm.sleeps == 3 && sm.wakes == 3);
}

/*
 * With the card interrupt (T58b): cywfmBusSleepBefore() passes "the chip
 * signalled" as work, so a long check interval does not delay what the
 * chip starts.  The interrupt wakes at once, not as a look, restarts the
 * idle time, and the chip sleeps again only after the idle time.
 */
static void
testCardIntr(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 50, CYWFM_SLEEP_MS_MAX, 0);
	CHECK(cywfmSleepSmAfter(&sm, 50, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 50, true));
	/* No interrupt: the thread waits the whole check interval. */
	CHECK(cywfmSleepSmWaitMs(&sm, 50, 10) == CYWFM_SLEEP_MS_MAX);
	CHECK(cywfmSleepSmBefore(&sm, 52, false) == CYWFM_SLEEP_SKIP);
	/* An interrupt 5 ms after the sleep: wake now, 9995 ms early. */
	CHECK(cywfmSleepSmBefore(&sm, 55, true) == CYWFM_SLEEP_WAKE);
	CHECK(!sm.checkWake);
	CHECK(!cywfmSleepSmWoke(&sm, 57, true));
	CHECK(!sm.asleep && sm.lastActive == 57 && sm.wakes == 1);
	/* The round read a frame; the chip stays up for the idle time. */
	CHECK(cywfmSleepSmAfter(&sm, 58, true) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmWaitMs(&sm, 58, 10) == 10);
	CHECK(cywfmSleepSmAfter(&sm, 107, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 108, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 108, true));
	/* An interrupt with nothing to read still waits out the idle time. */
	CHECK(cywfmSleepSmBefore(&sm, 200, true) == CYWFM_SLEEP_WAKE);
	CHECK(!cywfmSleepSmWoke(&sm, 202, true));
	CHECK(cywfmSleepSmAfter(&sm, 203, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 252, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 252, true));
	/* Interrupts while awake change nothing: poll as before. */
	cywfmSleepSmInit(&sm, true, 50, 100, 0);
	CHECK(cywfmSleepSmBefore(&sm, 10, true) == CYWFM_SLEEP_GO);
	CHECK(sm.sleeps == 0 && sm.wakes == 0);
}

/* Clock wrap: differences are modulo 2^32. */
static void
testWrap(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 50, 100, 0xffffffe0u);
	CHECK(cywfmSleepSmAfter(&sm, 0x0000000fu, false) == CYWFM_SLEEP_STAY);
	CHECK(cywfmSleepSmAfter(&sm, 0x00000012u, false) == CYWFM_SLEEP_SLEEP);
}

/* A wake that fails: logged once, sleeping off, wakes until one works. */
static void
testWakeFails(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 0, 100, 0);
	CHECK(cywfmSleepSmAfter(&sm, 0, false) == CYWFM_SLEEP_SLEEP);
	CHECK(!cywfmSleepSmSlept(&sm, 0, true));
	CHECK(cywfmSleepSmBefore(&sm, 5, true) == CYWFM_SLEEP_WAKE);
	CHECK(cywfmSleepSmWoke(&sm, 105, false));
	CHECK(!sm.on && sm.asleep && sm.wakeTimeouts == 1);
	CHECK(cywfmSleepSmWaitMs(&sm, 110, 10) == 10);
	CHECK(cywfmSleepSmBefore(&sm, 110, false) == CYWFM_SLEEP_WAKE);
	CHECK(!cywfmSleepSmWoke(&sm, 210, false));	/* not logged again */
	CHECK(sm.wakeTimeouts == 2);
	CHECK(cywfmSleepSmBefore(&sm, 220, false) == CYWFM_SLEEP_WAKE);
	CHECK(!cywfmSleepSmWoke(&sm, 222, true));
	CHECK(cywfmSleepSmBefore(&sm, 230, false) == CYWFM_SLEEP_GO);
	CHECK(cywfmSleepSmAfter(&sm, 5000, false) == CYWFM_SLEEP_STAY);
}

/* A sleep that fails: counted as asleep, sleeping off, the next wakes. */
static void
testSleepFails(void)
{
	struct cywfmSleepSm sm;

	cywfmSleepSmInit(&sm, true, 0, 100, 0);
	CHECK(cywfmSleepSmAfter(&sm, 1, false) == CYWFM_SLEEP_SLEEP);
	CHECK(cywfmSleepSmSlept(&sm, 1, false));
	CHECK(sm.asleep && !sm.on && sm.sleepFails == 1 && sm.sleeps == 0);
	CHECK(cywfmSleepSmBefore(&sm, 2, false) == CYWFM_SLEEP_WAKE);
	CHECK(!cywfmSleepSmWoke(&sm, 3, true));
	/* Off already: a second failure is not reported again. */
	sm.asleep = false;
	CHECK(!cywfmSleepSmSlept(&sm, 4, false));
}

int
main(void)
{

	testConstants();
	testProbe();
	testEncoders();
	testOff();
	testClamp();
	testCycle();
	testCardIntr();
	testWrap();
	testWakeFails();
	testSleepFails();
	if (failures != 0) {
		printf("test_sleep: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_sleep: all passed\n");
	return (0);
}
