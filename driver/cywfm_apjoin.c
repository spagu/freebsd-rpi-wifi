/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, a station joins (T46;
 * docs/hostap-net80211.md, section 2.1; docs/hostap-firmware.md,
 * section 4).
 *
 * ASSOC_IND or REASSOC_IND the firmware accepted becomes a net80211
 * node with functions wlan.ko exports, as hostap_recv_mgmt() fills one
 * for a real request.  A join is taken only while a BSS runs (vap in
 * RUN, firmware BSS up).  Otherwise the firmware still has the station
 * (it beacons from SET_SSID on, before the start is done) and it is
 * removed there at once with command 201 (cywfmApKickNow()); it comes
 * back once the BSS runs.  A BSS restart during the join (generation
 * or cywfmApUp changed) leaves the new node again: it belongs to no BSS
 * the firmware runs.  A join net80211 refuses (no association ID left)
 * is counted with the refused joins; net80211 sent its refusal, which
 * the ic_send_mgmt hook turned into command 201 (cywfm_apkick.c).
 *
 * Context: the event task, vap held.  The com lock is held from the BSS
 * check through the node change, the post-join check and the stale
 * path, so a stop's node reclaim comes wholly before or after a join
 * (T46b); it is dropped only for cywfmApKickNow(), which sleeps.
 * Nothing under it sleeps (cywfm_apsta.c).  Compiled, never run on a
 * board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_input.h>

#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlap.h"

#define	CYWFM_AP_RATE_FLAGS	(IEEE80211_F_DOSORT | IEEE80211_F_DOFRATE | \
				    IEEE80211_F_DONEGO | IEEE80211_F_DODEL)

SYSCTL_DECL(_hw_cywfm);
static u_int	cywfmApJoins, cywfmApRejoins, cywfmApJoinBad;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_joins, CTLFLAG_RD, &cywfmApJoins, 0,
    "Access point: stations joined (ASSOC_IND)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_rejoins, CTLFLAG_RD, &cywfmApRejoins, 0,
    "Access point: stations joined again (REASSOC_IND)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_join_bad, CTLFLAG_RD, &cywfmApJoinBad,
    0, "Access point: joins refused (elements malformed or cut, no node, "
    "no association ID, BSS restarted)");

/* cywfmInit(): the counters of a new load. */
void
cywfmApJoinReset(void)
{

	cywfmApJoins = cywfmApRejoins = cywfmApJoinBad = 0;
}

/* Refuse a join: log why, remove the station in the firmware. */
static void
cywfmApJoinRefuse(const uint8_t *addr, uint16_t reason, const char *why)
{

	cywfmApJoinBad++;
	printf("cywfm: ap: join refused: %s; station removed (reason %u)\n",
	    why, reason);
	cywfmApKick(addr, reason);
}

/*
 * The node of a new station, filled as hostap_recv_mgmt() fills one
 * for a real request (design 2.1 steps 4-9); NULL without memory.  The
 * one reference is the node table's.
 */
static struct ieee80211_node *
cywfmApNode(struct ieee80211vap *vap, const uint8_t *addr,
    const uint8_t *ie, size_t len, const struct cywfmWlApIes *ies)
{
	struct ieee80211_node *ni;

	ni = ieee80211_dup_bss(vap, addr);
	if (ni == NULL)
		return (NULL);
	if (ies->rates.len != 0)
		(void)ieee80211_setup_rates(ni, ie + ies->rates.off,
		    ies->xrates.len != 0 ? ie + ies->xrates.off : NULL,
		    CYWFM_AP_RATE_FLAGS);
	/* The real field is not in the event: short slot and preamble. */
	ni->ni_capinfo = IEEE80211_CAPINFO_ESS |
	    IEEE80211_CAPINFO_SHORT_SLOTTIME |
	    IEEE80211_CAPINFO_SHORT_PREAMBLE |
	    ((vap->iv_flags & IEEE80211_F_PRIVACY) != 0 ?
	    IEEE80211_CAPINFO_PRIVACY : 0);
	if (len > 0) {
		/* ni_ies.rsn_ie: hostapd's IEEE80211_IOC_WPAIE reads it. */
		if (ieee80211_ies_init(&ni->ni_ies, ie, (int)len))
			ieee80211_ies_expand(&ni->ni_ies);
		else
			printf("cywfm: ap: join: no memory for %zu bytes of "
			    "elements\n", len);
	}
	ni->ni_flags |= IEEE80211_NODE_ASSOCID;
	if (cywfmWlApAuthAtJoin((vap->iv_flags & IEEE80211_F_WPA) != 0,
	    ni->ni_authmode == IEEE80211_AUTH_8021X))
		ieee80211_node_authorize(ni);
	return (ni);
}

/*
 * The BSS restarted while ni joined: leave it again, unless net80211
 * already took it out of the node table on its way out of RUN.  The
 * caller keeps its own reference; the lookup's is dropped here.  Com
 * lock held.
 */
static void
cywfmApJoinStale(struct ieee80211vap *vap, struct ieee80211_node *ni)
{
	struct ieee80211_node *cur;

	cur = ieee80211_find_vap_node(&vap->iv_ic->ic_sta, vap,
	    ni->ni_macaddr);
	if (cur == ni)
		ieee80211_node_leave(ni);	/* drops the table's reference */
	if (cur != NULL)
		ieee80211_free_node(cur);
	cywfmApJoinBad++;
	printf("cywfm: ap: join refused: the BSS restarted during the join%s\n",
	    cur == ni ? "; node removed" : "");
}

/*
 * The join lines: what the node got, then what the request carried.
 * Two lines, each under the 128 bytes of PRINTF_BUFR_SIZE (arm64
 * std.arm64): kernel printf() hands a longer line out in pieces, and
 * another printf() came between them in 14 of 14 join lines of run ap6
 * (T78).
 */
static void
cywfmApJoinLog(struct ieee80211vap *vap, struct ieee80211_node *ni,
    size_t len, const struct cywfmWlApIes *ies)
{

	printf("cywfm: ap: station joined: aid %u, %u stations, %s, %s\n",
	    IEEE80211_NODE_AID(ni), vap->iv_sta_assoc,
	    cywfmWlApJoinKindName(cywfmWlApJoinKindOf(ies,
	    (vap->iv_flags & IEEE80211_F_PRIVACY) != 0,
	    (vap->iv_flags & IEEE80211_F_WPA) != 0)),
	    ieee80211_node_is_authorized(ni) ? "authorised" :
	    "waiting for hostapd's authorisation");
	printf("cywfm: ap: join request: %u rates, %zu bytes of "
	    "elements%s%s%s\n", ni->ni_rates.rs_nrates, len,
	    ies->rsn.len != 0 ? ", RSN element" : "",
	    ies->wpa.len != 0 ? ", WPA element" : "",
	    ies->htcap.len != 0 ? ", HT (not used)" : "");
}

/* ASSOC_IND or REASSOC_IND accepted by the firmware (design 2.1). */
void
cywfmApJoin(struct ieee80211vap *vap, const struct cywfmEvQEntry *e,
    bool reassoc)
{
	struct ieee80211com *ic = vap->iv_ic;
	const uint8_t *addr = e->ev.addr;
	struct ieee80211_node *ni;
	struct cywfmWlApIes ies;
	enum cywfmWlResult res;
	size_t len;
	bool up;
	u_int gen;

	/* Com lock from the check to the node change (cywfm_apsta.c). */
	IEEE80211_LOCK(ic);
	gen = cywfmApGen(&up);
	if (!up || !cywfmApBssRuns(vap)) {	/* the com lock recurses */
		IEEE80211_UNLOCK(ic);	/* the kick sleeps */
		printf("cywfm: ap: join ignored: no BSS running; station "
		    "removed in the firmware\n");
		cywfmApKickNow(ic->ic_softc, addr, IEEE80211_REASON_UNSPECIFIED);
		return;
	}
	if (!cywfmEventStaIes(&e->ev, e->dataLen, &len)) {
		cywfmApJoinRefuse(addr, IEEE80211_REASON_UNSPECIFIED,
		    "request elements cut");
		goto out;
	}
	res = cywfmWlApIes(e->data, len, &ies);
	if (res != CYWFM_WL_OK) {
		cywfmApJoinRefuse(addr, IEEE80211_REASON_IE_INVALID,
		    "request elements malformed");
		goto out;
	}
	ni = ieee80211_find_vap_node(&ic->ic_sta, vap, addr);
	if (ni != NULL) {
		/* A station seen before starts clean: LEAVE, then JOIN. */
		if (ni != vap->iv_bss)
			ieee80211_node_leave(ni);
		ieee80211_free_node(ni);
	}
	ni = cywfmApNode(vap, addr, e->data, len, &ies);
	if (ni == NULL) {
		cywfmApJoinRefuse(addr, IEEE80211_REASON_UNSPECIFIED, "no node");
		goto out;
	}
	/* Our own reference: a refused join frees the table's. */
	ni = ieee80211_ref_node(ni);
	ieee80211_node_join(ni, reassoc ? IEEE80211_FC0_SUBTYPE_REASSOC_RESP :
	    IEEE80211_FC0_SUBTYPE_ASSOC_RESP);
	if (cywfmApGen(&up) != gen || !up)
		cywfmApJoinStale(vap, ni);
	else if (ni->ni_associd == 0) {
		/* node_join() sent its refusal (201) and left the node. */
		cywfmApJoinBad++;
		printf("cywfm: ap: join refused by net80211: no association "
		    "ID, %u stations; station removed\n", vap->iv_sta_assoc);
	} else {
		if (reassoc)
			cywfmApRejoins++;
		else
			cywfmApJoins++;
		cywfmApJoinLog(vap, ni, len, &ies);
	}
	ieee80211_free_node(ni);
out:
	IEEE80211_UNLOCK(ic);
}
