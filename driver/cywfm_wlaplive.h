/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: which net80211 request on a running BSS the
 * firmware takes live, with no kernel dependencies (host tests:
 * tests/test_wlaplive.c).
 *
 * net80211 answers a request that changes a flag of the vap
 * (IEEE80211_IOC_HIDESSID and others) with ERESTART, and while the vap
 * is up calls iv_reset; the default answer, ENETRESET, restarts the
 * vap, which stops the BSS and starts it again (docs/hostap-net80211.md
 * 1.4).  A request listed here is sent to the firmware as one variable
 * instead and iv_reset answers 0.
 *
 * Only IEEE80211_IOC_HIDESSID is listed: F_HIDESSID is what the start
 * sends as closednet (cywfmWlApConfig(), after SET_SSID).  [U] Whether
 * the firmware applies closednet to a BSS that is already up: neither
 * reference driver sends it other than at the start (OpenBSD
 * sys/dev/ic/bwfm.c bwfm_hostap(); Linux brcmfmac cfg80211.c
 * brcmf_cfg80211_start_ap(), closednet from the hidden-SSID setting of
 * the start, and brcmf_cfg80211_stop_ap(), closednet 0).  The board
 * test settles it (beacon and probe response of the running BSS).
 */

#ifndef _CYWFM_WLAPLIVE_H_
#define	_CYWFM_WLAPLIVE_H_

#include "cywfm_wlapcfg.h"

/* The request, as the kernel side maps net80211's ioctl type. */
enum cywfmWlReset {
	CYWFM_WL_RESET_OTHER,		/* any other: the default answer */
	CYWFM_WL_RESET_HIDESSID		/* IEEE80211_IOC_HIDESSID */
};

struct cywfmWlApLiveIn {
	enum cywfmWlReset req;
	bool		enabled;	/* hw.cywfm.ap_hide_live */
	bool		vapRun;		/* the vap is in RUN, no change queued */
	bool		bssUp;		/* the BSS runs in the firmware */
	bool		hidden;		/* F_HIDESSID now */
};

/*
 * True when the request on this state is handled live: the single step
 * to send is then in *step (variable "closednet", 1 or 0, on the
 * interface of the BSS, not per BSS as in the start's plan, not soft).
 * False: the caller returns what the default iv_reset returned.
 */
bool	cywfmWlApLive(const struct cywfmWlApLiveIn *in,
	    struct cywfmWlApStep *step);

#endif /* _CYWFM_WLAPLIVE_H_ */
