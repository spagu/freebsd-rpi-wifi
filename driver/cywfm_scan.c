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
 * sc->scanBusy is 1 from the request to the first of: end event, abort,
 * timeout; whoever moves it to 0 (atomically) does the cleanup.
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
#include "cywfm_wlscan.h"

#define	CYWFM_SCAN_TIMEOUT_MS	10000

static struct timeout_task cywfmScanTimeout;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scans, CTLFLAG_RD, &cywfmSc.scanSyncId, 0,
    "Scans sent to the firmware");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_results, CTLFLAG_RD,
    &cywfmSc.scanResults, 0, "Networks added by the last scan");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_refused, CTLFLAG_RD,
    &cywfmSc.scanRefused, 0, "Scan results refused by the checks");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, scan_stale, CTLFLAG_RD, &cywfmSc.scanStale,
    0, "Scan results of an earlier scan");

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

	if (atomic_cmpset_int(&sc->scanBusy, 1, 0) == 0)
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

static void
cywfmScanCurchan(struct ieee80211_scan_state *ss,
    unsigned long maxdwell __unused)
{
	struct cywfmSoftc *sc = ss->ss_ic->ic_softc;
	uint8_t params[CYWFM_ESCAN_PARAMS_LEN];
	const uint8_t *ssid = NULL;
	size_t len, ssidLen = 0;
	int error;

	if (atomic_cmpset_int(&sc->scanBusy, 0, 1) == 0)
		return;			/* this scan was sent already */
	if (ss->ss_nssid > 0) {
		ssid = ss->ss_ssid[0].ssid;
		ssidLen = (size_t)ss->ss_ssid[0].len;
	}
	sc->scanSyncId++;
	sc->scanResults = 0;
	error = cywfmEventEscanParams(params, sizeof(params),
	    (uint16_t)sc->scanSyncId, ssid, ssidLen,
	    (ss->ss_flags & IEEE80211_SCAN_ACTIVE) == 0, &len) ==
	    CYWFM_EVENT_OK ? 0 : EINVAL;
	if (error == 0)
		error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_UP, 1);
	if (error == 0)
		error = cywfmVarSet(sc, "escan", params, len);
	if (error != 0) {
		atomic_store_rel_int(&sc->scanBusy, 0);
		printf("cywfm: scan %u not started: errno %d\n",
		    sc->scanSyncId, error);
		ieee80211_scan_done(ss->ss_vap);
		return;
	}
	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmScanTimeout,
	    MAX(1, CYWFM_SCAN_TIMEOUT_MS * hz / 1000));
	if (cywfmDebug)
		printf("cywfm: scan %u started%s\n", sc->scanSyncId,
		    ssidLen > 0 ? " for one SSID" : "");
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

	if (atomic_cmpset_int(&sc->scanBusy, 1, 0) == 0)
		return;
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmScanTimeout,
	    NULL);
	cywfmScanAbort(sc);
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
	/* T64d: a monitor vap keeps no scan table of the firmware's. */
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
	ieee80211_add_scan(vap, chan, &sp, mtod(m, struct ieee80211_frame *),
	    IEEE80211_FC0_SUBTYPE_PROBE_RESP, rssi, nf);
	sc->scanResults++;
	if (cywfmDebug)
		printf("cywfm: scan result %6D, channel %u, %d dBm\n",
		    bss->bssid, ":", bss->chan, bss->rssi);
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
		if (count == 1)
			cywfmScanAdd(sc, data, &bss);
		return;
	}
	/* The end of the scan, whatever the reason. */
	if (atomic_cmpset_int(&sc->scanBusy, 1, 0) == 0)
		return;			/* aborted or timed out already */
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmScanTimeout,
	    NULL);
	if (cywfmDebug || ev->status != CYWFM_E_STATUS_SUCCESS)
		printf("cywfm: scan %u ended: status %u (%s), %u networks\n",
		    sc->scanSyncId, ev->status,
		    cywfmEventStatusName(ev->status), sc->scanResults);
	cywfmScanFinish(sc);
}

void
cywfmScanAttach(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;

	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmScanTimeout, 0,
	    cywfmScanTimedOut, sc);
	sc->scanBusy = 0;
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
