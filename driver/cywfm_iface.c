/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: a second interface on the chip, its rules and life cycle (multi-vap
 * step 3; docs/multi-vap.md sections 2.1 and 3.3 items 1-2,
 * docs/multi-vap-driver.md section 2.2).
 *
 * `ifconfig wlan1 create wlandev cywfm0 wlanmode hostap` beside a
 * station vap asks the firmware for a second interface
 * (cywfm_ifacefw.c) with the address derived from the chip's
 * (cywfmWlIfMac(); `wlanaddr` instead if unicast and locally
 * administered).  The IF event that confirms it gives the firmware's
 * interface and bsscfg indexes, which slot 1 is mapped to
 * (cywfm_ifstate.c), and the address the vap takes.  Destroying the
 * vap removes the firmware interface: "bsscfg:interface_remove" on the
 * interface itself, then the IF event with action delete, not waited
 * for at unload (the event task has stopped then).  The IF event bit
 * enters the event mask with the first request (sc->evIfOn) and stays.
 *
 * Which vaps may exist together is in cywfm_ifacerule.c.
 *
 * Every step is logged for the first board run (probes B1, B2, B4 of
 * docs/multi-vap.md section 6): nothing here has run on a chip.
 *
 * A creation that times out, or whose indexes are refused, may leave the
 * firmware interface behind: logged, and a late ADD event for it is
 * removed (cywfmIfaceAbandoned()).  Events of an unmapped bsscfg of a
 * second interface are dropped, also after it has gone
 * (cywfmIfaceForeignLocked()).
 *
 * Locking: no lock is held across a firmware command or the wait, the
 * vap lock cywfmWlSx included.  Slot 1 is reserved under sc->txMtx
 * (cywfmIfaceReserve(), from the check of the combination) until the
 * interface is removed or its creation failed, so two creations never
 * overlap.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_wlif.h"

static bool	cywfmIfaceTaken;	/* slot 1 reserved; sc->txMtx */
static int	cywfmIfaceGoneBss = -1;	/* bsscfg of the last one; txMtx */
static u_int	cywfmIfaceCreateVer;	/* hw.cywfm.iface_create_ver */
static u_int	cywfmIfaceVerUsed;
static int	cywfmIfaceIfIdx = -1, cywfmIfaceBssIdx = -1;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_UINT(_hw_cywfm, OID_AUTO, iface_create_ver, CTLFLAG_RWTUN,
    &cywfmIfaceCreateVer, 0,
    "interface_create version: 0 as Linux (1, 2, then 3 if reported), 1-3");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, iface_ver, CTLFLAG_RD, &cywfmIfaceVerUsed,
    0, "interface_create version the firmware took, 0: none");
SYSCTL_INT(_hw_cywfm, OID_AUTO, iface_ifidx, CTLFLAG_RD, &cywfmIfaceIfIdx,
    0, "Firmware interface of the second interface, -1: none");
SYSCTL_INT(_hw_cywfm, OID_AUTO, iface_bsscfg, CTLFLAG_RD, &cywfmIfaceBssIdx,
    0, "Firmware bsscfg of the second interface, -1: none");

/*
 * Under sc->txMtx: an unmapped bsscfg bss belongs to a second interface
 * (slot 1 reserved: being created; or the bsscfg of the last one
 * removed, whose late events must not reach the station).
 */
bool
cywfmIfaceForeignLocked(struct cywfmSoftc *sc, u_int bss)
{

	mtx_assert(&sc->txMtx, MA_OWNED);
	return (cywfmIfaceTaken || (int)bss == cywfmIfaceGoneBss);
}

/*
 * Reserve slot 1 for a vap being created; false when it is reserved
 * already (a creation or removal under way, or a second vap exists).
 */
bool
cywfmIfaceReserve(struct cywfmSoftc *sc)
{
	bool ok;

	mtx_lock(&sc->txMtx);
	ok = !cywfmIfaceTaken;
	cywfmIfaceTaken = true;
	mtx_unlock(&sc->txMtx);
	return (ok);
}

/* Slot 1 is free again; its indexes are forgotten. */
static void
cywfmIfaceRelease(struct cywfmSoftc *sc)
{

	cywfmIfaceExpect(0);
	mtx_lock(&sc->txMtx);
	cywfmWlIfMapDel(&sc->ifMap, CYWFM_IF_SECOND);
	if (sc->ifs[CYWFM_IF_SECOND].ifIdx != 0)
		cywfmIfaceGoneBss = sc->ifs[CYWFM_IF_SECOND].bssIdx;
	sc->ifs[CYWFM_IF_SECOND].ifIdx = 0;
	sc->ifs[CYWFM_IF_SECOND].bssIdx = 0;
	cywfmIfaceTaken = false;
	mtx_unlock(&sc->txMtx);
	cywfmIfaceIfIdx = cywfmIfaceBssIdx = -1;
}

/* The address to ask for; false: wlanaddr refused (logged). */
static bool
cywfmIfaceAddrFor(struct cywfmSoftc *sc, int flags, const uint8_t *mac,
    uint8_t *addr)
{

	if ((flags & IEEE80211_CLONE_MACADDR) == 0) {
		cywfmWlIfMac(sc->mac, 0, addr);
		return (true);
	}
	if (cywfmWlIfMacOk(mac)) {
		memcpy(addr, mac, CYWFM_WLIF_ADDR_LEN);
		return (true);
	}
	printf("cywfm: wlanaddr %6D refused: not unicast and locally "
	    "administered\n", mac, ":");
	return (false);
}

/*
 * Map slot 1 to the indexes of the IF event ev; refused (EIO) when they
 * are the primary's or another slot's.
 */
static int
cywfmIfaceMap(struct cywfmSoftc *sc, const struct cywfmWlIfEvent *ev)
{
	struct cywfmIf *ifc = &sc->ifs[CYWFM_IF_SECOND];
	int error;

	mtx_lock(&sc->txMtx);
	error = ev->ifIdx == 0 || cywfmWlIfMapAdd(&sc->ifMap,
	    CYWFM_IF_SECOND, ev->ifIdx, ev->bssIdx) != CYWFM_WLIF_OK ? EIO : 0;
	if (error == 0) {
		ifc->ifIdx = ev->ifIdx;
		ifc->bssIdx = ev->bssIdx;
	}
	mtx_unlock(&sc->txMtx);
	return (error);
}

/*
 * Create the firmware interface of slot 1 (reserved by
 * cywfmIfaceSlotFor()) for an access point; from ic_vap_create, no lock
 * held.  mac and flags are those of the clone request; *addr becomes
 * the address the IF event confirms, the vap's.  On an error slot 1 is
 * free again.
 */
int
cywfmIfaceCreate(struct cywfmSoftc *sc, int flags, const uint8_t *mac,
    uint8_t *addr)
{
	uint8_t evAddr[CYWFM_WLIF_ADDR_LEN];
	struct cywfmWlIfEvent ev;
	sbintime_t took;
	u_int ver = 0;
	bool held;
	int error;

	if (!cywfmIfaceAddrFor(sc, flags, mac, addr)) {
		cywfmIfaceRelease(sc);
		return (EINVAL);
	}
	if (!sc->evIfOn) {
		sc->evIfOn = true;
		(void)cywfmEventMask(sc, false);
	}
	cywfmIfaceExpect(CYWFM_WLIF_ADD);
	error = cywfmIfaceRequest(sc, cywfmIfaceCreateVer, addr, &ver);
	if (error == 0)
		error = cywfmIfaceWait(CYWFM_WLIF_ADD, &ev, evAddr, &took);
	held = error == ETIMEDOUT;	/* the request or its event */
	if (error == 0) {
		error = cywfmIfaceMap(sc, &ev);
		printf("cywfm: second interface %s: version %u, IF event "
		    "after %ju ms: ifidx %u, bsscfg %u, role %u (%s), address "
		    "%6D (asked %6D)\n", error == 0 ? "created" :
		    "refused (indexes in use)", ver, (uintmax_t)sbttoms(took),
		    ev.ifIdx, ev.bssIdx, ev.role, cywfmWlIfRoleName(ev.role),
		    evAddr, ":", addr, ":");
		held = error != 0;
	}
	if (error != 0) {
		cywfmIfaceRelease(sc);
		/*
		 * The firmware may hold it.  A refused map is not removed:
		 * its indexes are the station's (0) or above 15.
		 */
		if (held)
			cywfmIfaceAbandoned(error == ETIMEDOUT);
		return (error == ETIMEDOUT ? EIO : error);
	}
	cywfmIfaceVerUsed = ver;
	cywfmIfaceIfIdx = ev.ifIdx;
	cywfmIfaceBssIdx = ev.bssIdx;
	memcpy(addr, evAddr, CYWFM_WLIF_ADDR_LEN);
	cywfmIfaceReadBack(sc, ev.ifIdx, ev.bssIdx, addr);
	return (0);
}

/*
 * Remove the firmware interface of slot 1, whose vap has gone, and free
 * the slot; from ic_vap_delete.  detaching: at unload, without the wait
 * (the event task has stopped).
 */
void
cywfmIfaceRemove(struct cywfmSoftc *sc, bool detaching)
{
	uint8_t ifIdx, bssIdx, evAddr[CYWFM_WLIF_ADDR_LEN];
	struct cywfmWlIfEvent ev;
	sbintime_t took;
	int error;

	mtx_lock(&sc->txMtx);
	ifIdx = sc->ifs[CYWFM_IF_SECOND].ifIdx;
	bssIdx = sc->ifs[CYWFM_IF_SECOND].bssIdx;
	mtx_unlock(&sc->txMtx);
	cywfmIfaceExpect(detaching ? 0 : CYWFM_WLIF_DEL);
	error = cywfmVarSetIf(sc, ifIdx, bssIdx, "interface_remove", NULL, 0);
	printf("cywfm: interface_remove of bsscfg %u on interface %u: errno "
	    "%d\n", bssIdx, ifIdx, error);
	if (!detaching && error == 0 &&
	    cywfmIfaceWait(CYWFM_WLIF_DEL, &ev, evAddr, &took) == 0)
		printf("cywfm: second interface removed: IF event after %ju "
		    "ms, ifidx %u, bsscfg %u\n", (uintmax_t)sbttoms(took),
		    ev.ifIdx, ev.bssIdx);
	cywfmIfaceRelease(sc);
}

/* At net80211 attach, before any vap. */
void
cywfmIfaceAttach(struct cywfmSoftc *sc __unused)
{

	cywfmIfaceFwAttach();
	cywfmIfaceTaken = false;
	cywfmIfaceGoneBss = -1;
	cywfmIfaceVerUsed = 0;
	cywfmIfaceIfIdx = cywfmIfaceBssIdx = -1;
}

/* After ieee80211_ifdetach(): every vap has gone. */
void
cywfmIfaceDetach(struct cywfmSoftc *sc __unused)
{

	cywfmIfaceFwDetach();
}
