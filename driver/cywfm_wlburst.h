/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The probe burst of hw.cywfm.join_seq_burst (default 0: off), with no
 * kernel dependencies: compiled into the module and into the host test
 * tests/test_wlburst.c.
 *
 * Why: on the 43455 the first join after a load fails on 2.4 GHz about
 * every second load (docs/limits.md).  Measured with a monitor capture
 * over 28 loads: the firmware's 802.11 sequence counter starts again
 * at each load, so the first authentication goes out with the same
 * number (38, Retry set) each time; when the access point answered that
 * number in the load before, it acknowledges the frame and stays silent
 * (duplicate detection), 11 of 13 failures.  The burst makes the
 * firmware send a random number of probe requests just before the first
 * join, so that the first authentication carries another number.  That
 * probe requests take numbers from the same counter as the
 * authentication is an assumption a board run checks.
 *
 * The rule (cywfmWlBurstWant()), in this order: switch off, nothing; not
 * the first join after the load (attach), nothing; a scan already holds
 * the firmware, nothing (that scan's probes move the counter anyway);
 * no channel to join on, nothing.  Otherwise a burst of 1 to
 * CYWFM_WL_BURST_PROBES_MAX probes, from a kernel random value drawn at
 * the join, on the join's channel, active time CYWFM_WL_BURST_PROBE_MS
 * per probe (the join's own spacing, cywfm_wlkey.c), and a wait for its
 * end of the active time plus CYWFM_WL_BURST_MARGIN_MS.  The first join
 * is spent by its decision, whatever the outcome.
 *
 * The wait (cywfmWlBurstStep(), every CYWFM_WL_BURST_POLL_MS): the end
 * of the scan first, then the interface gone (down, destroyed, module
 * unloading), then the time.  A wait that did not see the end stops the
 * firmware scan (cywfmWlBurstAbort()).  The join goes out after every
 * outcome, exactly as with the switch off.
 *
 * Who ends a scan: the busy flag of the firmware scan holds the scan
 * number of its owner (0: free), taken in one step with the flag, so an
 * event, a timeout or an abort of another scan finds a number that is not
 * its own and leaves the flag alone (cywfmWlScanOwns(),
 * cywfmWlScanTimeoutOwns()).
 */

#ifndef _CYWFM_WLBURST_H_
#define	_CYWFM_WLBURST_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

#define	CYWFM_WL_BURST_PROBES_MAX 16	/* probe requests, at most */
#define	CYWFM_WL_BURST_PROBE_MS	20	/* active time per probe */
#define	CYWFM_WL_BURST_MARGIN_MS 500	/* wait past the active time */
#define	CYWFM_WL_BURST_POLL_MS	10	/* look at the scan this often */
#define	CYWFM_WL_BURST_WAIT_MAX_MS					\
	(CYWFM_WL_BURST_PROBES_MAX * CYWFM_WL_BURST_PROBE_MS +		\
	CYWFM_WL_BURST_MARGIN_MS)

/* The decision, a step of the wait, and the outcome logged. */
enum cywfmWlBurst {
	CYWFM_WL_BURST_OFF = 0,		/* hw.cywfm.join_seq_burst 0 */
	CYWFM_WL_BURST_NOT_FIRST,	/* a join since the load already */
	CYWFM_WL_BURST_SCAN_BUSY,	/* another scan holds the firmware */
	CYWFM_WL_BURST_NO_CHAN,		/* the join names no channel */
	CYWFM_WL_BURST_GO,		/* send it */
	CYWFM_WL_BURST_WAIT,		/* still scanning */
	CYWFM_WL_BURST_ENDED,		/* the firmware ended the scan */
	CYWFM_WL_BURST_TIMEOUT,		/* no end within the wait */
	CYWFM_WL_BURST_GONE,		/* interface down or going */
	CYWFM_WL_BURST_START_FAILED	/* the scan request was refused */
};

/* What the decision looks at, read by the kernel side at the join. */
struct cywfmWlBurstIn {
	bool		on;		/* hw.cywfm.join_seq_burst */
	bool		first;		/* the first join since attach */
	bool		scanBusy;	/* a scan of the firmware runs */
	unsigned	chan;		/* the join's channel, 0: none */
	uint32_t	rnd;		/* kernel random value */
};

/* The burst asked for. */
struct cywfmWlBurstPlan {
	uint32_t	probes;		/* probe requests, 1..max */
	uint32_t	activeMs;	/* active time on the channel */
	uint32_t	waitMs;		/* bound of the wait for its end */
};

enum cywfmWlBurst cywfmWlBurstWant(const struct cywfmWlBurstIn *in,
	    struct cywfmWlBurstPlan *plan);
enum cywfmWlBurst cywfmWlBurstStep(bool ended, bool gone, uint32_t elapsedMs,
	    uint32_t waitMs);
bool	cywfmWlBurstAbort(enum cywfmWlBurst step);
bool	cywfmWlBurstLogged(enum cywfmWlBurst outcome);
bool	cywfmWlScanOwns(uint32_t owner, bool syncKnown, uint16_t sync);
bool	cywfmWlScanTimeoutOwns(uint32_t owner, uint32_t armed);
const char *cywfmWlBurstName(enum cywfmWlBurst outcome);

#endif /* _CYWFM_WLBURST_H_ */
