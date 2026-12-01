/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: association run by the firmware (iteration 10, T19; replaces
 * the hw.cywfm.join sysctl of iteration 8).
 *
 * net80211 picks the network (wpa_supplicant's MLME_ASSOC, or its own
 * choice after `ifconfig wlan0 ssid ...`) and moves the vap to AUTH.
 * cywfmAssocNewState(), called from iv_newstate, then sends the join:
 * DOWN, infrastructure mode, authentication type, key
 * management and ciphers, power save (hw.cywfm.pm, default 0: off),
 * the firmware's own roaming off (hw.cywfm.roam_off, default 1: a roam
 * would need a new handshake from wpa_supplicant), the RSN or WPA
 * element of wpa_supplicant for a WPA network, UP, then the "join" variable with SSID, BSSID and the
 * channel of the scan entry (SET_SSID when the firmware refuses it).
 * hw.cywfm.join_down=0 (T20b) drops the DOWN, the infrastructure mode
 * and the UP from every join but the first one after attach, as
 * brcmfmac's connect path does not take the interface down; the rest
 * is set with the radio up.  The infrastructure mode is the one
 * setting the firmware accepts only with the interface down, so it
 * stays together with DOWN and UP, once.  Default 1: DOWN and UP
 * before each join, as before.
 * Two joins are at least 1 s apart: closer ones wedged the firmware in
 * other drivers.  Leaving AUTH, ASSOC or RUN for anything but RUN sends
 * DISASSOC.
 *
 * Events (cywfmAssocEvent(), from the event task) move the vap on: a
 * successful association result (after reading "assoc_info" and the
 * association elements, hw.cywfm.assoc_info) moves AUTH to RUN directly (the path
 * net80211 keeps for a join done in firmware), which tells
 * wpa_supplicant through the routing socket that the station is
 * associated; a failed join, authentication or association result
 * moves AUTH back to SCAN and reports a disassociation, so
 * wpa_supplicant tries again at once; an authentication or association
 * event with status unsolicited is no result and leaves the join
 * running (cywfmEventJoinVerdict(), hw.cywfm.join_unsolicited).  In RUN, a deauthentication, a
 * disassociation, a link down or a roam event (the firmware moved to
 * another access point, which needs a new handshake) moves the vap to SCAN (not INIT,
 * which would empty the scan cache that wpa_supplicant joins from).  A
 * join that has not reached RUN after CYWFM_JOIN_TIMEOUT_MS moves back
 * to SCAN too, as does a join the firmware refused.
 *
 * Static WEP (T40): wsec 1, wpa_auth 0, an empty element (an open join
 * too: it clears the element of an earlier WPA join); the authentication
 * type follows `ifconfig wlan0 authmode` (wpa_supplicant's auth_alg):
 * open system, shared key, or automatic.  After UP and before the join
 * every WEP key of the vap goes to the firmware again ("wsec_key"), the
 * transmit key with the primary flag: net80211 may name the transmit
 * key after the keys reached iv_key_set, and Linux brcmfmac sends the
 * key of a WEP connect at the same point (cywfm_keygroup.c, shared with
 * the access point).  A WEP join without a transmit key is refused
 * before any command.  Not compiled and not run on a board.
 *
 * With hw.cywfm.join_wpa_cap 1 (default 0) a WPA2 join sets the
 * firmware's "wpa_cap" to the RSN capabilities of wpa_supplicant's
 * element before "wpaie" (cywfmAssocWpaCap(); an experiment against the
 * 0x000c of the first request after a load, cywfm_wlreqie.h).  Stop
 * undoes nothing: the firmware is loaded again with the module, and
 * every join sets the variable again.  Not compiled.
 *
 * The SSID and the BSSID are logged only with hw.cywfm.debug; keys never.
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
#include <sys/endian.h>
#include <sys/time.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlkey.h"
#include "cywfm_wlreqie.h"

#define	CYWFM_JOIN_TIMEOUT_MS	8000
#define	CYWFM_REASON_LEAVING	3	/* deauthenticated: station leaving */
#define	CYWFM_LEAVE_WAIT_MAX	2000	/* ms, hw.cywfm.leave_wait_ms */
#define	CYWFM_ASSOC_ID		0xc001	/* when the firmware gives none */

SYSCTL_DECL(_hw_cywfm);
static int cywfmPm = 0;
SYSCTL_INT(_hw_cywfm, OID_AUTO, pm, CTLFLAG_RWTUN, &cywfmPm, 0,
    "Power save mode sent with each join (0 off, 1 max, 2 fast)");
static int cywfmAssocInfoRead = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, assoc_info, CTLFLAG_RWTUN,
    &cywfmAssocInfoRead, 0,
    "1: read assoc_info and the association elements after event 7");
static int cywfmRoamOff = 1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, roam_off, CTLFLAG_RWTUN, &cywfmRoamOff, 0,
    "1: the firmware does not roam by itself (sent with each join)");

static int cywfmJoinDown = 1;
static int cywfmLeaveDisassoc = 1;
static int cywfmLeaveWaitMs;
SYSCTL_INT(_hw_cywfm, OID_AUTO, leave_disassoc, CTLFLAG_RWTUN,
    &cywfmLeaveDisassoc, 0,
    "1: DISASSOC to the firmware when the network is left; 0: none (T43b)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, leave_wait_ms, CTLFLAG_RWTUN,
    &cywfmLeaveWaitMs, 0,
    "Wait after DISASSOC before the next command, ms (0-2000, T43b)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_down, CTLFLAG_RWTUN, &cywfmJoinDown, 0,
    "1: DOWN and UP before each join; 0: only before the first one");
static int cywfmJoinWaitMs;
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_wait_ms, CTLFLAG_RWTUN,
    &cywfmJoinWaitMs, 0,
    "Wait after a join's UP before the join, ms (0-2000, T43c)");
/* Only the event task writes it. */
static u_int cywfmJoinIeDiffers;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_ie_differs, CTLFLAG_RD,
    &cywfmJoinIeDiffers, 0,
    "Joins whose request carried another RSN/WPA element than the one given");
/* Experiment: "wpa_cap" from the RSN element (cywfm_wlreqie.h). */
static int cywfmJoinWpaCap;
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_wpa_cap, CTLFLAG_RWTUN,
    &cywfmJoinWpaCap, 0,
    "1: a WPA2 join sets wpa_cap to the RSN capabilities of its element");
/* Only the event task writes it. */
static u_int cywfmJoinUnsolicited;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_unsolicited, CTLFLAG_RD,
    &cywfmJoinUnsolicited, 0,
    "Join events with status unsolicited, ignored during a join");

/* What a join needs, copied from net80211 under the com lock. */
struct cywfmAssocReq {
	struct cywfmWlJoin join;
	enum cywfmWlSec	sec;
	enum cywfmWlAuth auth;
	uint8_t		ie[CYWFM_WL_IE_MAX];
	size_t		ieLen;
	struct cywfmGroupKeys wep;	/* WEP keys and transmit key */
};

static struct timeout_task cywfmJoinTimeout;
static sbintime_t cywfmJoinLast;	/* uptime of the last join */
static volatile u_int cywfmJoinRefused;	/* the firmware said no */
static bool cywfmInfraSet;		/* DOWN, infra, UP done since attach */
/*
 * T78: the "wpaie" of the last join, for the check of the request
 * after the association.  The join writes it before its "join" command,
 * the event task reads it after the association event that command
 * brings; no lock, like cywfmJoinLast: a join overlapping the check can
 * only make its one line wrong.
 */
static uint8_t cywfmJoinIe[CYWFM_WL_IE_MAX];
static size_t cywfmJoinIeLen;
static bool cywfmJoinWpaCapSaid;	/* a refused wpa_cap was logged */

static const char *const cywfmSecName[] = {
	[CYWFM_WL_SEC_OPEN] = "open",
	[CYWFM_WL_SEC_WPA] = "WPA-PSK",
	[CYWFM_WL_SEC_WPA2] = "WPA2-PSK",
	[CYWFM_WL_SEC_WEP] = "WEP",
};

static void
cywfmAssocCopy(struct ieee80211vap *vap, struct cywfmAssocReq *r)
{
	struct ieee80211_node *ni = vap->iv_bss;
	struct ieee80211_appie *ie = vap->iv_appie_wpa;

	memset(r, 0, sizeof(*r));
	r->join.ssidLen = MIN(ni->ni_esslen, CYWFM_WL_SSID_MAX);
	memcpy(r->join.ssid, ni->ni_essid, r->join.ssidLen);
	IEEE80211_ADDR_COPY(r->join.bssid, ni->ni_bssid);
	if (ni->ni_chan != NULL && ni->ni_chan != IEEE80211_CHAN_ANYC) {
		r->join.chan = ieee80211_chan2ieee(vap->iv_ic, ni->ni_chan);
		r->join.band = IEEE80211_IS_CHAN_5GHZ(ni->ni_chan) ?
		    CYWFM_WL_BAND_5G : CYWFM_WL_BAND_2G;
	}
	r->sec = cywfmWlSecOf((vap->iv_flags & IEEE80211_F_PRIVACY) != 0,
	    (vap->iv_flags & IEEE80211_F_WPA1) != 0,
	    (vap->iv_flags & IEEE80211_F_WPA2) != 0);
	r->auth = ni->ni_authmode == IEEE80211_AUTH_SHARED ?
	    CYWFM_WL_AUTH_SHARED : ni->ni_authmode == IEEE80211_AUTH_AUTO ?
	    CYWFM_WL_AUTH_AUTO : CYWFM_WL_AUTH_OPEN;
	if (r->sec == CYWFM_WL_SEC_WEP)
		cywfmKeysGroupCopy(vap, true, &r->wep);
	if (ie != NULL) {
		r->ieLen = MIN(ie->ie_len, sizeof(r->ie));
		memcpy(r->ie, ie->ie_data, r->ieLen);
	}
}

/*
 * hw.cywfm.join_wpa_cap 1 (experiment, cywfm_wlreqie.h): "wpa_cap" from
 * the RSN capabilities of wpa_supplicant's element, before "wpaie".
 * Nothing for a WPA1, open or WEP join.  A refusal is logged once per
 * load and the join goes on; nothing is restored afterwards, as the next
 * join sets it again.  May sleep.
 */
static void
cywfmAssocWpaCap(struct cywfmSoftc *sc, const uint8_t *ie, size_t ieLen)
{
	uint32_t cap;
	int error;

	if (!cywfmWlJoinWpaCap(ie, ieLen, &cap))
		return;
	error = cywfmVarSetInt(sc, "wpa_cap", cap);
	if (error == 0) {
		printf("cywfm: join: wpa_cap 0x%04x set\n", cap);
		return;
	}
	if (cywfmJoinWpaCapSaid)
		return;
	cywfmJoinWpaCapSaid = true;
	printf("cywfm: join: wpa_cap 0x%04x refused, errno %d; the join goes "
	    "on (logged once)\n", cap, error);
}

/* The join itself; may sleep. */
static int
cywfmAssocSend(struct cywfmSoftc *sc, const struct cywfmAssocReq *r)
{
	uint8_t params[CYWFM_WL_JOIN_LEN];
	struct { uint32_t cmd, val; } set[6];
	struct cywfmWlSecSet sec;
	struct cywfmWlMvJoinIn rin;
	struct cywfmWlMvJoinOut rules;
	bool full;
	uint32_t rsnAuth, mfp = CYWFM_WL_MFP_NONE;
	enum cywfmWlResult res;
	sbintime_t since;
	size_t i, len, ieLen = 0;
	int32_t status;
	int error, wpaErr;

	if (cywfmWlSecurity(r->sec, r->auth, &sec) != CYWFM_WL_OK) {
		printf("cywfm: join: security %d not supported\n",
		    (int)r->sec);
		return (EOPNOTSUPP);
	}
	/* Without it the firmware has nothing to send with. */
	if (r->sec == CYWFM_WL_SEC_WEP && (r->wep.tx >= CYWFM_WL_WEP_NKEY ||
	    r->wep.len[r->wep.tx] == 0)) {
		printf("cywfm: join: WEP network without a transmit key "
		    "(ifconfig wlan0 weptxkey)\n");
		return (EINVAL);
	}
	if (cywfmWlIe(sec.handshake, r->ie, r->ieLen, &ieLen) !=
	    CYWFM_WL_OK) {
		printf("cywfm: join: no RSN or WPA element for a %s network\n",
		    cywfmSecName[r->sec]);
		return (EINVAL);
	}
	/*
	 * T42: the AKM and the 802.11w bits of wpa_supplicant's RSN
	 * element.  An SAE element is refused here, not by the firmware.
	 * With hw.cywfm.mfp=0 wpa_auth stays as before and no "mfp" goes
	 * out, so a WPA2 join sends what it sent before.
	 */
	if (r->sec == CYWFM_WL_SEC_WPA2 && r->ie[0] == IEEE80211_ELEMID_RSN) {
		res = cywfmWlRsnSecurity(r->ie, ieLen, &rsnAuth, &mfp);
		if (res == CYWFM_WL_UNSUPPORTED) {
			printf("cywfm: join: WPA3-SAE is not supported "
			    "(docs/net80211-design.md, section 9)\n");
			return (EOPNOTSUPP);
		}
		if (res != CYWFM_WL_OK) {
			printf("cywfm: join: RSN element not readable (%s)\n",
			    cywfmWlResultName(res));
			return (EINVAL);
		}
		if (cywfmMfp != 0)
			sec.wpaAuth = rsnAuth;
	}
	since = getsbinuptime() - cywfmJoinLast;
	if (cywfmJoinLast != 0 && since < SBT_1S)
		pause_sbt("cywfmj", SBT_1S - since, 0, 0);
	cywfmJoinDiagBefore(sc);
	/*
	 * DOWN, infrastructure mode and UP: see the header comment; beside
	 * an access point (T54) never, and PM 0, roam_off 1, the access
	 * point stopped first on another channel (cywfm_apfollow.c).
	 */
	memset(&rin, 0, sizeof(rin));
	rin.pm = cywfmPm;
	rin.roamOff = cywfmRoamOff;
	rin.joinDown = cywfmJoinDown != 0;
	rin.infraSet = cywfmInfraSet;
	rin.joinCtl = r->join.chan;
	rin.joinBand = r->join.band;
	cywfmApJoinRules(sc, &rin, &rules);
	full = rules.full;
	set[0].cmd = CYWFM_BCDC_CMD_DOWN;	set[0].val = 1;
	set[1].cmd = CYWFM_BCDC_CMD_SET_INFRA;	set[1].val = 1;
	set[2].cmd = CYWFM_BCDC_CMD_SET_AUTH;	set[2].val = sec.auth;
	set[3].cmd = CYWFM_BCDC_CMD_SET_WPA_AUTH; set[3].val = sec.wpaAuth;
	set[4].cmd = CYWFM_BCDC_CMD_SET_WSEC;	set[4].val = sec.wsec;
	set[5].cmd = CYWFM_BCDC_CMD_SET_PM;	set[5].val = rules.pm;
	for (i = full ? 0 : 2, error = 0; i < nitems(set) && error == 0; i++)
		error = cywfmCmdSetInt(sc, set[i].cmd, set[i].val);
	if (error == 0)
		error = cywfmVarSetInt(sc, "roam_off", rules.roamOff);
	/* After wpa_auth and wsec, as OpenBSD bwfm(4) sends it. */
	if (error == 0 && cywfmMfp != 0)
		error = cywfmVarSetInt(sc, "mfp", mfp);
	if (error == 0 && cywfmJoinWpaCap != 0)
		cywfmAssocWpaCap(sc, r->ie, ieLen);
	/*
	 * Every join: the element, or an empty one for an open or WEP
	 * network, which clears the element of an earlier WPA join (run
	 * ap4).  A refused clear does not stop the join; Linux ignores
	 * that answer too (brcmf_cfg80211_connect()).
	 */
	if (error == 0) {
		wpaErr = cywfmVarSet(sc, "wpaie", r->ie, ieLen);
		memcpy(cywfmJoinIe, r->ie, ieLen);
		cywfmJoinIeLen = wpaErr == 0 ? ieLen : 0;
		if (ieLen > 0)
			error = wpaErr;
		else if (wpaErr != 0)
			printf("cywfm: join: element of an earlier join not "
			    "cleared, errno %d\n", wpaErr);
	}
	if (error == 0 && full) {
		error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_UP, 1);
		cywfmInfraSet = error == 0;
		/* T43c: does the radio need time after UP? */
		if (error == 0 && cywfmJoinWaitMs > 0)
			pause_sbt("cywfmw", SBT_1MS * MIN(cywfmJoinWaitMs,
			    2000), 0, 0);
	}
	if (error == 0 && r->sec == CYWFM_WL_SEC_WEP)
		error = cywfmKeysGroupSend(sc, &r->wep, "join");
	if (error != 0) {
		printf("cywfm: join: settings refused, errno %d\n", error);
		return (error);
	}
	cywfmJoinLast = getsbinuptime();
	(void)cywfmWlJoinParams(&r->join, params, sizeof(params), &len);
	error = cywfmVarSet(sc, "join", params, len);
	if (error != 0) {
		(void)cywfmWlSsidJoinParams(&r->join, params, sizeof(params),
		    &len);
		status = 0;
		error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_SET_SSID, true, params,
		    len, len, NULL, 0, NULL, &status);
		if (error != 0) {
			printf("cywfm: join refused: firmware status %d, "
			    "errno %d\n", status, error);
			return (error);
		}
	}
	printf("cywfm: join started: %s, authentication %u, channel %u\n",
	    cywfmSecName[r->sec], sec.auth, r->join.chan);
	if (cywfmMfp != 0)
		printf("cywfm: join: wpa_auth 0x%x, mfp %u\n", sec.wpaAuth,
		    mfp);
	/* T20b: what each join sent; the SSID and BSSID stay out. */
	printf("cywfm: join sent: chanspec 0x%04x, ssid length %zu, "
	    "element length %zu, join_down %d at %ju ms\n",
	    cywfmWlChanspec(r->join.chan, r->join.band), r->join.ssidLen,
	    ieLen, cywfmJoinDown, (uintmax_t)sbttoms(cywfmJoinLast));
	if (cywfmDebug) {
		printf("cywfm: join of \"%.*s\" %6D\n", (int)r->join.ssidLen,
		    r->join.ssid, r->join.bssid, ":");
		cywfmIfNote(sc, CYWFM_IF_PRIMARY, "join sent", 0);
	}
	return (0);
}

/*
 * Leave the network.  The DISASSOC command returns before the frame is
 * on the air, and the radio's DOWN often follows within milliseconds
 * (interface destroyed, module unloaded, wpa_supplicant ended):
 * hw.cywfm.leave_wait_ms holds the caller that long after the command,
 * hw.cywfm.leave_disassoc=0 sends none, so that the access point keeps
 * the station (T43b: joins right after a load).  Every leave is logged
 * with its time.
 */
static void
cywfmAssocLeave(struct cywfmSoftc *sc, const uint8_t *bssid)
{
	uint8_t buf[CYWFM_WL_SCBVAL_LEN];
	int32_t status;
	size_t len;
	int error, waitMs;

	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmJoinTimeout,
	    NULL);
	if (cywfmLeaveDisassoc == 0) {
		printf("cywfm: leave: no disassociation sent at %ju ms\n",
		    (uintmax_t)sbttoms(sbinuptime()));
		return;
	}
	(void)cywfmWlScbVal(buf, sizeof(buf), CYWFM_REASON_LEAVING, bssid,
	    &len);
	status = 0;
	error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_DISASSOC, true, buf, len, len,
	    NULL, 0, NULL, &status);
	waitMs = MIN(MAX(cywfmLeaveWaitMs, 0), CYWFM_LEAVE_WAIT_MAX);
	printf("cywfm: leave: disassociation at %ju ms: firmware status %d, "
	    "errno %d, wait %d ms\n", (uintmax_t)sbttoms(sbinuptime()),
	    status, error, waitMs);
	if (waitMs > 0)
		pause_sbt("cywfmlv", SBT_1MS * waitMs, 0, 0);
}

static bool
cywfmAssocJoined(enum ieee80211_state state)
{

	return (state == IEEE80211_S_AUTH || state == IEEE80211_S_ASSOC ||
	    state == IEEE80211_S_RUN);
}

/*
 * From iv_newstate, with the com lock held: the firmware side of the
 * change from vap->iv_state to nstate.  Drops the lock while it sends
 * commands, as iwi(4) does.
 */
void
cywfmAssocNewState(struct ieee80211vap *vap, int nstate)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct cywfmSoftc *sc = ic->ic_softc;
	struct cywfmAssocReq req;
	uint8_t bssid[IEEE80211_ADDR_LEN];
	bool leave, join;
	int error;

	leave = cywfmAssocJoined(vap->iv_state) &&
	    nstate != IEEE80211_S_RUN && nstate != IEEE80211_S_ASSOC;
	join = nstate == IEEE80211_S_AUTH;
	if (!leave && !join)
		return;
	IEEE80211_ADDR_COPY(bssid, vap->iv_bss->ni_bssid);
	if (join)
		cywfmAssocCopy(vap, &req);
	IEEE80211_UNLOCK(ic);
	if (leave)
		cywfmAssocLeave(sc, bssid);
	if (join) {
		error = cywfmAssocSend(sc, &req);
		explicit_bzero(&req, sizeof(req));
		atomic_store_rel_int(&cywfmJoinRefused, error != 0);
		taskqueue_enqueue_timeout(taskqueue_thread, &cywfmJoinTimeout,
		    error != 0 ? 0 : MAX(1, CYWFM_JOIN_TIMEOUT_MS * hz / 1000));
	}
	IEEE80211_LOCK(ic);
}

/*
 * A join that did not reach RUN: back to SCAN, and tell userland.
 * net80211 sends nothing for AUTH to SCAN (only leaving RUN reports a
 * disassociation), so wpa_supplicant kept waiting for its own 10 s
 * association timeout after the firmware had given up in 0.8 s (runs
 * K1, K2 in docs/hardware.md).  The disassociation message
 * (RTM_IEEE80211_DISASSOC) makes it try again at once.
 */
static void
cywfmAssocGiveUp(struct ieee80211vap *vap)
{

	ieee80211_notify_node_leave(vap->iv_bss);
	ieee80211_new_state(vap, IEEE80211_S_SCAN, 0);
}

/* Back to SCAN from a join that did not reach RUN. */
static void
cywfmAssocTimedOut(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct ieee80211vap *vap;

	vap = cywfmWlVapHold(sc);
	if (vap != NULL && vap->iv_state == IEEE80211_S_AUTH) {
		if (atomic_load_acq_int(&cywfmJoinRefused) == 0)
			printf("cywfm: join: no association after %d ms\n",
			    CYWFM_JOIN_TIMEOUT_MS);
		cywfmAssocGiveUp(vap);
	}
	cywfmWlVapRelease(sc);
}

static void
cywfmAssocFailed(struct ieee80211vap *vap, const struct cywfmEvent *ev)
{

	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmJoinTimeout,
	    NULL);
	printf("cywfm: join failed: %s status %u (%s), reason %u\n",
	    cywfmEventName(ev->type), ev->status,
	    cywfmEventStatusName(ev->status), ev->reason);
	cywfmAssocGiveUp(vap);
}

/*
 * T78: the RSN or WPA element of the request the firmware sent against
 * the one the join gave it.  wpa_supplicant puts the given one into
 * message 2 of 4 and never sees the request's (driver_bsd.c), so an
 * access point that compares the two (hostapd) refuses the handshake
 * when they differ (run ap6).  One line and join_ie_differs; with no
 * element given (open, WEP) nothing is checked.
 */
static void
cywfmAssocReqCheck(const uint8_t *req, size_t len, bool cut)
{
	struct cywfmWlReqIeCmp c;

	cywfmWlReqIeCompare(cywfmJoinIe, cywfmJoinIeLen, req, len, cut, &c);
	if (c.kind == CYWFM_WL_REQIE_SAME || c.kind == CYWFM_WL_REQIE_SKIP)
		return;
	if (cywfmWlReqIeDiffers(c.kind))
		cywfmJoinIeDiffers++;
	if (c.kind == CYWFM_WL_REQIE_CAPS)
		printf("cywfm: join: request has RSN capabilities 0x%04x, "
		    "wpa_supplicant's element 0x%04x\n", (u_int)c.airCaps,
		    (u_int)c.givenCaps);
	else
		printf("cywfm: join: request element against "
		    "wpa_supplicant's: %s\n", cywfmWlReqIeName(c.kind));
}

/*
 * After a successful association result: read "assoc_info" (request
 * and response lengths, with their fixed fields, and flags) and the
 * elements of both frames, as brcmfmac does, with the same read sizes.
 * Firmware 7.45.x is reported to drop the link when they are not read
 * (docs/net80211-design.md, section 7).  Only the lengths are logged,
 * and the request's element is checked over the element length alone
 * (cywfm_wlreqie.h: "assoc_req_ies" holds the elements from byte 0).
 */
static void
cywfmAssocInfo(struct cywfmSoftc *sc)
{
	uint8_t buf[CYWFM_WL_IE_MAX * 2];
	struct cywfmWlAssocInfo ai;
	size_t len;
	int error;

	error = cywfmVarGet(sc, "assoc_info", buf, 64, &len);
	if (error != 0 || cywfmWlAssocInfoGet(buf, len, &ai) != CYWFM_WL_OK) {
		printf("cywfm: assoc_info: errno %d, %zu bytes\n", error,
		    error != 0 ? 0 : len);
		return;
	}
	if (ai.reqLen > 0 && cywfmVarGet(sc, "assoc_req_ies", buf,
	    MIN(ai.reqLen, sizeof(buf)), &len) == 0)
		cywfmAssocReqCheck(buf, MIN(len, ai.reqIeLen),
		    ai.reqIeLen > len);
	if (ai.respLen > 0)
		(void)cywfmVarGet(sc, "assoc_resp_ies", buf,
		    MIN(ai.respLen, sizeof(buf)), &len);
	printf("cywfm: assoc_info: request elements %u, response %u bytes "
	    "at %ju ms\n", ai.reqLen, ai.respLen,
	    (uintmax_t)sbttoms(sbinuptime()));
}

/* From the event task: join results, link changes and disconnects. */
void
cywfmAssocEvent(struct cywfmSoftc *sc, const struct cywfmEvent *ev)
{
	struct ieee80211vap *vap;
	enum ieee80211_state state;
	enum cywfmEventJoin verdict;
	bool ok = ev->status == CYWFM_E_STATUS_SUCCESS;

	vap = cywfmWlVapHold(sc);
	/* An access point's events go to cywfm_apsta.c; monitor: none. */
	if (vap == NULL || vap->iv_opmode == IEEE80211_M_HOSTAP ||
	    vap->iv_opmode == IEEE80211_M_MONITOR)
		goto out;
	state = vap->iv_state;
	if (state == IEEE80211_S_AUTH && (ev->type == CYWFM_E_AUTH ||
	    ev->type == CYWFM_E_ASSOC || ev->type == CYWFM_E_REASSOC ||
	    ev->type == CYWFM_E_SET_SSID))
		printf("cywfm: join: %s status %u after %ju ms\n",
		    cywfmEventName(ev->type), ev->status,
		    (uintmax_t)sbttoms(getsbinuptime() - cywfmJoinLast));
	verdict = cywfmEventJoinVerdict(ev->type, ev->status);
	if (state == IEEE80211_S_AUTH &&
	    verdict == CYWFM_EVENT_JOIN_UNSOLICITED) {
		cywfmJoinUnsolicited++;
		printf("cywfm: join: %s status %u (unsolicited) ignored, the "
		    "join goes on (%u so far)\n", cywfmEventName(ev->type),
		    ev->status, cywfmJoinUnsolicited);
		goto out;
	}
	switch (ev->type) {
	case CYWFM_E_ASSOC:
	case CYWFM_E_REASSOC:
		if (state != IEEE80211_S_AUTH)
			break;
		if (verdict == CYWFM_EVENT_JOIN_FAILED) {
			cywfmAssocFailed(vap, ev);
			break;
		}
		(void)taskqueue_cancel_timeout(taskqueue_thread,
		    &cywfmJoinTimeout, NULL);
		if (cywfmAssocInfoRead)
			cywfmAssocInfo(sc);
		if (vap->iv_bss->ni_associd == 0)
			vap->iv_bss->ni_associd = CYWFM_ASSOC_ID;
		ieee80211_new_state(vap, IEEE80211_S_RUN,
		    IEEE80211_FC0_SUBTYPE_ASSOC_RESP);
		break;
	case CYWFM_E_SET_SSID:
	case CYWFM_E_AUTH:
		if (state == IEEE80211_S_AUTH)
			cywfmJoinDiagResult(sc, ev->status);
		if (state == IEEE80211_S_AUTH &&
		    verdict == CYWFM_EVENT_JOIN_FAILED)
			cywfmAssocFailed(vap, ev);
		break;
	case CYWFM_E_LINK:
		if ((ev->flags & CYWFM_EVENT_FLAG_LINK) != 0)
			break;
		goto lost;
	case CYWFM_E_ROAM:
		/* Success: a new access point, its keys and handshake gone. */
		if (!ok)
			break;
		goto lost;
	default:
lost:
		if (state != IEEE80211_S_RUN)
			break;
		printf("cywfm: link lost: %s, reason %u\n",
		    cywfmEventName(ev->type), ev->reason);
		ieee80211_new_state(vap, IEEE80211_S_SCAN, 0);
		break;
	}
out:
	cywfmWlVapRelease(sc);
}

void
cywfmAssocAttach(struct cywfmSoftc *sc)
{

	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmJoinTimeout, 0,
	    cywfmAssocTimedOut, sc);
	cywfmJoinLast = 0;
	cywfmJoinIeLen = 0;
	cywfmJoinWpaCapSaid = false;
	cywfmInfraSet = false;
}

/* T43c: hw.cywfm.init_set set the infrastructure mode at start. */
void
cywfmAssocInfraDone(void)
{

	cywfmInfraSet = true;
}

/*
 * After an access point stop (cywfm_ap.c, net80211's task): the next
 * join sends DOWN, infrastructure mode and UP again, also with
 * hw.cywfm.join_down=0, since the stop left the interface in neither.
 */
void
cywfmAssocInfraReset(void)
{

	cywfmInfraSet = false;
}

/* After ieee80211_ifdetach(): no vap, no join any more. */
void
cywfmAssocDetach(struct cywfmSoftc *sc __unused)
{

	taskqueue_drain_timeout(taskqueue_thread, &cywfmJoinTimeout);
}
