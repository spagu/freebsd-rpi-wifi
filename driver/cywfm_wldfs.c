/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point on a radar channel: the "dfs_status" answer and the
 * host's steps; contract in cywfm_wldfs.h.  No kernel dependencies:
 * tested on the host.
 */

#include "cywfm_wldfs.h"

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

enum cywfmWlResult
cywfmWlDfsStatus(const uint8_t *buf, size_t len, struct cywfmWlDfsStatus *st)
{

	if (len < CYWFM_WL_DFS_STATUS_LEN)
		return (CYWFM_WL_SHORT);
	st->state = getLe32(buf);
	st->duration = getLe32(buf + 4);
	st->chanspec = (uint16_t)(buf[8] | buf[9] << 8);
	return (st->state > CYWFM_WL_DFS_STATE_MAX ? CYWFM_WL_BAD_VERSION :
	    CYWFM_WL_OK);
}

int
cywfmWlDfsFwState(bool answered, bool unsupported, const uint8_t *buf,
    size_t len)
{
	struct cywfmWlDfsStatus st;

	if (!answered)
		return (unsupported ? CYWFM_WL_DFS_NONE : CYWFM_WL_DFS_UNREAD);
	if (cywfmWlDfsStatus(buf, len, &st) == CYWFM_WL_SHORT)
		return (CYWFM_WL_DFS_UNREAD);
	/* Never negative: a huge state must not read as "unsupported". */
	return (st.state > CYWFM_WL_DFS_STATE_MAX ? CYWFM_WL_DFS_UNKNOWN :
	    (int)st.state);
}

/* CAC: wait, open, or stop (see cywfm_wldfs.h). */
static enum cywfmWlDfsAct
cywfmWlDfsCac(enum cywfmWlDfsState *state, int fwState, bool first,
    unsigned elapsedS)
{

	switch (fwState) {
	case CYWFM_WL_DFS_ISM:
		*state = CYWFM_WL_DFSST_SERVICE;
		return (CYWFM_WL_DFSACT_OPEN);
	case CYWFM_WL_DFS_NONE:
		if (!first)
			return (CYWFM_WL_DFSACT_KEEP);
		*state = CYWFM_WL_DFSST_SERVICE;
		return (CYWFM_WL_DFSACT_OPEN);
	case CYWFM_WL_DFS_IDLE:
		if (elapsedS < CYWFM_WL_DFS_IDLE_GRACE)
			return (CYWFM_WL_DFSACT_KEEP);
		*state = CYWFM_WL_DFSST_SERVICE;
		return (CYWFM_WL_DFSACT_OPEN);
	case CYWFM_WL_DFS_PREISM:
	case CYWFM_WL_DFS_POSTISM:
	case CYWFM_WL_DFS_UNREAD:
		return (CYWFM_WL_DFSACT_KEEP);
	default:
		*state = CYWFM_WL_DFSST_STOPPED;
		return (CYWFM_WL_DFSACT_STOP);
	}
}

enum cywfmWlDfsAct
cywfmWlDfsStep(enum cywfmWlDfsState *state, int fwState, bool first,
    unsigned elapsedS, unsigned limitS)
{
	enum cywfmWlDfsAct act;

	switch (*state) {
	case CYWFM_WL_DFSST_CAC:
		act = cywfmWlDfsCac(state, fwState, first, elapsedS);
		if (act == CYWFM_WL_DFSACT_KEEP && limitS != 0 &&
		    elapsedS >= limitS) {
			*state = CYWFM_WL_DFSST_STOPPED;
			act = CYWFM_WL_DFSACT_STOP;
		}
		return (act);
	case CYWFM_WL_DFSST_SERVICE:
		if (fwState == CYWFM_WL_DFS_ISM || fwState == CYWFM_WL_DFS_IDLE ||
		    fwState == CYWFM_WL_DFS_NONE || fwState == CYWFM_WL_DFS_UNREAD)
			return (CYWFM_WL_DFSACT_KEEP);
		*state = CYWFM_WL_DFSST_STOPPED;
		return (CYWFM_WL_DFSACT_STOP);
	default:
		return (CYWFM_WL_DFSACT_KEEP);
	}
}

const char *
cywfmWlDfsStateName(enum cywfmWlDfsState state)
{

	switch (state) {
	case CYWFM_WL_DFSST_NONE:
		return ("none");
	case CYWFM_WL_DFSST_CAC:
		return ("cac");
	case CYWFM_WL_DFSST_SERVICE:
		return ("service");
	case CYWFM_WL_DFSST_STOPPED:
		return ("stopped");
	default:
		return ("unknown");
	}
}
