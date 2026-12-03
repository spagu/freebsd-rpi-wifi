/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The ioctl gate of the vaps, with no kernel dependencies: compiled
 * into the module and into the host test tests/test_wlgate.c.
 *
 * Why: an ioctl on wlanN holds the ifnet (ifioctl() takes a reference),
 * not the vap, and a clone destroy does not wait for it.  The driver
 * frees the vap in cywfmWlVapDelete(); an ioctl still inside
 * ieee80211_ioctl() would then read and write freed memory.  The gate
 * counts the ioctls in progress per vap slot, keyed by the ifnet
 * pointer (the key is only compared, never dereferenced, so a refused
 * call touches no vap memory).  The delete closes the slot, which
 * refuses new calls, and waits until the calls in progress are gone.
 *
 * The table has no lock: the caller holds one mutex (cywfmWlIoMtx,
 * cywfm_wlan.c) around every call.  Kernel glue: cywfm_wlan.c, the
 * wrapper in cywfm_keys.c.  The bound of the wait is a log line, not a
 * timeout (cywfmWlGateWaitStep()): freeing the vap after a timeout is
 * the bug the gate removes.
 */

#ifndef _CYWFM_WLGATE_H_
#define	_CYWFM_WLGATE_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_WL_GATE_SLOTS	2	/* one per vap slot (CYWFM_IF_MAX) */
#define	CYWFM_WL_GATE_LOG_MS	5000	/* one log line after this wait */
#define	CYWFM_WL_GATE_PAUSE_MS	100	/* length of one wait step */

/* One entry per vap slot. */
struct cywfmWlGateEnt {
	const void	*key;		/* the ifnet; NULL: closed */
	unsigned int	calls;		/* ioctls in progress */
	bool		closing;	/* closed, the delete waits */
};

struct cywfmWlGate {
	struct cywfmWlGateEnt ent[CYWFM_WL_GATE_SLOTS];
};

/* What the delete does after each step of its wait. */
enum cywfmWlGateStep {
	CYWFM_WL_GATE_DONE = 0,	/* no call in progress */
	CYWFM_WL_GATE_LOG,	/* print the one line, then wait on */
	CYWFM_WL_GATE_WAIT	/* wait one more step */
};

bool	cywfmWlGateOpen(struct cywfmWlGate *g, unsigned int slot,
	    const void *key);
int	cywfmWlGateEnter(struct cywfmWlGate *g, const void *key);
bool	cywfmWlGateExit(struct cywfmWlGate *g, int slot);
unsigned int cywfmWlGateClose(struct cywfmWlGate *g, unsigned int slot);
enum cywfmWlGateStep cywfmWlGateWaitStep(unsigned int calls,
	    unsigned int waitedMs, bool logged);
void	cywfmWlGateDone(struct cywfmWlGate *g, unsigned int slot);

#endif /* _CYWFM_WLGATE_H_ */
