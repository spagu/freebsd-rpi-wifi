/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The probe burst of hw.cywfm.join_seq_burst: when it runs, how many
 * probes, the wait for its end; see cywfm_wlburst.h.
 */

#ifndef _KERNEL
#include <string.h>
#else
#include <sys/param.h>
#include <sys/systm.h>
#endif

#include "cywfm_wlburst.h"

/*
 * Whether the join of in bursts first; with GO, plan holds the burst,
 * else it is zero.
 */
enum cywfmWlBurst
cywfmWlBurstWant(const struct cywfmWlBurstIn *in,
    struct cywfmWlBurstPlan *plan)
{

	memset(plan, 0, sizeof(*plan));
	if (!in->on)
		return (CYWFM_WL_BURST_OFF);
	if (!in->first)
		return (CYWFM_WL_BURST_NOT_FIRST);
	if (in->scanBusy)
		return (CYWFM_WL_BURST_SCAN_BUSY);
	if (in->chan == 0)
		return (CYWFM_WL_BURST_NO_CHAN);
	plan->probes = 1 + in->rnd % CYWFM_WL_BURST_PROBES_MAX;
	plan->activeMs = plan->probes * CYWFM_WL_BURST_PROBE_MS;
	plan->waitMs = plan->activeMs + CYWFM_WL_BURST_MARGIN_MS;
	return (CYWFM_WL_BURST_GO);
}

/*
 * One look at a burst elapsedMs after its request: ENDED, GONE, TIMEOUT
 * (at waitMs), or WAIT.
 */
enum cywfmWlBurst
cywfmWlBurstStep(bool ended, bool gone, uint32_t elapsedMs, uint32_t waitMs)
{

	if (ended)
		return (CYWFM_WL_BURST_ENDED);
	if (gone)
		return (CYWFM_WL_BURST_GONE);
	if (elapsedMs >= waitMs)
		return (CYWFM_WL_BURST_TIMEOUT);
	return (CYWFM_WL_BURST_WAIT);
}

/* After the wait ended with step: the firmware scan still runs. */
bool
cywfmWlBurstAbort(enum cywfmWlBurst step)
{

	return (step == CYWFM_WL_BURST_TIMEOUT ||
	    step == CYWFM_WL_BURST_GONE);
}

/* Whether a join with this outcome logs its line (hw.cywfm.debug). */
bool
cywfmWlBurstLogged(enum cywfmWlBurst outcome)
{

	return (outcome != CYWFM_WL_BURST_OFF &&
	    outcome != CYWFM_WL_BURST_NOT_FIRST);
}

/*
 * Whether an end event ends the scan owner holds the flag for: the flag
 * is taken, and the event's scan number (sync, low 16 bits; unknown for
 * an event that could not be read, which ends the scan that runs) is the
 * owner's.
 */
bool
cywfmWlScanOwns(uint32_t owner, bool syncKnown, uint16_t sync)
{

	if (owner == 0)
		return (false);
	return (!syncKnown || (uint16_t)owner == sync);
}

/* Whether the timeout armed for scan armed ends the scan owner holds. */
bool
cywfmWlScanTimeoutOwns(uint32_t owner, uint32_t armed)
{

	return (owner != 0 && owner == armed);
}

const char *
cywfmWlBurstName(enum cywfmWlBurst outcome)
{

	switch (outcome) {
	case CYWFM_WL_BURST_OFF:
		return ("off");
	case CYWFM_WL_BURST_NOT_FIRST:
		return ("not the first join");
	case CYWFM_WL_BURST_SCAN_BUSY:
		return ("a scan is running");
	case CYWFM_WL_BURST_NO_CHAN:
		return ("no channel");
	case CYWFM_WL_BURST_GO:
		return ("go");
	case CYWFM_WL_BURST_WAIT:
		return ("waiting");
	case CYWFM_WL_BURST_ENDED:
		return ("ended");
	case CYWFM_WL_BURST_TIMEOUT:
		return ("timed out");
	case CYWFM_WL_BURST_GONE:
		return ("interface gone");
	case CYWFM_WL_BURST_START_FAILED:
		return ("not started");
	default:
		return ("unknown");
	}
}
