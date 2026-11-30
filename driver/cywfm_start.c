/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: decisions of the start thread on "sdiob" and of the lifetime of
 * the softc's locks; see cywfm_start.h.
 */

#ifdef _KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#include <stdio.h>
#endif

#include "cywfm_start.h"

enum cywfmStartStep
cywfmStartNext(bool cancel, bool rootMounted)
{

	if (cancel)
		return (CYWFM_START_STEP_CANCEL);
	return (rootMounted ? CYWFM_START_STEP_RUN : CYWFM_START_STEP_WAIT);
}

enum cywfmStartState
cywfmStartOutcome(bool complete, bool stopAfter, bool cancelled)
{

	if (cancelled)
		return (CYWFM_START_CANCELLED);
	if (stopAfter)
		return (CYWFM_START_STOPPED);
	return (complete ? CYWFM_START_DONE : CYWFM_START_FAILED);
}

enum cywfmDetachStep
cywfmDetachNext(bool running, bool readingFiles, unsigned waitedMs,
    unsigned limitMs, unsigned filesLimitMs)
{

	if (!running)
		return (CYWFM_DETACH_STOP);
	if (readingFiles && waitedMs >= filesLimitMs)
		return (CYWFM_DETACH_BUSY_FILES);
	return (waitedMs < limitMs ? CYWFM_DETACH_WAIT : CYWFM_DETACH_BUSY);
}

const char *
cywfmStartStateName(enum cywfmStartState state)
{

	switch (state) {
	case CYWFM_START_NONE:
		return ("none");
	case CYWFM_START_WAITING:
		return ("waiting for root");
	case CYWFM_START_RUNNING:
		return ("running");
	case CYWFM_START_DONE:
		return ("done");
	case CYWFM_START_STOPPED:
		return ("stopped");
	case CYWFM_START_FAILED:
		return ("failed");
	case CYWFM_START_CANCELLED:
		return ("cancelled");
	}
	return ("unknown");
}

void
cywfmStartText(char *buf, size_t len, enum cywfmStartState state,
    const char *stage)
{

	if (state == CYWFM_START_STOPPED || state == CYWFM_START_FAILED ||
	    state == CYWFM_START_CANCELLED)
		snprintf(buf, len, "%s after %s", cywfmStartStateName(state),
		    stage);
	else
		snprintf(buf, len, "%s", cywfmStartStateName(state));
}

bool
cywfmLifeNext(enum cywfmLife *life, enum cywfmLifeEvent ev)
{
	enum cywfmLife next;

	if (*life == CYWFM_LIFE_NONE && ev == CYWFM_LIFE_INIT)
		next = CYWFM_LIFE_UP;
	else if ((*life == CYWFM_LIFE_UP || *life == CYWFM_LIFE_STOPPING) &&
	    ev == CYWFM_LIFE_STOP)
		next = CYWFM_LIFE_STOPPING;
	else if (*life == CYWFM_LIFE_STOPPING && ev == CYWFM_LIFE_GONE)
		next = CYWFM_LIFE_NONE;
	else
		return (false);
	*life = next;
	return (true);
}

int
cywfmLifeErrno(enum cywfmLife life)
{

	return (life == CYWFM_LIFE_UP ? 0 : ENXIO);
}
