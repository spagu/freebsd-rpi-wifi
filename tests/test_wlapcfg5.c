/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for cywfmWlApGateRetry() (driver/cywfm_wlapgate.c):
 * the start again of a hostap vap whose interface-up net80211 dropped
 * (docs/hostap-net80211.md, section 1.6).  A small model of the 15.1
 * rules involved drives the gate of test_wlapcfg4.c and the retry:
 *
 * - SIOCSIFFLAGS with IFF_UP starts the vap only from INIT
 *   (ieee80211_ioctl.c 3624-3635); otherwise the up is dropped;
 * - a down clears IFF_DRV_RUNNING and asks for INIT (ieee80211_proto.c
 *   2098-2119); the INIT is discarded while a start's SCAN is queued and
 *   iv_nstate still says INIT (2727-2745);
 * - the queue of net80211's task (ic_tq) runs in order; the driver puts
 *   its first retry check behind each move into INIT (only with
 *   hw.cywfm.ap_up_retry 1: retryOn); the give-up task and the second
 *   check run on taskqueue_thread, when the test says;
 * - SIOCSIFFLAGS sets IFF_UP (net/if.c 2614) and then calls the vap's
 *   ioctl (2617) with no lock between: simUpFlag() and simUpIoctl() are
 *   separate steps, simUp() is both at once;
 * - ieee80211_start_locked() of a running vap still kicks the state
 *   machine (ieee80211_proto.c 1987-2019): every start counts;
 * - a RUN asked for while the vap is in RUN (create_ibss() of a second
 *   SCAN, ieee80211_node.c 933) sends nothing (cywfmApNewState());
 * - the give-up task leaves a vap with a transition queued alone and,
 *   with retryOn, queues the retry check instead (cywfm_aptry.c).
 * Called from test_wlapcfg.c.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlapcfg.h"

int	wlapcfg5Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

enum simState { S_INIT, S_SCAN, S_RUN };
enum simTask { T_SCAN, T_RUN, T_INIT, T_REINIT, T_RETRY };

#define	SIM_QLEN	32

struct sim {
	enum simState	state;
	enum simTask	q[SIM_QLEN];	/* ic_tq, in order */
	int		qn;
	bool		up;		/* IFF_UP */
	bool		running;	/* IFF_DRV_RUNNING */
	bool		resume;		/* IEEE80211_FEXT_RESUME */
	bool		vap;		/* the slot still holds the vap */
	bool		ready;		/* SSID and element in: a plan */
	bool		privacy, wpa2;
	bool		held;		/* cywfmApHeld */
	bool		bss;		/* the firmware's BSS runs */
	bool		bssSec;		/* ... with security */
	bool		openSeen;	/* a BSS ever started open */
	bool		giveUp;		/* the give-up task is queued */
	bool		late;		/* the second retry check is armed */
	bool		retryOn;	/* hw.cywfm.ap_up_retry */
	int		retries;	/* hw.cywfm.ap_up_retries */
	int		starts;		/* ieee80211_start_locked() calls */
	int		inits;		/* INIT asked for by the second check */
	int		bssStarts;	/* BSS starts sent to the firmware */
};

static void
simInit(struct sim *s, bool retryOn)
{

	memset(s, 0, sizeof(*s));
	s->vap = true;
	s->retryOn = retryOn;
}

static void
simPush(struct sim *s, enum simTask t)
{

	if (s->qn < SIM_QLEN)
		s->q[s->qn++] = t;
}

static bool
simQueued(const struct sim *s, enum simTask t)
{
	int i;

	for (i = 0; i < s->qn; i++)
		if (s->q[i] == t)
			return (true);
	return (false);
}

/* A transition is queued (iv_nstate_n != 0). */
static bool
simPending(const struct sim *s)
{

	return (simQueued(s, T_SCAN) || simQueued(s, T_RUN) ||
	    simQueued(s, T_INIT) || simQueued(s, T_REINIT));
}

/* ieee80211_start_locked() with the parent's start_all folded in. */
static void
simStart(struct sim *s)
{

	s->running = true;
	s->starts++;
	simPush(s, T_REINIT);
}

/* SIOCSIFFLAGS, first half: IFF_UP set, the ioctl not called yet. */
static void
simUpFlag(struct sim *s)
{

	s->up = true;
}

/* Second half: the vap's ioctl under the com lock (3624-3635). */
static void
simUpIoctl(struct sim *s)
{

	if (s->up && s->state == S_INIT)
		simStart(s);
}

/* ifconfig up, or hostapd's bsd_ctrl_iface(1). */
static void
simUp(struct sim *s)
{

	simUpFlag(s);
	simUpIoctl(s);
}

/* ifconfig down, or hostapd's bsd_ctrl_iface(0). */
static void
simDown(struct sim *s)
{

	s->up = false;
	if (!s->running)
		return;
	s->running = false;
	if (!simQueued(s, T_SCAN))	/* else discarded: STATEWAIT */
		simPush(s, T_INIT);
}

/* An ENETRESET while up and running (SSID, APPIE, authmode). */
static void
simReset(struct sim *s)
{

	if (s->up && s->running)
		simStart(s);
}

/* The driver's part of a move out of RUN, then the retry check. */
static void
simEnterInit(struct sim *s)
{
	struct cywfmWlApGate g;

	g.ifUp = s->up && s->running;
	g.sec = CYWFM_WL_SEC_OPEN;
	g.held = s->held;
	s->held = cywfmWlApGateHeld(&g, false);
	s->bss = false;
	s->state = S_INIT;
	if (s->retryOn)
		simPush(s, T_RETRY);
}

static void
simEnterRun(struct sim *s)
{
	struct cywfmWlApGate g;

	s->state = S_RUN;
	g.ifUp = s->up && s->running;
	g.sec = cywfmWlSecOf(s->privacy, false, s->wpa2);
	g.held = s->held;
	if (cywfmWlApGateRun(&g) != CYWFM_WL_APGO_START || !s->ready) {
		s->giveUp = true;
		return;
	}
	s->bss = true;
	s->bssStarts++;
	s->bssSec = g.sec != CYWFM_WL_SEC_OPEN;
	if (!s->bssSec)
		s->openSeen = true;
	s->held = cywfmWlApGateHeld(&g, true);
}

/* A retry check: the first from ic_tq, the second from simLate(). */
static void
simRetry(struct sim *s, bool second)
{
	struct cywfmWlApRetry r;

	r.vap = s->vap;
	r.init = s->state == S_INIT && !simPending(s);
	r.run = s->state == S_RUN && !simPending(s);
	r.bssUp = s->bss;
	r.adminUp = s->up;
	r.running = s->running;
	r.resume = s->resume;
	r.second = second;
	switch (cywfmWlApGateRetry(&r)) {
	case CYWFM_WL_APRETRY_AGAIN:
		s->late = true;
		break;
	case CYWFM_WL_APRETRY_START:
		s->retries++;
		simStart(s);
		break;
	case CYWFM_WL_APRETRY_INIT:
		s->inits++;
		simPush(s, T_INIT);
		break;
	case CYWFM_WL_APRETRY_NONE:
		break;
	}
}

/* The second check fires (taskqueue_thread, CYWFM_WL_AP_RETRY_MS on). */
static void
simLate(struct sim *s)
{

	if (!s->late)
		return;
	s->late = false;
	simRetry(s, true);
}

/* Vap destroy: slot cleared, then the second check cancelled. */
static void
simDestroy(struct sim *s)
{

	s->vap = false;
	s->late = false;
}

/* One task of ic_tq. */
static bool
simStep(struct sim *s)
{
	enum simTask t;

	if (s->qn == 0)
		return (false);
	t = s->q[0];
	memmove(&s->q[0], &s->q[1], (size_t)(s->qn - 1) * sizeof(s->q[0]));
	s->qn--;
	if (!s->vap && t != T_RETRY)
		return (true);		/* vap_detach drained them */
	switch (t) {
	case T_REINIT:			/* newstate_cb: INIT, then SCAN */
		simEnterInit(s);
		simPush(s, T_SCAN);
		break;
	case T_SCAN:			/* create_ibss: RUN */
		s->state = S_SCAN;
		simPush(s, T_RUN);
		break;
	case T_RUN:			/* RUN to RUN sends nothing */
		if (s->state != S_RUN)
			simEnterRun(s);
		break;
	case T_INIT:
		simEnterInit(s);
		break;
	case T_RETRY:
		simRetry(s, false);
		break;
	}
	return (true);
}

static void
simDrain(struct sim *s)
{

	while (simStep(s))
		;
}

/* Both queues until nothing is left, the second check included. */
static void
simSettle(struct sim *s)
{

	for (;;) {
		simDrain(s);
		if (!s->late)
			return;
		simLate(s);
	}
}

/*
 * The give-up task (taskqueue_thread): INIT from RUN, nothing queued;
 * else the retry check, which looks once the queue has run.
 */
static void
simGiveUp(struct sim *s)
{

	if (!s->giveUp)
		return;
	s->giveUp = false;
	if (!s->vap)
		return;
	if (s->state == S_RUN && !simPending(s))
		simPush(s, T_INIT);
	else if (s->retryOn)
		simPush(s, T_RETRY);
}

/* hostapd from bsd_init() to its element (hostapd.c 1568-1650). */
static void
simHostapdSetup(struct sim *s, bool secured)
{

	s->privacy = secured;
	s->wpa2 = secured;
	s->ready = true;
}

/* Every input on its own, in the first check and in the second. */
static void
testRetryTable(void)
{
	struct cywfmWlApRetry r = { .vap = true, .init = true,
	    .adminUp = true, .running = false, .resume = false,
	    .second = false };
	struct cywfmWlApRetry x;
	int i;

	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_AGAIN);
	r.second = true;
	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_START);
	for (i = 0; i < 2; i++) {
		r.second = i != 0;
		x = r;
		x.vap = false;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.init = false;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.adminUp = false;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.running = true;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.resume = true;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.bssUp = true;		/* INIT with a BSS: not ours to judge */
		CHECK(cywfmWlApGateRetry(&x) == (i == 0 ?
		    CYWFM_WL_APRETRY_AGAIN : CYWFM_WL_APRETRY_START));
	}
}

/* RUN with no BSS, idle, not running: up or not, two looks. */
static void
testRetryTableRun(void)
{
	struct cywfmWlApRetry r = { .vap = true, .run = true,
	    .adminUp = true };
	struct cywfmWlApRetry x;
	int i;

	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_AGAIN);
	r.second = true;
	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_START);
	r.adminUp = false;
	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_INIT);
	r.second = false;
	CHECK(cywfmWlApGateRetry(&r) == CYWFM_WL_APRETRY_AGAIN);
	for (i = 0; i < 4; i++) {
		r.second = (i & 1) != 0;
		r.adminUp = (i & 2) != 0;
		x = r;
		x.bssUp = true;		/* a BSS runs: no second start */
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.running = true;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.resume = true;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.vap = false;
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
		x = r;
		x.run = false;		/* SCAN, or a transition queued */
		CHECK(cywfmWlApGateRetry(&x) == CYWFM_WL_APRETRY_NONE);
	}
}

/*
 * The usual first start (zero-ap6-runs.txt, start 2): the kit's up,
 * a RUN without an SSID, INIT; hostapd's down and up after that INIT.
 */
static void
testDownThenUpAfterInit(void)
{
	struct sim s;

	simInit(&s, true);
	simUp(&s);
	simDrain(&s);
	CHECK(s.state == S_RUN && s.giveUp);
	simGiveUp(&s);
	simSettle(&s);
	CHECK(s.state == S_INIT && s.running);
	simDown(&s);
	simSettle(&s);
	simHostapdSetup(&s, true);
	simUp(&s);
	simSettle(&s);
	CHECK(s.bss && s.bssSec && !s.openSeen && s.retries == 0);
}

/*
 * Run a1, start 1: hostapd's down comes while the start's SCAN is still
 * queued (INIT discarded), its up while the vap is in RUN (dropped).
 * Ends with the first check done: the second one armed or not.
 */
static void
lostUp(struct sim *s, bool retryOn, bool secured)
{

	simInit(s, retryOn);
	simUp(s);
	simStep(s);			/* REINIT: SCAN queued */
	simDown(s);			/* discarded, running cleared */
	CHECK(!s->running && simQueued(s, T_SCAN));
	simDrain(s);
	CHECK(s->state == S_RUN && s->giveUp && !s->bss);
	simHostapdSetup(s, secured);
	simUp(s);			/* vap in RUN: dropped */
	CHECK(s->up && !s->running);
	simGiveUp(s);
	simDrain(s);
}

static void
testLostUp(void)
{
	struct sim s;

	/* hw.cywfm.ap_up_retry 0: no check queued, no BSS (0.22.2). */
	lostUp(&s, false, true);
	CHECK(!s.late);
	simSettle(&s);
	CHECK(!s.bss && s.state == S_INIT && s.up && !s.running);
	CHECK(s.retries == 0 && s.starts == 1);
	/* With the retry: the first check only arms the second. */
	lostUp(&s, true, true);
	CHECK(s.late && !s.running && s.retries == 0 && s.starts == 1);
	simLate(&s);
	CHECK(s.running && s.retries == 1 && s.starts == 2);
	simSettle(&s);
	CHECK(s.bss && s.bssSec && s.retries == 1 && s.running);
	/* Open configured: started open, as asked. */
	lostUp(&s, true, false);
	simSettle(&s);
	CHECK(s.bss && !s.bssSec && s.retries == 1);
}

/*
 * The race of the review: the first check runs between the up's IFF_UP
 * and its ioctl.  It sees INIT, IFF_UP set, IFF_DRV_RUNNING clear, as
 * for a lost up; the ioctl then starts the vap itself.  One start, no
 * retry counted.
 */
static void
testUpInWindow(void)
{
	struct sim s;

	simInit(&s, true);
	simHostapdSetup(&s, true);
	simUp(&s);
	simSettle(&s);
	CHECK(s.bss && s.starts == 1);
	simDown(&s);			/* INIT queued */
	simStep(&s);			/* INIT: first check queued */
	CHECK(s.state == S_INIT && simQueued(&s, T_RETRY));
	simUpFlag(&s);			/* net/if.c 2614 */
	simStep(&s);			/* the first check, in the window */
	CHECK(s.late && s.starts == 1);
	simUpIoctl(&s);			/* 2617: still INIT, starts */
	CHECK(s.starts == 2 && s.running);
	simSettle(&s);
	CHECK(s.bss && s.bssSec && s.starts == 2 && s.retries == 0);
}

/* A down between the two checks: nothing starts. */
static void
testDownBetweenChecks(void)
{
	struct sim s;

	lostUp(&s, true, true);
	CHECK(s.late);
	simDown(&s);			/* IFF_UP cleared, nothing running */
	simSettle(&s);
	CHECK(!s.bss && !s.running && s.retries == 0 && s.starts == 1);
	/* Down and up again between them: the up starts, the check not. */
	lostUp(&s, true, true);
	simDown(&s);
	simUp(&s);
	CHECK(s.running && s.starts == 2);
	simSettle(&s);
	CHECK(s.bss && s.retries == 0 && s.starts == 2);
}

/* Destroy, or unload, between the two checks: nothing starts. */
static void
testGoneBetweenChecks(void)
{
	struct sim s;

	/* Destroy: the vap delete cancels the second check. */
	lostUp(&s, true, true);
	CHECK(s.late);
	simDestroy(&s);
	CHECK(!s.late);
	simSettle(&s);
	CHECK(!s.bss && s.retries == 0 && s.starts == 1);
	/* Unload: the slot is empty when the drained check runs. */
	lostUp(&s, true, true);
	s.vap = false;
	simLate(&s);
	CHECK(!s.bss && !s.late && s.retries == 0 && s.starts == 1);
}

/* The up lands after the give-up asked for INIT, before that INIT ran. */
static void
testUpBeforeGiveUpInit(void)
{
	struct sim s;

	simInit(&s, true);
	simUp(&s);
	simStep(&s);
	simDown(&s);
	simDrain(&s);
	simGiveUp(&s);			/* INIT queued, vap still in RUN */
	simHostapdSetup(&s, true);
	simUp(&s);
	CHECK(!s.running);
	simSettle(&s);
	CHECK(s.bss && s.bssSec && s.retries == 1);
	/* No second retry: nothing left to do. */
	simSettle(&s);
	CHECK(s.retries == 1);
}

/* The down's INIT queued behind RUN, the up before it ran. */
static void
testUpBeforeQueuedInit(void)
{
	struct sim s;

	simInit(&s, true);
	simHostapdSetup(&s, true);
	simUp(&s);
	simDrain(&s);
	CHECK(s.bss && s.state == S_RUN);
	simDown(&s);			/* INIT queued */
	simUp(&s);			/* dropped: RUN */
	simSettle(&s);
	CHECK(s.bss && s.running && s.retries == 1);
}

/* Bursts: the BSS ends up running exactly when the interface is up. */
static void
testBursts(void)
{
	struct sim s;
	int i;

	for (i = 0; i < 4; i++) {
		simInit(&s, true);
		simHostapdSetup(&s, true);
		simUp(&s);
		if (i & 1)
			simStep(&s);
		simDown(&s);
		simUp(&s);
		if (i & 2)
			simSettle(&s);
		simDown(&s);
		simUp(&s);
		simSettle(&s);
		simGiveUp(&s);
		simSettle(&s);
		CHECK(s.bss && s.running && s.retries <= 2);
	}
	/* Ending down: no BSS, no retry left behind. */
	simInit(&s, true);
	simHostapdSetup(&s, true);
	simUp(&s);
	simStep(&s);
	simDown(&s);
	simUp(&s);
	simDown(&s);
	simSettle(&s);
	simGiveUp(&s);
	simSettle(&s);
	CHECK(!s.bss && !s.running && s.retries == 0);
}

/*
 * hostapd stops (section 1.5): privacy off, element removed (restart),
 * the down lost in the restart.  No BSS, none open, no retry: the
 * interface is down.
 */
static void
testHostapdStop(void)
{
	struct sim s;

	simInit(&s, true);
	simHostapdSetup(&s, true);
	simUp(&s);
	simDrain(&s);
	CHECK(s.bss && s.bssSec && s.held);
	s.privacy = false;
	s.wpa2 = false;
	simReset(&s);
	simStep(&s);			/* REINIT: the BSS stops */
	simDown(&s);			/* discarded */
	simSettle(&s);
	simGiveUp(&s);
	simSettle(&s);
	CHECK(!s.bss && !s.openSeen && s.retries == 0 && !s.held);
	/* The down after the restart instead: HOLD, then INIT. */
	simInit(&s, true);
	simHostapdSetup(&s, true);
	simUp(&s);
	simDrain(&s);
	s.privacy = false;
	s.wpa2 = false;
	simReset(&s);
	simSettle(&s);
	CHECK(!s.bss && s.giveUp && s.held);
	simGiveUp(&s);
	simSettle(&s);			/* up and running: no retry */
	CHECK(!s.bss && s.retries == 0 && s.held);
	simDown(&s);
	simSettle(&s);
	CHECK(!s.bss && !s.openSeen && s.retries == 0 && !s.held);
}

/* Destroy or unload while the first check is queued: nothing starts. */
static void
testGoneDuringRetry(void)
{
	struct sim s;

	simInit(&s, true);
	simUp(&s);
	simStep(&s);
	simDown(&s);
	simDrain(&s);
	simHostapdSetup(&s, true);
	simUp(&s);
	simGiveUp(&s);
	simStep(&s);			/* INIT: retry check queued */
	CHECK(simQueued(&s, T_RETRY));
	s.vap = false;			/* slot cleared by the delete */
	simSettle(&s);
	CHECK(!s.bss && !s.late && s.retries == 0);
	/* net80211's suspend: it resumes the vap itself. */
	simInit(&s, true);
	simUp(&s);
	simStep(&s);
	simDown(&s);
	simDrain(&s);
	simUp(&s);
	s.resume = true;
	simGiveUp(&s);
	simSettle(&s);
	CHECK(s.retries == 0 && !s.running);
}

/*
 * The lost starts of the Zero 2 W (0.22.3-t79, 4 of 20): hostapd's
 * element restarts the vap (a second REINIT), its down lands after the
 * first REINIT pass (INIT discarded, running cleared), two SCANs each
 * ask for RUN.  The first RUN meets the gate (not up and running), the
 * give-up task runs while the second RUN is queued and does nothing, the
 * second RUN is RUN to RUN.  Ends with the give-up done: the vap in RUN,
 * no BSS, nothing queued but the retry check (retryOn).
 */
static void
runWedge(struct sim *s, bool retryOn)
{

	simInit(s, retryOn);
	simHostapdSetup(s, true);
	simUp(s);
	simReset(s);			/* the element: REINIT twice */
	simStep(s);			/* first REINIT pass: INIT, SCAN */
	simDown(s);			/* discarded, running cleared */
	CHECK(!s->running && simQueued(s, T_SCAN));
	while (!s->giveUp && simStep(s))
		;
	CHECK(s->state == S_RUN && !s->bss && simQueued(s, T_RUN));
	simGiveUp(s);			/* a RUN queued: no INIT */
	CHECK(!simQueued(s, T_INIT));
}

static void
testRunWedge(void)
{
	struct sim s;

	/* 0.22.3: the vap stays in RUN, up and not running, for good. */
	runWedge(&s, false);
	simUp(&s);			/* hostapd's up: RUN, dropped */
	simSettle(&s);
	CHECK(s.state == S_RUN && s.up && !s.running && !s.bss);
	CHECK(s.retries == 0 && s.bssStarts == 0 && !simPending(&s));
	simDown(&s);			/* hostapd's stop: not running, dropped */
	simUp(&s);
	simSettle(&s);
	CHECK(s.state == S_RUN && !s.bss && s.retries == 0);
	/* With the retry: started once, from RUN. */
	runWedge(&s, true);
	simUp(&s);
	simDrain(&s);			/* RUN to RUN, then the first check */
	CHECK(s.late && !s.running && s.retries == 0);
	simLate(&s);
	CHECK(s.running && s.retries == 1);
	simSettle(&s);
	CHECK(s.bss && s.bssSec && s.bssStarts == 1 && s.retries == 1);
	CHECK(s.running && s.inits == 0 && !s.openSeen);
	/* Nothing left to do: no second start. */
	simGiveUp(&s);
	simSettle(&s);
	CHECK(s.bssStarts == 1 && s.retries == 1);
}

/* hostapd's up comes after both checks, or between them. */
static void
testRunWedgeUpLate(void)
{
	struct sim s;

	/* After: the second check puts the vap in INIT, the up starts it. */
	runWedge(&s, true);
	simSettle(&s);
	CHECK(s.inits == 1 && s.state == S_INIT && !s.bss && !s.running);
	CHECK(s.retries == 0 && !s.late);
	simUp(&s);
	simSettle(&s);
	CHECK(s.bss && s.bssStarts == 1 && s.retries == 0 && s.inits == 1);
	/* Between: the first sees it down, the second up. */
	runWedge(&s, true);
	simDrain(&s);
	CHECK(s.late && !s.up);
	simUp(&s);			/* dropped: RUN */
	CHECK(!s.running);
	simSettle(&s);
	CHECK(s.bss && s.bssStarts == 1 && s.retries == 1 && s.inits == 0);
}

/* hostapd stops, or the vap goes, while the wedge is being checked. */
static void
testRunWedgeStopOrGone(void)
{
	struct sim s;

	/* Stop between the checks: INIT, no BSS, none open. */
	runWedge(&s, true);
	simUp(&s);
	simDrain(&s);
	CHECK(s.late);
	simDown(&s);			/* IFF_UP cleared; nothing running */
	simSettle(&s);
	CHECK(s.state == S_INIT && !s.bss && !s.openSeen && s.retries == 0);
	CHECK(s.inits == 1 && s.bssStarts == 0);
	/* Destroy between the checks: the second is cancelled. */
	runWedge(&s, true);
	simUp(&s);
	simDrain(&s);
	simDestroy(&s);
	simSettle(&s);
	CHECK(!s.bss && s.retries == 0 && s.inits == 0);
	/* Unload: the drained second check finds no vap. */
	runWedge(&s, true);
	simUp(&s);
	simDrain(&s);
	s.vap = false;
	simLate(&s);
	CHECK(!s.bss && !s.late && s.retries == 0 && s.inits == 0);
	/* Destroy before the give-up task: it finds no vap, queues nothing. */
	runWedge(&s, true);
	s.giveUp = true;
	s.vap = false;
	while (simStep(&s))
		;
	simGiveUp(&s);
	CHECK(!simQueued(&s, T_RETRY) && !s.late);
}

int
wlapcfg5Run(void)
{

	testRetryTable();
	testRetryTableRun();
	testRunWedge();
	testRunWedgeUpLate();
	testRunWedgeStopOrGone();
	testDownThenUpAfterInit();
	testLostUp();
	testUpInWindow();
	testDownBetweenChecks();
	testGoneBetweenChecks();
	testUpBeforeGiveUpInit();
	testUpBeforeQueuedInit();
	testBursts();
	testHostapdStop();
	testGoneDuringRetry();
	return (failures);
}
