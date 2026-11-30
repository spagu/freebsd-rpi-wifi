/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Flow control stall guard: the decision, with no kernel dependencies
 * (tests/test_fcstall.c).  The poll thread feeds it once per round
 * (cywfm_fcguard.c); it answers true once when the firmware's flow
 * control mask has held the station's data back for too long.
 *
 * Seen on the Pi 4 (docs/boards.md, "data stopped by the firmware
 * after a join"): 33 s after a join the mask went 0 -> 0xff and stayed
 * there for 30 minutes, with 128 packets queued, events and control
 * answers still arriving and the link still "associated"; a new join
 * released it at once.  Ordinary stops in TCP runs last milliseconds.
 *
 * The guard is armed while all of these hold:
 *
 *   boundMs  is not 0 (hw.cywfm.fc_stall_ms; 0 switches the guard off)
 *   staRun   the primary interface is a station in state RUN: never for
 *            an access point, a link that is down or a join that has
 *            not reached RUN yet
 *   queued   at least one packet waits in the station's queue: an idle
 *            link is left alone
 *   stopped  the mask has the bit of the precedence the data path uses
 *            (dataBit, cywfmDataPrec() of priority 0)
 *
 * It fires when it has stayed armed without a break for boundMs, and
 * then not again until it was disarmed once (the stop ended, the queue
 * emptied, or the station left RUN, as the recovery makes it do).  The
 * time is counted from the moment all four began to hold, so a stop
 * that began during a join counts only from RUN on.
 */

#ifndef _CYWFM_FCSTALL_H_
#define	_CYWFM_FCSTALL_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

#define	CYWFM_FC_STALL_MS	10000	/* default of hw.cywfm.fc_stall_ms */

/* State of the guard; poll thread only.  All zero: disarmed. */
struct cywfmFcStall {
	uint64_t	sinceMs;	/* uptime when it was armed */
	bool		armed;
	bool		fired;		/* fired since it was armed */
};

/* What the poll thread saw in one round. */
struct cywfmFcStallIn {
	uint64_t	nowMs;		/* uptime */
	unsigned int	boundMs;	/* 0: guard off */
	uint8_t		fcMask;		/* mask from the chip */
	uint8_t		dataBit;	/* the data path's precedence bit */
	bool		staRun;		/* primary is a station in RUN */
	unsigned int	queued;		/* packets in its queue */
};

void	cywfmFcStallReset(struct cywfmFcStall *s);
bool	cywfmFcStallStep(struct cywfmFcStall *s,
	    const struct cywfmFcStallIn *in);
uint64_t cywfmFcStallHeldMs(const struct cywfmFcStall *s, uint64_t nowMs);

#endif /* _CYWFM_FCSTALL_H_ */
