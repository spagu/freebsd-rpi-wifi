/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * A station and an access point on one chip: the driver's decisions
 * (multi-vap steps 4-5).  Contract and the net80211 facts they rest on in
 * cywfm_wlmvap.h.  No kernel dependencies: tested on the host.
 */

#include "cywfm_wlmvap.h"

/* A direct INIT from markwaiting(): absorbed, or the stock stop. */
static unsigned
cywfmWlMvPark(const struct cywfmWlMvCall *c, const char **why)
{
	bool parkable;

	parkable = c->role == CYWFM_WL_MV_AP2 ? c->ostate == CYWFM_WL_S_RUN :
	    c->ostate >= CYWFM_WL_S_SCAN && c->ostate <= CYWFM_WL_S_RUN &&
	    c->ostate != CYWFM_WL_S_CAC;
	if (parkable && c->absorb) {
		*why = "parked by the other interface's scan (markwaiting): "
		    "absorbed, nothing sent";
		return (CYWFM_WL_MV_ABSORB | CYWFM_WL_MV_LOG);
	}
	*why = !c->absorb ? "parked by the other interface's scan, not "
	    "absorbed (hw.cywfm.ap2_absorb=0): stock handling" :
	    "parked by the other interface's scan in a state that is not "
	    "absorbed: stock handling";
	return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_LOG |
	    (c->role == CYWFM_WL_MV_AP2 ? CYWFM_WL_MV_STOP : 0));
}

/* A direct call (state differs from iv_nstate) of the access point. */
static unsigned
cywfmWlMvApDirect(const struct cywfmWlMvCall *c, const char **why)
{

	if (c->nstate == CYWFM_WL_S_INIT)
		return (cywfmWlMvPark(c, why));
	if (c->nstate != CYWFM_WL_S_RUN) {
		*why = "direct call not classified: stock handling";
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_STOP | CYWFM_WL_MV_LOG);
	}
	*why = "woken by the station's RUN (wakeupwaiting)";
	if (c->ostate == CYWFM_WL_S_INIT)
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_DUE | CYWFM_WL_MV_LOG);
	if (c->ostate == CYWFM_WL_S_RUN)
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_LOG);
	return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_START | CYWFM_WL_MV_LOG);
}

/* A call of the access point of the second interface. */
static unsigned
cywfmWlMvAp(const struct cywfmWlMvCall *c, const char **why)
{
	unsigned unpark = 0;

	if (c->nstate != CYWFM_WL_S_INIT && !c->addrOk) {
		*why = "the interface's address was changed: refused";
		return (CYWFM_WL_MV_REFUSE | CYWFM_WL_MV_LOG);
	}
	if (c->nstate != c->pending)
		return (cywfmWlMvApDirect(c, why));
	*why = "normal path";
	if (c->nstate == CYWFM_WL_S_SCAN)
		unpark = CYWFM_WL_MV_UNPARK;
	if (c->nstate != CYWFM_WL_S_RUN)
		return (CYWFM_WL_MV_STOP | CYWFM_WL_MV_PARENT | unpark);
	if (c->ostate == CYWFM_WL_S_INIT) {
		*why = "INIT to RUN: the start waits for create_ibss's RUN to "
		    "RUN";
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_DUE | CYWFM_WL_MV_LOG);
	}
	if (c->ostate == CYWFM_WL_S_RUN && !c->startDue)
		return (CYWFM_WL_MV_PARENT);
	return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_START);
}

unsigned
cywfmWlMvNewState(const struct cywfmWlMvCall *c, const char **why)
{

	*why = "one interface";
	if (c->role == CYWFM_WL_MV_ALONE)
		return (CYWFM_WL_MV_PARENT);
	if (c->role == CYWFM_WL_MV_AP2)
		return (cywfmWlMvAp(c, why));
	if (c->nstate != c->pending) {
		if (c->nstate == CYWFM_WL_S_INIT)
			return (cywfmWlMvPark(c, why));
		*why = "direct call of the station (wakeupwaiting): stock "
		    "handling";
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_LOG);
	}
	*why = "normal path";
	if (c->nstate == CYWFM_WL_S_SCAN)
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_UNPARK |
		    CYWFM_WL_MV_LEFT);
	if (c->nstate == CYWFM_WL_S_INIT)
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_LEFT);
	if (c->nstate == CYWFM_WL_S_RUN && c->ostate != CYWFM_WL_S_RUN)
		return (CYWFM_WL_MV_PARENT | CYWFM_WL_MV_FOLLOW);
	return (CYWFM_WL_MV_PARENT);
}

void
cywfmWlMvJoin(const struct cywfmWlMvJoinIn *in, struct cywfmWlMvJoinOut *out,
    const char **why)
{

	out->full = in->joinDown || !in->infraSet;
	out->pm = (uint32_t)in->pm;
	out->roamOff = in->roamOff != 0;
	out->stopAp = false;
	*why = "no access point";
	if (!in->ap)
		return;
	out->full = false;
	if (in->override) {
		out->pm = 0;
		out->roamOff = 1;
	}
	*why = !in->apUp ? "access point BSS not running" :
	    !in->stopOnMove ? "access point left running "
	    "(hw.cywfm.ap2_stop_on_move=0)" :
	    !in->follow ? "access point left running (hw.cywfm.ap2_follow=0: "
	    "nothing would start it again)" :
	    in->joinCtl == 0 ? "join channel unknown: access point stopped" :
	    in->joinCtl != in->apCtl || in->joinBand != in->apBand ?
	    "join on another channel: access point stopped" :
	    "join on the access point's channel";
	out->stopAp = in->apUp && in->stopOnMove && in->follow &&
	    (in->joinCtl == 0 ||
	    in->joinCtl != in->apCtl || in->joinBand != in->apBand);
}

/* The station is not in RUN: restore the BSS a failed join stopped. */
static enum cywfmWlMvFollowAct
cywfmWlMvRestore(const struct cywfmWlMvFollowIn *in, const char **why)
{

	if (in->apUp || !in->joinStop) {
		*why = "station not in RUN: access point kept";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (in->staJoining) {
		*why = "station joining: the end of its join decides";
		return (CYWFM_WL_MV_F_NONE);
	}
	*why = "the station's join ended without RUN: restart on the access "
	    "point's channel";
	return (CYWFM_WL_MV_F_RESTORE);
}

enum cywfmWlMvFollowAct
cywfmWlMvFollow(const struct cywfmWlMvFollowIn *in, const char **why)
{

	if (!in->apRun) {
		*why = "access point not in RUN";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (!in->apIfUp) {
		*why = "access point interface not running";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (in->pending) {
		*why = "a state change is pending: the next one decides";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (!in->follow) {
		*why = "following off (hw.cywfm.ap2_follow=0)";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (!in->staRun)
		return (cywfmWlMvRestore(in, why));
	if (!in->apUp) {
		*why = "access point BSS stopped: restart on the station's "
		    "channel";
		return (CYWFM_WL_MV_F_MOVE);
	}
	if (!in->staOk) {
		*why = "station channel not read: access point kept";
		return (CYWFM_WL_MV_F_NONE);
	}
	if (in->staCtl != in->apCtl || in->staBand != in->apBand) {
		*why = "station on another channel: restart on its channel";
		return (CYWFM_WL_MV_F_MOVE);
	}
	*why = "station on the access point's channel: nothing to do";
	return (CYWFM_WL_MV_F_NONE);
}
