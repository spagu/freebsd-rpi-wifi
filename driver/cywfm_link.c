/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: link statistics of the station (iteration 11, T20).
 *
 * net80211 asks for the signal, the noise floor and the transmit rate
 * of the access point in places that hold its locks (ifconfig,
 * wlanstat, the media status); a firmware command sleeps.  So a task
 * on the system task queue reads the values every hw.cywfm.link_ms
 * (default 1000) while the vap is in RUN and keeps them in a cache:
 * GET_RSSI and GET_PHY_NOISE in dBm, GET_RATE in 500 kbit/s and the
 * "chanspec" and "qtxpower" variables.  The two getter hooks of the com
 * (ic_node_getrssi, ic_node_getsignal) answer from the cache for the
 * vap's access point and from net80211's own state for any other node;
 * the rate goes into the node (ni_txrate), which the media status
 * prints.  Signal and noise follow the convention of the scan code
 * (cywfmWlSignal(): half dB above the noise floor, noise in dBm).
 * Leaving RUN empties the cache and stops the task.
 *
 * "qtxpower" is the firmware's own cap (31.5 dBm unless set by hand,
 * run K in docs/hardware.md), not the regulatory limit, which the
 * firmware applies on top from its tables.  It becomes the current
 * channel's ic_maxpower (what the radio may do); `ifconfig wlan0'
 * reports the smaller of that and the channel's regulatory limit
 * (ic_maxregpower, from regdomain.xml through cywfm_country.c), so
 * txpower stays 0 when net80211 has no country.
 *
 * The channel the firmware reports is only compared with the one
 * net80211 took from the scan entry; a difference is logged.  The
 * decoding is in cywfm_wllink.c, tested on the host.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wllink.h"

#define	CYWFM_LINK_MS_MAX	60000

SYSCTL_DECL(_hw_cywfm);
static int cywfmLinkMs = 1000;
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_ms, CTLFLAG_RWTUN, &cywfmLinkMs, 0,
    "Interval of the link statistics read in state RUN, ms (0: off)");

/* Last values; under cywfmLinkMtx, the dBm values also read by sysctl. */
static struct {
	bool	valid;
	int8_t	rssi;		/* half dB above the noise floor */
	int8_t	noise;		/* dBm */
	int	rssiDbm;
	int	noiseDbm;
	int	rate;		/* 500 kbit/s, 0: unknown */
	int	chan;		/* 0: unknown */
	int	txpower;	/* half dBm, 0: unknown */
} cywfmLink;
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_rssi, CTLFLAG_RD, &cywfmLink.rssiDbm, 0,
    "Signal of the access point in dBm (0: not read)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_noise, CTLFLAG_RD,
    &cywfmLink.noiseDbm, 0, "Noise floor in dBm (0: not read)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_rate, CTLFLAG_RD, &cywfmLink.rate, 0,
    "Current rate in 500 kbit/s (0: not read)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_chan, CTLFLAG_RD, &cywfmLink.chan, 0,
    "Channel the firmware reports (0: not read)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, link_txpower, CTLFLAG_RD,
    &cywfmLink.txpower, 0,
    "Transmit power limit of the firmware in half dBm (0: not read)");

static struct mtx cywfmLinkMtx;
static struct timeout_task cywfmLinkTask;
static int8_t (*cywfmLinkNetRssi)(const struct ieee80211_node *);
static void (*cywfmLinkNetSignal)(const struct ieee80211_node *, int8_t *,
    int8_t *);

/* The cached signal for the vap's access point; false for any node. */
static bool
cywfmLinkCached(const struct ieee80211_node *ni, int8_t *rssi, int8_t *noise)
{
	bool ok;

	mtx_lock(&cywfmLinkMtx);
	ok = cywfmLink.valid && ni == ni->ni_vap->iv_bss;
	if (ok) {
		*rssi = cywfmLink.rssi;
		*noise = cywfmLink.noise;
	}
	mtx_unlock(&cywfmLinkMtx);
	return (ok);
}

static int8_t
cywfmLinkGetRssi(const struct ieee80211_node *ni)
{
	int8_t rssi, noise;

	if (cywfmLinkCached(ni, &rssi, &noise))
		return (rssi);
	return (cywfmLinkNetRssi(ni));
}

static void
cywfmLinkGetSignal(const struct ieee80211_node *ni, int8_t *rssi,
    int8_t *noise)
{

	if (!cywfmLinkCached(ni, rssi, noise))
		cywfmLinkNetSignal(ni, rssi, noise);
}

static void
cywfmLinkClear(void)
{

	mtx_lock(&cywfmLinkMtx);
	memset(&cywfmLink, 0, sizeof(cywfmLink));
	mtx_unlock(&cywfmLinkMtx);
}

static void
cywfmLinkArm(int ms)
{

	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmLinkTask,
	    MAX(1, ms * hz / 1000));
}

/* One command with a 32-bit answer. */
static int
cywfmLinkGetWord(struct cywfmSoftc *sc, uint32_t cmd, uint32_t *val)
{
	uint8_t buf[4];
	int32_t status;
	size_t len;
	int error;

	memset(buf, 0, sizeof(buf));
	error = cywfmCtlCall(sc, cmd, false, buf, sizeof(buf), sizeof(buf),
	    buf, sizeof(buf), &len, &status);
	if (error != 0)
		return (error);
	if (len < sizeof(buf))
		return (EIO);
	*val = cywfmBcdcGetLe32(buf);
	return (0);
}

/* Read the five values; what fails or makes no sense stays unknown. */
static void
cywfmLinkRead(struct cywfmSoftc *sc, struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	enum cywfmWlBand band;
	uint32_t raw;
	uint8_t rate = 0;
	unsigned chan = 0;
	int rssiDbm = 0, noiseDbm = 0, rssi, noise, txpower = 0;

	if (cywfmLinkGetWord(sc, CYWFM_BCDC_CMD_GET_RSSI, &raw) != 0 ||
	    !cywfmWlDbm(raw, &rssiDbm))
		rssiDbm = 0;
	if (cywfmLinkGetWord(sc, CYWFM_BCDC_CMD_GET_PHY_NOISE, &raw) != 0 ||
	    !cywfmWlDbm(raw, &noiseDbm))
		noiseDbm = 0;
	if (cywfmLinkGetWord(sc, CYWFM_BCDC_CMD_GET_RATE, &raw) != 0 ||
	    !cywfmWlRate(raw, &rate))
		rate = 0;
	if (cywfmVarGetInt(sc, "chanspec", &raw) != 0 ||
	    cywfmWlChanspecChan(raw, &chan, &band) != CYWFM_WL_OK)
		chan = 0;
	if (cywfmVarGetInt(sc, "qtxpower", &raw) != 0 ||
	    !cywfmWlTxPower(raw, &txpower))
		txpower = 0;
	if (rssiDbm == 0)
		return;			/* not associated for the firmware */
	cywfmWlSignal(rssiDbm, noiseDbm, &rssi, &noise);
	mtx_lock(&cywfmLinkMtx);
	cywfmLink.valid = true;
	cywfmLink.rssi = (int8_t)rssi;
	cywfmLink.noise = (int8_t)noise;
	cywfmLink.rssiDbm = rssiDbm;
	cywfmLink.noiseDbm = noiseDbm;
	cywfmLink.rate = rate;
	cywfmLink.chan = (int)chan;
	cywfmLink.txpower = txpower;
	mtx_unlock(&cywfmLinkMtx);
	/* The node is read by the media status under the com lock. */
	IEEE80211_LOCK(ic);
	if (vap->iv_state == IEEE80211_S_RUN) {
		if (rate != 0)
			ieee80211_node_set_txrate_dot11rate(vap->iv_bss, rate);
		if (txpower != 0 && ic->ic_curchan != NULL &&
		    ic->ic_curchan != IEEE80211_CHAN_ANYC)
			ic->ic_curchan->ic_maxpower = (int8_t)txpower;
		if (chan != 0 && vap->iv_bss->ni_chan != IEEE80211_CHAN_ANYC &&
		    ieee80211_chan2ieee(ic, vap->iv_bss->ni_chan) != chan &&
		    cywfmDebug)
			printf("cywfm: link: firmware on channel %u, net80211 "
			    "on %d\n", chan,
			    ieee80211_chan2ieee(ic, vap->iv_bss->ni_chan));
	}
	IEEE80211_UNLOCK(ic);
}

/* From the task queue: read, then again after the interval. */
static void
cywfmLinkTick(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct ieee80211vap *vap;

	vap = cywfmWlVapHold(sc);
	if (vap != NULL && vap->iv_state == IEEE80211_S_RUN &&
	    cywfmLinkMs > 0) {
		cywfmLinkRead(sc, vap);
		cywfmLinkArm(MIN(cywfmLinkMs, CYWFM_LINK_MS_MAX));
	}
	cywfmWlVapRelease(sc);
}

/*
 * From iv_newstate, with the com lock held (nothing here sleeps):
 * entering RUN starts the reads, leaving it ends them.
 */
void
cywfmLinkNewState(struct ieee80211vap *vap, int nstate)
{

	if (nstate == IEEE80211_S_RUN) {
		if (vap->iv_state != IEEE80211_S_RUN && cywfmLinkMs > 0)
			cywfmLinkArm(MIN(cywfmLinkMs, CYWFM_LINK_MS_MAX));
		return;
	}
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmLinkTask,
	    NULL);
	cywfmLinkClear();
}

/* After ieee80211_ifattach(), which sets the net80211 hooks. */
void
cywfmLinkAttach(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;

	mtx_init(&cywfmLinkMtx, "cywfm link", NULL, MTX_DEF);
	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmLinkTask, 0,
	    cywfmLinkTick, sc);
	cywfmLinkNetRssi = ic->ic_node_getrssi;
	cywfmLinkNetSignal = ic->ic_node_getsignal;
	ic->ic_node_getrssi = cywfmLinkGetRssi;
	ic->ic_node_getsignal = cywfmLinkGetSignal;
	cywfmLinkClear();
}

/* After ieee80211_ifdetach(): no vap, so no task re-arms itself. */
void
cywfmLinkDetach(struct cywfmSoftc *sc __unused)
{

	taskqueue_drain_timeout(taskqueue_thread, &cywfmLinkTask);
	mtx_destroy(&cywfmLinkMtx);
}
