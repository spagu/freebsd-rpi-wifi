/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point on a radar (DFS) channel: the firmware's DFS status and
 * what the host does with it, with no kernel dependencies (host tests:
 * tests/test_wldfs.c).  Design: docs/hostap-dfs.md.
 *
 * The firmware owns the channel availability check (CAC), radar
 * detection, the non-occupancy list and any channel move.  The driver
 * only follows: its data gate for the BSS stays closed until the
 * firmware reports the channel in service, and the BSS is stopped
 * (vap to INIT) when the firmware reports anything else afterwards.
 *
 * "dfs_status" answer (wl_dfs_status_t of the Infineon host driver
 * headers; name and layout unverified on these firmware builds):
 *   0-3 state: 0 idle, 1 CAC before service (pre-ISM), 2 in service
 *       (ISM), 3 channel switch (CSA), 4 CAC after service (post-ISM),
 *       5 pre-ISM out of channel, 6 post-ISM out of channel
 *   4-7 duration in the state (unit unverified)
 *   8-9 the chanspec cleared, 10-11 pad
 */

#ifndef _CYWFM_WLDFS_H_
#define	_CYWFM_WLDFS_H_

#include "cywfm_wlscan.h"

#define	CYWFM_WL_DFS_STATUS_LEN	12
#define	CYWFM_WL_DFS_IDLE	0
#define	CYWFM_WL_DFS_PREISM	1
#define	CYWFM_WL_DFS_ISM	2
#define	CYWFM_WL_DFS_CSA	3
#define	CYWFM_WL_DFS_POSTISM	4
#define	CYWFM_WL_DFS_STATE_MAX	6
#define	CYWFM_WL_DFS_NONE	(-1)	/* "unsupported": no DFS status */
#define	CYWFM_WL_DFS_UNREAD	(-2)	/* not read: timeout, error, short */
#define	CYWFM_WL_DFS_UNKNOWN	(CYWFM_WL_DFS_STATE_MAX + 1)
#define	CYWFM_WL_DFS_IDLE_GRACE	5	/* s an idle state may precede CAC */

/* The host's state of a start on a radar channel. */
enum cywfmWlDfsState {
	CYWFM_WL_DFSST_NONE = 0,	/* no radar channel: nothing to do */
	CYWFM_WL_DFSST_CAC,		/* gate closed, waiting for the firmware */
	CYWFM_WL_DFSST_SERVICE,		/* gate open */
	CYWFM_WL_DFSST_STOPPED		/* gate closed, BSS stopped */
};

/* What a step asks the kernel side to do. */
enum cywfmWlDfsAct {
	CYWFM_WL_DFSACT_KEEP = 0,	/* nothing; poll again */
	CYWFM_WL_DFSACT_OPEN,		/* open the data gate */
	CYWFM_WL_DFSACT_STOP		/* close the gate, BSS down, vap INIT */
};

struct cywfmWlDfsStatus {
	uint32_t	state;
	uint32_t	duration;
	uint16_t	chanspec;
};

/* Decode a "dfs_status" answer of len bytes.  SHORT under 12 bytes;
 * BAD_VERSION for a state over 6. */
enum cywfmWlResult cywfmWlDfsStatus(const uint8_t *buf, size_t len,
	    struct cywfmWlDfsStatus *st);

/* The fwState of one "dfs_status" read (wide channels review): answered, the
 * answer's state, CYWFM_WL_DFS_UNKNOWN for one over 6; not answered,
 * CYWFM_WL_DFS_NONE only when the firmware said it does not know the
 * variable (unsupported), else CYWFM_WL_DFS_UNREAD, as for an answer
 * under 12 bytes. */
int	cywfmWlDfsFwState(bool answered, bool unsupported, const uint8_t *buf,
	    size_t len);

/* One poll of a start on a radar channel: *state moves on, the action
 * is returned.  fwState: the status state, or CYWFM_WL_DFS_NONE when
 * the firmware has none (unsupported), CYWFM_WL_DFS_UNREAD when it was
 * not read; first: the first read after the start;
 * elapsedS since the start, limitS the CAC limit (0: none).
 *   CAC:     ISM: SERVICE, open.  Unsupported at the first read: SERVICE,
 *            open (nothing to follow; the firmware alone holds the
 *            channel quiet).  Unsupported later, or not read: keep
 *            (so the limit ends a CAC that is never read).  Idle within the
 *            grace: keep; idle after it: SERVICE, open (the firmware
 *            reports no CAC to wait for).  Pre- and post-ISM CAC: keep.
 *            CSA, out of channel, unknown: STOPPED, stop.  Any keep at
 *            or past the limit: STOPPED, stop.
 *   SERVICE: ISM, idle, unsupported, not read: keep; anything else:
 *            STOPPED, stop.
 *   NONE, STOPPED: keep. */
enum cywfmWlDfsAct cywfmWlDfsStep(enum cywfmWlDfsState *state, int fwState,
	    bool first, unsigned elapsedS, unsigned limitS);

/* The state by name, for the log and the sysctl. */
const char *cywfmWlDfsStateName(enum cywfmWlDfsState state);

#endif /* _CYWFM_WLDFS_H_ */
