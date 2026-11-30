/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, the firmware side of a BSS start and stop
 * (T46-T48; docs/hostap-net80211.md, section 1.4;
 * docs/hostap-firmware.md, sections 2 and 3;
 * docs/hostap-firmware-security.md, sections 1 and 3).
 *
 * cywfmApSnapshot() copies the vap under the com lock: SSID, channel
 * and width (T53, cywfm_widechan.c),
 * flags, beacon interval and DTIM, hostapd's RSN element (T47) and WPA
 * element (T62, WPA-PSK and WPA/WPA2 mixed, compiled, never run), the
 * group and WEP keys, the WEP authentication mode (T48).
 * cywfmApPlan() turns the copy into the ordered steps of
 * cywfmWlApConfig() and logs in one line why a start is refused before
 * any command.  cywfmApRun() sends the steps with the lock dropped, one
 * log line per failed step.  cywfmApSaveRead() reads, once before the
 * first start, the values the stop writes back.
 *
 * Variants the specification leaves open, read at each start (RWTUN,
 * so they can be flipped at the board): hw.cywfm.ap_bssid_bcast,
 * ap_sec_vars, ap_wme_off_always (cywfmWlApBss), ap_regulatory.
 * Defaults are the recommended variants.  Context and locking: see
 * cywfm_ap.c.  Compiled, never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_ap.h"
#include "cywfm_wlif.h"

SYSCTL_DECL(_hw_cywfm);
static int cywfmApBssidBcast;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_bssid_bcast, CTLFLAG_RWTUN,
    &cywfmApBssidBcast, 0,
    "Access point: 1: SET_SSID with BSSID ff:ff:ff:ff:ff:ff, 0: zero");
static int cywfmApSecVars;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_sec_vars, CTLFLAG_RWTUN, &cywfmApSecVars,
    0, "Access point: 1: auth, wsec, wpa_auth as variables, 0: commands");
static int cywfmApWmeOffAlways;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_wme_off_always, CTLFLAG_RWTUN,
    &cywfmApWmeOffAlways, 0,
    "Access point: 1: wme_bss_disable 1 for every RSN network");
static int cywfmApRegulatory = -1;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_regulatory, CTLFLAG_RWTUN,
    &cywfmApRegulatory, 0,
    "Access point: SET_REGULATORY value at a start, -1: not sent");

/*
 * Copy what a start needs from the vap into st, com lock held (design
 * 1.4).  False, with a log line, without a fixed channel: automatic
 * channel selection is not offered.
 */
bool
cywfmApSnapshot(struct ieee80211vap *vap, struct cywfmApBssStart *st)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct ieee80211_node *ni = vap->iv_bss;
	struct cywfmWlApBss *b = &st->bss;

	IEEE80211_LOCK_ASSERT(ic);
	memset(b, 0, sizeof(*b));
	st->waitIe = false;
	if (!cywfmIfTarget(ic->ic_softc, vap, &st->slot, &st->ifIdx,
	    &st->bssCfg)) {
		printf("cywfm: ap: the second interface has gone\n");
		return (false);
	}
	/*
	 * T54: also beside a station, whose channel the start takes: with
	 * no channel, net80211's restarts (ENETRESET) would scan.
	 */
	if (vap->iv_des_chan == IEEE80211_CHAN_ANYC ||
	    ic->ic_bsschan == IEEE80211_CHAN_ANYC) {
		printf("cywfm: ap: no fixed channel: automatic channel "
		    "selection is not supported (ifconfig wlan0 channel N)\n");
		return (false);
	}
	b->ssidLen = MIN(ni->ni_esslen, CYWFM_WL_SSID_MAX);
	memcpy(b->ssid, ni->ni_essid, b->ssidLen);
	cywfmWideApChan(ic, &b->ch, &st->wide);	/* T53: width, centre */
	cywfmApIfSnap(vap, st);		/* T54: beside a station */
	b->hidden = (vap->iv_flags & IEEE80211_F_HIDESSID) != 0;
	b->isolate = (vap->iv_flags & IEEE80211_F_NOBRIDGE) != 0;
	b->bintval = ic->ic_bintval;
	b->dtim = vap->iv_dtim_period;
	b->privacy = (vap->iv_flags & IEEE80211_F_PRIVACY) != 0;
	b->wpa1 = (vap->iv_flags & IEEE80211_F_WPA1) != 0;
	b->wpa2 = (vap->iv_flags & IEEE80211_F_WPA2) != 0;
	/* T47: the security hostapd wants is only in this element. */
	if (vap->iv_rsn_ie != NULL) {
		b->rsnIeLen = 2 + (size_t)vap->iv_rsn_ie[1];
		memcpy(st->rsnIe, vap->iv_rsn_ie, b->rsnIeLen);
		b->rsnIe = st->rsnIe;
	}
	/* T62: WPA-PSK and WPA/WPA2 mixed, net80211's split of APPIE. */
	if (vap->iv_wpa_ie != NULL) {
		b->wpaIeLen = 2 + (size_t)vap->iv_wpa_ie[1];
		memcpy(st->wpaIe, vap->iv_wpa_ie, b->wpaIeLen);
		b->wpaIe = st->wpaIe;
	}
	cywfmKeysGroupCopy(vap, false, &st->keys);
	/* T48: WEP authentication from ifconfig's or hostapd's authmode. */
	b->auth = ni->ni_authmode == IEEE80211_AUTH_SHARED ?
	    CYWFM_WL_AUTH_SHARED : ni->ni_authmode == IEEE80211_AUTH_AUTO ?
	    CYWFM_WL_AUTH_AUTO : CYWFM_WL_AUTH_OPEN;
	b->wepTxKey = st->keys.tx;
	b->regulatory = CYWFM_WL_AP_UNKNOWN;
	b->secVars = cywfmApSecVars != 0;
	b->bssidBcast = cywfmApBssidBcast != 0;
	b->wmeOffAlways = cywfmApWmeOffAlways != 0;
	b->secondary = st->slot == CYWFM_IF_SECOND;	/* T54 */
	return (true);
}

/*
 * The values a stop writes back, read once before the first start
 * (firmware 3); a value the firmware does not answer stays UNKNOWN.
 */
void
cywfmApSaveRead(struct cywfmSoftc *sc, struct cywfmApBssStart *st)
{
	static const char *const names[] = { "arp_ol", "arpoe", "ndoe",
	    "mfp", "wme_bss_disable" };
	struct cywfmWlApSaved *s = &st->saved;
	int64_t *vals[] = { &s->arpOl, &s->arpoe, &s->ndoe, &s->mfp,
	    &s->wmeBssDisable };
	uint8_t buf[4];
	uint32_t v;
	size_t i, len;

	/* On the interface of the start; mfp per BSS (T54). */
	for (i = 0; i < nitems(names); i++)
		*vals[i] = cywfmVarGetIntIf(sc, st->ifIdx, i == 3 ? st->bssCfg :
		    CYWFM_WLIF_PLAIN, names[i], &v) == 0 ? (int64_t)v :
		    CYWFM_WL_AP_UNKNOWN;
	s->regulatory = cywfmCmdGet(sc, CYWFM_BCDC_CMD_GET_REGULATORY, NULL,
	    0, buf, sizeof(buf), &len) == 0 && len >= sizeof(buf) ?
	    (int64_t)le32dec(buf) : CYWFM_WL_AP_UNKNOWN;
	st->savedRead = true;
	st->savedSlot = st->slot;
	printf("cywfm: ap: firmware values kept for the stop: arp_ol %jd, "
	    "arpoe %jd, ndoe %jd, mfp %jd, wme_bss_disable %jd, regulatory "
	    "%jd (-1: not read)\n", (intmax_t)s->arpOl, (intmax_t)s->arpoe,
	    (intmax_t)s->ndoe, (intmax_t)s->mfp, (intmax_t)s->wmeBssDisable,
	    (intmax_t)s->regulatory);
}

/*
 * The steps of a start from the copy (cywfmWlApConfig()); false, with
 * one log line saying why, when the start is refused before any
 * command.
 */
bool
cywfmApPlan(struct cywfmApBssStart *st)
{
	struct cywfmWlApBss *b = &st->bss;
	struct cywfmWlApSec sec;
	enum cywfmWlResult res;

	st->waitIe = false;
	if (cywfmApRegulatory >= 0 &&
	    st->saved.regulatory != CYWFM_WL_AP_UNKNOWN)
		b->regulatory = cywfmApRegulatory;
	/* Without it the firmware has nothing to send with (T48). */
	if (cywfmWlSecOf(b->privacy, b->wpa1, b->wpa2) == CYWFM_WL_SEC_WEP &&
	    (b->wepTxKey >= CYWFM_WL_WEP_NKEY ||
	    st->keys.len[b->wepTxKey] == 0)) {
		printf("cywfm: ap: WEP access point without a transmit key "
		    "(ifconfig wlan0 weptxkey N)\n");
		return (false);
	}
	res = cywfmWlApConfig(b, &st->plan);
	if (res == CYWFM_WL_OK)
		return (true);
	if (cywfmWlApChanOk(&b->ch) != CYWFM_WL_OK)
		printf("cywfm: ap: channel %u at %u MHz (centre %u) refused "
		    "(%s): the firmware does not permit it for an access point "
		    "in the country set, or 2.4 GHz wider than 20 MHz, or a "
		    "width the firmware does not list (hw.cywfm.ap_wide)\n",
		    b->ch.ctl, b->ch.width, b->ch.centre,
		    cywfmWlResultName(res));
	else if (cywfmWlResultWaits(res)) {
		/*
		 * hostapd brings the vap up before it sets the SSID, and
		 * sets privacy and the WPA/RSN flags before it delivers the
		 * element: expected waits, not failures (T74).  Each line
		 * stays under the 128 bytes of PRINTF_BUFR_SIZE (T78), or
		 * another line can cut it.
		 */
		st->waitIe = true;
		if (res == CYWFM_WL_NO_SSID)
			printf("cywfm: ap: BSS start waits: %s, hostapd brings "
			    "the vap up before it sets the SSID; the start is "
			    "repeated\n", cywfmWlResultName(res));
		else
			printf("cywfm: ap: BSS start waits: %s (%s); the start "
			    "is repeated\n", cywfmWlResultName(res),
			    cywfmApSecName(b));
	} else if (res == CYWFM_WL_PAIR_DIFF)
		printf("cywfm: ap: BSS start refused before any command: %s: "
		    "the firmware builds both elements from one cipher word "
		    "and lists TKIP before CCMP, so a client would fail at "
		    "message 3 of 4 (IE does not match the beacon); give "
		    "wpa_pairwise and rsn_pairwise the same single cipher "
		    "(%s)\n", cywfmWlResultName(res), cywfmApSecName(b));
	else if (cywfmWlApSecurity(b, &sec) != CYWFM_WL_OK)
		printf("cywfm: ap: BSS start refused before any command: %s "
		    "(%s; offered: open, WEP, WPA2-PSK with CCMP only, "
		    "WPA-PSK and WPA/WPA2-PSK with TKIP or CCMP)\n",
		    cywfmWlResultName(res), cywfmApSecName(b));
	/* An SSID over 32 bytes, or beacon interval and DTIM that do not fit. */
	else
		printf("cywfm: ap: BSS start refused before any command: %s "
		    "(ssid length %zu: 1-32)\n", cywfmWlResultName(res),
		    b->ssidLen);
	return (false);
}

/*
 * Send the steps of st->plan in order, com lock not held, may sleep;
 * OP_KEYS sends the copied group and WEP keys (security 3).  Every
 * failed step is logged with its number; one that is not soft ends the
 * run with its errno.  start: a start (else a stop), whose SET_SSID is
 * marked as sent first (cywfmApSsidSent(), cywfm_aptry.c).
 */
int
cywfmApRun(struct cywfmSoftc *sc, const struct cywfmApBssStart *st,
    bool start)
{
	static const char *const opName[] = { [CYWFM_WL_AP_OP_CMD] = "command",
	    [CYWFM_WL_AP_OP_SSID] = "SET_SSID", [CYWFM_WL_AP_OP_KEYS] = "keys",
	    [CYWFM_WL_AP_OP_WAIT] = "wait" };
	const struct cywfmWlApPlan *plan = &st->plan;
	const struct cywfmWlApStep *s;
	int32_t status;
	const char *what = start ? "start" : "stop";
	size_t i;
	int error;

	for (i = 0; i < plan->n; i++) {
		s = &plan->step[i];
		status = 0;
		error = 0;
		switch (s->op) {
		case CYWFM_WL_AP_OP_CMD:
			error = cywfmCmdSetIntIf(sc, st->ifIdx, s->cmd, s->val);
			break;
		case CYWFM_WL_AP_OP_VAR:
			error = cywfmVarSetIntIf(sc, st->ifIdx, s->bss ?
			    st->bssCfg : CYWFM_WLIF_PLAIN, s->name, s->val);
			break;
		case CYWFM_WL_AP_OP_SSID:
			if (start)
				cywfmApSsidSent();
			error = cywfmCtlCallIf(sc, st->ifIdx, s->cmd, true,
			    plan->ssidParams,
			    sizeof(plan->ssidParams), sizeof(plan->ssidParams),
			    NULL, 0, NULL, &status);
			break;
		case CYWFM_WL_AP_OP_KEYS:
			error = cywfmKeysGroupSendIf(sc, st->ifIdx, s->bss ?
			    st->bssCfg : CYWFM_WLIF_PLAIN, &st->keys, "ap");
			break;
		case CYWFM_WL_AP_OP_WAIT:
			pause_sbt("cywfmap", SBT_1MS * s->val, 0, 0);
			break;
		}
		if (error == 0)
			continue;
		printf("cywfm: ap: %s step %zu failed: %s, command %u, value "
		    "%u: firmware status %d, errno %d%s\n", what, i + 1,
		    s->op == CYWFM_WL_AP_OP_VAR ? s->name : opName[s->op],
		    s->cmd, s->val, status, error,
		    s->soft ? " (soft, next step)" : "");
		if (!s->soft)
			return (error);
	}
	return (0);
}
