/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: net80211 scans run by the firmware (iteration 9b; replaces the
 * hw.cywfm.scan sysctl of iteration 7).
 *
 * The pattern of ipw(4): the firmware scans every channel at once.
 * The first ic_scan_curchan of a scan brings the radio up and sends one
 * escan (cywfm_event.c) for the SSID of the request, or any network,
 * active unless net80211 asks for a passive scan; it arms no timer, so
 * net80211 stays on that first channel until the end.  Sending from
 * ic_scan_curchan, not ic_scan_start, keeps every result: net80211
 * discards results until the first ic_scan_curchan has returned.
 *
 * Each ESCAN_RESULT event of this scan (same sync ID) is checked and
 * turned into a probe response (cywfm_wlscan.c), parsed by net80211's
 * own ieee80211_parse_beacon() and added to the scan cache with
 * ieee80211_add_scan(); a refused record is counted
 * (hw.cywfm.scan_refused), events of an older scan too
 * (hw.cywfm.scan_stale).  The event that ends the scan ends the
 * net80211 scan (ieee80211_scan_done()).  A scan net80211 stops early
 * (ic_scan_end while the firmware scans: interface down, vap removed,
 * scan cancelled) aborts the firmware scan; a firmware scan that has not
 * ended after CYWFM_SCAN_TIMEOUT_MS is aborted and ended.
 *
 * sc->scanBusy holds the scan number of its owner (0: free) from the
 * request to the first of: end event, abort, timeout; the number is put
 * in with the flag, before sc->scanSyncId counts it.  Whoever moves it to
 * 0 (atomically, from the number it read) does the cleanup, and only for
 * the scan whose number it holds: an end event of another scan
 * (cywfmWlScanOwns()) or the timeout armed for another scan
 * (cywfmScanTimeoutId, cywfmWlScanTimeoutOwns()) leaves it alone.
 * The 32-bit scan number would reach 0 only after 2^32 scans; that wrap
 * is not handled.
 *
 * Scans during a join: the firmware refuses a scan while a join runs, and
 * net80211 restarts its scan at once after each refusal.  The join cancels
 * net80211's scan at its start (cywfmScanJoinStart(), called by
 * cywfmAssocNewState() before the join's commands) and
 * cywfmScanCurchan() cancels every scan asked for while the join runs
 * (cywfmAssocJoinRuns(), rule cywfmWlScanGo() in cywfm_wlscan.c), without
 * a command or a scan number; hw.cywfm.scan_join_cancels counts the
 * requests (net80211 keeps its own cancel flag private, so a repeated
 * request counts again).  A
 * cancelled scan is not restarted (ieee80211_scan_sw.c).  The counter has
 * one writer, net80211's task thread.
 *
 * The probe burst (hw.cywfm.join_seq_burst, cywfm_wlburst.h) is a scan
 * of the driver's own, not net80211's: cywfmScanBurst(), called by the
 * first join after a load in net80211's task before its "join" command,
 * sends one escan on the join's channel with a random probe count and
 * waits for its end, polling, no lock held across the pause.  Its scan
 * number (cywfmScanBurstId, the marker) tells its events apart: its
 * results go nowhere (net80211 hears of no scan), its end only sets
 * cywfmScanBurstEnded for the waiting join.  net80211 cannot start a
 * scan meanwhile: its scan and state tasks share one taskqueue thread,
 * which the waiting join holds; the scan timeout and ic_scan_end leave
 * a burst alone.  A wait that ends without the end event (bound, or the
 * interface gone) moves scanBusy to 0 itself and stops the firmware
 * scan; the join then goes out as with the switch off.  Down, destroy
 * and unload are queued behind the join in that taskqueue, or close the
 * event queue (unload), which ends the wait at the next poll.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <sys/time.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_input.h>

#include "cywfm_bcdc.h"
#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlburst.h"
#include "cywfm_wlscan.h"

#define	CYWFM_SCAN_TIMEOUT_MS	10000

static struct timeout_task cywfmScanTimeout;
/* The scan number the timeout is armed for; written before it is armed. */
static volatile u_int cywfmScanTimeoutId;
/*
 * The marker: the scan number (sc->scanSyncId) of the last burst, 0:
 * none since attach.  Written by the burst before its escan goes out,
 * read by the event task and the scan timeout.
 */
static volatile u_int cywfmScanBurstId;
static volatile u_int cywfmScanBurstEnded;	/* its end event came */
/* Written only by the burst, in net80211's task. */
static u_int cywfmScanBursts;
static u_int cywfmScanBurstProbes;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scans, CTLFLAG_RD, &cywfmSc.scanSyncId, 0,
    "Scan numbers taken: escan requests made, refused ones and probe bursts "
    "included");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_join_cancels, CTLFLAG_RD,
    &cywfmSc.scanJoinCancels, 0,
    "Cancel requests for a net80211 scan of the joining vap, made because a "
    "firmware join ran");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_results, CTLFLAG_RD,
    &cywfmSc.scanResults, 0, "Networks added by the last scan");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_refused, CTLFLAG_RD,
    &cywfmSc.scanRefused, 0, "Scan results refused by the checks");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_stale, CTLFLAG_RD, &cywfmSc.scanStale,
    0, "Scan results of an earlier scan");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_noise_odd, CTLFLAG_RD,
    &cywfmSc.scanNoiseOdd, 0,
    "Scan records with a noise floor above -40 dBm, counted since attach");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_seq_bursts, CTLFLAG_RD,
    &cywfmScanBursts, 0,
    "Probe bursts sent before a first join since attach (join_seq_burst)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_seq_burst_probes, CTLFLAG_RD,
    &cywfmScanBurstProbes, 0, "Probe requests the last burst asked for");

/* The scan number owner is the probe burst's (0 is no scan). */
static bool
cywfmScanIsBurstId(u_int owner)
{

	return (owner != 0 && atomic_load_acq_int(&cywfmScanBurstId) == owner);
}

static void
cywfmScanAbort(struct cywfmSoftc *sc)
{
	uint8_t params[CYWFM_SCAN_ABORT_LEN];
	int32_t status;
	size_t len;
	int error;

	(void)cywfmEventScanAbortParams(params, sizeof(params), &len);
	error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_SCAN, true, params, len, len,
	    NULL, 0, NULL, &status);
	if (error != 0)
		printf("cywfm: scan %u abort: firmware status %d, errno %d\n",
		    sc->scanSyncId, status, error);
}

/* End the net80211 scan of the vap, if there still is one. */
static void
cywfmScanFinish(struct cywfmSoftc *sc)
{
	struct ieee80211vap *vap;

	vap = cywfmWlVapHold(sc);
	if (vap != NULL)
		ieee80211_scan_done(vap);
	cywfmWlVapRelease(sc);
}

static void
cywfmScanTimedOut(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	u_int owner;

	/* A late timeout of an earlier scan: its owner ended it already. */
	owner = atomic_load_acq_int(&sc->scanBusy);
	if (!cywfmWlScanTimeoutOwns(owner,
	    atomic_load_acq_int(&cywfmScanTimeoutId)) ||
	    atomic_cmpset_int(&sc->scanBusy, owner, 0) == 0)
		return;
	printf("cywfm: scan %u: no end after %d ms, stopped\n",
	    sc->scanSyncId, CYWFM_SCAN_TIMEOUT_MS);
	cywfmScanAbort(sc);
	cywfmScanFinish(sc);
}

static void
cywfmScanStart(struct ieee80211com *ic __unused)
{
	/* The request goes out from the first ic_scan_curchan. */
}

/*
 * Single task thread: this and cywfmScanBurstRun() both run in
 * net80211's scan/state taskqueue thread, one after the other, so
 * sc->scanSyncId and sc->scanResults have one writer; the flag's
 * cmpset only settles the race with the event task and the timeout.
 */
static void
cywfmScanCurchan(struct ieee80211_scan_state *ss,
    unsigned long maxdwell __unused)
{
	struct cywfmSoftc *sc = ss->ss_ic->ic_softc;
	uint8_t params[CYWFM_ESCAN_PARAMS_LEN];
	struct cywfmEventScanReq req;
	size_t len;
	u_int id;
	int error;

	switch (cywfmWlScanGo(cywfmAssocJoinRuns(),
	    atomic_load_acq_int(&sc->scanBusy))) {
	case CYWFM_WL_SCAN_CANCEL:
		/*
		 * A join runs and the firmware would refuse the escan: no
		 * command, no scan number, no log.  The com lock is dropped
		 * here; the scan task ends the scan without a restart.
		 */
		sc->scanJoinCancels++;
		ieee80211_cancel_scan(ss->ss_vap);
		return;
	case CYWFM_WL_SCAN_SENT:
		return;			/* this scan was sent already */
	case CYWFM_WL_SCAN_SEND:
		break;
	}
	id = sc->scanSyncId + 1;
	if (atomic_cmpset_int(&sc->scanBusy, 0, id) == 0)
		return;			/* taken meanwhile */
	memset(&req, 0, sizeof(req));
	if (ss->ss_nssid > 0) {
		req.ssid = ss->ss_ssid[0].ssid;
		req.ssidLen = (size_t)ss->ss_ssid[0].len;
	}
	req.passive = (ss->ss_flags & IEEE80211_SCAN_ACTIVE) == 0;
	sc->scanSyncId++;
	sc->scanResults = 0;
	error = cywfmEventEscanParams(params, sizeof(params),
	    (uint16_t)sc->scanSyncId, &req, &len) == CYWFM_EVENT_OK ? 0 :
	    EINVAL;
	if (error == 0)
		error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_UP, 1);
	if (error == 0)
		error = cywfmVarSet(sc, "escan", params, len);
	if (error != 0) {
		/*
		 * Ended already by the event task (an unreadable end event
		 * for this scan): it called ieee80211_scan_done().
		 */
		if (atomic_cmpset_int(&sc->scanBusy, id, 0) == 0)
			return;
		printf("cywfm: scan %u not started: errno %d\n", id, error);
		ieee80211_scan_done(ss->ss_vap);
		return;
	}
	atomic_store_rel_int(&cywfmScanTimeoutId, sc->scanSyncId);
	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmScanTimeout,
	    MAX(1, CYWFM_SCAN_TIMEOUT_MS * hz / 1000));
	if (cywfmDebug)
		printf("cywfm: scan %u started%s\n", sc->scanSyncId,
		    req.ssidLen > 0 ? " for one SSID" : "");
}

static void
cywfmScanMindwell(struct ieee80211_scan_state *ss __unused)
{
	/* The firmware decides when a channel is done. */
}

/* net80211 ends the scan: stop the firmware if it still scans. */
static void
cywfmScanEnd(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;
	u_int owner;

	/* The burst is not net80211's to stop. */
	owner = atomic_load_acq_int(&sc->scanBusy);
	if (owner == 0 || cywfmScanIsBurstId(owner) ||
	    atomic_cmpset_int(&sc->scanBusy, owner, 0) == 0)
		return;
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmScanTimeout,
	    NULL);
	cywfmScanAbort(sc);
}

/*
 * The join starts (cywfmAssocNewState(), net80211's task, com lock dropped):
 * end the firmware scan the driver owns, then cancel net80211's, which a
 * move to AUTH from outside does not end by itself.  A cancelled scan is not
 * restarted.  A probe burst is left alone (cywfmScanEnd()).
 */
void
cywfmScanJoinStart(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct cywfmSoftc *sc = ic->ic_softc;
	bool scanning;

	/* net80211 keeps the cancel flag of its scan private: ss_vap only. */
	IEEE80211_LOCK(ic);
	scanning = (ic->ic_flags & IEEE80211_F_SCAN) != 0 &&
	    ic->ic_scan != NULL && ic->ic_scan->ss_vap == vap;
	IEEE80211_UNLOCK(ic);
	cywfmScanEnd(ic);
	ieee80211_cancel_scan(vap);
	if (scanning)
		sc->scanJoinCancels++;
}

/* The channel of the com a record names, or NULL. */
static struct ieee80211_channel *
cywfmScanChannel(struct ieee80211com *ic, const struct cywfmWlBss *bss)
{
	struct ieee80211_channel *c;

	if (bss->band == CYWFM_WL_BAND_5G)
		return (ieee80211_find_channel_byieee(ic, bss->chan,
		    IEEE80211_CHAN_A));
	c = ieee80211_find_channel_byieee(ic, bss->chan, IEEE80211_CHAN_G);
	return (c != NULL ? c : ieee80211_find_channel_byieee(ic, bss->chan,
	    IEEE80211_CHAN_B));
}

/* One checked record into the scan cache of the vap. */
static void
cywfmScanAdd(struct cywfmSoftc *sc, const uint8_t *data,
    const struct cywfmWlBss *bss)
{
	struct ieee80211_scanparams sp;
	struct ieee80211_channel *chan;
	struct ieee80211vap *vap;
	struct mbuf *m;
	size_t size, len;
	int rssi, nf;

	vap = cywfmWlVapHold(sc);
	if (vap == NULL || (vap->iv_ic->ic_flags & IEEE80211_F_SCAN) == 0)
		goto out;		/* nobody scans any more */
	/* A monitor vap keeps no scan table of the firmware's. */
	if (vap->iv_opmode == IEEE80211_M_MONITOR)
		goto out;
	chan = cywfmScanChannel(vap->iv_ic, bss);
	size = CYWFM_WL_FRAME_FIXED + bss->ieLen;
	m = chan != NULL ? m_get2(size, M_NOWAIT, MT_DATA, M_PKTHDR) : NULL;
	if (m == NULL ||
	    cywfmWlFrame(bss, data, mtod(m, uint8_t *), size, &len) !=
	    CYWFM_WL_OK) {
		sc->scanRefused++;
		if (cywfmDebug)
			printf("cywfm: scan result %6D refused: %s, channel "
			    "%u, capability 0x%04x, %zu bytes of elements\n",
			    bss->bssid, ":", chan == NULL ? "no channel" :
			    m == NULL ? "no mbuf" : "frame not built", bss->chan, bss->capinfo,
			    bss->ieLen);
		goto out_m;
	}
	m->m_len = m->m_pkthdr.len = len;
	if (ieee80211_parse_beacon(vap->iv_bss, m, chan, &sp) != 0) {
		sc->scanRefused++;
		if (cywfmDebug)
			printf("cywfm: scan result %6D refused: net80211 "
			    "parse status 0x%x, channel %u, capability "
			    "0x%04x, %zu bytes of elements\n", bss->bssid,
			    ":", sp.status, bss->chan, bss->capinfo,
			    bss->ieLen);
		goto out_m;
	}
	cywfmWlSignal(bss->rssi, bss->noise, &rssi, &nf);
	if (cywfmWlNoiseOdd(bss->noise))
		sc->scanNoiseOdd++;	/* the event task is the one writer */
	ieee80211_add_scan(vap, chan, &sp, mtod(m, struct ieee80211_frame *),
	    IEEE80211_FC0_SUBTYPE_PROBE_RESP, rssi, nf);
	sc->scanResults++;
	if (cywfmDebug)
		printf("cywfm: scan result %6D, channel %u, %d dBm, "
		    "raw_rssi %d raw_noise %d net80211_rssi %d net80211_nf %d\n",
		    bss->bssid, ":", bss->chan, bss->rssi, bss->rssi,
		    bss->noise, rssi, nf);
out_m:
	m_freem(m);
out:
	cywfmWlVapRelease(sc);
}

/* From the event task: an ESCAN_RESULT event, len bytes of data. */
void
cywfmScanEvent(struct cywfmSoftc *sc, const struct cywfmEvent *ev,
    const uint8_t *data, size_t len)
{
	enum cywfmWlResult res;
	struct cywfmWlBss bss;
	uint16_t sync = 0, count = 0;
	u_int owner;

	res = cywfmWlEscan(data, len, &sync, &count, &bss);
	if (res != CYWFM_WL_OK) {
		sc->scanRefused++;
		if (cywfmDebug)
			printf("cywfm: scan result of %zu bytes refused: %s\n",
			    len, cywfmWlResultName(res));
		if (ev->status == CYWFM_E_STATUS_PARTIAL)
			return;
	} else if (sync != (uint16_t)sc->scanSyncId) {
		sc->scanStale++;
		return;
	} else if (ev->status == CYWFM_E_STATUS_PARTIAL) {
		/* The burst's results are not net80211's. */
		if (count == 1 && !cywfmScanIsBurstId(sc->scanSyncId))
			cywfmScanAdd(sc, data, &bss);
		return;
	}
	/* The end of the scan, whatever the reason. */
	owner = atomic_load_acq_int(&sc->scanBusy);
	if (owner == 0)
		return;			/* aborted or timed out already */
	if (!cywfmWlScanOwns(owner, res == CYWFM_WL_OK, sync)) {
		sc->scanStale++;	/* the end of a scan that is over */
		return;
	}
	if (atomic_cmpset_int(&sc->scanBusy, owner, 0) == 0)
		return;			/* aborted or timed out meanwhile */
	if (cywfmScanIsBurstId(owner)) {
		/* No round for net80211: the waiting join goes on. */
		atomic_store_rel_int(&cywfmScanBurstEnded, 1);
		return;
	}
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmScanTimeout,
	    NULL);
	if (cywfmDebug || ev->status != CYWFM_E_STATUS_SUCCESS)
		printf("cywfm: scan %u ended: status %u (%s), %u networks\n",
		    sc->scanSyncId, ev->status,
		    cywfmEventStatusName(ev->status), sc->scanResults);
	cywfmScanFinish(sc);
}

/*
 * While a burst waits: the module unloads (the event queue is closed,
 * no end event can come), the station vap is gone (destroy) or its
 * interface is down.  Takes sc->evMtx, then cywfmWlSx, one at a time.
 */
static bool
cywfmScanBurstGone(struct cywfmSoftc *sc)
{
	struct ieee80211vap *vap;
	bool gone;

	mtx_lock(&sc->evMtx);
	gone = !sc->evOpen;
	mtx_unlock(&sc->evMtx);
	vap = cywfmWlVapHold(sc);
	gone = gone || vap == NULL || (if_getflags(vap->iv_ifp) & IFF_UP) == 0;
	cywfmWlVapRelease(sc);
	return (gone);
}

/* Send the burst of plan on the join's channel; its wait's last step. */
static enum cywfmWlBurst
cywfmScanBurstRun(struct cywfmSoftc *sc, const struct cywfmWlJoin *join,
    const struct cywfmWlBurstPlan *plan)
{
	uint8_t params[CYWFM_ESCAN_PARAMS_MAX];
	struct cywfmEventScanReq req;
	enum cywfmWlBurst step;
	sbintime_t start;
	size_t len;
	u_int id, marker;
	int error;

	/*
	 * The marker goes out before the flag is taken, so that no end
	 * event of this scan can find the flag with a marker not yet set;
	 * a refused flag puts the old marker back (the next scan number is
	 * this one).
	 */
	id = sc->scanSyncId + 1;
	marker = atomic_load_acq_int(&cywfmScanBurstId);
	atomic_store_rel_int(&cywfmScanBurstEnded, 0);
	atomic_store_rel_int(&cywfmScanBurstId, id);
	if (atomic_cmpset_rel_int(&sc->scanBusy, 0, id) == 0) {
		atomic_store_rel_int(&cywfmScanBurstId, marker);
		return (CYWFM_WL_BURST_SCAN_BUSY);
	}
	memset(&req, 0, sizeof(req));
	req.ssid = join->ssid;
	req.ssidLen = join->ssidLen;
	req.chanspec = cywfmWlChanspec(join->chan, join->band);
	req.nprobes = plan->probes;
	req.activeMs = plan->activeMs;
	sc->scanSyncId++;
	error = cywfmEventEscanParams(params, sizeof(params),
	    (uint16_t)sc->scanSyncId, &req, &len) == CYWFM_EVENT_OK ? 0 :
	    EINVAL;
	if (error == 0)
		error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_UP, 1);
	if (error == 0)
		error = cywfmVarSet(sc, "escan", params, len);
	if (error != 0) {
		(void)atomic_cmpset_int(&sc->scanBusy, sc->scanSyncId, 0);
		return (CYWFM_WL_BURST_START_FAILED);
	}
	cywfmScanBursts++;
	cywfmScanBurstProbes = plan->probes;
	start = getsbinuptime();
	for (;;) {
		step = cywfmWlBurstStep(
		    atomic_load_acq_int(&cywfmScanBurstEnded) != 0,
		    cywfmScanBurstGone(sc),
		    (uint32_t)sbttoms(getsbinuptime() - start), plan->waitMs);
		if (step != CYWFM_WL_BURST_WAIT)
			break;
		pause_sbt("cywfmsb", SBT_1MS * CYWFM_WL_BURST_POLL_MS, 0, 0);
	}
	/* Whoever moves scanBusy to 0 cleans up: here, an abort. */
	if (cywfmWlBurstAbort(step)) {
		if (atomic_cmpset_int(&sc->scanBusy, sc->scanSyncId, 0) != 0)
			cywfmScanAbort(sc);
		else
			step = CYWFM_WL_BURST_ENDED;	/* its end came first */
	}
	return (step);
}

/*
 * hw.cywfm.join_seq_burst (cywfm_wlburst.h): before the "join" of join,
 * the first since attach when first, a single-channel scan with a
 * random probe count, ended before this returns; at most
 * CYWFM_WL_BURST_WAIT_MAX_MS plus the commands.  The join goes on after
 * every outcome.  net80211's task, no lock held; sleeps.
 */
void
cywfmScanBurst(struct cywfmSoftc *sc, const struct cywfmWlJoin *join,
    bool on, bool first)
{
	struct cywfmWlBurstPlan plan;
	struct cywfmWlBurstIn in;
	enum cywfmWlBurst outcome;
	sbintime_t start;

	memset(&in, 0, sizeof(in));
	in.on = on;
	in.first = first;
	in.scanBusy = atomic_load_acq_int(&sc->scanBusy) != 0;
	in.chan = join->chan;
	in.rnd = arc4random();
	start = getsbinuptime();
	outcome = cywfmWlBurstWant(&in, &plan);
	if (outcome == CYWFM_WL_BURST_GO)
		outcome = cywfmScanBurstRun(sc, join, &plan);
	if (cywfmDebug && cywfmWlBurstLogged(outcome))
		printf("cywfm: join: probe burst %u: %u probes on channel %u, "
		    "%s after %ju ms\n", cywfmScanBursts, plan.probes,
		    join->chan, cywfmWlBurstName(outcome),
		    (uintmax_t)sbttoms(getsbinuptime() - start));
}

void
cywfmScanAttach(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;

	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmScanTimeout, 0,
	    cywfmScanTimedOut, sc);
	sc->scanBusy = 0;
	atomic_store_rel_int(&cywfmScanBurstId, 0);
	atomic_store_rel_int(&cywfmScanBurstEnded, 0);
	atomic_store_rel_int(&cywfmScanTimeoutId, 0);
	cywfmScanBursts = 0;
	cywfmScanBurstProbes = 0;
	ic->ic_scan_start = cywfmScanStart;
	ic->ic_scan_curchan = cywfmScanCurchan;
	ic->ic_scan_mindwell = cywfmScanMindwell;
	ic->ic_scan_end = cywfmScanEnd;
}

/* After ieee80211_ifdetach(): no scan runs any more. */
void
cywfmScanDetach(struct cywfmSoftc *sc)
{

	taskqueue_drain_timeout(taskqueue_thread, &cywfmScanTimeout);
	sc->scanBusy = 0;
}
