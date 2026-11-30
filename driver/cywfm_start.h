/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the start thread of bus "sdiob" (T29d) and the lifetime of the
 * softc's locks (T29i), their decisions without kernel dependencies, so
 * that they can be tested on the host.
 *
 * On "sdiob" the attach returns at once and the chip bring-up
 * (cywfmStart()) runs in a thread of its own, from a kldload as well as
 * from the kernel's discovery at boot; there the thread first waits for
 * the root file system.  Detach asks the thread to end: it stops at the
 * next completed stage, the way hw.cywfm.stop_after does, and detach
 * waits a bounded time for it.  A thread still in a command after that
 * time keeps the module loaded (EBUSY) instead of unloading code it
 * runs.  hw.cywfm.start reports the thread's state.  A thread inside
 * the firmware file read (firmware_get(), which a kldunload's kernel
 * linker lock blocks) gets a shorter wait (T29j).
 *
 * The lifetime of the softc's locks (T29i), on both buses: they exist
 * from cywfmInit() to the end of cywfmStop().  Entry points from outside
 * the bring-up (sysctl handlers) pass a gate that refuses them with
 * ENXIO in any other state, and from the start of cywfmStop() on; the
 * table is in docs/development.md, section "Lifetime of the locks".
 */

#ifndef _CYWFM_START_H_
#define	_CYWFM_START_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#endif

#define	CYWFM_START_TEXT_LEN	48

/* What the start thread did; "none" on a bus without one. */
enum cywfmStartState {
	CYWFM_START_NONE = 0,	/* no start thread */
	CYWFM_START_WAITING,	/* for the root file system */
	CYWFM_START_RUNNING,	/* cywfmStart() runs */
	CYWFM_START_DONE,	/* every stage, to net80211 */
	CYWFM_START_STOPPED,	/* at hw.cywfm.stop_after */
	CYWFM_START_FAILED,	/* a stage failed; the log says which */
	CYWFM_START_CANCELLED	/* detach ended it */
};

/* The thread before the bring-up. */
enum cywfmStartStep {
	CYWFM_START_STEP_WAIT = 0,	/* no root file system yet */
	CYWFM_START_STEP_RUN,
	CYWFM_START_STEP_CANCEL		/* detach came first */
};

/* Detach, looking at the thread. */
enum cywfmDetachStep {
	CYWFM_DETACH_STOP = 0,	/* thread gone: undo the bring-up */
	CYWFM_DETACH_WAIT,	/* thread still running, time left */
	CYWFM_DETACH_BUSY,	/* still running after the limit: EBUSY */
	CYWFM_DETACH_BUSY_FILES	/* in the file read after its limit: EBUSY */
};

/* Lifetime of the softc's locks, under the gate's lock. */
enum cywfmLife {
	CYWFM_LIFE_NONE = 0,	/* before cywfmInit(), after cywfmStop() */
	CYWFM_LIFE_UP,		/* from cywfmInit() to cywfmStop() */
	CYWFM_LIFE_STOPPING	/* cywfmStop() runs or returned EBUSY */
};

enum cywfmLifeEvent {
	CYWFM_LIFE_INIT = 0,	/* cywfmInit() has created the locks */
	CYWFM_LIFE_STOP,	/* cywfmStop() begins */
	CYWFM_LIFE_GONE		/* cywfmStop() has destroyed the locks */
};

enum cywfmStartStep cywfmStartNext(bool cancel, bool rootMounted);

/*
 * Result of the bring-up.  A detach outranks stop_after, which
 * outranks a complete run; anything else is a failure.
 */
enum cywfmStartState cywfmStartOutcome(bool complete, bool stopAfter,
	    bool cancelled);

/*
 * Detach after waitedMs: STOP once the thread is gone, BUSY_FILES while
 * it is still inside the firmware file read at filesLimitMs, BUSY at
 * limitMs, WAIT before.
 */
enum cywfmDetachStep cywfmDetachNext(bool running, bool readingFiles,
	    unsigned waitedMs, unsigned limitMs, unsigned filesLimitMs);

/*
 * Apply ev to *life.  NONE -INIT-> UP -STOP-> STOPPING -GONE-> NONE;
 * STOP again on STOPPING is the retry after an EBUSY.  Any other pair
 * leaves *life as it was and returns false.
 */
bool	cywfmLifeNext(enum cywfmLife *life, enum cywfmLifeEvent ev);

/* An entry point in this state: 0 in UP, ENXIO otherwise. */
int	cywfmLifeErrno(enum cywfmLife life);

#ifdef _KERNEL
/*
 * The gate (cywfm.c).  0: the locks exist and stay until
 * cywfmLifeExit(); otherwise the errno, nothing held.
 */
int	cywfmLifeEnter(void);
void	cywfmLifeExit(void);
#endif

const char *cywfmStartStateName(enum cywfmStartState state);

/*
 * hw.cywfm.start: the state name, and for an end before net80211 the
 * last completed stage ("failed after chipid").
 */
void	cywfmStartText(char *buf, size_t len, enum cywfmStartState state,
	    const char *stage);

#endif /* _CYWFM_START_H_ */
