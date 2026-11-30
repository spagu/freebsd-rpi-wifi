/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: what the two BSS files of access point mode share (kernel
 * only): cywfm_ap.c runs the lifecycle from iv_newstate, cywfm_apcfg.c
 * copies the vap and sends the ordered steps of cywfm_wlapcfg.h,
 * cywfm_aptry.c ties late actions to the start attempt.  Everything
 * here is used from net80211's task only (cywfm_ap.c).
 */

#ifndef _CYWFM_AP_H_
#define	_CYWFM_AP_H_

#include "cywfm_wlapcfg.h"
#include "cywfm_wide.h"
#include "cywfm_wldfs.h"

/* A BSS start: the vap's values, the firmware's at load, the steps. */
struct cywfmApBssStart {
	struct cywfmWlApPlan plan;
	struct cywfmWlApBss bss;
	struct cywfmWlApSaved saved;
	struct cywfmGroupKeys keys;	/* group and WEP keys, sent again */
	uint8_t		rsnIe[2 + 255];	/* copy of hostapd's iv_rsn_ie */
	uint8_t		wpaIe[2 + 255];	/* T62: copy of its iv_wpa_ie */
	struct cywfmWlWide wide;	/* T53: the firmware's list, copied */
	bool		savedRead;	/* saved holds the values at load */
	u_int		savedSlot;	/* the interface they were read on */
	/* T54: where the start goes (cywfm_apif.c); slot 0: as before. */
	u_int		slot;		/* interface entry of the vap */
	uint8_t		ifIdx;		/* firmware interface: BCDC header */
	int		bssCfg;		/* bsscfg of prefixed variables, or
					   CYWFM_WLIF_PLAIN on slot 0 */
	bool		staRun;		/* a station vap is in RUN */
	bool		waitIe;		/* plan refused: waits for hostapd */
};

/* cywfm_apcfg.c */
bool	cywfmApSnapshot(struct ieee80211vap *vap, struct cywfmApBssStart *st);
void	cywfmApSaveRead(struct cywfmSoftc *sc, struct cywfmApBssStart *st);
bool	cywfmApPlan(struct cywfmApBssStart *st);
int	cywfmApRun(struct cywfmSoftc *sc, const struct cywfmApBssStart *st,
	    bool start);
const char *cywfmApSecName(const struct cywfmWlApBss *b);

/* cywfm_apif.c: a start on the second interface (T54) */
void	cywfmApIfSnap(struct ieee80211vap *vap, struct cywfmApBssStart *st);
void	cywfmApIfChannel(struct cywfmSoftc *sc, struct cywfmApBssStart *st);
bool	cywfmApIfStopPlan(struct cywfmApBssStart *st);

/* cywfm_apdfsprep.c: the firmware's list and marks, the gate, BSS down */
bool	cywfmApDfsPrepare(struct cywfmSoftc *sc,
	    const struct ieee80211vap *vap, struct cywfmApBssStart *st,
	    bool *radar);

void	cywfmApDfsReset(void);

/* cywfm_apdfs.c: a start on a radar channel follows the firmware (T53) */
extern u_int	cywfmApDfsSt;		/* enum cywfmWlDfsState, atomic */
extern u_int	cywfmApDfsStops;	/* hw.cywfm.ap_dfs_stops */
void	cywfmApDfsBegin(struct cywfmSoftc *sc, u_int gen, uint16_t cs);
void	cywfmApDfsEnd(void);
void	cywfmApDfsDown(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
	    const char *why);
void	cywfmApDfsAttach(struct cywfmSoftc *sc);
void	cywfmApDfsDetach(void);

/* cywfm_aptry.c: the start attempt, its give-up task, SET_SSID failed,
 * the retry of a dropped interface-up */
void	cywfmApTryNext(void);
void	cywfmApGiveUpQueue(void);
void	cywfmApRetryQueue(struct ieee80211com *ic);
void	cywfmApSsidSent(void);
bool	cywfmApSsidFailClaim(void);
void	cywfmApTryAttach(struct cywfmSoftc *sc);
void	cywfmApTryDetach(void);

#endif /* _CYWFM_AP_H_ */
