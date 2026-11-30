/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: the ordered firmware settings of a BSS start and
 * stop.  Contract and spec references in cywfm_wlap.h.  No kernel
 * dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlapcfg.h"

#define	CYWFM_WL_WEP_TX_MAX	3	/* highest WEP key slot */

/* Append a step; a plan never holds more than CYWFM_WL_AP_STEPS_MAX. */
static void
cywfmWlApAdd(struct cywfmWlApPlan *plan, enum cywfmWlApOp op, uint32_t cmd,
    const char *name, uint32_t val, bool soft)
{
	struct cywfmWlApStep *st;

	if (plan->n < CYWFM_WL_AP_STEPS_MAX) {
		st = &plan->step[plan->n++];
		st->op = op;
		st->cmd = cmd;
		st->name = name;
		st->val = val;
		st->soft = soft;
	}
}

static void
cywfmWlApCmd(struct cywfmWlApPlan *plan, uint32_t cmd, uint32_t val,
    bool soft)
{

	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_CMD, cmd, NULL, val, soft);
}

static void
cywfmWlApVar(struct cywfmWlApPlan *plan, const char *name, uint32_t val,
    bool soft)
{

	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_VAR, 0, name, val, soft);
}

/*
 * The step just added is a per-BSS one (T54: second interface only);
 * every caller has added one, so plan->n is not 0.
 */
static void
cywfmWlApPerBss(struct cywfmWlApPlan *plan, bool secondary)
{

	if (secondary)
		plan->step[plan->n - 1].bss = true;
}

/*
 * A security value as the variable name or as the command cmd; on a
 * second interface always the variable, per BSS (Linux bsscfg form).
 */
static void
cywfmWlApSecStep(struct cywfmWlApPlan *plan, const struct cywfmWlApBss *bss,
    const char *name, uint32_t cmd, uint32_t val)
{

	if (bss->secVars || bss->secondary) {
		cywfmWlApVar(plan, name, val, false);
		cywfmWlApPerBss(plan, bss->secondary);
	} else
		cywfmWlApCmd(plan, cmd, val, false);
}

/* Step 12 and 13 of firmware 2: security, keys, WEP transmit key. */
static void
cywfmWlApSecSteps(struct cywfmWlApPlan *plan, const struct cywfmWlApBss *bss,
    const struct cywfmWlApSec *sec)
{
	bool wpa2 = sec->sec == CYWFM_WL_SEC_WPA2;

	if (wpa2)
		cywfmWlApVar(plan, "wme_bss_disable",
		    (uint32_t)sec->wmeBssDisable, false);
	cywfmWlApSecStep(plan, bss, "auth", CYWFM_BCDC_CMD_SET_AUTH,
	    sec->set.auth);
	cywfmWlApSecStep(plan, bss, "wsec", CYWFM_BCDC_CMD_SET_WSEC,
	    sec->set.wsec);
	/* Hard for WPA and WPA2 (T62: WPA-PSK too), soft for open and WEP. */
	cywfmWlApVar(plan, "mfp", sec->mfp, !sec->set.handshake);
	cywfmWlApPerBss(plan, bss->secondary);
	cywfmWlApSecStep(plan, bss, "wpa_auth", CYWFM_BCDC_CMD_SET_WPA_AUTH,
	    sec->set.wpaAuth);
	if (sec->sec != CYWFM_WL_SEC_OPEN) {
		cywfmWlApAdd(plan, CYWFM_WL_AP_OP_KEYS, 0, NULL, 0, false);
		cywfmWlApPerBss(plan, bss->secondary);
	}
	if (sec->sec == CYWFM_WL_SEC_WEP)
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_KEY_PRIMARY,
		    bss->wepTxKey, true);
}

/* Check the inputs of a start and build its SET_SSID parameters. */
static enum cywfmWlResult
cywfmWlApCheck(const struct cywfmWlApBss *bss, struct cywfmWlApSec *sec,
    struct cywfmWlApPlan *plan)
{
	struct cywfmWlJoin join;
	enum cywfmWlResult res;
	size_t len;

	res = cywfmWlApChanOk(&bss->ch);
	if (res != CYWFM_WL_OK)
		return (res);
	if (bss->bintval > 0xffff || bss->dtim > 0xff)
		return (CYWFM_WL_BAD_LEN);
	/* T74: hostapd brings the vap up before the SSID: a wait, first. */
	if (bss->ssidLen == 0)
		return (CYWFM_WL_NO_SSID);
	res = cywfmWlApSecurity(bss, sec);
	if (res != CYWFM_WL_OK)
		return (res);
	if (sec->sec == CYWFM_WL_SEC_WEP && bss->wepTxKey > CYWFM_WL_WEP_TX_MAX)
		return (CYWFM_WL_BAD_KEY);
	memset(&join, 0, sizeof(join));
	memcpy(join.ssid, bss->ssid, sizeof(join.ssid));
	join.ssidLen = bss->ssidLen;
	if (bss->bssidBcast)
		memset(join.bssid, 0xff, sizeof(join.bssid));
	return (cywfmWlSsidJoinParams(&join, plan->ssidParams,
	    sizeof(plan->ssidParams), &len));
}

enum cywfmWlResult
cywfmWlApConfig(const struct cywfmWlApBss *bss, struct cywfmWlApPlan *plan)
{
	struct cywfmWlApSec sec;
	enum cywfmWlResult res;

	memset(plan, 0, sizeof(*plan));
	res = cywfmWlApCheck(bss, &sec, plan);
	if (res != CYWFM_WL_OK) {
		memset(plan, 0, sizeof(*plan));
		return (res);
	}
	cywfmWlApVar(plan, "mpc", 0, true);
	cywfmWlApVar(plan, "arp_ol", 0, true);
	cywfmWlApVar(plan, "arpoe", 0, true);
	cywfmWlApVar(plan, "ndoe", 0, true);
	/* T54: the radio's, not the second interface's to change. */
	if (bss->regulatory >= 0 && !bss->secondary)
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_REGULATORY,
		    (uint32_t)bss->regulatory, true);
	if (bss->bintval != 0)
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_BCNPRD, bss->bintval, false);
	if (bss->dtim != 0)
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_DTIMPRD, bss->dtim, false);
	/* T54: DOWN and apsta 0 would end the station's link (1.4). */
	if (!bss->secondary) {
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_DOWN, 1, false);
		cywfmWlApVar(plan, "apsta", 0, true);
	}
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_INFRA, 1, false);
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_AP, 1, false);
	cywfmWlApVar(plan, "chanspec", cywfmWlApChanspec(&bss->ch), false);
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_UP, 1, false);
	cywfmWlApSecSteps(plan, bss, &sec);
	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_SSID, CYWFM_BCDC_CMD_SET_SSID, NULL,
	    0, false);
	cywfmWlApVar(plan, "closednet", bss->hidden, false);
	cywfmWlApVar(plan, "ap_isolate", bss->isolate, !bss->isolate);
	return (CYWFM_WL_OK);
}

/* A saved value that was read: a 32-bit word, not UNKNOWN. */
static bool
cywfmWlApKnown(int64_t v)
{

	return (v >= 0 && v <= (int64_t)UINT32_MAX);
}

/* A saved variable back, when it was read; bss: per BSS (T54). */
static void
cywfmWlApRestore(struct cywfmWlApPlan *plan, const char *name, int64_t v,
    bool bss)
{

	if (cywfmWlApKnown(v)) {
		cywfmWlApVar(plan, name, (uint32_t)v, true);
		cywfmWlApPerBss(plan, bss);
	}
}

/* The saved values back at the end of a stop. */
static void
cywfmWlApRestoreAll(struct cywfmWlApPlan *plan,
    const struct cywfmWlApSaved *saved, bool secondary)
{

	cywfmWlApRestore(plan, "arp_ol", saved->arpOl, false);
	cywfmWlApRestore(plan, "arpoe", saved->arpoe, false);
	cywfmWlApRestore(plan, "ndoe", saved->ndoe, false);
	cywfmWlApRestore(plan, "mfp", saved->mfp, secondary);
	cywfmWlApRestore(plan, "wme_bss_disable", saved->wmeBssDisable, false);
}

enum cywfmWlResult
cywfmWlApConfigStop(const struct cywfmWlApSaved *saved,
    struct cywfmWlApPlan *plan)
{

	memset(plan, 0, sizeof(*plan));
	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_WAIT, 0, NULL,
	    CYWFM_WL_AP_STOP_WAIT_MS, true);
	cywfmWlApVar(plan, "closednet", 0, true);
	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_SSID, CYWFM_BCDC_CMD_SET_SSID, NULL,
	    0, true);
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_DOWN, 1, true);
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_AP, 0, true);
	if (cywfmWlApKnown(saved->regulatory))
		cywfmWlApCmd(plan, CYWFM_BCDC_CMD_SET_REGULATORY,
		    (uint32_t)saved->regulatory, true);
	cywfmWlApCmd(plan, CYWFM_BCDC_CMD_UP, 1, true);
	cywfmWlApVar(plan, "mpc", 1, true);
	cywfmWlApRestoreAll(plan, saved, false);
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlApConfigStopSecond(const struct cywfmWlApSaved *saved, bool mpcBack,
    struct cywfmWlApPlan *plan)
{

	memset(plan, 0, sizeof(*plan));
	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_WAIT, 0, NULL,
	    CYWFM_WL_AP_STOP_WAIT_MS, true);
	cywfmWlApAdd(plan, CYWFM_WL_AP_OP_SSID, CYWFM_BCDC_CMD_SET_SSID, NULL,
	    0, true);
	if (mpcBack)
		cywfmWlApVar(plan, "mpc", 1, true);
	cywfmWlApRestoreAll(plan, saved, true);
	return (CYWFM_WL_OK);
}
