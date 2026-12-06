/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Flow control stall guard: the decision, with no kernel dependencies
 * (tests/test_fcstall.c).  The poll thread feeds it once per round
 * (cywfm_fcguard.c); it answers REJOIN once when the firmware's flow
 * control mask has held the station's data back for too long, and
 * GIVE_UP when it fires again after its own re-join and no data frame
 * came in since the re-join opened the port (docs/error-recovery.md).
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
 *
 * The re-join memory, added to the rules above:
 *
 *   - Each round, before the hold test: while rejoined and not marked,
 *     the first round with staRun and portOpen takes rxMark (rx_packets)
 *     and sets marked.  While marked, a round with rxPackets other than
 *     rxMark clears rejoined and marked: a frame came in, so the re-join
 *     released the flow.  So does a data bit that stays clear in the mask
 *     for CYWFM_FC_STALL_RELEASE_MS while marked: the firmware released
 *     the data, whether or not a frame came in (a tx-only flow).  The
 *     release is timed from the first marked round with the bit clear
 *     (releasing, releaseMs) and starts again when the bit comes back, so
 *     a mask that lets go for a round or two and holds again keeps the
 *     memory and the next firing gives up instead of re-joining once more
 *     every boundMs without end.  Frames that came in before the
 *     port opened (the join's own EAPOL) are not counted, since the mark
 *     is taken at the opening.
 *   - When the hold ends only armed, fired and sinceMs are cleared: the
 *     memory survives the station leaving RUN, which the re-join itself
 *     does.  cywfmFcStallReset() clears everything and is called only at
 *     the start.
 *   - At a firing the answer is GIVE_UP with rejoined set; otherwise it
 *     is REJOIN, and rejoined is set with marked cleared.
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
#define	CYWFM_FC_STALL_RELEASE_MS 1000	/* data bit clear this long: released */

/* What one round of the guard answers. */
enum cywfmFcStallAct {
	CYWFM_FC_STALL_NONE = 0,	/* nothing to do */
	CYWFM_FC_STALL_REJOIN,		/* the existing answer "true" */
	CYWFM_FC_STALL_GIVE_UP		/* fired again, no frame since the re-join */
};

/* State of the guard; poll thread only.  All zero: disarmed. */
struct cywfmFcStall {
	uint64_t	sinceMs;	/* uptime when it was armed */
	uint64_t	rxMark;		/* rx_packets when the port opened */
	uint64_t	releaseMs;	/* uptime when the data bit went clear */
	bool		armed;
	bool		fired;		/* fired since it was armed */
	bool		rejoined;	/* re-joined; no frame received since */
	bool		marked;		/* rxMark taken: the port opened */
	bool		releasing;	/* marked, data bit clear since releaseMs */
};

/* What the poll thread saw in one round. */
struct cywfmFcStallIn {
	uint64_t	nowMs;		/* uptime */
	unsigned int	boundMs;	/* 0: guard off */
	uint8_t		fcMask;		/* mask from the chip */
	uint8_t		dataBit;	/* the data path's precedence bit */
	bool		staRun;		/* primary is a station in RUN */
	unsigned int	queued;		/* packets in its queue */
	bool		portOpen;	/* the primary's port is open */
	uint64_t	rxPackets;	/* rx_packets, total since the start */
};

void	cywfmFcStallReset(struct cywfmFcStall *s);	/* all, re-join memory too */
enum cywfmFcStallAct cywfmFcStallStep(struct cywfmFcStall *s,
	    const struct cywfmFcStallIn *in);
uint64_t cywfmFcStallHeldMs(const struct cywfmFcStall *s, uint64_t nowMs);

#endif /* _CYWFM_FCSTALL_H_ */
