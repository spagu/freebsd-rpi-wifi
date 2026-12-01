/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Fault classes of the poll thread and what to do about them, with no
 * kernel dependencies (tests/test_fault.c).  The design, with the
 * thresholds and the reasons for them, is docs/error-recovery.md.
 *
 * The poll thread feeds cywfmFaultStep() once per round.  The state is
 * the thread's own (like the stall guard's) and is cleared by
 * cywfmFaultReset() when the thread starts, at the same moment the
 * totals in struct cywfmFaultIn start from 0.  A class is found when
 * its threshold is reached; if several are reached in one round the
 * order is STUCK, TRAP, BUS, FRAMES, SILENT, STALL.  cywfmFaultDecide()
 * turns the class and the state of the module into an action and
 * cywfmFaultText() into the text of hw.cywfm.fault and of the log line.
 */

#ifndef _CYWFM_FAULT_H_
#define	_CYWFM_FAULT_H_

#include "cywfm_fw.h"			/* struct cywfmTrapRec */

#define	CYWFM_FAULT_BUS_ROUNDS		10	/* was CYWFM_POLL_MAX_ERRORS */
#define	CYWFM_FAULT_FRAME_ROUNDS	10
#define	CYWFM_FAULT_SILENT_TIMEOUTS	3
#define	CYWFM_FAULT_RECOVER_MAX		10
#define	CYWFM_FAULT_TEXT_LEN		128	/* trap record and restart text */

enum cywfmFaultClass {
	CYWFM_FAULT_NONE = 0,
	CYWFM_FAULT_BUS,
	CYWFM_FAULT_FRAMES,
	CYWFM_FAULT_STUCK,
	CYWFM_FAULT_TRAP,
	CYWFM_FAULT_SILENT,
	CYWFM_FAULT_STALL
};
enum cywfmFaultAction {
	CYWFM_FAULT_GO_ON = 0,
	CYWFM_FAULT_NOTE,
	CYWFM_FAULT_DOWN,
	CYWFM_FAULT_RESTART,
	CYWFM_FAULT_HOLD
};

struct cywfmFaultIn {			/* one poll round */
	int		pollError;	/* errno of the round, 0 */
	bool		stuck;		/* a request in the controller */
	bool		fwHalted;
	unsigned int	ctlTimeouts;	/* totals since the load */
	unsigned int	framesTaken;	/* sum of rx_control..rx_other */
	unsigned int	framesRefused;	/* rx_errors */
	unsigned int	fcStallMs;	/* cywfmFcGuardPoll(): 0, or held ms */
	enum cywfmFaultClass inject;	/* hw.cywfm.fault_inject, once */
};
struct cywfmFaultSm {
	unsigned int	busRounds;
	unsigned int	frameRounds;
	unsigned int	silentTimeouts;
	unsigned int	lastTimeouts;
	unsigned int	lastTaken;
	unsigned int	lastRefused;
	int		lastError;
};
struct cywfmFaultCtx {
	bool		armed;		/* a complete start, no stop yet */
	bool		coldStart;	/* the start power-cycles the chip */
	bool		warmReset;	/* unload_reset is set */
	unsigned int	recoverMax;
	unsigned int	restarts;	/* done in this load */
};

void	cywfmFaultReset(struct cywfmFaultSm *sm);
enum cywfmFaultClass cywfmFaultStep(struct cywfmFaultSm *sm,
	    const struct cywfmFaultIn *in, int *detail);
enum cywfmFaultAction cywfmFaultDecide(enum cywfmFaultClass c,
	    const struct cywfmFaultCtx *ctx);
const char *cywfmFaultName(enum cywfmFaultClass c);
void	cywfmFaultText(char *buf, size_t len, enum cywfmFaultClass c,
	    int detail, const struct cywfmTrapRec *tr, enum cywfmFaultAction a,
	    const struct cywfmFaultCtx *ctx);	/* tr: NULL, or the record */

#endif /* _CYWFM_FAULT_H_ */
