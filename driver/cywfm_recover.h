/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: what the module does after a fatal fault (docs/error-recovery.md):
 * the recovery thread that stops the chip and, with hw.cywfm.recover
 * above 0, starts it again, the lock cywfmRecMtx, the sysctls
 * hw.cywfm.fault, recover, restarts and fault_inject, and the devctl
 * notification.  The decision itself, with no kernel dependencies, is in
 * cywfm_fault.[ch].
 */

#ifndef _CYWFM_RECOVER_H_
#define	_CYWFM_RECOVER_H_

#include "cywfm_fault.h"

struct cywfmSoftc;

/* cywfmRecoverCancel() waits for the thread as detach waits for the start. */
#define	CYWFM_RECOVER_WAIT_MS	60000	/* thread in a command */
#define	CYWFM_RECOVER_FILES_MS	5000	/* thread in the file read */
#define	CYWFM_RECOVER_TICK_MS	100

/* hw.cywfm.fault_inject: 0 is off; each value stands for one class. */
#define	CYWFM_INJECT_BUS	1
#define	CYWFM_INJECT_FRAMES	2
#define	CYWFM_INJECT_TRAP	3
#define	CYWFM_INJECT_SILENT	4
#define	CYWFM_INJECT_STALL	5

/* Bus load or attach: no fault, 0 restarts, no cancel. */
void	cywfmRecoverReset(void);

/* The beginning of cywfmStart(): forgets a fault noted by an earlier start. */
void	cywfmRecoverStartBegin(void);

/*
 * The end of a complete cywfmStart() (on); the start of cywfmStop() (off).
 * On is refused (false) when a fault was noted since cywfmStart() began.
 */
bool	cywfmRecoverArm(bool on);

/* Bus unload or detach, before cywfmStop(): 0 or EBUSY. */
int	cywfmRecoverCancel(void);

/*
 * Poll thread, no lock held, before pollTd is cleared.  tr: the trap
 * record, NULL for every other class or when it could not be read.
 */
void	cywfmRecoverRequest(struct cywfmSoftc *sc, enum cywfmFaultClass c,
	    int detail, const struct cywfmTrapRec *tr);

/* hw.cywfm.fault_inject, read once: the class, or NONE. */
enum cywfmFaultClass cywfmRecoverInjected(void);

#endif /* _CYWFM_RECOVER_H_ */
