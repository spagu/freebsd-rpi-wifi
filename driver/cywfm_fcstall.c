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
	s->armed = false;
	s->fired = false;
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
 * One round of the poll thread.  True exactly once per armed period,
 * when it has lasted in->boundMs.
 */
bool
cywfmFcStallStep(struct cywfmFcStall *s, const struct cywfmFcStallIn *in)
{
	bool hold;

	hold = in->boundMs != 0 && in->staRun && in->queued > 0 &&
	    (in->fcMask & in->dataBit) != 0;
	if (!hold) {
		cywfmFcStallReset(s);
		return (false);
	}
	if (!s->armed) {
		s->armed = true;
		s->sinceMs = in->nowMs;
		return (false);
	}
	if (s->fired || cywfmFcStallHeldMs(s, in->nowMs) < in->boundMs)
		return (false);
	s->fired = true;
	return (true);
}
