/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Flow control stall guard, the decision; rules in cywfm_fcstall.h. */

#include "cywfm_fcstall.h"

void
cywfmFcStallReset(struct cywfmFcStall *s)
{

	s->sinceMs = 0;
	s->rxMark = 0;
	s->armed = false;
	s->fired = false;
	s->rejoined = false;
	s->marked = false;
}

/* Milliseconds the guard has been armed at nowMs; 0 when it is not. */
uint64_t
cywfmFcStallHeldMs(const struct cywfmFcStall *s, uint64_t nowMs)
{

	if (!s->armed || nowMs < s->sinceMs)
		return (0);
	return (nowMs - s->sinceMs);
}

/*
 * Re-join memory: take the mark when the port opens, clear it on a frame
 * or when the firmware released the data (the mask lost the data bit).
 */
static void
cywfmFcStallRx(struct cywfmFcStall *s, const struct cywfmFcStallIn *in)
{

	if (!s->rejoined)
		return;
	if (!s->marked) {
		if (in->staRun && in->portOpen) {
			s->rxMark = in->rxPackets;
			s->marked = true;
		}
	} else if ((in->fcMask & in->dataBit) == 0 ||
	    in->rxPackets != s->rxMark) {
		s->rejoined = false;
		s->marked = false;
	}
}

/*
 * One round of the poll thread.  REJOIN exactly once per armed period,
 * when it has lasted in->boundMs; GIVE_UP instead when the guard
 * re-joined before and no frame came in since.
 */
enum cywfmFcStallAct
cywfmFcStallStep(struct cywfmFcStall *s, const struct cywfmFcStallIn *in)
{
	bool hold;

	cywfmFcStallRx(s, in);
	hold = in->boundMs != 0 && in->staRun && in->queued > 0 &&
	    (in->fcMask & in->dataBit) != 0;
	if (!hold) {
		s->sinceMs = 0;
		s->armed = false;
		s->fired = false;
		return (CYWFM_FC_STALL_NONE);
	}
	if (!s->armed) {
		s->armed = true;
		s->sinceMs = in->nowMs;
		return (CYWFM_FC_STALL_NONE);
	}
	if (s->fired || cywfmFcStallHeldMs(s, in->nowMs) < in->boundMs)
		return (CYWFM_FC_STALL_NONE);
	s->fired = true;
	if (s->rejoined)
		return (CYWFM_FC_STALL_GIVE_UP);
	s->rejoined = true;
	s->marked = false;
	return (CYWFM_FC_STALL_REJOIN);
}
