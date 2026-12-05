/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: what the driver does with each firmware event (iteration 7).
 * The table below names the events the driver handles; the event mask
 * enables exactly these (cywfmEventMask()).  The handlers run in the
 * dispatch task (cywfm_events.c).  Scan results go to net80211
 * (cywfm_scan.c); join results, link changes and disconnects are logged
 * and drive the vap state (cywfm_assoc.c).
 *
 * Access point (docs/hostap-firmware.md section 4): the entries
 * marked ap are enabled only while a BSS runs (cywfmEventMaskAp() on
 * top of the station mask, from cywfm_ap.c); with a hostap vap the
 * join, link and leave events go to cywfm_apsta.c instead of the
 * station state machine.  Without a hostap vap the mask and the
 * handling are those of station mode.
 *
 * Second interface (docs/multi-vap.md section 1.2): the IF event
 * (54) is in the table but enters the mask only once a second
 * interface was asked for (sc->evIfOn), so that the mask of a
 * single-interface run stays as it was; it is decoded and logged.
 * Every other event goes by its bsscfg (cywfmEvSlot()): the second
 * interface's to the access point code (step 5).
 *
 * TKIP Michael failures: MIC_ERROR is in the station mask, so it
 * arrives in both roles, and goes to net80211 for the vap of its slot
 * (cywfm_mic.c).
 *
 * External SAE (docs/wpa3-sae.md): events 187 to 189 lie beyond the 144
 * bits of "event_msgs".  Their entries are marked sae and stay out of that
 * mask; cywfmSaeEventsInit(), called at the end of cywfmEventMask(), enables
 * them through "event_msgs_ext" once per load, when hw.cywfm.sae is 1 and
 * the firmware has the route.  The handler is cywfm_sae.c.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_event.h"
#include "cywfm_var.h"
#include "cywfm_wlif.h"

#define	CYWFM_EV_TYPES	256	/* event types logged once each */

/* Event types logged once; event task only; cleared by cywfmInit(). */
static uint32_t cywfmEvSeen[CYWFM_EV_TYPES / 32];

/* A handler; slot: the interface the event's bsscfg belongs to. */
typedef void cywfmEvHandler(struct cywfmSoftc *, const struct cywfmEvQEntry *,
    int);

static cywfmEvHandler cywfmEvAssoc, cywfmEvAp, cywfmEvScanResult,
    cywfmEvScanDone, cywfmEvIf;

/*
 * Events the driver handles; ap: only in the mask while a BSS runs;
 * iface: only once a second interface was asked for; sae: beyond the bits
 * of "event_msgs", enabled through "event_msgs_ext" (cywfm_sae.c).
 */
static const struct {
	uint32_t	type;
	cywfmEvHandler	*handler;
	bool		ap;
	bool		iface;
	bool		sae;
} cywfmEvTable[] = {
	{ CYWFM_E_LINK, cywfmEvAssoc },
	{ CYWFM_E_SET_SSID, cywfmEvAssoc },
	{ CYWFM_E_AUTH, cywfmEvAssoc },
	{ CYWFM_E_ASSOC, cywfmEvAssoc },
	{ CYWFM_E_REASSOC, cywfmEvAssoc },
	{ CYWFM_E_DEAUTH, cywfmEvAssoc },
	{ CYWFM_E_DEAUTH_IND, cywfmEvAssoc },
	{ CYWFM_E_DISASSOC, cywfmEvAssoc },
	{ CYWFM_E_DISASSOC_IND, cywfmEvAssoc },
	{ CYWFM_E_ROAM, cywfmEvAssoc },
	{ CYWFM_E_ESCAN_RESULT, cywfmEvScanResult },
	{ CYWFM_E_SCAN_COMPLETE, cywfmEvScanDone },
	{ CYWFM_E_MIC_ERROR, cywfmMicEvent },	/* TKIP MIC, both roles */
	{ CYWFM_E_AUTH_IND, cywfmEvAp, true },
	{ CYWFM_E_ASSOC_IND, cywfmEvAp, true },
	{ CYWFM_E_REASSOC_IND, cywfmEvAp, true },
	{ CYWFM_E_PRUNE, cywfmEvAp, true },
	{ CYWFM_E_AP_STARTED, cywfmEvAp, true },
	{ CYWFM_E_DFS_AP_STOP, cywfmEvAp, true },
	{ CYWFM_E_DFS_AP_RESUME, cywfmEvAp, true },
	{ CYWFM_E_CSA_COMPLETE_IND, cywfmEvAp, true },	/* channel switch */
	{ CYWFM_E_IF, cywfmEvIf, false, true },
	{ CYWFM_E_EXT_AUTH_REQ, cywfmSaeEvent, false, false, true },
	{ CYWFM_E_EXT_AUTH_FRAME, cywfmSaeEvent, false, false, true },
	{ CYWFM_E_EXT_AUTH_TXSTAT, cywfmSaeEvent, false, false, true },
};

/* True when the vap is an access point; event task, no lock held. */
static bool
cywfmEvApMode(struct cywfmSoftc *sc)
{
	struct ieee80211vap *vap;
	bool ap;

	vap = cywfmWlVapHold(sc);
	ap = vap != NULL && vap->iv_opmode == IEEE80211_M_HOSTAP;
	cywfmWlVapRelease(sc);
	return (ap);
}

/* Events of access point mode (cywfm_apsta.c). */
static void
cywfmEvAp(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
    int slot __unused)
{

	cywfmApEvent(sc, e);
}

/*
 * Join results, link changes, disconnects: logged, then to the vap; for
 * a hostap vap, or the second interface's bsscfg, to the access
 * point code, which logs them itself.
 */
static void
cywfmEvAssoc(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e, int slot)
{

	if (slot == CYWFM_IF_SECOND || cywfmEvApMode(sc)) {
		cywfmApEvent(sc, e);
		return;
	}

	printf("cywfm: event %s%s: status %u (%s), reason %u, address %6D\n",
	    cywfmEventName(e->ev.type), e->ev.type != CYWFM_E_LINK ? "" :
	    (e->ev.flags & CYWFM_EVENT_FLAG_LINK) != 0 ? " up" : " down",
	    e->ev.status, cywfmEventStatusName(e->ev.status), e->ev.reason,
	    e->ev.addr, ":");
	cywfmAssocEvent(sc, &e->ev);
}

/* One network found, or the end of the scan. */
static void
cywfmEvScanResult(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
    int slot __unused)
{

	cywfmScanEvent(sc, &e->ev, e->data, e->dataLen);
}

/*
 * A firmware interface was added, removed or changed: decoded and
 * logged with every field, for the first board run (probe B1), then
 * handed to a creation or removal that waits for it (cywfm_ifacefw.c).
 */
static void
cywfmEvIf(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
    int slot __unused)
{
	struct cywfmWlIfEvent ifev;
	enum cywfmWlIfResult res;

	res = cywfmWlIfEventParse(e->data, e->dataLen, &ifev);
	if (res != CYWFM_WLIF_OK) {
		printf("cywfm: event interface: %zu bytes refused: %s\n",
		    e->dataLen, cywfmWlIfResultName(res));
		return;
	}
	printf("cywfm: event interface %s: ifidx %u, bsscfg %u, role %u "
	    "(%s), flags %#x, status %u, address %6D, message ifidx %u "
	    "bsscfg %u\n", cywfmWlIfActionName(ifev.action), ifev.ifIdx,
	    ifev.bssIdx, ifev.role, cywfmWlIfRoleName(ifev.role), ifev.flags,
	    e->ev.status, e->ev.addr, ":", e->ev.ifIdx, e->ev.bssIdx);
	cywfmIfaceEvent(sc, &ifev, e->ev.addr);
}

/*
 * The slot an event belongs to, by its bsscfg (docs/multi-vap.md 1.3, as Linux
 * routes by bsscfgidx): the second interface's bsscfg goes to the access point
 * code; -1 drops it, with a log line: a bsscfg other than 0 while a second
 * interface is being created and not mapped yet, or that of a second interface
 * already removed.  Everything else, the IF event and every event of a
 * single-interface run included, belongs to slot 0 as before multi-vap.
 */
static int
cywfmEvSlot(struct cywfmSoftc *sc, const struct cywfmEvent *ev)
{
	bool drop;
	int slot;

	if (ev->type == CYWFM_E_IF)
		return (CYWFM_IF_PRIMARY);
	mtx_lock(&sc->txMtx);
	slot = cywfmWlIfMapByBss(&sc->ifMap, ev->bssIdx);
	drop = slot < 0 && ev->bssIdx != 0 &&
	    cywfmIfaceForeignLocked(sc, ev->bssIdx);
	mtx_unlock(&sc->txMtx);
	if (slot == CYWFM_IF_SECOND)
		return (CYWFM_IF_SECOND);
	if (!drop)
		return (CYWFM_IF_PRIMARY);
	printf("cywfm: event %u (%s) of bsscfg %u, not mapped, dropped: "
	    "status %u, reason %u\n", ev->type, cywfmEventName(ev->type),
	    ev->bssIdx, ev->status, ev->reason);
	return (-1);
}

static void
cywfmEvScanDone(struct cywfmSoftc *sc __unused,
    const struct cywfmEvQEntry *e, int slot __unused)
{

	printf("cywfm: event scan complete (legacy): status %u (%s)\n",
	    e->ev.status, cywfmEventStatusName(e->ev.status));
}

/*
 * multi-vap step 0 (docs/multi-vap.md section 5): log once per event type the
 * first event whose interface or BSS configuration index is not 0;
 * nothing is routed by them yet.  Event task only.
 */
static void
cywfmEvIfNote(const struct cywfmEvent *ev)
{

	if (ev->ifIdx == 0 && ev->bssIdx == 0 && ev->bcdcIf == 0)
		return;
	if (ev->type < CYWFM_EV_TYPES) {
		if ((cywfmEvSeen[ev->type / 32] & 1u << ev->type % 32) != 0)
			return;
		cywfmEvSeen[ev->type / 32] |= 1u << ev->type % 32;
	}
	printf("cywfm: event %u (%s) on interface %u, bsscfg %u, BCDC "
	    "interface %u (first one of its type other than 0)\n", ev->type,
	    cywfmEventName(ev->type), ev->ifIdx, ev->bssIdx, ev->bcdcIf);
}

/* cywfmInit(): every event type is "first" again. */
void
cywfmEvHandlersReset(void)
{

	memset(cywfmEvSeen, 0, sizeof(cywfmEvSeen));
}

void
cywfmEvDispatch(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e)
{
	size_t i;
	int slot;

	cywfmEvIfNote(&e->ev);
	slot = cywfmEvSlot(sc, &e->ev);
	if (slot < 0)
		return;
	for (i = 0; i < nitems(cywfmEvTable); i++) {
		if (cywfmEvTable[i].type == e->ev.type) {
			sc->evHandled++;
			cywfmEvTable[i].handler(sc, e, slot);
			return;
		}
	}
	printf("cywfm: event %u (%s) not handled: status %u, reason %u\n",
	    e->ev.type, cywfmEventName(e->ev.type), e->ev.status,
	    e->ev.reason);
}

/*
 * Enable exactly the station events of the table, and with ap those of
 * the access point too (cywfmEventMaskAp(), cywfm_ap.c at a BSS start;
 * the station mask again at the stop), and the IF event once
 * sc->evIfOn is set.  The mask the firmware had is read first and
 * logged by the number of events it enabled.
 */
int
cywfmEventMask(struct cywfmSoftc *sc, bool ap)
{
	uint8_t mask[CYWFM_EVENT_MASK_LEN];
	size_t i, len, on;
	u_int before;
	int error;

	error = cywfmVarGet(sc, "event_msgs", mask, sizeof(mask), &len);
	if (error != 0)
		return (error);
	for (i = 0, before = 0; i < len; i++)
		before += bitcount32(mask[i]);
	memset(mask, 0, sizeof(mask));
	for (i = 0, on = 0; i < nitems(cywfmEvTable); i++)
		if (!cywfmEvTable[i].ap && !cywfmEvTable[i].sae &&
		    (!cywfmEvTable[i].iface || sc->evIfOn) &&
		    cywfmEventMaskSet(mask, sizeof(mask), cywfmEvTable[i].type))
			on++;
	if (ap) {
		(void)cywfmEventMaskAp(mask, sizeof(mask));
		for (i = 0, on = 0; i < sizeof(mask); i++)
			on += bitcount32(mask[i]);
	}
	error = cywfmVarSet(sc, "event_msgs", mask, sizeof(mask));
	if (error != 0)
		return (error);
	printf("cywfm: event mask: %zu events on (firmware had %u)%s%s\n",
	    on, before, ap ? ", access point" : "",
	    sc->evIfOn ? ", interface events" : "");
	/* The events past the mask above, once per load (hw.cywfm.sae). */
	cywfmSaeEventsInit(sc);
	return (0);
}
