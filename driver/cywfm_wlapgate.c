/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: whether a move of the hostap vap into RUN starts
 * its BSS (docs/hostap-net80211.md, section 1.5).  Contract in
 * cywfm_wlapcfg.h.  No kernel dependencies: tested on the host
 * (tests/test_wlapcfg4.c, the retry: tests/test_wlapcfg5.c).
 *
 * hostapd's teardown clears privacy and its element on a running
 * secured BSS before it takes the interface down; each element change
 * restarts the BSS.  Such a restart must not put the network on the air
 * open.  Only a down of the interface (or a start with security) ends
 * the hold; an access point that never ran secured is never held.
 */

#include "cywfm_wlapcfg.h"

enum cywfmWlApGo
cywfmWlApGateRun(const struct cywfmWlApGate *g)
{

	if (!g->ifUp)
		return (CYWFM_WL_APGO_DOWN);
	if (g->held && g->sec == CYWFM_WL_SEC_OPEN)
		return (CYWFM_WL_APGO_HOLD);
	return (CYWFM_WL_APGO_START);
}

bool
cywfmWlApGateHeld(const struct cywfmWlApGate *g, bool started)
{

	if (started)
		return (g->sec != CYWFM_WL_SEC_OPEN);
	return (g->held && g->ifUp);
}

/*
 * The interface-up net80211 dropped (design 1.6): SIOCSIFFLAGS starts a
 * vap only from INIT, so an up that lands while a down's INIT is still
 * queued, or discarded, leaves IFF_UP set with IFF_DRV_RUNNING clear.
 * Nothing but that up sets IFF_UP without starting the vap, except an up
 * still on its way: IFF_UP is set before the ioctl runs.  So the first
 * check only asks for a second one; the start waits for that.
 *
 * A vap left in RUN with no BSS and not running (the give-up task found a
 * RUN queued behind the refused start, and that RUN to RUN sends nothing)
 * takes neither an up nor a down from SIOCSIFFLAGS: the second check
 * starts it when the interface is up, else puts it in INIT, where the
 * next up starts it.
 */
enum cywfmWlApRetryGo
cywfmWlApGateRetry(const struct cywfmWlApRetry *r)
{

	if (!r->vap || r->running || r->resume)
		return (CYWFM_WL_APRETRY_NONE);
	if (r->init && r->adminUp)
		return (r->second ? CYWFM_WL_APRETRY_START :
		    CYWFM_WL_APRETRY_AGAIN);
	if (!r->run || r->bssUp)
		return (CYWFM_WL_APRETRY_NONE);
	if (!r->second)
		return (CYWFM_WL_APRETRY_AGAIN);
	return (r->adminUp ? CYWFM_WL_APRETRY_START : CYWFM_WL_APRETRY_INIT);
}
