/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlmvap.c (T54 steps 4-5): every
 * class of iv_newstate call for one vap, the station and the access
 * point of the second interface (direct calls of markwaiting and
 * wakeupwaiting, the normal path, an address change), the join rules
 * with and without an access point, and the follow decision.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlmvap.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	I	CYWFM_WL_S_INIT
#define	S	CYWFM_WL_S_SCAN
#define	A	CYWFM_WL_S_AUTH
#define	R	CYWFM_WL_S_RUN
#define	P	CYWFM_WL_MV_PARENT
#define	LOG	CYWFM_WL_MV_LOG

/* The bits for one call; absorb on, address kept, no start due. */
static unsigned
call(enum cywfmWlMvRole role, unsigned o, unsigned n, unsigned pending,
    bool absorb, bool due, bool addrOk)
{
	struct cywfmWlMvCall c;
	const char *why = NULL;
	unsigned act;

	memset(&c, 0, sizeof(c));
	c.role = role;
	c.ostate = o;
	c.nstate = n;
	c.pending = pending;
	c.absorb = absorb;
	c.startDue = due;
	c.addrOk = addrOk;
	act = cywfmWlMvNewState(&c, &why);
	CHECK(why != NULL && why[0] != '\0');
	return (act);
}

#define	ST(o, n, p)	call(CYWFM_WL_MV_STA, o, n, p, true, false, true)
#define	AP(o, n, p)	call(CYWFM_WL_MV_AP2, o, n, p, true, false, true)

static void
testAlone(void)
{

	CHECK(call(CYWFM_WL_MV_ALONE, R, I, R, true, false, true) == P);
	CHECK(call(CYWFM_WL_MV_ALONE, I, S, S, false, true, false) == P);
}

static void
testStation(void)
{

	/* markwaiting() from the AP's forced scan: absorbed. */
	CHECK(ST(R, I, R) == (CYWFM_WL_MV_ABSORB | LOG));
	CHECK(ST(S, I, S) == (CYWFM_WL_MV_ABSORB | LOG));
	CHECK(ST(A, I, R) == (CYWFM_WL_MV_ABSORB | LOG));
	CHECK(ST(CYWFM_WL_S_CAC, I, R) == (P | LOG));
	CHECK(ST(CYWFM_WL_S_SLEEP, I, R) == (P | LOG));
	CHECK(call(CYWFM_WL_MV_STA, R, I, R, false, false, true) == (P | LOG));
	/* wakeupwaiting(): stock. */
	CHECK(ST(I, S, I) == (P | LOG));
	/* Normal path. */
	CHECK(ST(R, S, S) == (P | CYWFM_WL_MV_UNPARK | CYWFM_WL_MV_LEFT));
	CHECK(ST(A, S, S) == (P | CYWFM_WL_MV_UNPARK | CYWFM_WL_MV_LEFT));
	CHECK(ST(A, R, R) == (P | CYWFM_WL_MV_FOLLOW));
	CHECK(ST(R, R, R) == P);
	CHECK(ST(S, A, A) == P);
	/* REINIT and normal INIT: a join, if any, ended. */
	CHECK(ST(R, I, I) == (P | CYWFM_WL_MV_LEFT));
}

static void
testAccessPoint(void)
{

	/* markwaiting(). */
	CHECK(AP(R, I, R) == (CYWFM_WL_MV_ABSORB | LOG));
	CHECK(AP(S, I, S) == (P | CYWFM_WL_MV_STOP | LOG));
	CHECK(call(CYWFM_WL_MV_AP2, R, I, R, false, false, true) ==
	    (P | CYWFM_WL_MV_STOP | LOG));
	/* wakeupwaiting(). */
	CHECK(AP(I, R, I) == (P | CYWFM_WL_MV_DUE | LOG));
	CHECK(AP(R, R, S) == (P | LOG));
	CHECK(AP(S, R, I) == (P | CYWFM_WL_MV_START | LOG));
	CHECK(AP(R, S, R) == (P | CYWFM_WL_MV_STOP | LOG));
	/* Normal path. */
	CHECK(AP(I, R, R) == (P | CYWFM_WL_MV_DUE | LOG));
	CHECK(AP(R, R, R) == P);
	CHECK(call(CYWFM_WL_MV_AP2, R, R, R, true, true, true) ==
	    (P | CYWFM_WL_MV_START));
	CHECK(AP(S, R, R) == (P | CYWFM_WL_MV_START));
	CHECK(AP(R, S, S) == (P | CYWFM_WL_MV_STOP | CYWFM_WL_MV_UNPARK));
	CHECK(AP(I, S, S) == (P | CYWFM_WL_MV_STOP | CYWFM_WL_MV_UNPARK));
	CHECK(AP(R, I, I) == (P | CYWFM_WL_MV_STOP));
	/* A changed address: only INIT passes. */
	CHECK(call(CYWFM_WL_MV_AP2, I, S, S, true, false, false) ==
	    (CYWFM_WL_MV_REFUSE | LOG));
	CHECK(call(CYWFM_WL_MV_AP2, R, I, I, true, false, false) ==
	    (P | CYWFM_WL_MV_STOP));
}

static void
joinIn(struct cywfmWlMvJoinIn *in, bool ap)
{

	memset(in, 0, sizeof(*in));
	in->ap = ap;
	in->apUp = true;
	in->apCtl = in->joinCtl = 6;
	in->pm = 2;
	in->roamOff = 0;
	in->joinDown = true;
	in->infraSet = true;
	in->override = true;
	in->stopOnMove = true;
	in->follow = true;
}

static void
testJoin(void)
{
	struct cywfmWlMvJoinOut out;
	struct cywfmWlMvJoinIn in;
	const char *why;

	/* No access point: the join of before T54. */
	joinIn(&in, false);
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.full && out.pm == 2 && out.roamOff == 0 && !out.stopAp);
	in.joinDown = false;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(!out.full);
	in.infraSet = false;
	in.roamOff = 5;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.full && out.roamOff == 1);
	/* Beside an access point on the same channel. */
	joinIn(&in, true);
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(!out.full && out.pm == 0 && out.roamOff == 1 && !out.stopAp);
	CHECK(strstr(why, "access point's channel") != NULL);
	in.override = false;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.pm == 2 && out.roamOff == 0);
	in.joinCtl = 11;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.stopAp && strstr(why, "another channel") != NULL);
	in.joinCtl = 6;
	in.joinBand = CYWFM_WL_BAND_5G;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.stopAp);
	in.joinCtl = 0;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(out.stopAp && strstr(why, "unknown") != NULL);
	in.stopOnMove = false;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(!out.stopAp && strstr(why, "left running") != NULL);
	/* Without following nothing would start it again: not stopped. */
	in.stopOnMove = true;
	in.follow = false;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(!out.stopAp && strstr(why, "ap2_follow=0") != NULL);
	in.follow = true;
	in.apUp = false;
	cywfmWlMvJoin(&in, &out, &why);
	CHECK(!out.stopAp && strstr(why, "not running") != NULL);
}

#define	F(in)	cywfmWlMvFollow(in, &why)
#define	NONE	CYWFM_WL_MV_F_NONE
#define	MOVE	CYWFM_WL_MV_F_MOVE

static void
testFollow(void)
{
	struct cywfmWlMvFollowIn in;
	const char *why;

	memset(&in, 0, sizeof(in));
	CHECK(F(&in) == NONE && strstr(why, "not in RUN") != NULL);
	in.apRun = true;
	CHECK(F(&in) == NONE && strstr(why, "interface not") != NULL);
	in.apIfUp = true;
	in.pending = true;
	CHECK(F(&in) == NONE && strstr(why, "pending") != NULL);
	in.pending = false;
	CHECK(F(&in) == NONE && strstr(why, "off") != NULL);
	in.follow = true;
	/* The station not in RUN: only a BSS a join stopped comes back. */
	in.apUp = true;
	CHECK(F(&in) == NONE && strstr(why, "kept") != NULL);
	in.apUp = false;
	CHECK(F(&in) == NONE && strstr(why, "kept") != NULL);
	in.joinStop = true;
	in.staJoining = true;
	CHECK(F(&in) == NONE && strstr(why, "joining") != NULL);
	in.staJoining = false;
	CHECK(F(&in) == CYWFM_WL_MV_F_RESTORE &&
	    strstr(why, "without RUN") != NULL);
	/* The station in RUN: the access point moves to its channel. */
	in.staRun = true;
	CHECK(F(&in) == MOVE && strstr(why, "stopped") != NULL);
	in.apUp = true;
	in.apCtl = 6;
	CHECK(F(&in) == NONE && strstr(why, "not read") != NULL);
	in.staOk = true;
	in.staCtl = 11;
	CHECK(F(&in) == MOVE && strstr(why, "another") != NULL);
	in.staCtl = 6;
	in.staBand = CYWFM_WL_BAND_5G;
	CHECK(F(&in) == MOVE);
	in.staBand = CYWFM_WL_BAND_2G;
	CHECK(F(&in) == NONE && strstr(why, "nothing") != NULL);
}

int
main(void)
{

	testAlone();
	testStation();
	testAccessPoint();
	testJoin();
	testFollow();
	if (failures != 0) {
		printf("test_wlmvap: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlmvap: all tests passed\n");
	return (0);
}
