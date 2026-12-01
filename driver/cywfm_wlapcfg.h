/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: the security of a BSS and the ordered firmware
 * settings of its start and stop, with no kernel dependencies (host
 * tests: tests/test_wlap.c).  Spec references as in cywfm_wlap.h.
 *
 * A plan is a list of steps the kernel side sends in order, each with
 * cywfmCmdSetInt() (OP_CMD), cywfmVarSetInt() (OP_VAR) or
 * cywfmCtlCall() (OP_SSID, the plan's 52 bytes of SET_SSID parameters,
 * cywfmWlSsidJoinParams() layout).  OP_KEYS: every set group and WEP
 * key of the vap again (cywfmWlKey() entries), since the firmware drops
 * WEP keys at DOWN (security 3).  OP_WAIT: sleep, no command.  A failed
 * step that is not soft ends the start: log it and give up (net80211
 * 1.4); a soft one is logged and the next step runs.  struct
 * cywfmWlApPlan is about 650 bytes: allocate it or keep it in the
 * softc rather than on a deep stack.
 */

#ifndef _CYWFM_WLAPCFG_H_
#define	_CYWFM_WLAPCFG_H_

#include "cywfm_wlap.h"

#define	CYWFM_WL_AP_STEPS_MAX	24	/* steps of a start or a stop */
#define	CYWFM_WL_AP_STOP_WAIT_MS 400	/* deauths outstanding (firmware 3) */
#define	CYWFM_WL_AP_UNKNOWN	(-1)	/* saved value not read */

/* Security of a BSS start (security 1). */
struct cywfmWlApSec {
	enum cywfmWlSec	sec;		/* open, WEP, WPA, WPA2 (or mixed) */
	struct cywfmWlSecSet set;	/* auth, wsec, wpa_auth */
	uint32_t	mfp;		/* always 0: no 802.11w */
	int32_t		wmeBssDisable;	/* WPA2 only; else UNKNOWN: not sent */
};

/*
 * A BSS start as the kernel side snapshots it from the vap (net80211
 * 1.4).  auth: IEEE80211_AUTH_OPEN, SHARED, AUTO map to the cywfmWlAuth
 * of the same name (read for WEP only).  The last three fields pick
 * variants the spec leaves open; false is the recommended one.
 */
struct cywfmWlApBss {
	uint8_t		ssid[CYWFM_WL_SSID_MAX];
	size_t		ssidLen;	/* 1-32 */
	struct cywfmWlApChan ch;	/* channel and width (T53) */
	bool		hidden;		/* F_HIDESSID: closednet 1 */
	bool		isolate;	/* F_NOBRIDGE: ap_isolate 1 */
	uint32_t	bintval;	/* TU, 0: firmware default */
	uint32_t	dtim;		/* 1-255, 0: firmware default */
	bool		privacy, wpa1, wpa2;	/* F_PRIVACY, F_WPA1, F_WPA2 */
	enum cywfmWlAuth auth;		/* WEP: from ni_authmode of iv_bss */
	uint32_t	wepTxKey;	/* WEP: iv_def_txkey, 0-3 */
	const uint8_t	*rsnIe;		/* WPA2: copy of iv_rsn_ie */
	size_t		rsnIeLen;
	const uint8_t	*wpaIe;		/* WPA1 (T62): copy of iv_wpa_ie */
	size_t		wpaIeLen;
	int32_t		regulatory;	/* SET_REGULATORY value, <0: not sent */
	bool		secVars;	/* auth, wsec, wpa_auth as variables */
	bool		bssidBcast;	/* SET_SSID BSSID ff:..:ff, not zero */
	bool		wmeOffAlways;	/* wme_bss_disable 1 for every RSN */
	/* T54: a second interface (bsscfg not 0) beside a station. */
	bool		secondary;
};

/*
 * Values read once before the first start, written back at the stop;
 * CYWFM_WL_AP_UNKNOWN: not read, not written (firmware 3).
 */
struct cywfmWlApSaved {
	int64_t		arpOl, arpoe, ndoe;	/* offloads */
	int64_t		mfp, wmeBssDisable;
	int64_t		regulatory;	/* GET_REGULATORY answer */
};

/* What one step of a plan does. */
enum cywfmWlApOp {
	CYWFM_WL_AP_OP_CMD = 1,	/* command cmd, 32-bit val */
	CYWFM_WL_AP_OP_VAR,	/* variable name, 32-bit val */
	CYWFM_WL_AP_OP_SSID,	/* SET_SSID with the plan's ssidParams */
	CYWFM_WL_AP_OP_KEYS,	/* send every set group and WEP key again */
	CYWFM_WL_AP_OP_WAIT	/* sleep val milliseconds */
};

struct cywfmWlApStep {
	enum cywfmWlApOp op;
	uint32_t	cmd;		/* OP_CMD, OP_SSID */
	const char	*name;		/* OP_VAR: a string constant */
	uint32_t	val;		/* OP_CMD, OP_VAR; ms for OP_WAIT */
	bool		soft;		/* failure is logged, next step runs */
	/*
	 * OP_VAR, OP_KEYS: per BSS, so with the "bsscfg:" prefix on a
	 * second interface; only in its plans (T54).
	 */
	bool		bss;
};

/* The ordered firmware settings of a start or a stop. */
struct cywfmWlApPlan {
	struct cywfmWlApStep step[CYWFM_WL_AP_STEPS_MAX];
	size_t		n;
	uint8_t		ssidParams[CYWFM_WL_SSIDJOIN_LEN];
};

/* --- cywfm_wlapsec.c ---------------------------------------------- */

/*
 * Security of a start from bss (security 1, 2, 6; net80211 5): open;
 * WEP with bss->auth (open, shared, auto); WPA2-PSK when the RSN
 * element names group and pairwise CCMP, AKM PSK (00-0f-ac:2), no MFPC
 * or MFPR: wsec 4 (AES), wpa_auth 0x80, mfp 0, wme_bss_disable 0 when
 * the RSN capabilities have replay counter bits (2-3), else 1 (Linux
 * rule; wmeOffAlways: 1 always).
 * T62, never run: WPA-PSK (wpa1 alone) from the WPA element (vendor
 * 00:50:f2 type 1, version 1, AKM 00:50:f2:2, TKIP or CCMP): wpa_auth
 * 0x04, wsec the bits of its ciphers (TKIP 2, AES 4), no
 * wme_bss_disable.  WPA/WPA2 mixed (wpa1 and wpa2 with both elements):
 * wpa_auth 0x84 (OpenBSD bwfm(4)), wsec the bits of both elements,
 * whose RSN element may then name TKIP too and whose group ciphers must
 * agree; wme_bss_disable by the RSN rule.  wpa1 and wpa2 without a WPA
 * element: WPA2 alone, as before T62.  TKIP in a WPA2-only element,
 * other AKMs, 802.11w, different group ciphers: CYWFM_WL_UNSUPPORTED;
 * WPA or WPA2 with the element not delivered yet (hostapd sets
 * privacy and the flags first): NO_IE, a wait; an element that is
 * there but unreadable: BAD_IE.
 * T73: a mixed network whose pairwise lists the firmware's single wsec
 * word cannot reproduce (the lists differ, or an element lists two
 * ciphers: the firmware's order, TKIP first, is not hostapd's):
 * CYWFM_WL_PAIR_DIFF; wpa_supplicant would fail at message 3 of 4.
 */
enum cywfmWlResult cywfmWlApSecurity(const struct cywfmWlApBss *bss,
	    struct cywfmWlApSec *sec);

/* --- cywfm_wlapcfg.c ---------------------------------------------- */

/*
 * The ordered steps of a BSS start (firmware 2, security 1, 3): mpc 0,
 * arp_ol/arpoe/ndoe 0, SET_REGULATORY, SET_BCNPRD, SET_DTIMPRD (each
 * when given), DOWN, apsta 0, SET_INFRA 1, SET_AP 1, chanspec, UP, then
 * security (wme_bss_disable for WPA2, auth, wsec, mfp, wpa_auth: Linux
 * order; for WPA-PSK the same without wme_bss_disable, mfp a hard step
 * as for WPA2, soft for open and WEP), OP_KEYS and SET_KEY_PRIMARY for
 * WEP, OP_KEYS for WPA and WPA2, the
 * 52-byte SET_SSID (count 0, BSSID zero or broadcast), closednet,
 * ap_isolate; the chanspec is cywfmWlApChanspec().  Errors: channel
 * (cywfmWlApChanOk()), NO_SSID (T74: SSID empty, a wait, checked
 * before the security), BAD_SSID (over 32 bytes), BAD_LEN
 * (bintval over 65535, dtim over 255), BAD_KEY (wepTxKey over 3), and
 * those of cywfmWlApSecurity(); *plan is then empty.
 */
enum cywfmWlResult cywfmWlApConfig(const struct cywfmWlApBss *bss,
	    struct cywfmWlApPlan *plan);

/*
 * The ordered steps of a stop (firmware 3), every one soft: wait 400
 * ms, closednet 0, SET_SSID all zero, DOWN, SET_AP 0, SET_REGULATORY
 * back, UP, mpc 1, offloads, mfp and wme_bss_disable back (each saved
 * value only when known).  The kernel side must send DOWN, SET_INFRA
 * and UP on the next station join.  Always CYWFM_WL_OK.
 */
enum cywfmWlResult cywfmWlApConfigStop(const struct cywfmWlApSaved *saved,
	    struct cywfmWlApPlan *plan);

/*
 * T54, docs/multi-vap.md 1.3-1.5: with bss->secondary set,
 * cywfmWlApConfig() leaves out what acts on the whole radio or on the
 * station beside it (DOWN, apsta 0, SET_REGULATORY) and sends the
 * security as variables (auth, wsec, wpa_auth, mfp), marked bss like
 * OP_KEYS, as Linux brcmf_cfg80211_start_ap() does for an interface
 * other than 0 on a chip with mchan; every other step as for bsscfg 0.
 * The plans of bsscfg 0 are unchanged, bss false in every step.
 */

/*
 * The stop of a second interface's BSS, every step soft: wait 400 ms,
 * the empty SET_SSID alone stops it (no closednet 0, DOWN, SET_AP 0,
 * SET_REGULATORY or UP, which would reach the station), mpc 1 when
 * mpcBack (Linux), offloads, mfp (bss) and wme_bss_disable back when
 * known.  Always CYWFM_WL_OK.
 */
enum cywfmWlResult cywfmWlApConfigStopSecond(
	    const struct cywfmWlApSaved *saved, bool mpcBack,
	    struct cywfmWlApPlan *plan);

/* --- cywfm_wlapgate.c --------------------------------------------- */

/* What a hostap vap's move into RUN does with its BSS (net80211 1.5). */
enum cywfmWlApGo {
	CYWFM_WL_APGO_START = 0,	/* start as the snapshot says */
	CYWFM_WL_APGO_DOWN,		/* ifnet not up and running: none */
	CYWFM_WL_APGO_HOLD		/* a secured BSS left open: none */
};

/*
 * The inputs of the decision.  ifUp: IFNET_IS_UP_RUNNING() of the
 * vap's ifnet; sec: the snapshot's security (cywfmWlSecOf()); held: a
 * start with security took since the ifnet was last down.
 */
struct cywfmWlApGate {
	bool		ifUp;
	enum cywfmWlSec	sec;
	bool		held;
};

/*
 * DOWN when the ifnet is not up and running (net80211 dropped the
 * down while the driver's stop ran with the com lock dropped, and the
 * vap came back to RUN); HOLD when held and sec is open (hostapd's
 * teardown cleared privacy and the element of a running secured BSS);
 * else START.  DOWN and HOLD send nothing; the caller moves the vap to
 * INIT.
 */
enum cywfmWlApGo cywfmWlApGateRun(const struct cywfmWlApGate *g);

/*
 * held after a start that took (started: true when g->sec is not
 * open) or after a move out of RUN (started false: kept while g->ifUp,
 * which is a restart; cleared when the ifnet is down, an explicit
 * stop).
 */
bool	cywfmWlApGateHeld(const struct cywfmWlApGate *g, bool started);

/*
 * A hostap vap seen from the retry check (net80211 1.6).  vap: the
 * driver's slot still holds it (no destroy, no unload); init: iv_state
 * INIT and settled (no transition queued or running: iv_nstate_n 0,
 * iv_nstate equal to iv_state); run: iv_state RUN and settled; bssUp:
 * the firmware's BSS runs (cywfmApGen()); adminUp: IFF_UP on its ifnet;
 * running: IFF_DRV_RUNNING; resume: IEEE80211_FEXT_RESUME (a suspend
 * net80211 undoes itself); second: this is the late check,
 * CYWFM_WL_AP_RETRY_MS after a first one that asked for it.
 */
struct cywfmWlApRetry {
	bool	vap;
	bool	init;
	bool	run;
	bool	bssUp;
	bool	adminUp;
	bool	running;
	bool	resume;
	bool	second;
};

/*
 * What the retry check does.  SIOCSIFFLAGS sets IFF_UP before it calls
 * the vap's ioctl, with no lock between (net/if.c 2614-2617 of 15.1), so
 * a first check can see an up the ioctl has not handled yet; only a
 * second look, later, tells a lost up from one in flight.
 */
enum cywfmWlApRetryGo {
	CYWFM_WL_APRETRY_NONE = 0,	/* nothing lost: leave the vap */
	CYWFM_WL_APRETRY_AGAIN,		/* look once more, later */
	CYWFM_WL_APRETRY_START,		/* the up was lost: start the vap */
	CYWFM_WL_APRETRY_INIT		/* stuck in RUN, down: to INIT */
};

#define	CYWFM_WL_AP_RETRY_MS	100	/* first check to the second */

/*
 * INIT: NONE unless the interface is up and its vap sits in INIT,
 * settled and not running (an up net80211 dropped, or one still on its
 * way through the ioctl); then AGAIN from the first check, START from
 * the second: the caller starts the vap as SIOCSIFFLAGS would have,
 * ieee80211_start_locked().  An up the ioctl handled in between set
 * IFF_DRV_RUNNING, a down cleared IFF_UP: the second check is NONE.
 * RUN, settled, no BSS, not running (no ioctl moves such a vap): AGAIN
 * from the first check; the second gives START with IFF_UP, else INIT
 * (the caller asks net80211 for INIT, as the lost down would have).  A
 * running vap, a BSS, a resume or no vap: NONE.
 */
enum cywfmWlApRetryGo cywfmWlApGateRetry(const struct cywfmWlApRetry *r);

#endif /* _CYWFM_WLAPCFG_H_ */
