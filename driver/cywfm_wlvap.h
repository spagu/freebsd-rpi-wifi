/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the driver's vap, shared by cywfm_wlan.c (create, delete) and
 * cywfm_wlstate.c (the iv_newstate wrapper; T54 step 4).  Kernel only.
 */

#ifndef _CYWFM_WLVAP_H_
#define	_CYWFM_WLVAP_H_

/*
 * net80211's vap first, then the driver's part.  slot and addr are set
 * at create and never change; parked and startDue are read and written
 * with the com lock held, from the iv_newstate wrapper (and startDue
 * set by the follow task's restore, cywfm_apfollow.c).
 */
struct cywfmVap {
	struct ieee80211vap vap;
	int		(*newstate)(struct ieee80211vap *,
			    enum ieee80211_state, int);
	int		(*reset)(struct ieee80211vap *, u_long);
					/* net80211's iv_reset, AP vap only */
	u_int		slot;		/* interface entry (T54) */
	bool		parked;		/* markwaiting() absorbed (step 4) */
	bool		startDue;	/* AP: INIT -> RUN seen (step 5) */
	uint8_t		addr[IEEE80211_ADDR_LEN];	/* address at create */
};

/* cywfm_wlstate.c */
int	cywfmWlNewState(struct ieee80211vap *vap, enum ieee80211_state nstate,
	    int arg);

#endif /* _CYWFM_WLVAP_H_ */
