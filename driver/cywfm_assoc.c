/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: association run by the firmware (iteration 10; replaces
 * the hw.cywfm.join sysctl of iteration 8).
 *
 * net80211 picks the network (wpa_supplicant's MLME_ASSOC, or its own choice
 * after `ifconfig wlan0 ssid ...`) and moves the vap to AUTH.
 * cywfmAssocNewState(), called from iv_newstate, then sends the join: DOWN,
 * infrastructure mode, authentication type, key management and ciphers, power
 * save (hw.cywfm.pm, default 0: off), the firmware's own roaming off
 * (hw.cywfm.roam_off, default 1: a roam would need a new handshake from
 * wpa_supplicant), the RSN or WPA element of wpa_supplicant for a WPA network,
 * UP, then the "join" variable with SSID, BSSID and the channel of the scan
 * entry (SET_SSID when the firmware refuses it). hw.cywfm.join_down=0 drops the
 * DOWN, the infrastructure mode and the UP from every join but the first one
 * after attach, as brcmfmac's connect path does not take the interface down;
 * the rest is set with the radio up.  The infrastructure mode is the one
 * setting the firmware accepts only with the interface down, so it stays
 * together with DOWN and UP, once.  Default 1: DOWN and UP before each join, as
 * before. Two joins are at least 1 s apart: closer ones wedged the firmware in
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
 * Static WEP: wsec 1, wpa_auth 0, an empty element (an open join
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
 * External SAE (hw.cywfm.sae 1 with the capability on, cywfm_sae.c): a join
 * whose RSN element names AKM 8 sends wpa_auth 0x40000 and authentication
 * type 3, "extauth_enable" 1 before the element, and arms the state of
 * cywfm_wlsae.c before its "join" command.  Leaving AUTH or any joined
 * state first ends an external authentication still in progress
 * (cywfmSaeLeave(), before the DISASSOC).  Any other SAE element is refused
 * with the reason in the line.  Compiled for mmcbr and sdiob; the SAE join
 * path is not run (no WPA3 access point yet).
 *
 * With hw.cywfm.join_ie_rejoin 1 (the default) a WPA or WPA2 association
 * whose request carried another element than wpa_supplicant's
 * (cywfmAssocReqCheck(), before RUN is asked for) is not reported: the
 * event task asks net80211 for AUTH again, and the AUTH to AUTH change
 * leaves (DISASSOC, as any leave), drops an EAPOL frame kept from the
 * association left, waits for the link down of the association left
 * (at most 1 s after the leave, then a 0.5 s settle;
 * cywfmAssocRejoinWait()) and sends the same join, after at least 1 s
 * of pause behind the join's UP (cywfmWlRejoinUpWaitMs()), from the node
 * net80211 still holds (cywfmAssocRejoin(), cywfm_wlreqie.h).  The join
 * timeout is armed again at the decision, so a change net80211 discards
 * still ends in SCAN.  Every event that comes before the rejoin's "join"
 * command belongs to the association left: its link up and join result
 * are ignored, its link down is noted for the wait.  A rejoin whose join
 * fails ends there: the next join wpa_supplicant asks for is an ordinary
 * one, and no second rejoin comes before an association is reported.
 * Not compiled.
 *
 * With hw.cywfm.join_seq_burst 1 (default 0) the first join after attach
 * sends, after its settings and before its "join" command, a probe
 * burst of random length on its channel and waits for its end
 * (cywfmScanBurst(), cywfm_scan.c; rule in cywfm_wlburst.h), so that
 * its first authentication does not carry the sequence number of the
 * load before.  Every outcome of the burst leads to the join.  Not
 * compiled.
 *
 * While a join runs the firmware refuses every scan request (busy), and
 * net80211 asks again after each refusal.  A join starts from outside the
 * scan (wpa_supplicant's MLME_ASSOC), so net80211 keeps its scan going.
 * cywfmAssocNewState() therefore keeps cywfmAssocJoining, 1 from the change
 * to AUTH until the next change to anything else, and cywfmScanJoinStart()
 * (cywfm_scan.c) cancels net80211's scan before the join's commands;
 * cywfmScanCurchan() cancels any scan asked for while the flag is 1, and
 * sends no escan.  Not compiled.
 *
 * The SSID and the BSSID are logged only with hw.cywfm.debug; keys never.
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
#define	CYWFM_JOIN_TIMEOUT_TICKS MAX(1, CYWFM_JOIN_TIMEOUT_MS * hz / 1000)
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
    "1: DISASSOC to the firmware when the network is left; 0: none");
SYSCTL_INT(_hw_cywfm, OID_AUTO, leave_wait_ms, CTLFLAG_RWTUN,
    &cywfmLeaveWaitMs, 0,
    "Wait after DISASSOC before the next command, ms (0-2000)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_down, CTLFLAG_RWTUN, &cywfmJoinDown, 0,
    "1: DOWN and UP before each join; 0: only before the first one");
static int cywfmJoinWaitMs;
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_wait_ms, CTLFLAG_RWTUN,
    &cywfmJoinWaitMs, 0,
    "Wait after a join's UP before the join, ms (0-2000)");
/* Only the event task writes it. */
static u_int cywfmJoinIeDiffers;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_ie_differs, CTLFLAG_RD,
    &cywfmJoinIeDiffers, 0,
    "Joins whose request carried another RSN/WPA element than the one given");
static int cywfmJoinIeRejoin = CYWFM_JOIN_IE_REJOIN_DEFAULT;
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_ie_rejoin, CTLFLAG_RWTUN,
    &cywfmJoinIeRejoin, 0,
    "1 (default): a WPA/WPA2 association whose request element differs is "
    "left and joined again once; 0: reported as it is");
/* Only the event task writes it. */
static u_int cywfmJoinIeRejoins;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, join_ie_rejoins, CTLFLAG_RD,
    &cywfmJoinIeRejoins, 0,
    "Associations left and joined again for a differing request element");
static int cywfmJoinSeqBurst;
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_seq_burst, CTLFLAG_RWTUN,
    &cywfmJoinSeqBurst, 0,
    "1: a probe burst of random length before the first join after a load; "
    "0 (default): none");
/* A join reached its "join" command since attach; net80211's task only. */
static bool cywfmJoinSent;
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
/*
 * 1 while a station change to AUTH is the last one (the join runs or is
 * about to), 0 after any other: RUN, SCAN, INIT.  Written at the top of
 * cywfmAssocNewState(), before its early return, read by
 * cywfmAssocJoinRuns(); all of them run in net80211's task thread.
 */
static volatile u_int cywfmAssocJoining;
static bool cywfmInfraSet;		/* DOWN, infra, UP done since attach */
/*
 * The "wpaie" of the last join, for the check of the request
 * after the association.  The join writes it before its "join" command,
 * the event task reads it after the association event that command
 * brings; no lock, like cywfmJoinLast: a join overlapping the check can
 * only make its one line wrong.
 */
static uint8_t cywfmJoinIe[CYWFM_WL_IE_MAX];
static size_t cywfmJoinIeLen;
static enum cywfmWlSec cywfmJoinSec;	/* of the last join, as the element */
/*
 * The rejoin (cywfm_wlreqie.h): the joins sent, counted by the join
 * just before its "join" command (net80211's task), read by the event
 * task; cywfmRejoin is written only by the event task, before it asks
 * net80211 for AUTH, so net80211's task reads it after the com lock.
 */
static volatile u_int cywfmJoinGen;
static struct cywfmWlRejoin cywfmRejoin;
/*
 * Uptime in ms of the link down of the association left, 0: none yet.
 * The event task clears it at the decision and stores it; the rejoin's
 * wait in net80211's task reads it.
 */
static volatile u_int cywfmRejoinDownAt;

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

/* The join itself; may sleep. */
static int
cywfmAssocSend(struct cywfmSoftc *sc, const struct cywfmAssocReq *r)
{
	uint8_t params[CYWFM_WL_JOIN_LEN];
	struct { uint32_t cmd, val; } set[6];
	struct cywfmWlSecSet sec;
	struct cywfmWlMvJoinIn rin;
	struct cywfmWlMvJoinOut rules;
	bool full, saeJoin = false;
	uint32_t rsnAuth = 0, mfp = CYWFM_WL_MFP_NONE;
	enum cywfmWlResult res;
	sbintime_t since;
	size_t i, len, ieLen = 0;
	int upWaitMs;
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
	 * The AKM and the 802.11w bits of wpa_supplicant's RSN
	 * element.  An SAE element is refused here, not by the firmware.
	 * With hw.cywfm.mfp=0 wpa_auth stays as before and no "mfp" goes
	 * out, so a WPA2 join sends what it sent before.
	 */
	if (r->sec == CYWFM_WL_SEC_WPA2 && r->ie[0] == IEEE80211_ELEMID_RSN) {
		res = cywfmWlRsnSecurity(r->ie, ieLen, cywfmSaeAllowed(),
		    &rsnAuth, &mfp);
		if (res == CYWFM_WL_UNSUPPORTED) {
			if (cywfmSae != 0)
				printf("cywfm: join: WPA3-SAE is not supported "
				    "(%s)\n", cywfmSaeRefusal());
			else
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
		/* External SAE: authentication type 3, armed below. */
		saeJoin = rsnAuth == CYWFM_WL_WPA_SAE;
		if (saeJoin)
			sec.auth = CYWFM_WL_AUTH_SAE;
	}
	since = getsbinuptime() - cywfmJoinLast;
	if (cywfmJoinLast != 0 && since < SBT_1S)
		pause_sbt("cywfmj", SBT_1S - since, 0, 0);
	cywfmJoinDiagBefore(sc);
	/*
	 * DOWN, infrastructure mode and UP: see the header comment; beside
	 * an access point never, and PM 0, roam_off 1, the access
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
	/*
	 * External SAE: before "wpaie".  WPA2 joins have always run with the
	 * value of 1 the variable has after a load; written 1, never 0.
	 */
	if (error == 0 && saeJoin)
		error = cywfmVarSetInt(sc, "extauth_enable", 1);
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
		cywfmJoinSec = r->sec;
		if (ieLen > 0)
			error = wpaErr;
		else if (wpaErr != 0)
			printf("cywfm: join: element of an earlier join not "
			    "cleared, errno %d\n", wpaErr);
	}
	if (error == 0 && full) {
		error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_UP, 1);
		cywfmInfraSet = error == 0;
		/*
		 * The radio needs time after UP: join_wait_ms for every
		 * join, at least 1 s for the rejoin's (its gen is still
		 * the one left: the "join" is not sent yet).  No lock is
		 * held here (cywfmAssocNewState() dropped the com lock).
		 */
		upWaitMs = cywfmWlRejoinUpWaitMs(cywfmWlRejoinLate(
		    &cywfmRejoin, atomic_load_acq_int(&cywfmJoinGen)),
		    MIN(cywfmJoinWaitMs, 2000));
		if (error == 0 && upWaitMs > 0)
			pause_sbt("cywfmw", SBT_1MS * upWaitMs, 0, 0);
	}
	if (error == 0 && r->sec == CYWFM_WL_SEC_WEP)
		error = cywfmKeysGroupSend(sc, &r->wep, "join");
	if (error != 0) {
		printf("cywfm: join: settings refused, errno %d\n", error);
		return (error);
	}
	/* hw.cywfm.join_seq_burst: the first join since attach spends it. */
	cywfmScanBurst(sc, &r->join, cywfmJoinSeqBurst != 0, !cywfmJoinSent);
	cywfmJoinSent = true;
	cywfmJoinLast = getsbinuptime();
	/* Events from here on may be this join's (cywfmWlRejoinLate()). */
	atomic_add_rel_int(&cywfmJoinGen, 1);
	/* The firmware may ask for the exchange at once: armed before. */
	if (saeJoin)
		cywfmSaeArm(r->join.ssid, r->join.ssidLen, r->join.bssid,
		    r->join.chan);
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
	/* What each join sent; the SSID and BSSID stay out. */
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
 * the station (joins right after a load).  Every leave is logged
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

/* Uptime in ms, never 0 (0 marks "none" in cywfmRejoinDownAt). */
static u_int
cywfmAssocNowMs(void)
{

	return (MAX((u_int)sbttoms(getsbinuptime()), 1));
}

/*
 * Before the rejoin's join, after its DISASSOC: the link down of the
 * association left, at most CYWFM_WL_REJOIN_DOWN_MAX_MS, then the settle
 * (cywfmWlRejoinWait()), so that the firmware and the access point are
 * done with the association left; leftAt: when the leave began.
 * net80211's task, no lock held; one line with the times.
 */
static void
cywfmAssocRejoinWait(u_int leftAt)
{
	u_int downAt, now, waitMs;

	for (;;) {
		downAt = atomic_load_acq_int(&cywfmRejoinDownAt);
		now = cywfmAssocNowMs();
		waitMs = cywfmWlRejoinWait(downAt != 0, now - leftAt,
		    now - downAt);
		if (waitMs == 0)
			break;
		pause_sbt("cywfmrj", SBT_1MS * waitMs, 0, 0);
	}
	if (downAt != 0)
		printf("cywfm: join: rejoin after the link down of the "
		    "association left (%d ms after the leave) and %d ms "
		    "settle\n", (int)(downAt - leftAt),
		    CYWFM_WL_REJOIN_SETTLE_MS);
	else
		printf("cywfm: join: rejoin without a link down of the "
		    "association left after %d ms\n",
		    CYWFM_WL_REJOIN_DOWN_MAX_MS);
}

/*
 * Before the rejoin's join, after its DISASSOC: an EAPOL frame kept from
 * before RUN (cywfm_eapol.c) is message 1 of the association left, and
 * passed up at the rejoin's RUN it would answer a handshake the access
 * point has dropped.  Takes sc->txMtx.
 */
static void
cywfmAssocEapolDrop(struct cywfmSoftc *sc)
{
	struct mbuf *m;

	mtx_lock(&sc->txMtx);
	m = cywfmEapolForget(sc, &sc->ifs[CYWFM_IF_PRIMARY]);
	mtx_unlock(&sc->txMtx);
	m_freem(m);
}

static bool
cywfmAssocJoined(enum ieee80211_state state)
{

	return (state == IEEE80211_S_AUTH || state == IEEE80211_S_ASSOC ||
	    state == IEEE80211_S_RUN);
}

/* True while a join runs (the last station change was to AUTH). */
bool
cywfmAssocJoinRuns(void)
{

	return (atomic_load_acq_int(&cywfmAssocJoining) != 0);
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
	bool leave, join, rejoin;
	u_int leftAt;
	int error;

	join = nstate == IEEE80211_S_AUTH;
	atomic_store_rel_int(&cywfmAssocJoining, join);
	leave = cywfmAssocJoined(vap->iv_state) &&
	    nstate != IEEE80211_S_RUN && nstate != IEEE80211_S_ASSOC;
	if (!leave && !join)
		return;
	/* The rejoin of cywfmAssocRejoin(): its "join" not sent yet. */
	rejoin = leave && join && cywfmWlRejoinLate(&cywfmRejoin,
	    atomic_load_acq_int(&cywfmJoinGen));
	IEEE80211_ADDR_COPY(bssid, vap->iv_bss->ni_bssid);
	if (join)
		cywfmAssocCopy(vap, &req);
	IEEE80211_UNLOCK(ic);
	leftAt = cywfmAssocNowMs();
	if (leave) {
		/* An external authentication ends first (cywfm_sae.c). */
		cywfmSaeLeave(sc, vap->iv_ifp);
		cywfmAssocLeave(sc, bssid);
	}
	if (rejoin) {
		cywfmAssocEapolDrop(sc);
		cywfmAssocRejoinWait(leftAt);
	}
	if (join) {
		/* net80211's scan ends here, before the join's commands. */
		cywfmScanJoinStart(vap);
		error = cywfmAssocSend(sc, &req);
		explicit_bzero(&req, sizeof(req));
		atomic_store_rel_int(&cywfmJoinRefused, error != 0);
		taskqueue_enqueue_timeout(taskqueue_thread, &cywfmJoinTimeout,
		    error != 0 ? 0 : CYWFM_JOIN_TIMEOUT_TICKS);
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

	if (cywfmWlRejoinOwn(&cywfmRejoin, atomic_load_acq_int(&cywfmJoinGen)))
		printf("cywfm: join: the rejoin's join failed; the next join "
		    "is an ordinary one\n");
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
 * The RSN or WPA element of the request the firmware sent against
 * the one the join gave it.  wpa_supplicant puts the given one into
 * message 2 of 4 and never sees the request's (driver_bsd.c), so an
 * access point that compares the two (hostapd) refuses the handshake
 * when they differ (run ap6).  One line and join_ie_differs; with no
 * element given (open, WEP) nothing is checked.  Returns the kind.
 */
static enum cywfmWlReqIe
cywfmAssocReqCheck(const uint8_t *req, size_t len, bool cut)
{
	struct cywfmWlReqIeCmp c;

	cywfmWlReqIeCompare(cywfmJoinIe, cywfmJoinIeLen, req, len, cut, &c);
	if (c.kind == CYWFM_WL_REQIE_SAME || c.kind == CYWFM_WL_REQIE_SKIP)
		return (c.kind);
	if (cywfmWlReqIeDiffers(c.kind))
		cywfmJoinIeDiffers++;
	if (c.kind == CYWFM_WL_REQIE_CAPS)
		printf("cywfm: join: request has RSN capabilities 0x%04x, "
		    "wpa_supplicant's element 0x%04x\n", (u_int)c.airCaps,
		    (u_int)c.givenCaps);
	else
		printf("cywfm: join: request element against "
		    "wpa_supplicant's: %s\n", cywfmWlReqIeName(c.kind));
	return (c.kind);
}

/*
 * After a successful association result: read "assoc_info" (request
 * and response lengths, with their fixed fields, and flags) and the
 * elements of both frames, as brcmfmac does, with the same read sizes.
 * Firmware 7.45.x is reported to drop the link when they are not read
 * (docs/net80211-design.md, section 7).  Only the lengths are logged,
 * and the request's element is checked over the element length alone
 * (cywfm_wlreqie.h: "assoc_req_ies" holds the elements from byte 0).
 * Returns the kind of the check, SKIP when there was none.
 */
static enum cywfmWlReqIe
cywfmAssocInfo(struct cywfmSoftc *sc)
{
	uint8_t buf[CYWFM_WL_IE_MAX * 2];
	struct cywfmWlAssocInfo ai;
	enum cywfmWlReqIe kind = CYWFM_WL_REQIE_SKIP;
	size_t len;
	int error;

	error = cywfmVarGet(sc, "assoc_info", buf, 64, &len);
	if (error != 0 || cywfmWlAssocInfoGet(buf, len, &ai) != CYWFM_WL_OK) {
		printf("cywfm: assoc_info: errno %d, %zu bytes\n", error,
		    error != 0 ? 0 : len);
		return (kind);
	}
	if (ai.reqLen > 0 && cywfmVarGet(sc, "assoc_req_ies", buf,
	    MIN(ai.reqLen, sizeof(buf)), &len) == 0)
		kind = cywfmAssocReqCheck(buf, MIN(len, ai.reqIeLen),
		    ai.reqIeLen > len);
	if (ai.respLen > 0)
		(void)cywfmVarGet(sc, "assoc_resp_ies", buf,
		    MIN(ai.respLen, sizeof(buf)), &len);
	printf("cywfm: assoc_info: request elements %u, response %u bytes "
	    "at %ju ms\n", ai.reqLen, ai.respLen,
	    (uintmax_t)sbttoms(sbinuptime()));
	return (kind);
}

/*
 * hw.cywfm.join_ie_rejoin: after the request check of an association
 * (kind) and before net80211 hears of it.  True when the association is
 * left for a rejoin (cywfmWlRejoinWant(), cywfm_wlreqie.h): the join
 * timeout armed again, then AUTH asked of net80211, whose AUTH to AUTH
 * change runs cywfmAssocNewState() with leave and join.  The event task,
 * vap held, no lock; ieee80211_new_state() takes the com lock.
 */
static bool
cywfmAssocRejoin(struct ieee80211vap *vap, enum cywfmWlReqIe kind)
{
	enum cywfmWlRejoinAct act;
	uint32_t gen;

	gen = atomic_load_acq_int(&cywfmJoinGen);
	act = cywfmWlRejoinWant(&cywfmRejoin, cywfmJoinIeRejoin != 0,
	    cywfmJoinSec, kind, gen);
	if (act == CYWFM_WL_REJOIN_AGAIN)
		printf("cywfm: join: request element still differs after the "
		    "rejoin; association reported\n");
	if (act == CYWFM_WL_REJOIN_SPENT)
		printf("cywfm: join: request element differs after a failed "
		    "rejoin; association reported, no second rejoin\n");
	if (act != CYWFM_WL_REJOIN_GO) {
		cywfmWlRejoinReported(&cywfmRejoin, gen);
		return (false);
	}
	cywfmWlRejoinLeft(&cywfmRejoin, gen);
	atomic_store_rel_int(&cywfmRejoinDownAt, 0);
	cywfmJoinIeRejoins++;
	printf("cywfm: join: request element differs from wpa_supplicant's; "
	    "leaving and joining again\n");
	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmJoinTimeout,
	    CYWFM_JOIN_TIMEOUT_TICKS);
	ieee80211_new_state(vap, IEEE80211_S_AUTH, 0);
	return (true);
}

/* From the event task: join results, link changes and disconnects. */
void
cywfmAssocEvent(struct cywfmSoftc *sc, const struct cywfmEvent *ev)
{
	struct ieee80211vap *vap;
	enum ieee80211_state state;
	enum cywfmEventJoin verdict;
	enum cywfmWlReqIe kind;
	bool joinEv, ok = ev->status == CYWFM_E_STATUS_SUCCESS;

	vap = cywfmWlVapHold(sc);
	/* An access point's events go to cywfm_apsta.c; monitor: none. */
	if (vap == NULL || vap->iv_opmode == IEEE80211_M_HOSTAP ||
	    vap->iv_opmode == IEEE80211_M_MONITOR)
		goto out;
	state = vap->iv_state;
	joinEv = state == IEEE80211_S_AUTH && (ev->type == CYWFM_E_AUTH ||
	    ev->type == CYWFM_E_ASSOC || ev->type == CYWFM_E_REASSOC ||
	    ev->type == CYWFM_E_SET_SSID);
	if (joinEv)
		printf("cywfm: join: %s status %u after %ju ms\n",
		    cywfmEventName(ev->type), ev->status,
		    (uintmax_t)sbttoms(getsbinuptime() - cywfmJoinLast));
	/* Before the rejoin's "join": the association left, not its own. */
	if (state == IEEE80211_S_AUTH) {
		switch (cywfmWlRejoinEvent(&cywfmRejoin,
		    atomic_load_acq_int(&cywfmJoinGen),
		    ev->type == CYWFM_E_LINK &&
		    (ev->flags & CYWFM_EVENT_FLAG_LINK) == 0)) {
		case CYWFM_WL_REJOIN_EV_DOWN:
			atomic_store_rel_int(&cywfmRejoinDownAt,
			    cywfmAssocNowMs());
			printf("cywfm: join: link down of the association "
			    "left, the rejoin follows\n");
			goto out;
		case CYWFM_WL_REJOIN_EV_LATE:
			printf("cywfm: join: %s status %u of the association "
			    "left, ignored\n", cywfmEventName(ev->type),
			    ev->status);
			goto out;
		case CYWFM_WL_REJOIN_EV_OURS:
			break;
		}
	}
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
		kind = CYWFM_WL_REQIE_SKIP;
		if (cywfmAssocInfoRead)
			kind = cywfmAssocInfo(sc);
		/* The check above, net80211 not told yet: RUN or a rejoin. */
		if (cywfmAssocRejoin(vap, kind))
			break;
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
	cywfmJoinGen = 0;
	atomic_store_rel_int(&cywfmJoinRefused, 0);
	atomic_store_rel_int(&cywfmAssocJoining, 0);
	atomic_store_rel_int(&cywfmRejoinDownAt, 0);
	cywfmJoinIeDiffers = 0;
	cywfmJoinIeRejoins = 0;
	cywfmJoinUnsolicited = 0;
	memset(&cywfmRejoin, 0, sizeof(cywfmRejoin));
	cywfmInfraSet = false;
	cywfmJoinSent = false;		/* the next join is the first */
}

/* hw.cywfm.init_set set the infrastructure mode at start. */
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
