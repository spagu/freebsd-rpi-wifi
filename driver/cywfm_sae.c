/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: external SAE, the kernel side (docs/wpa3-sae.md; the pure part is
 * cywfm_wlsae.c, the userland interface cywfm_extauth.h).  With
 * hw.cywfm.sae=1 (default 0), hw.cywfm.mfp=1 and a firmware whose "cap"
 * lists sae_ext, a join with AKM 8 is run with external authentication:
 * the firmware asks the host for the SAE exchange (event 187), hands over
 * the Authentication frames it receives (188), takes the ones the host
 * sends ("mgmt_frame") and the verdict ("auth_status").  The host side is
 * a wpa_supplicant with a patch, through private requests on the vap and
 * a routing message that announces a record.
 *
 * Lock.  cywfmSaeMtx guards the state machine, the copy of the join, the
 * ring, the sequence number and the in-flight flag (struct cywfmWlSae).
 * It is a leaf: never held with another driver lock, never across a
 * firmware command, copyin(), copyout(), malloc() or rt_ieee80211msg().
 * Its only sleep is msleep() on itself, in cywfmSaeLeave().  It lives as
 * long as the module image (MTX_SYSINIT), like cywfmWlIoMtx.  Taken by the
 * event task, the ioctl wrapper (inside the vap gate, no driver lock held),
 * net80211's task (arming, leave), cywfmSaeReset() and cywfmSaeStop().  The
 * poll thread never takes it.  The counters are read-only statics: their
 * sysctls need no cywfmLifeSx gate.
 *
 * Compiled for mmcbr and sdiob.  Run on a board: the load and unload with
 * sae=0 and sae=1.  Not run: events 187 and 188, mgmt_frame and
 * auth_status (no WPA3 access point yet).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/priv.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>
#include <net/route.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlsae.h"

#define	CYWFM_SAE_CAP_LEN	448	/* the read size of hw.cywfm.fw_get */
#define	CYWFM_SAE_LEAVE_SLACK_MS 100
#define	CYWFM_SAE_VAR_MGMT	"mgmt_frame"
#define	CYWFM_SAE_VAR_STATUS	"auth_status"
#define	CYWFM_SAE_VAR_EMX	"event_msgs_ext"

/* The request of "mgmt_frame": name, NUL, header and body. */
#define	CYWFM_SAE_MGMT_REQ_MAX	(sizeof(CYWFM_SAE_VAR_MGMT) +		\
				    CYWFM_WL_SAE_MGMT_HDR + CYWFM_XA_BODY_MAX)

MALLOC_DECLARE(M_CYWFM);

CTASSERT(CYWFM_SAE_MGMT_REQ_MAX <= CYWFM_CTL_TX_MAX - CYWFM_BCDC_HDR_LEN);
/* The routing message, header and notice, fits one mbuf. */
CTASSERT(sizeof(struct if_announcemsghdr) + sizeof(struct cywfmXaNotify) <=
    MLEN);

int cywfmSae = 0;
SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, sae, CTLFLAG_RDTUN, &cywfmSae, 0,
    "1: WPA3-SAE joins with external authentication, when the firmware has "
    "the route and mfp is 1; 0 (default): refused");

static int cywfmSaeCap;
SYSCTL_INT(_hw_cywfm, OID_AUTO, sae_cap, CTLFLAG_RD, &cywfmSaeCap, 0,
    "1: external SAE is on for this load");

static struct mtx cywfmSaeMtx;
MTX_SYSINIT(cywfmSaeMtx, &cywfmSaeMtx, "cywfm sae", MTX_DEF);
static struct cywfmWlSae cywfmSaeSt;	/* under cywfmSaeMtx */
static bool cywfmSaeProbed;		/* the events stage ran, this load */

SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_requests, CTLFLAG_RD,
    &cywfmSaeSt.cnt.requests, 0, "Events 187 taken as the start of SAE");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_aborts, CTLFLAG_RD,
    &cywfmSaeSt.cnt.aborts, 0, "Events 187 taken as an abort");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_rx, CTLFLAG_RD, &cywfmSaeSt.cnt.rx, 0,
    "Authentication frames passed up");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_rx_dropped, CTLFLAG_RD,
    &cywfmSaeSt.cnt.rxDropped, 0, "SAE events and records dropped");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_req_dropped, CTLFLAG_RD,
    &cywfmSaeSt.cnt.reqDropped, 0, "Events 187 dropped");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_frame_dropped, CTLFLAG_RD,
    &cywfmSaeSt.cnt.frameDropped, 0, "Events 188 dropped");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_tx, CTLFLAG_RD, &cywfmSaeSt.cnt.tx, 0,
    "mgmt_frame writes");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_tx_refused, CTLFLAG_RD,
    &cywfmSaeSt.cnt.txRefused, 0,
    "TX requests refused before they reached the firmware");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_status, CTLFLAG_RD,
    &cywfmSaeSt.cnt.status, 0, "auth_status writes");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_status_skipped, CTLFLAG_RD,
    &cywfmSaeSt.cnt.statusSkipped, 0,
    "auth_status writes of a leave skipped, a command still in flight");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, sae_tx_status, CTLFLAG_RD,
    &cywfmSaeSt.cnt.txStatus, 0, "Events 189, the status of a mgmt_frame");

static const char *const cywfmSaeRxName[] = {
	[CYWFM_WL_SAE_RX_QUEUED] = "queued",
	[CYWFM_WL_SAE_RX_NOT_ACTIVE] = "no external authentication in progress",
	[CYWFM_WL_SAE_RX_NO_MATCH] = "no Authentication frame of the access "
	    "point in the data",
	[CYWFM_WL_SAE_RX_TOO_BIG] = "frame over the size limit",
	[CYWFM_WL_SAE_RX_FULL] = "ring full",
};

/* True when the capability is on and mfp is 1: a join may use AKM 8. */
bool
cywfmSaeAllowed(void)
{

	return (atomic_load_acq_int(&cywfmSaeCap) != 0 && cywfmMfp != 0);
}

/* The reason in the refusal of a join with an SAE element. */
const char *
cywfmSaeRefusal(void)
{
	enum cywfmWlSaeGate gate;

	gate = cywfmWlSaeGate(cywfmSae != 0, cywfmMfp != 0,
	    atomic_load_acq_int(&cywfmSaeCap) != 0);
	if (gate == CYWFM_WL_SAE_GATE_ON)
		return ("only AKM 8 is supported");
	return (cywfmWlSaeGateName(gate));
}

/*
 * Enable events 187 to 189 through "event_msgs_ext" (read with the header
 * as input, write "set mask").
 */
static int
cywfmSaeEmxApply(struct cywfmSoftc *sc)
{
	uint8_t in[CYWFM_WL_SAE_EMX_HDR];
	uint8_t ans[CYWFM_WL_SAE_EMX_LEN], out[CYWFM_WL_SAE_EMX_LEN];
	size_t len, inLen, outLen;
	int error;

	(void)cywfmWlSaeEmxGet(in, sizeof(in), &inLen);
	error = cywfmVarGetIn(sc, CYWFM_SAE_VAR_EMX, in, inLen, ans,
	    sizeof(ans), &len);
	if (error == 0 && cywfmWlSaeEmxSet(ans, len, out, sizeof(out),
	    &outLen) != CYWFM_WL_SAE_OK)
		error = EINVAL;
	if (error == 0)
		error = cywfmVarSet(sc, CYWFM_SAE_VAR_EMX, out, outLen);
	return (error);
}

/*
 * At the events stage (cywfmEventMask(), after every write of
 * "event_msgs"): with sae=1 and
 * mfp=1, read "cap" for the word sae_ext, then enable events 187 to 189
 * through "event_msgs_ext".  Any failure leaves the capability off with
 * one line; the stage completes either way.  The first call probes; each
 * later one, with the capability on, applies the extension again, since
 * whether the firmware keeps the bits from 144 up across a write of
 * "event_msgs" is not known.
 */
void
cywfmSaeEventsInit(struct cywfmSoftc *sc)
{
	uint8_t cap[CYWFM_SAE_CAP_LEN];
	enum cywfmWlSaeGate gate;
	size_t len;
	int error;

	if (cywfmSaeProbed) {
		/* event_msgs was written again: the extension may be gone. */
		if (atomic_load_acq_int(&cywfmSaeCap) != 0 &&
		    (error = cywfmSaeEmxApply(sc)) != 0) {
			printf("cywfm: sae: event_msgs_ext not re-applied, "
			    "errno %d, external SAE off\n", error);
			atomic_store_rel_int(&cywfmSaeCap, 0);
		}
		return;
	}
	cywfmSaeProbed = true;
	gate = cywfmWlSaeGate(cywfmSae != 0, cywfmMfp != 0, true);
	if (gate == CYWFM_WL_SAE_GATE_OFF)
		return;
	if (gate == CYWFM_WL_SAE_GATE_NEEDS_MFP) {
		printf("cywfm: sae: %s, external SAE stays off\n",
		    cywfmWlSaeGateName(gate));
		return;
	}
	error = cywfmVarGet(sc, "cap", cap, sizeof(cap), &len);
	if (error != 0) {
		printf("cywfm: sae: cap not readable, errno %d, external SAE "
		    "stays off\n", error);
		return;
	}
	if (!cywfmWlSaeCapHas(cap, len, CYWFM_WL_SAE_CAP_WORD)) {
		printf("cywfm: sae: %s: the firmware offers no external SAE "
		    "(cap has no %s)\n", cywfmWlSaeGateName(
		    CYWFM_WL_SAE_GATE_NO_ROUTE), CYWFM_WL_SAE_CAP_WORD);
		return;
	}
	error = cywfmSaeEmxApply(sc);
	if (error != 0) {
		printf("cywfm: sae: event_msgs_ext refused, errno %d, external "
		    "SAE stays off\n", error);
		return;
	}
	printf("cywfm: event_msgs_ext: events %u-%u on\n",
	    CYWFM_E_EXT_AUTH_REQ, CYWFM_E_EXT_AUTH_TXSTAT);
	atomic_store_rel_int(&cywfmSaeCap, 1);
}

/* A join with AKM 8 was sent (net80211's task): arm the state machine. */
void
cywfmSaeArm(const uint8_t *ssid, size_t ssidLen, const uint8_t *bssid,
    unsigned chan)
{

	mtx_lock(&cywfmSaeMtx);
	cywfmWlSaeArm(&cywfmSaeSt, ssid, ssidLen, bssid, chan);
	mtx_unlock(&cywfmSaeMtx);
}

/* Tell userland a record waits; no lock held. */
static void
cywfmSaePost(if_t ifp, struct cywfmXaNotify *note)
{

	rt_ieee80211msg(ifp, CYWFM_XA_RTM, note, sizeof(*note));
}

/*
 * The debug line of a dropped event 187 or 188: the state it met and the
 * event's own fields, to tell which event the firmware sends outside an
 * exchange (docs/wpa3-sae.md, section 10).  No address: the line may be
 * copied into a report.
 */
static void
cywfmSaeDropLog(const struct cywfmEvQEntry *e, int slot,
    enum cywfmWlSaeState state, const char *why)
{
	struct cywfmWlSaeReq req;
	const char *act;

	act = "frame";
	if (e->ev.type == CYWFM_E_EXT_AUTH_REQ) {
		cywfmWlSaeReqDecode(e->data, e->dataLen, &req);
		act = req.action == CYWFM_XA_ACT_ABORT ? "request abort" :
		    "request start";
	}
	printf("cywfm: sae: event %u (%s) dropped on interface %d in "
	    "state %s: %s; status %u reason %u auth %u flags 0x%x len %zu\n",
	    e->ev.type, act, slot, cywfmWlSaeStateName(state), why,
	    e->ev.status, e->ev.reason, e->ev.authType, e->ev.flags,
	    e->dataLen);
}

/* Events 187, 188 and 189, from the event task, no lock held. */
void
cywfmSaeEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e, int slot)
{
	struct cywfmXaNotify note;
	struct ieee80211vap *vap;
	enum cywfmWlSaeState state;
	enum cywfmWlSaeRx rx;
	bool frame;

	frame = e->ev.type == CYWFM_E_EXT_AUTH_FRAME;
	if (slot != CYWFM_IF_PRIMARY) {
		if (e->ev.type == CYWFM_E_EXT_AUTH_REQ || frame) {
			mtx_lock(&cywfmSaeMtx);
			state = cywfmSaeSt.state;
			cywfmWlSaeDrop(&cywfmSaeSt, frame);
			mtx_unlock(&cywfmSaeMtx);
			if (cywfmDebug)
				cywfmSaeDropLog(e, slot, state,
				    "not the primary interface");
		}
		return;
	}
	mtx_lock(&cywfmSaeMtx);
	state = cywfmSaeSt.state;
	switch (e->ev.type) {
	case CYWFM_E_EXT_AUTH_REQ:
		rx = cywfmWlSaeOnRequest(&cywfmSaeSt, e->ev.addr, e->data,
		    e->dataLen, &note);
		break;
	case CYWFM_E_EXT_AUTH_FRAME:
		rx = cywfmWlSaeOnFrame(&cywfmSaeSt, e->data, e->dataLen,
		    &note);
		break;
	default:
		cywfmSaeSt.cnt.txStatus++;
		mtx_unlock(&cywfmSaeMtx);
		if (cywfmDebug)
			printf("cywfm: sae: mgmt_frame transmit status %u\n",
			    e->ev.status);
		return;
	}
	mtx_unlock(&cywfmSaeMtx);
	if (rx != CYWFM_WL_SAE_RX_QUEUED) {
		if (cywfmDebug)
			cywfmSaeDropLog(e, slot, state, cywfmSaeRxName[rx]);
		return;
	}
	vap = cywfmWlVapHold(sc);
	if (vap != NULL && vap->iv_opmode == IEEE80211_M_STA)
		cywfmSaePost(vap->iv_ifp, &note);
	cywfmWlVapRelease(sc);
}

/*
 * The vap leaves AUTH or any joined state (cywfmAssocNewState(), net80211's
 * task, before the DISASSOC, no lock held).  In ACTIVE: LEAVING, wait for
 * a command in flight (at most ctl_timeout_ms and a little more), then
 * auth_status "fail", IDLE, and an abort record for userland.  A command
 * still in flight after the deadline skips the write (counted in
 * sae_status_skipped).  A refused write is logged and the leave goes on.
 * Any other state just ends.
 */
void
cywfmSaeLeave(struct cywfmSoftc *sc, if_t ifp)
{
	uint8_t buf[CYWFM_WL_SAE_ASTAT_LEN], bssid[CYWFM_XA_ADDR_LEN];
	uint8_t ssid[CYWFM_XA_SSID_MAX];
	struct cywfmXaNotify note;
	sbintime_t deadline, now;
	size_t len = 0, ssidLen;
	bool queued, busy;
	int error;

	mtx_lock(&cywfmSaeMtx);
	if (!cywfmWlSaeLeaveBegin(&cywfmSaeSt)) {
		mtx_unlock(&cywfmSaeMtx);
		return;
	}
	deadline = sbinuptime() + SBT_1MS * (cywfmCtlTimeout() +
	    CYWFM_SAE_LEAVE_SLACK_MS);
	while (cywfmSaeSt.inFlight && (now = sbinuptime()) < deadline)
		(void)msleep_sbt(&cywfmSaeSt, &cywfmSaeMtx, 0, "cywfmsae",
		    deadline - now, 0, 0);
	memcpy(bssid, cywfmSaeSt.bssid, sizeof(bssid));
	ssidLen = cywfmSaeSt.ssidLen;
	memcpy(ssid, cywfmSaeSt.ssid, sizeof(ssid));
	busy = cywfmSaeSt.inFlight;
	if (busy)
		cywfmSaeSt.cnt.statusSkipped++;
	mtx_unlock(&cywfmSaeMtx);
	if (busy) {
		/* A write racing a mgmt_frame may halt the firmware. */
		printf("cywfm: sae: leave: command still in flight, "
		    "auth_status skipped\n");
	} else {
		(void)cywfmWlSaeAuthStatus(buf, sizeof(buf), false, bssid,
		    ssid, ssidLen, NULL, &len);
		error = cywfmVarSet(sc, CYWFM_SAE_VAR_STATUS, buf, len);
		if (error != 0)
			printf("cywfm: sae: leave: auth_status fail: "
			    "errno %d\n", error);
		else if (cywfmDebug)
			printf("cywfm: sae: leave: auth_status fail written\n");
	}
	mtx_lock(&cywfmSaeMtx);
	queued = cywfmWlSaeLeaveEnd(&cywfmSaeSt, &note);
	mtx_unlock(&cywfmSaeMtx);
	if (queued)
		cywfmSaePost(ifp, &note);
}

/* The errno of a TX request the checks refused. */
static int
cywfmSaeTxErrno(enum cywfmWlSaeTx res)
{

	switch (res) {
	case CYWFM_WL_SAE_TX_BAD_FRAME:
		return (EINVAL);
	case CYWFM_WL_SAE_TX_BUSY:
		return (EBUSY);
	default:
		return (ENOTCONN);
	}
}

/* CAPS: the version, whether AKM 8 is usable, the body limit. */
static int
cywfmSaeReqCaps(struct ieee80211vap *vap __unused, struct ieee80211req *ireq)
{
	struct cywfmXaCaps caps;

	if (ireq->i_len < sizeof(caps))
		return (EINVAL);
	memset(&caps, 0, sizeof(caps));
	caps.version = CYWFM_XA_VERSION;
	caps.flags = cywfmSaeAllowed() ? CYWFM_XA_CAP_SAE : 0;
	caps.bodyMax = CYWFM_XA_BODY_MAX;
	ireq->i_len = sizeof(caps);
	return (copyout(&caps, ireq->i_data, sizeof(caps)));
}

/*
 * RECV: the oldest record, and its frame.  The buffer is allocated before
 * the lock, the copy out after it; a copyout that fails loses the record.
 * A buffer too small gives EMSGSIZE and keeps the record on the ring;
 * sys_ioctl() copies the request back only on success, so no size comes
 * back: userland sizes the buffer from CAPS (record, header, bodyMax).
 */
static int
cywfmSaeReqRecv(struct ieee80211vap *vap __unused, struct ieee80211req *ireq)
{
	uint8_t *buf;
	size_t need = 0;
	int error;

	error = priv_check(curthread, PRIV_NET80211_VAP_MANAGE);
	if (error != 0)
		return (error);
	buf = malloc(CYWFM_WL_SAE_RECORD_MAX, M_CYWFM, M_WAITOK);
	mtx_lock(&cywfmSaeMtx);
	switch (cywfmWlSaeRecv(&cywfmSaeSt, buf, MIN(ireq->i_len,
	    CYWFM_WL_SAE_RECORD_MAX), &need)) {
	case CYWFM_WL_SAE_RECV_NONE:
		error = ENOENT;
		break;
	case CYWFM_WL_SAE_RECV_SMALL:
		/* i_len is not copied out on an error: it carries no size. */
		error = EMSGSIZE;
		break;
	default:
		error = 0;
		break;
	}
	mtx_unlock(&cywfmSaeMtx);
	if (error == 0) {
		ireq->i_len = (uint16_t)need;
		error = copyout(buf, ireq->i_data, need);
	}
	free(buf, M_CYWFM);
	return (error);
}

/*
 * The "mgmt_frame" write of a TX request: the request (name, NUL, value)
 * on the heap, since it is longer than cywfmVarSet() takes.
 */
static int
cywfmSaeTxWrite(struct ieee80211vap *vap, const uint8_t *frame, size_t len,
    unsigned chan, const uint8_t *bssid, uint16_t packetId)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	uint8_t *req;
	size_t valLen;
	int32_t status;
	int error;

	req = malloc(CYWFM_SAE_MGMT_REQ_MAX, M_CYWFM, M_WAITOK);
	memcpy(req, CYWFM_SAE_VAR_MGMT, sizeof(CYWFM_SAE_VAR_MGMT));
	if (cywfmWlSaeMgmtFrame(req + sizeof(CYWFM_SAE_VAR_MGMT),
	    CYWFM_SAE_MGMT_REQ_MAX - sizeof(CYWFM_SAE_VAR_MGMT), frame, len,
	    bssid, chan, packetId, &valLen) != CYWFM_WL_SAE_OK) {
		free(req, M_CYWFM);
		return (EINVAL);
	}
	valLen += sizeof(CYWFM_SAE_VAR_MGMT);
	status = 0;
	error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_SET_VAR, true, req, valLen,
	    valLen, NULL, 0, NULL, &status);
	free(req, M_CYWFM);
	if (error != 0)
		printf("cywfm: sae: mgmt_frame refused: firmware status %d, "
		    "errno %d\n", status, error);
	return (error);
}

/* TX: one Authentication frame to the firmware (checks in cywfm_wlsae.c). */
static int
cywfmSaeReqTx(struct ieee80211vap *vap, struct ieee80211req *ireq)
{
	uint8_t *frame, bssid[CYWFM_XA_ADDR_LEN];
	enum cywfmWlSaeTx res;
	unsigned chan;
	uint16_t packetId;
	size_t len = ireq->i_len;
	int error;

	error = priv_check(curthread, PRIV_NET80211_VAP_MANAGE);
	if (error != 0)
		return (error);
	if (len > CYWFM_XA_FRAME_MAX) {
		mtx_lock(&cywfmSaeMtx);
		cywfmSaeSt.cnt.txRefused++;
		mtx_unlock(&cywfmSaeMtx);
		return (EINVAL);
	}
	frame = malloc(CYWFM_XA_FRAME_MAX, M_CYWFM, M_WAITOK);
	error = copyin(ireq->i_data, frame, len);
	if (error != 0) {
		free(frame, M_CYWFM);
		return (error);
	}
	mtx_lock(&cywfmSaeMtx);
	res = cywfmWlSaeTxBegin(&cywfmSaeSt, cywfmCountryWritten(), frame, len,
	    &chan, bssid);
	packetId = (uint16_t)cywfmSaeSt.cnt.tx;
	mtx_unlock(&cywfmSaeMtx);
	if (res != CYWFM_WL_SAE_TX_OK) {
		free(frame, M_CYWFM);
		return (cywfmSaeTxErrno(res));
	}
	error = cywfmSaeTxWrite(vap, frame, len, chan, bssid, packetId);
	free(frame, M_CYWFM);
	mtx_lock(&cywfmSaeMtx);
	cywfmWlSaeTxEnd(&cywfmSaeSt);
	wakeup(&cywfmSaeSt);
	mtx_unlock(&cywfmSaeMtx);
	return (error);
}

/* STATUS: the verdict of the SAE exchange, as "auth_status". */
static int
cywfmSaeReqStatus(struct ieee80211vap *vap, struct ieee80211req *ireq)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	struct cywfmXaStatus st;
	uint8_t buf[CYWFM_WL_SAE_ASTAT_LEN];
	size_t len = 0;
	int error;

	error = priv_check(curthread, PRIV_NET80211_VAP_MANAGE);
	if (error != 0)
		return (error);
	if (ireq->i_len != sizeof(st))
		return (EINVAL);
	error = copyin(ireq->i_data, &st, sizeof(st));
	if (error == 0 && st.version != CYWFM_XA_VERSION)
		error = EINVAL;
	if (error != 0)
		goto out;
	mtx_lock(&cywfmSaeMtx);
	switch (cywfmWlSaeStatusBegin(&cywfmSaeSt, &st, buf, sizeof(buf),
	    &len)) {
	case CYWFM_WL_SAE_ST_OK:
		error = 0;
		break;
	case CYWFM_WL_SAE_ST_BUSY:
		error = EBUSY;
		break;
	case CYWFM_WL_SAE_ST_NOT_ACTIVE:
		error = ENOTCONN;
		break;
	default:
		error = EINVAL;
		break;
	}
	mtx_unlock(&cywfmSaeMtx);
	if (error != 0)
		goto out;
	error = cywfmVarSet(sc, CYWFM_SAE_VAR_STATUS, buf, len);
	if (error != 0)
		printf("cywfm: sae: auth_status refused, errno %d\n", error);
	mtx_lock(&cywfmSaeMtx);
	cywfmWlSaeStatusEnd(&cywfmSaeSt, st.status == 0, error);
	wakeup(&cywfmSaeSt);
	mtx_unlock(&cywfmSaeMtx);
out:
	explicit_bzero(&st, sizeof(st));	/* the PMKID */
	explicit_bzero(buf, sizeof(buf));
	return (error);
}

/* The private requests; moving to numbers agreed in net80211 changes this. */
static const struct {
	u_long		cmd;
	uint16_t	type;
	int		(*handler)(struct ieee80211vap *,
			    struct ieee80211req *);
} cywfmSaeReqs[] = {
	{ SIOCG80211, CYWFM_XA_IOC_CAPS, cywfmSaeReqCaps },
	{ SIOCG80211, CYWFM_XA_IOC_RECV, cywfmSaeReqRecv },
	{ SIOCS80211, CYWFM_XA_IOC_TX, cywfmSaeReqTx },
	{ SIOCS80211, CYWFM_XA_IOC_STATUS, cywfmSaeReqStatus },
};

/*
 * The ioctl wrapper's hook (cywfmKeysIoctl(), inside the vap gate, no
 * driver lock held): true when the request was one of ours, with the
 * result in *error.  With hw.cywfm.sae=0 none is: net80211 refuses the
 * number with EINVAL, as before.  Station vap, primary interface only.
 * Without the capability CAPS answers no flags, the rest EOPNOTSUPP.
 */
bool
cywfmSaeIoctl(struct ieee80211vap *vap, u_long cmd, struct ieee80211req *ireq,
    int slot, int *error)
{
	size_t i;

	if (cywfmSae == 0)
		return (false);
	for (i = 0; i < nitems(cywfmSaeReqs); i++) {
		if (cywfmSaeReqs[i].cmd != cmd ||
		    cywfmSaeReqs[i].type != ireq->i_type)
			continue;
		if (vap->iv_opmode != IEEE80211_M_STA ||
		    slot != CYWFM_IF_PRIMARY ||
		    (cywfmSaeReqs[i].type != CYWFM_XA_IOC_CAPS &&
		    atomic_load_acq_int(&cywfmSaeCap) == 0))
			*error = EOPNOTSUPP;
		else
			*error = cywfmSaeReqs[i].handler(vap, ireq);
		return (true);
	}
	return (false);
}

/* cywfmStaticsReset(): the start of a load. */
void
cywfmSaeReset(void)
{

	mtx_lock(&cywfmSaeMtx);
	cywfmWlSaeReset(&cywfmSaeSt);
	mtx_unlock(&cywfmSaeMtx);
	cywfmSaeProbed = false;
	atomic_store_rel_int(&cywfmSaeCap, 0);
}

/*
 * cywfmStop(), after cywfmWlDetach(): neither an event nor a request can
 * reach the state any more (the event task ended, the vap delete closed
 * the ioctl gate).  Clears the state and the ring; sends no command.
 */
void
cywfmSaeStop(void)
{

	mtx_lock(&cywfmSaeMtx);
	explicit_bzero(&cywfmSaeSt, sizeof(cywfmSaeSt));
	mtx_unlock(&cywfmSaeMtx);
	cywfmSaeProbed = false;
	atomic_store_rel_int(&cywfmSaeCap, 0);
}
