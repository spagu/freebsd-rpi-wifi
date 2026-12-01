/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the interface entries and their state (iteration 8; one entry
 * per firmware interface since multi-vap, docs/multi-vap.md section 3.1).
 *
 * sc->ifs[] holds one entry ("slot") per firmware interface the driver
 * uses: slot 0 (CYWFM_IF_PRIMARY) is the primary interface, firmware
 * interface 0 and bsscfg 0, which every vap of a single-interface run
 * takes; slot 1 is a second interface (cywfm_iface.c).  sc->ifMap ties
 * the slots to the firmware's indexes: received data are routed by
 * their BCDC interface index through it (cywfm_datapath.c).
 *
 * Each entry has its vap and interface, whether the vap is in RUN, the
 * port (all packets or only EAPOL), the key gate and its own transmit
 * queue (cywfm_ifnet.c).  Leaving RUN or losing the vap affects that
 * entry only: the station leaving RUN does not drop the access point's
 * packets.
 *
 * Key gate (cywfm_keys.c): when a pairwise key is queued, the packets
 * queued so far on that interface (message 4 of the handshake) may
 * still leave, later ones wait until the key is in the chip.
 *
 * Locking: everything here is under sc->txMtx, a leaf lock.  The
 * receive path reads the vap inside the network epoch, so removing it
 * clears the pointers and waits for the epoch before the vap goes
 * (cywfm_wlan.c).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/epoch.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_wlif.h"
#include "cywfm_wlvap.h"

/*
 * At load, before net80211 is attached: every entry empty, the primary
 * mapped to firmware interface 0 and bsscfg 0.
 */
void
cywfmIfInit(struct cywfmSoftc *sc)
{
	struct cywfmIf *ifc;
	u_int i;

	mtx_lock(&sc->txMtx);
	for (i = 0; i < CYWFM_IF_MAX; i++) {
		ifc = &sc->ifs[i];
		mbufq_init(&ifc->txQ, CYWFM_TXQ_MAX);
		ifc->vap = NULL;
		ifc->ifp = NULL;
		ifc->ifRunning = false;
		ifc->portOpen = false;
		ifc->txGate = false;
		ifc->txGateLeft = 0;
		ifc->ifIdx = 0;
		ifc->bssIdx = 0;
	}
	sc->txNextSlot = 0;
	cywfmWlIfMapInit(&sc->ifMap);
	(void)cywfmWlIfMapAdd(&sc->ifMap, CYWFM_IF_PRIMARY, 0, 0);
	mtx_unlock(&sc->txMtx);
}

/* Under sc->txMtx: the slot of vap, -1 when it has none. */
int
cywfmIfSlotLocked(struct cywfmSoftc *sc, const struct ieee80211vap *vap)
{
	u_int i;

	mtx_assert(&sc->txMtx, MA_OWNED);
	if (vap == NULL)
		return (-1);
	for (i = 0; i < CYWFM_IF_MAX; i++) {
		if (sc->ifs[i].vap == vap)
			return ((int)i);
	}
	return (-1);
}

/*
 * Where commands for vap go (docs/multi-vap.md 1.3): its slot, the
 * firmware interface for the BCDC header and the bsscfg of prefixed
 * variables; slot 0 has interface 0 and the plain names, the bytes of
 * before multi-vap.  A vap without a slot is the primary's unless its record
 * says second (being created, or being detached after its slot was
 * cleared: its key deletes must not reach the station's bsscfg 0); it
 * then takes slot 1's indexes while they are mapped.  False: drop the
 * operation (slot 1's interface has gone).  Takes sc->txMtx.
 */
bool
cywfmIfTarget(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    u_int *slot, uint8_t *ifIdx, int *bss)
{
	bool ok = true;
	int s;

	mtx_lock(&sc->txMtx);
	s = cywfmIfSlotLocked(sc, vap);
	if (s < 0 && vap != NULL &&
	    ((const struct cywfmVap *)vap)->slot == CYWFM_IF_SECOND)
		s = CYWFM_IF_SECOND;
	*slot = s < 0 ? CYWFM_IF_PRIMARY : (u_int)s;
	if (*slot != CYWFM_IF_PRIMARY && sc->ifs[*slot].ifIdx == 0)
		ok = false;	/* unmapped: never interface 0 */
	*ifIdx = *slot == CYWFM_IF_PRIMARY ? 0 : sc->ifs[*slot].ifIdx;
	*bss = *slot == CYWFM_IF_PRIMARY ? CYWFM_WLIF_PLAIN :
	    sc->ifs[*slot].bssIdx;
	mtx_unlock(&sc->txMtx);
	return (ok);
}

/* The vap of slot was created (vap) or is about to go (NULL). */
void
cywfmIfSetVap(struct cywfmSoftc *sc, u_int slot, struct ieee80211vap *vap)
{
	struct cywfmIf *ifc = &sc->ifs[slot];
	struct mbuf *m;

	mtx_lock(&sc->txMtx);
	ifc->ifRunning = false;
	ifc->portOpen = false;
	cywfmIfFlush(sc, ifc);
	m = cywfmEapolForget(sc, ifc);
	ifc->vap = vap;
	ifc->ifp = vap != NULL ? vap->iv_ifp : NULL;
	mtx_unlock(&sc->txMtx);
	m_freem(m);
}

/*
 * With hw.cywfm.debug: one line of what the interface entry of slot
 * holds and what the firmware's flow control says, for the sequence of a
 * re-join (from a state change or a join, never from the data path).
 * dropped: the packets the change flushed.  Takes sc->txMtx.
 */
void
cywfmIfNote(struct cywfmSoftc *sc, u_int slot, const char *what,
    u_int dropped)
{
	struct cywfmIf *ifc = &sc->ifs[slot];
	u_int queued, gateLeft;
	bool running, portOpen, gate, held;

	if (!cywfmDebug)
		return;
	mtx_lock(&sc->txMtx);
	running = ifc->ifRunning;
	portOpen = ifc->portOpen;
	gate = ifc->txGate;
	gateLeft = ifc->txGateLeft;
	queued = (u_int)mbufq_len(&ifc->txQ);
	held = ifc->eapolHeld != NULL;
	mtx_unlock(&sc->txMtx);
	printf("cywfm: interface %u %s at %ju ms: running %d, port open %d, "
	    "key gate %d (%u left), %u queued, %u flushed, EAPOL kept %d, "
	    "flow control mask %#x\n", slot, what,
	    (uintmax_t)sbttoms(sbinuptime()), running, portOpen, gate,
	    gateLeft, queued, dropped, held, sc->fcMask);
}

/*
 * vap entered (true) or left (false) state RUN; portOpen when all
 * packets may pass from now on (no privacy).  A vap without a slot
 * changes nothing.
 */
void
cywfmIfSetRunning(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    bool running, bool portOpen)
{
	struct cywfmIf *ifc;
	u_int dropped = 0;
	int slot;

	mtx_lock(&sc->txMtx);
	slot = cywfmIfSlotLocked(sc, vap);
	if (slot >= 0) {
		ifc = &sc->ifs[slot];
		ifc->ifRunning = running;
		ifc->portOpen = running && portOpen;
		if (!running) {
			dropped = (u_int)mbufq_len(&ifc->txQ);
			cywfmIfFlush(sc, ifc);
		} else
			cywfmEapolRelease(sc, ifc);	/* message 1 first? */
	}
	mtx_unlock(&sc->txMtx);
	if (slot >= 0)
		cywfmIfNote(sc, (u_int)slot, running ? "entered RUN" :
		    "left RUN", dropped);
}

/* The pairwise key of slot is in the chip: all packets may pass. */
void
cywfmIfPortOpen(struct cywfmSoftc *sc, u_int slot)
{
	struct cywfmIf *ifc = &sc->ifs[slot];

	mtx_lock(&sc->txMtx);
	ifc->portOpen = ifc->ifRunning;
	mtx_unlock(&sc->txMtx);
}

/*
 * Slot leaves RUN for the host although its vap stays (an access point
 * whose BSS was stopped under it): nothing passes, its queue is
 * flushed.
 */
void
cywfmIfSlotDown(struct cywfmSoftc *sc, u_int slot)
{
	struct cywfmIf *ifc = &sc->ifs[slot];

	mtx_lock(&sc->txMtx);
	ifc->ifRunning = false;
	ifc->portOpen = false;
	cywfmIfFlush(sc, ifc);
	mtx_unlock(&sc->txMtx);
}

/*
 * The vap of slot if packets may pass now, else NULL; inside the
 * epoch.  portOpen: all packets, else only EAPOL.
 */
struct ieee80211vap *
cywfmIfRunningSlot(struct cywfmSoftc *sc, u_int slot, bool *portOpen)
{
	struct cywfmIf *ifc = &sc->ifs[slot];
	struct ieee80211vap *vap;

	NET_EPOCH_ASSERT();
	mtx_lock(&sc->txMtx);
	vap = ifc->ifRunning ? ifc->vap : NULL;
	*portOpen = ifc->portOpen;
	mtx_unlock(&sc->txMtx);
	return (vap);
}

/*
 * The slot of firmware interface ifIdx (-1: none mapped) and, as
 * cywfmIfRunningSlot(), its vap if packets may pass; inside the epoch.
 */
struct ieee80211vap *
cywfmIfRunning(struct cywfmSoftc *sc, uint8_t ifIdx, bool *portOpen,
    int *slot)
{

	mtx_lock(&sc->txMtx);
	*slot = cywfmWlIfMapByIf(&sc->ifMap, ifIdx);
	mtx_unlock(&sc->txMtx);
	*portOpen = false;
	if (*slot < 0)
		return (NULL);
	return (cywfmIfRunningSlot(sc, (u_int)*slot, portOpen));
}

/* A pairwise key was queued on slot: what is queued may still leave. */
void
cywfmIfTxGateClose(struct cywfmSoftc *sc, u_int slot)
{
	struct cywfmIf *ifc = &sc->ifs[slot];

	mtx_lock(&sc->txMtx);
	if (!ifc->txGate) {
		ifc->txGate = true;
		ifc->txGateLeft = (u_int)mbufq_len(&ifc->txQ);
	}
	mtx_unlock(&sc->txMtx);
}

/* True once the packets the gate of slot let through have left. */
bool
cywfmIfTxGatePassed(struct cywfmSoftc *sc, u_int slot)
{
	struct cywfmIf *ifc = &sc->ifs[slot];
	bool passed;

	mtx_lock(&sc->txMtx);
	passed = !ifc->txGate || ifc->txGateLeft == 0;
	mtx_unlock(&sc->txMtx);
	return (passed);
}

/* The key of slot is in the chip (or failed): all may pass again. */
void
cywfmIfTxGateOpen(struct cywfmSoftc *sc, u_int slot)
{
	struct cywfmIf *ifc = &sc->ifs[slot];

	mtx_lock(&sc->txMtx);
	ifc->txGate = false;
	ifc->txGateLeft = 0;
	mtx_unlock(&sc->txMtx);
	mtx_lock(&sc->pollMtx);
	wakeup(&sc->pollStop);
	mtx_unlock(&sc->pollMtx);
}
