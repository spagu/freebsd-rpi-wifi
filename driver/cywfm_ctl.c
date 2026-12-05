/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: synchronous firmware commands (iteration 6).
 *
 * A caller (the load thread, a sysctl handler) puts one BCDC command
 * (cywfm_bcdc.c) into the control slot, wakes the poll thread and
 * sleeps until the answer with the same request ID arrives, the timeout
 * hw.cywfm.ctl_timeout_ms passes or polling stops.  The poll thread
 * sends the slot (cywfm_frame.c) and hands every control frame it
 * receives to cywfmCtlAnswer().  One command at a time: a second caller
 * waits until the first is done.  An answer that matches no waiting
 * request (wrong ID, one that came after its request timed out, too
 * short) is dropped and counted in hw.cywfm.ctl_dropped.
 *
 * All state of the control channel is under sc->pollMtx, which is held
 * only to copy in or out, never across a bus command (lock order in
 * cywfm_poll.c).
 *
 * Interface (docs/multi-vap.md section 1.3): every command carries
 * the firmware interface index in its header, 0 for the primary
 * interface and for every command of a single-interface run.  The
 * answer's index is compared with the one sent; a difference is counted
 * (hw.cywfm.ctl_if_mismatch) and the first ones logged.
 *
 * Named variables and the helpers for 32-bit values are in
 * cywfm_ctlvar.c.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wlscan.h"

#define	CYWFM_CTL_TIMEOUT_MAX	10000	/* ms */
#define	CYWFM_CTL_IF_LOG	4	/* index mismatches logged */
#define	CYWFM_CTL_DROP_LOG	8	/* dropped control frames logged */

static int	cywfmCtlTimeoutMs = 1000;
static u_int	cywfmCtlIfMismatch;
static u_int	cywfmCtlDropLogged;	/* zero again at each cywfmInit() */

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, ctl_timeout_ms, CTLFLAG_RWTUN,
    &cywfmCtlTimeoutMs, 0, "Wait for a firmware answer, ms (1-10000)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_calls, CTLFLAG_RD, &cywfmSc.ctlCalls,
    0, "Firmware commands sent");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_timeouts, CTLFLAG_RD,
    &cywfmSc.ctlTimeouts, 0, "Firmware commands without an answer in time");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_fw_errors, CTLFLAG_RD,
    &cywfmSc.ctlFwErrors, 0,
    "Firmware commands refused, scan requests answered busy not counted");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_busy, CTLFLAG_RD,
    &cywfmSc.scanBusyAnswers, 0, "Scan requests the firmware refused as busy");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_dropped, CTLFLAG_RD,
    &cywfmSc.ctlDropped, 0, "Control frames that answered no request");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ctl_if_mismatch, CTLFLAG_RD,
    &cywfmCtlIfMismatch, 0,
    "Firmware answers with another interface index than the command's");

/* cywfmInit(): the log limits and the mismatch count of a new load. */
void
cywfmCtlReset(void)
{

	cywfmCtlIfMismatch = 0;
	cywfmCtlDropLogged = 0;
}

/* The control channel takes commands.  sc->pollMtx held. */
static bool
cywfmCtlOpen(const struct cywfmSoftc *sc)
{

	return (sc->pollTd != NULL && !sc->pollStop && !sc->pollEnding);
}

/* As cywfmCtlOpen(), for a caller that holds no lock. */
bool
cywfmCtlReady(struct cywfmSoftc *sc)
{
	bool open;

	mtx_lock(&sc->pollMtx);
	open = cywfmCtlOpen(sc);
	mtx_unlock(&sc->pollMtx);
	return (open);
}

/* From the poll thread: a frame on the control channel. */
void
cywfmCtlAnswer(struct cywfmSoftc *sc, const uint8_t *buf, size_t len)
{
	struct cywfmBcdcHdr hdr;
	enum cywfmBcdcResult res;
	size_t dataLen;

	res = cywfmBcdcParse(buf, len, &hdr, &dataLen);
	mtx_lock(&sc->pollMtx);
	if (res == CYWFM_BCDC_OK)
		res = sc->ctlWaiting ? cywfmBcdcMatch(&hdr, sc->ctlWaitId) :
		    CYWFM_BCDC_WRONG_ID;
	if (res != CYWFM_BCDC_OK) {
		sc->ctlDropped++;
		mtx_unlock(&sc->pollMtx);
		if (cywfmCtlDropLogged >= CYWFM_CTL_DROP_LOG && !cywfmDebug)
			return;
		if (cywfmCtlDropLogged < CYWFM_CTL_DROP_LOG)
			cywfmCtlDropLogged++;
		if (res == CYWFM_BCDC_SHORT)
			printf("cywfm: control frame of %zu bytes dropped\n",
			    len);
		else
			printf("cywfm: control answer dropped: command %u, "
			    "request %u: %s\n", hdr.cmd, (u_int)hdr.id,
			    cywfmBcdcResultName(res));
		return;
	}
	sc->ctlRxLen = MIN(dataLen, sizeof(sc->ctlRx));
	memcpy(sc->ctlRx, buf + CYWFM_BCDC_HDR_LEN, sc->ctlRxLen);
	sc->ctlHdr = hdr;
	sc->ctlDone = true;
	wakeup(&sc->ctlDone);
	mtx_unlock(&sc->pollMtx);
}

/* hw.cywfm.ctl_timeout_ms limited to 1-10000. */
int
cywfmCtlTimeout(void)
{

	return (MIN(MAX(cywfmCtlTimeoutMs, 1), CYWFM_CTL_TIMEOUT_MAX));
}

/* Wait for the answer until the deadline.  sc->pollMtx held. */
static int
cywfmCtlWait(struct cywfmSoftc *sc)
{
	sbintime_t deadline, now;
	int ms;

	ms = cywfmCtlTimeout();
	deadline = sbinuptime() + SBT_1MS * ms;
	while (!sc->ctlDone && cywfmCtlOpen(sc)) {
		now = sbinuptime();
		if (now >= deadline) {
			sc->ctlTimeouts++;
			printf("cywfm: command %u, request %u: no answer in "
			    "%d ms\n", sc->ctlWaitCmd, (u_int)sc->ctlWaitId,
			    ms);
			return (ETIMEDOUT);
		}
		(void)msleep_sbt(&sc->ctlDone, &sc->pollMtx, 0, "cywfmct",
		    deadline - now, 0, 0);
	}
	return (sc->ctlDone ? 0 : ENXIO);
}

/*
 * An answer came on another interface than its command went to;
 * sc->pollMtx held.  Counted always, logged the first times (multi-vap: what
 * the firmware echoes is unverified).
 */
static void
cywfmCtlIfCheck(const struct cywfmSoftc *sc, uint8_t ifIdx)
{

	mtx_assert(&sc->pollMtx, MA_OWNED);
	if (sc->ctlHdr.ifIdx == ifIdx)
		return;
	if (cywfmCtlIfMismatch++ < CYWFM_CTL_IF_LOG || cywfmDebug)
		printf("cywfm: command %u, request %u: sent on interface %u, "
		    "answered on %u\n", sc->ctlWaitCmd, (u_int)sc->ctlWaitId,
		    ifIdx, sc->ctlHdr.ifIdx);
}

/*
 * Send one command to firmware interface ifIdx (0: the primary) and
 * wait for its answer.  data (dataLen bytes) goes out in a buffer of
 * msgLen bytes; up to outSize bytes of the answer's buffer are copied
 * to out and their number to *outLen.  *status gets the firmware's
 * error code (0 when it did not answer).  Returns 0, the errno of the
 * firmware's code, ETIMEDOUT, ENXIO when polling is not running or
 * stopped, EMSGSIZE when the command does not fit the slot or the index
 * is above 15.  May sleep; no lock held.
 */
int
cywfmCtlCallIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd, bool set,
    const uint8_t *data, size_t dataLen, size_t msgLen, uint8_t *out,
    size_t outSize, size_t *outLen, int32_t *status)
{
	enum cywfmBcdcResult res;
	int error;

	*status = 0;
	if (outLen != NULL)
		*outLen = 0;
	mtx_lock(&sc->pollMtx);
	while (sc->ctlBusy && cywfmCtlOpen(sc))
		(void)msleep(&sc->ctlBusy, &sc->pollMtx, 0, "cywfmcb", 0);
	if (!cywfmCtlOpen(sc)) {
		mtx_unlock(&sc->pollMtx);
		return (ENXIO);
	}
	sc->ctlBusy = true;
	sc->ctlReqId++;
	res = cywfmBcdcBuild(sc->ctlTx, sizeof(sc->ctlTx), cmd, set, ifIdx,
	    sc->ctlReqId, data, dataLen, msgLen, &sc->ctlTxLen);
	if (res != CYWFM_BCDC_OK) {
		error = EMSGSIZE;
		goto out;
	}
	sc->ctlWaitCmd = cmd;
	sc->ctlWaitId = sc->ctlReqId;
	sc->ctlWaiting = true;
	sc->ctlDone = false;
	sc->ctlCalls++;
	wakeup(&sc->pollStop);		/* poll now, not at the next tick */
	error = cywfmCtlWait(sc);
	if (error == 0) {
		cywfmCtlIfCheck(sc, ifIdx);
		*status = sc->ctlHdr.status;
		error = cywfmBcdcErrno(&sc->ctlHdr);
		if (error != 0) {
			if (cmd == CYWFM_BCDC_CMD_SET_VAR && set &&
			    cywfmWlScanBusy(data, dataLen, *status))
				sc->scanBusyAnswers++;
			else
				sc->ctlFwErrors++;
		}
		if (out != NULL) {
			*outLen = MIN(sc->ctlRxLen, outSize);
			memcpy(out, sc->ctlRx, *outLen);
		}
	}
out:
	sc->ctlTxLen = 0;
	sc->ctlWaiting = false;
	sc->ctlBusy = false;
	wakeup(&sc->ctlBusy);
	mtx_unlock(&sc->pollMtx);
	return (error);
}

/* cywfmCtlCallIf() on the primary interface, as before multi-vap. */
int
cywfmCtlCall(struct cywfmSoftc *sc, uint32_t cmd, bool set,
    const uint8_t *data, size_t dataLen, size_t msgLen, uint8_t *out,
    size_t outSize, size_t *outLen, int32_t *status)
{

	return (cywfmCtlCallIf(sc, 0, cmd, set, data, dataLen, msgLen, out,
	    outSize, outLen, status));
}
