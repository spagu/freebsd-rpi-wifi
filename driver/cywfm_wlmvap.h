/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * A station and an access point on one chip (multi-vap steps 4-6,
 * docs/multi-vap.md sections 2.2 and 3.3): the decisions of the driver,
 * with no kernel dependencies, compiled into the module and into the
 * host tests (tests/test_wlmvap.c).
 *
 *   cywfmWlMvNewState()  what the iv_newstate wrapper does with one call
 *   cywfmWlMvJoin()      the settings of a station join beside an AP
 *   cywfmWlMvFollow()    whether the AP must restart on the station's
 *                        channel after the station reached RUN, or on
 *                        its own after a station join ended without RUN
 *
 * The classification of a call rests on net80211 of FreeBSD 15.1
 * (ieee80211_proto.c, read on the board, 15.1-RELEASE-p7): iv_newstate
 * has four callers, markwaiting() (2432, INIT), wakeupwaiting() (2488,
 * SCAN for a station, RUN otherwise), the REINIT path of
 * ieee80211_newstate_cb() (2583, after iv_nstate = INIT at 2577) and its
 * normal path (2609, after iv_nstate = the queued state at 2561);
 * iv_nstate is written nowhere else (ieee80211_new_state_locked() only
 * queues, 2880-2901).  A call whose state differs from iv_nstate is
 * therefore a direct one, from markwaiting() or wakeupwaiting().  A
 * direct call this file cannot place gets the stock handling (the
 * access point stops and starts again), never an absorbed one.
 */

#ifndef _CYWFM_WLMVAP_H_
#define	_CYWFM_WLMVAP_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

#include "cywfm_wlscan.h"

/* net80211's enum ieee80211_state (net80211/_ieee80211.h), checked
 * against it at compile time in the kernel glue (cywfm_wlstate.c). */
#define	CYWFM_WL_S_INIT		0
#define	CYWFM_WL_S_SCAN		1
#define	CYWFM_WL_S_AUTH		2
#define	CYWFM_WL_S_ASSOC	3
#define	CYWFM_WL_S_CAC		4
#define	CYWFM_WL_S_RUN		5
#define	CYWFM_WL_S_CSA		6
#define	CYWFM_WL_S_SLEEP	7

/* Which vap a call is for. */
enum cywfmWlMvRole {
	CYWFM_WL_MV_ALONE = 0,	/* one vap: the code of before multi-vap */
	CYWFM_WL_MV_STA,	/* the station, an access point beside it */
	CYWFM_WL_MV_AP2		/* the access point of the second interface */
};

/* What the wrapper does; several bits may be set. */
#define	CYWFM_WL_MV_PARENT	0x01	/* call net80211's handler */
#define	CYWFM_WL_MV_ABSORB	0x02	/* parked: return 0, send nothing */
#define	CYWFM_WL_MV_UNPARK	0x04	/* clear SCANWAIT of the parked vap */
#define	CYWFM_WL_MV_FOLLOW	0x08	/* after the parent: follow check */
#define	CYWFM_WL_MV_STOP	0x10	/* before the parent: BSS stop */
#define	CYWFM_WL_MV_START	0x20	/* after the parent: BSS start */
#define	CYWFM_WL_MV_DUE		0x40	/* the start waits for RUN -> RUN */
#define	CYWFM_WL_MV_REFUSE	0x80	/* refused, EOPNOTSUPP */
#define	CYWFM_WL_MV_LOG		0x100	/* a decision the run log must show */
#define	CYWFM_WL_MV_LEFT	0x200	/* station to SCAN/INIT: restore check */

/* One call of the iv_newstate wrapper. */
struct cywfmWlMvCall {
	enum cywfmWlMvRole role;
	unsigned	ostate;		/* vap->iv_state */
	unsigned	nstate;		/* the state asked for */
	unsigned	pending;	/* vap->iv_nstate */
	bool		absorb;		/* hw.cywfm.ap2_absorb */
	bool		startDue;	/* AP2: INIT -> RUN seen, start waits */
	bool		addrOk;		/* AP2: the address the firmware took */
};

/* The CYWFM_WL_MV_* bits for call c, and in *why one line for the log
 * (never NULL).  Role ALONE: PARENT only.  Direct INIT (markwaiting):
 * absorbed for the access point in RUN and for the station in SCAN,
 * AUTH, ASSOC or RUN, when absorb is set; else the stock handling
 * (AP2: STOP and PARENT).  Direct RUN of AP2 (wakeupwaiting): from INIT
 * PARENT and DUE, from RUN PARENT, else PARENT and START.  Normal path:
 * a SCAN UNPARKs the other vap; AP2 into RUN from INIT: DUE, RUN to
 * RUN with startDue: START, other states into RUN: START; AP2 out of
 * RUN or to any other state: STOP first; the station into RUN: FOLLOW,
 * into SCAN or INIT: LEFT (its join, if any, ended without RUN).
 * AP2 out of INIT with a changed address: REFUSE only. */
unsigned	cywfmWlMvNewState(const struct cywfmWlMvCall *c, const char **why);

/* A station join while a second interface may exist (multi-vap 3.3
 * item 3). */
struct cywfmWlMvJoinIn {
	bool		ap;		/* an access point on the second interface */
	bool		apUp;		/* its BSS runs in the firmware */
	unsigned	apCtl;		/* its control channel */
	enum cywfmWlBand apBand;
	unsigned	joinCtl;	/* the join's channel, 0: unknown */
	enum cywfmWlBand joinBand;
	int		pm;		/* hw.cywfm.pm */
	int		roamOff;	/* hw.cywfm.roam_off */
	bool		joinDown;	/* hw.cywfm.join_down */
	bool		infraSet;	/* DOWN, infra, UP done since attach */
	bool		override;	/* hw.cywfm.ap2_sta_override */
	bool		stopOnMove;	/* hw.cywfm.ap2_stop_on_move */
	bool		follow;		/* hw.cywfm.ap2_follow */
};

struct cywfmWlMvJoinOut {
	bool		full;		/* DOWN, SET_INFRA, ..., UP */
	uint32_t	pm;		/* SET_PM value */
	uint32_t	roamOff;	/* roam_off value */
	bool		stopAp;		/* stop the AP's BSS before the join */
};

/* Without ap: exactly what the join sent before multi-vap (full when
 * joinDown or not infraSet, pm, roamOff != 0).  With ap: never full;
 * with override PM 0 and roam_off 1; stopAp when the BSS runs,
 * stopOnMove and follow are set (without follow nothing would start
 * the BSS again) and the join's channel is unknown or another one.
 * *why: one line for the log. */
void	cywfmWlMvJoin(const struct cywfmWlMvJoinIn *in,
	    struct cywfmWlMvJoinOut *out, const char **why);

/* After the station reached RUN or left a join (multi-vap 3.3 item 4). */
struct cywfmWlMvFollowIn {
	bool		follow;		/* hw.cywfm.ap2_follow */
	bool		apRun;		/* the AP vap is in RUN */
	bool		apIfUp;		/* its ifnet has IFF_DRV_RUNNING */
	bool		pending;	/* a vap has a queued transition, or
					   the AP's start is due */
	bool		apUp;		/* its BSS runs in the firmware */
	bool		joinStop;	/* a station join stopped that BSS */
	bool		staRun;		/* the station vap is in RUN */
	bool		staJoining;	/* the station is in AUTH or ASSOC */
	unsigned	apCtl;		/* channel of that BSS */
	enum cywfmWlBand apBand;
	bool		staOk;		/* the station's chanspec was read */
	unsigned	staCtl;		/* its control channel */
	enum cywfmWlBand staBand;
};

enum cywfmWlMvFollowAct {
	CYWFM_WL_MV_F_NONE = 0,	/* nothing queued */
	CYWFM_WL_MV_F_MOVE,	/* AP INIT, then SCAN: the station's channel */
	CYWFM_WL_MV_F_RESTORE	/* AP RUN -> RUN with its start due: the
				   channel of its BSS node, as before */
};

/* Nothing unless the AP vap is in RUN, its interface running, no
 * transition pending and follow set.  Station in RUN: MOVE when the
 * AP's BSS is stopped or (the station's channel known) on another
 * channel.  Station not in RUN and not joining, the BSS stopped by a
 * join: RESTORE.  *why: the reason, either way; it names a restart
 * only when the result is not NONE. */
enum cywfmWlMvFollowAct cywfmWlMvFollow(const struct cywfmWlMvFollowIn *in,
	    const char **why);

#endif /* _CYWFM_WLMVAP_H_ */
