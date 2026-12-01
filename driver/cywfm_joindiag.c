/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: diagnostics of the first join after a load (T43c).  On the
 * Pi 4 about half of the first joins end in an authentication timeout
 * (docs/boards.md, T43b and T43c).  Two diagnostic tunables, both off
 * by default, so a load sends what it sent before:
 *
 *   hw.cywfm.init_set   a mask of settings Linux brcmfmac and OpenBSD
 *                       bwfm(4) send at start and this module does not,
 *                       sent once after the net80211 attach:
 *                         1  scan times: SET_SCAN_CHANNEL_TIME (185)
 *                            40 ms, SET_SCAN_UNASSOC_TIME (187) 40 ms,
 *                            SET_SCAN_PASSIVE_TIME (258) 120 ms (both)
 *                         2  "mpc" 1 (both)
 *                         4  "join_pref": RSSI delta 8 for 5 GHz, then
 *                            RSSI (both, brcmf_c_set_joinpref_default)
 *                         8  "bcn_timeout" 4 (brcmfmac with roaming
 *                            off)
 *                        16  SET_INFRA 1 with the radio still down, as
 *                            both drivers set it once at start: with
 *                            hw.cywfm.join_down=0 the first join then
 *                            sends no DOWN and UP either
 *                        32  SET_BAND (142) 2: the radio stays on 2.4 GHz
 *                            (scans and joins); neither driver sends it,
 *                            it tells whether the 5 GHz side of the
 *                            first scans matters
 *                       A setting the firmware refuses is logged and
 *                       the load goes on.
 *   hw.cywfm.join_counters  1: read the firmware's frame counters
 *                       before each join's first command and again at
 *                       its authentication result, and log the 32-bit
 *                       words that changed with their offsets (layout
 *                       in docs/sysctl.md, "The counters answer").
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wllink.h"

#define	CYWFM_CMD_SCAN_CHANNEL_TIME	185
#define	CYWFM_CMD_SCAN_UNASSOC_TIME	187
#define	CYWFM_CMD_SCAN_PASSIVE_TIME	258
#define	CYWFM_INIT_SCAN_TIMES		0x01
#define	CYWFM_INIT_MPC			0x02
#define	CYWFM_INIT_JOIN_PREF		0x04
#define	CYWFM_INIT_BCN_TIMEOUT		0x08
#define	CYWFM_INIT_INFRA		0x10
#define	CYWFM_INIT_BAND_2G		0x20
#define	CYWFM_CMD_SET_BAND		142	/* WLC_SET_BAND */
#define	CYWFM_BAND_2G			2	/* WLC_BAND_2G; 0 is auto */
#define	CYWFM_CNT_READ			896	/* the read that succeeds */
#define	CYWFM_CNT_LOG			24	/* changed words per log line */

CTASSERT(CYWFM_CNT_READ <= CYWFM_CTL_RX_MAX);
CTASSERT(CYWFM_WL_CNT_MAX <= CYWFM_CNT_READ);

static int cywfmInitSet;
static int cywfmJoinCounters;
SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, init_set, CTLFLAG_RDTUN, &cywfmInitSet, 0,
    "Start settings of brcmfmac/bwfm to send (mask, T43c diagnostic)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, join_counters, CTLFLAG_RWTUN,
    &cywfmJoinCounters, 0,
    "1: log frame counter changes from each join to its result (T43c)");

/* Two reads of one join; the event task and the join never overlap. */
static uint8_t	cywfmCntBefore[CYWFM_CNT_READ];
static uint8_t	cywfmCntAfter[CYWFM_CNT_READ];
static size_t	cywfmCntLen;		/* 0: no read pending */

/* brcmf_c_set_joinpref_default(): two 4-byte entries. */
static const uint8_t cywfmJoinPref[] = {
	4, 2, 8, 1,		/* RSSI delta, length 2, gain 8, 5 GHz */
	1, 2, 0, 0,		/* RSSI, length 2 */
};

static void
cywfmInitLog(const char *what, int error)
{

	if (error == 0)
		printf("cywfm: init_set: %s sent\n", what);
	else
		printf("cywfm: init_set: %s refused, errno %d\n", what, error);
}

/*
 * After the net80211 attach: the settings of hw.cywfm.init_set.  The
 * return value tells cywfm_assoc.c that the infrastructure mode is
 * set.
 */
bool
cywfmJoinDiagInit(struct cywfmSoftc *sc)
{
	int error;

	if (cywfmInitSet == 0)
		return (false);
	printf("cywfm: init_set 0x%x\n", cywfmInitSet);
	if ((cywfmInitSet & CYWFM_INIT_SCAN_TIMES) != 0) {
		error = cywfmCmdSetInt(sc, CYWFM_CMD_SCAN_CHANNEL_TIME, 40);
		if (error == 0)
			error = cywfmCmdSetInt(sc,
			    CYWFM_CMD_SCAN_UNASSOC_TIME, 40);
		if (error == 0)
			error = cywfmCmdSetInt(sc,
			    CYWFM_CMD_SCAN_PASSIVE_TIME, 120);
		cywfmInitLog("scan times 40/40/120 ms", error);
	}
	if ((cywfmInitSet & CYWFM_INIT_MPC) != 0)
		cywfmInitLog("mpc 1", cywfmVarSetInt(sc, "mpc", 1));
	if ((cywfmInitSet & CYWFM_INIT_JOIN_PREF) != 0)
		cywfmInitLog("join_pref", cywfmVarSet(sc, "join_pref",
		    cywfmJoinPref, sizeof(cywfmJoinPref)));
	if ((cywfmInitSet & CYWFM_INIT_BCN_TIMEOUT) != 0)
		cywfmInitLog("bcn_timeout 4",
		    cywfmVarSetInt(sc, "bcn_timeout", 4));
	if ((cywfmInitSet & CYWFM_INIT_BAND_2G) != 0)
		cywfmInitLog("band 2.4 GHz", cywfmCmdSetInt(sc,
		    CYWFM_CMD_SET_BAND, CYWFM_BAND_2G));
	if ((cywfmInitSet & CYWFM_INIT_INFRA) == 0)
		return (false);
	error = cywfmCmdSetInt(sc, CYWFM_BCDC_CMD_SET_INFRA, 1);
	cywfmInitLog("infra 1", error);
	return (error == 0);
}

/* Before a join's first command. */
void
cywfmJoinDiagBefore(struct cywfmSoftc *sc)
{
	size_t len;

	cywfmCntLen = 0;
	if (cywfmJoinCounters == 0)
		return;
	if (cywfmVarGet(sc, "counters", cywfmCntBefore,
	    sizeof(cywfmCntBefore), &len) != 0)
		return;
	if (cywfmWlCounters(cywfmCntBefore, len, &cywfmCntLen) != CYWFM_WL_OK) {
		printf("cywfm: join counters: answer of %zu bytes not read "
		    "(version %u)\n", len, cywfmCntBefore[0]);
		cywfmCntLen = 0;
	}
}

/* At the join's authentication result: what changed since. */
void
cywfmJoinDiagResult(struct cywfmSoftc *sc, unsigned status)
{
	struct cywfmWlCntDelta d[CYWFM_CNT_LOG];
	char line[CYWFM_CNT_LOG * 16 + 1];
	size_t i, n, len, cntLen, pos = 0;

	if (cywfmCntLen == 0)
		return;
	cntLen = cywfmCntLen;
	cywfmCntLen = 0;
	if (cywfmVarGet(sc, "counters", cywfmCntAfter, sizeof(cywfmCntAfter),
	    &len) != 0 || cywfmWlCounters(cywfmCntAfter, len, &len) !=
	    CYWFM_WL_OK || len != cntLen)
		return;
	n = cywfmWlCountersDiff(cywfmCntBefore, cywfmCntAfter, cntLen, d,
	    nitems(d));
	line[0] = '\0';
	for (i = 0; i < MIN(n, nitems(d)); i++) {
		if (pos >= sizeof(line))
			break;
		pos += snprintf(line + pos, sizeof(line) - pos, " %u:%+d",
		    d[i].off, (int32_t)d[i].delta);
	}
	printf("cywfm: join counters, authentication status %u: %zu "
	    "changed%s\n", status, n, line);
}
