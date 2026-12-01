/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Fault classes of the poll thread, their decision and their text; see
 * cywfm_fault.h and docs/error-recovery.md.
 */

#ifdef _KERNEL
#include <sys/limits.h>
#else
#include <limits.h>
#include <stdio.h>
#include <string.h>
#endif

#include "cywfm_fault.h"

void
cywfmFaultReset(struct cywfmFaultSm *sm)
{

	memset(sm, 0, sizeof(*sm));
}

/*
 * One poll round.  The totals in *in only grow (and wrap), so every
 * comparison is a difference.  All counts are updated each round, then
 * the class is picked in the order of cywfm_fault.h.  *detail is the
 * errno of a bus fault, the held milliseconds of a stall (capped at
 * INT_MAX), and 0 for every other class.
 */
enum cywfmFaultClass
cywfmFaultStep(struct cywfmFaultSm *sm, const struct cywfmFaultIn *in,
    int *detail)
{
	unsigned int timeouts, taken, refused;
	bool bus, frames, silent;

	*detail = 0;
	timeouts = in->ctlTimeouts - sm->lastTimeouts;
	taken = in->framesTaken - sm->lastTaken;
	refused = in->framesRefused - sm->lastRefused;
	sm->lastTimeouts = in->ctlTimeouts;
	sm->lastTaken = in->framesTaken;
	sm->lastRefused = in->framesRefused;

	if (in->pollError != 0) {
		sm->busRounds++;
		sm->lastError = in->pollError;
	} else
		sm->busRounds = 0;
	bus = sm->busRounds >= CYWFM_FAULT_BUS_ROUNDS;

	if (in->pollError == 0 && refused != 0 && taken == 0)
		sm->frameRounds++;
	else
		sm->frameRounds = 0;
	frames = sm->frameRounds >= CYWFM_FAULT_FRAME_ROUNDS;

	if (taken != 0)
		sm->silentTimeouts = 0;
	else
		sm->silentTimeouts += timeouts;
	silent = sm->silentTimeouts >= CYWFM_FAULT_SILENT_TIMEOUTS;

	if (in->stuck)
		return (CYWFM_FAULT_STUCK);
	if (in->inject >= CYWFM_FAULT_BUS && in->inject <= CYWFM_FAULT_STALL)
		return (in->inject);
	if (in->fwHalted)
		return (CYWFM_FAULT_TRAP);
	if (bus) {
		*detail = sm->lastError;
		return (CYWFM_FAULT_BUS);
	}
	if (frames)
		return (CYWFM_FAULT_FRAMES);
	if (silent)
		return (CYWFM_FAULT_SILENT);
	if (in->fcStallMs != 0) {
		*detail = in->fcStallMs > (unsigned int)INT_MAX ? INT_MAX :
		    (int)in->fcStallMs;
		return (CYWFM_FAULT_STALL);
	}
	return (CYWFM_FAULT_NONE);
}

/* Restarts the context allows: recoverMax, capped. */
static unsigned int
cywfmFaultLimit(const struct cywfmFaultCtx *ctx)
{

	return (ctx->recoverMax > CYWFM_FAULT_RECOVER_MAX ?
	    CYWFM_FAULT_RECOVER_MAX : ctx->recoverMax);
}

/*
 * What to do about a class: nothing, only note it (the recovery is not
 * armed), take the interface down, restart, or hold (stuck: nothing can
 * be done but wait for the controller).  A restart needs a cold chip
 * for a bus fault; a warm chip with an unload reset is never restarted.
 */
enum cywfmFaultAction
cywfmFaultDecide(enum cywfmFaultClass c, const struct cywfmFaultCtx *ctx)
{

	if (c == CYWFM_FAULT_NONE)
		return (CYWFM_FAULT_GO_ON);
	if (!ctx->armed)
		return (CYWFM_FAULT_NOTE);
	if (c == CYWFM_FAULT_STUCK)
		return (CYWFM_FAULT_HOLD);
	if (ctx->restarts >= cywfmFaultLimit(ctx))
		return (CYWFM_FAULT_DOWN);
	if (!ctx->coldStart && (c == CYWFM_FAULT_BUS ||
	    c == CYWFM_FAULT_FRAMES || ctx->warmReset))
		return (CYWFM_FAULT_DOWN);
	return (CYWFM_FAULT_RESTART);
}

const char *
cywfmFaultName(enum cywfmFaultClass c)
{

	switch (c) {
	case CYWFM_FAULT_NONE:
		return ("none");
	case CYWFM_FAULT_BUS:
		return ("bus");
	case CYWFM_FAULT_FRAMES:
		return ("frames");
	case CYWFM_FAULT_STUCK:
		return ("stuck");
	case CYWFM_FAULT_TRAP:
		return ("trap");
	case CYWFM_FAULT_SILENT:
		return ("silent");
	case CYWFM_FAULT_STALL:
		return ("stall");
	}
	return ("unknown");
}

/*
 * The text of hw.cywfm.fault and of the log line, cut at len - 1 bytes.
 * It is built in tmp, which holds the longest possible text with room
 * to spare (under 140 bytes against 256), so no part is ever left out.
 */
void
cywfmFaultText(char *buf, size_t len, enum cywfmFaultClass c, int detail,
    const struct cywfmTrapRec *tr, enum cywfmFaultAction a,
    const struct cywfmFaultCtx *ctx)
{
	char tmp[2 * CYWFM_FAULT_TEXT_LEN];
	size_t n;

	switch (c) {
	case CYWFM_FAULT_BUS:
		n = snprintf(tmp, sizeof(tmp),
		    "bus: %d failed polls, error %d", CYWFM_FAULT_BUS_ROUNDS,
		    detail);
		break;
	case CYWFM_FAULT_FRAMES:
		n = snprintf(tmp, sizeof(tmp),
		    "frames: %d polls with refused frames and none valid",
		    CYWFM_FAULT_FRAME_ROUNDS);
		break;
	case CYWFM_FAULT_STUCK:
		n = snprintf(tmp, sizeof(tmp),
		    "stuck: a request is still in the controller");
		break;
	case CYWFM_FAULT_TRAP:
		if (detail != 0)
			n = snprintf(tmp, sizeof(tmp), "trap: mailbox %#x",
			    (unsigned int)detail);
		else
			n = snprintf(tmp, sizeof(tmp),
			    "trap: firmware halted");
		if (tr != NULL && tr->trap)
			n += snprintf(tmp + n, sizeof(tmp) - n,
			    ", type %#x epc %#x pc %#x", tr->type, tr->epc,
			    tr->pc);
		if (tr != NULL && tr->assert)
			n += snprintf(tmp + n, sizeof(tmp) - n,
			    ", assert line %u", tr->assertLine);
		break;
	case CYWFM_FAULT_SILENT:
		n = snprintf(tmp, sizeof(tmp),
		    "silent: %d commands without an answer",
		    CYWFM_FAULT_SILENT_TIMEOUTS);
		break;
	case CYWFM_FAULT_STALL:
		n = snprintf(tmp, sizeof(tmp),
		    "stall: held %u ms after a re-join, no frame since",
		    (unsigned int)detail);
		break;
	default:
		n = snprintf(tmp, sizeof(tmp), "%s", cywfmFaultName(c));
		break;
	}
	switch (a) {
	case CYWFM_FAULT_GO_ON:
		break;
	case CYWFM_FAULT_NOTE:
		snprintf(tmp + n, sizeof(tmp) - n, "; during the bring-up");
		break;
	case CYWFM_FAULT_DOWN:
		snprintf(tmp + n, sizeof(tmp) - n, "; down");
		break;
	case CYWFM_FAULT_RESTART:
		snprintf(tmp + n, sizeof(tmp) - n, "; restart %u of %u",
		    ctx->restarts + 1, cywfmFaultLimit(ctx));
		break;
	case CYWFM_FAULT_HOLD:
		snprintf(tmp + n, sizeof(tmp) - n, "; restart the board");
		break;
	}
	if (len == 0)
		return;
	n = strlen(tmp);
	if (n >= len)
		n = len - 1;
	memcpy(buf, tmp, n);
	buf[n] = '\0';
}
