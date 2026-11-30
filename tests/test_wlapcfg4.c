/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlapgate.c: whether a hostap vap's
 * move into RUN starts its BSS, and the hold a start with security
 * leaves behind (docs/hostap-net80211.md, section 1.5).  The sequences
 * are the ones hostapd and net80211 produce: hostapd's teardown clears
 * privacy and its element on a running BSS before it takes the
 * interface down, and net80211 may lose that down (the vap comes back
 * to RUN with its ifnet down).  Called from test_wlapcfg.c.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlapcfg.h"

int	wlapcfg4Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* hostapd's element for wpa=2, rsn_pairwise=CCMP, WPA-PSK. */
static const uint8_t rsnIe[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0
};

/* The vap as the kernel side sees it; held is the driver's state. */
struct vapSim {
	bool	ifUp;		/* IFF_UP and IFF_DRV_RUNNING */
	bool	privacy, wpa1, wpa2;
	bool	held;
};

/* The move into RUN: the gate's answer; a start that is let through
 * takes in the firmware here, so the hold follows it. */
static enum cywfmWlApGo
simRun(struct vapSim *v)
{
	struct cywfmWlApGate g;
	enum cywfmWlApGo go;

	g.ifUp = v->ifUp;
	g.sec = cywfmWlSecOf(v->privacy, v->wpa1, v->wpa2);
	g.held = v->held;
	go = cywfmWlApGateRun(&g);
	if (go == CYWFM_WL_APGO_START)
		v->held = cywfmWlApGateHeld(&g, true);
	return (go);
}

/* A move out of RUN (restart or stop) with the ifnet as it is. */
static void
simLeave(struct vapSim *v)
{
	struct cywfmWlApGate g;

	g.ifUp = v->ifUp;
	g.sec = CYWFM_WL_SEC_OPEN;	/* not read for a move out of RUN */
	g.held = v->held;
	v->held = cywfmWlApGateHeld(&g, false);
}

/* An access point brought up open keeps working as before. */
static void
testOpenFromStart(void)
{
	struct vapSim v = { true, false, false, false, false };

	CHECK(simRun(&v) == CYWFM_WL_APGO_START && !v.held);
	simLeave(&v);			/* ifconfig wlan0 ssid ...: restart */
	CHECK(!v.held);
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && !v.held);
	/* WEP switched on while up: a secured restart. */
	simLeave(&v);
	v.privacy = true;
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
}

/* hostapd hands over a new element: a secured restart, not held. */
static void
testSecuredToSecured(void)
{
	struct vapSim v = { true, true, false, true, false };

	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
	simLeave(&v);
	CHECK(v.held);
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
	/* WPA2 to WPA/WPA2 mixed (T62): still secured. */
	simLeave(&v);
	v.wpa1 = true;
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
}

/*
 * hostapd stops (zero-ap3-a2-syslog.txt): privacy 0, element removed
 * (restart), authmode AUTO (restart), then the interface down.  Neither
 * restart may bring the network back open.
 */
static void
testSecuredToOpen(void)
{
	struct vapSim v = { true, true, false, true, false };

	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
	/* IOC_PRIVACY 0 restarts nothing; IOC_APPIE "" does. */
	v.privacy = false;
	simLeave(&v);
	CHECK(v.held);
	CHECK(simRun(&v) == CYWFM_WL_APGO_HOLD && v.held);
	/* IOC_AUTHMODE AUTO clears F_WPA and restarts once more. */
	v.wpa2 = false;
	simLeave(&v);
	CHECK(simRun(&v) == CYWFM_WL_APGO_HOLD && v.held);
	/* The down reaches the vap: the hold ends with it. */
	v.ifUp = false;
	simLeave(&v);
	CHECK(!v.held);
	/* ifconfig wlan0 up with an open configuration: an open start. */
	v.ifUp = true;
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && !v.held);
}

/* Static WEP removed while up holds the same way. */
static void
testWepToOpen(void)
{
	struct vapSim v = { true, true, false, false, false };

	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
	simLeave(&v);
	v.privacy = false;
	CHECK(simRun(&v) == CYWFM_WL_APGO_HOLD);
}

/*
 * The down lost by net80211 (its STATEWAIT check while the driver's
 * stop runs with the com lock dropped): the vap comes back to RUN with
 * its ifnet down.  No start, open or not; the vap goes to INIT with the
 * ifnet down, which ends the hold; the next hostapd starts WPA2.
 */
static void
testRepeatAfterLostDown(void)
{
	struct vapSim v = { true, true, false, true, false };

	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
	v.privacy = false;
	simLeave(&v);			/* the restart of IOC_APPIE "" */
	v.wpa2 = false;
	v.ifUp = false;			/* the down, discarded by net80211 */
	CHECK(simRun(&v) == CYWFM_WL_APGO_DOWN && v.held);
	simLeave(&v);			/* the give-up task: vap to INIT */
	CHECK(!v.held);
	/* A down ifnet wins even with security set and no hold. */
	v.privacy = true;
	v.wpa2 = true;
	CHECK(simRun(&v) == CYWFM_WL_APGO_DOWN && !v.held);
	/* Second hostapd: up from INIT, the element follows. */
	v.ifUp = true;
	CHECK(simRun(&v) == CYWFM_WL_APGO_START && v.held);
}

/*
 * hostapd's start sets privacy and the WPA flags before the element:
 * the gate lets the start through (the plan waits, NO_IE), and the hold
 * stays as it was, because nothing started.
 */
static void
testHalfDeliveredElement(void)
{
	struct cywfmWlApGate g;
	struct cywfmWlApBss b;
	struct cywfmWlApPlan plan;

	memset(&b, 0, sizeof(b));
	b.ssidLen = 4;
	memcpy(b.ssid, "T47a", 4);
	b.ch.ctl = 6;
	b.ch.centre = 6;
	b.ch.width = 20;
	b.ch.band = CYWFM_WL_BAND_2G;
	b.privacy = true;
	b.wpa2 = true;
	b.regulatory = -1;
	g.ifUp = true;
	g.sec = cywfmWlSecOf(b.privacy, b.wpa1, b.wpa2);
	g.held = false;
	CHECK(cywfmWlApGateRun(&g) == CYWFM_WL_APGO_START);
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_NO_IE && plan.n == 0);
	/* Held from an earlier WPA2 start: the same answers. */
	g.held = true;
	CHECK(cywfmWlApGateRun(&g) == CYWFM_WL_APGO_START);
	/* The element arrives: the start takes and is secured. */
	b.rsnIe = rsnIe;
	b.rsnIeLen = sizeof(rsnIe);
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK && plan.n > 0);
	CHECK(cywfmWlApGateHeld(&g, true));
	/* hostapd's teardown half done: privacy off, F_WPA2 still set. */
	g.sec = cywfmWlSecOf(false, false, true);
	CHECK(g.sec == CYWFM_WL_SEC_OPEN);
	CHECK(cywfmWlApGateRun(&g) == CYWFM_WL_APGO_HOLD);
}

int
wlapcfg4Run(void)
{

	testOpenFromStart();
	testSecuredToSecured();
	testSecuredToOpen();
	testWepToOpen();
	testRepeatAfterLostDown();
	testHalfDeliveredElement();
	return (failures);
}
