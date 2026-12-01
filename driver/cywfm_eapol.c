/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: an EAPOL frame that comes before RUN (iteration 11b, T20b).
 *
 * The firmware reports the association, the event task reads
 * assoc_info and asks net80211 for RUN, and net80211 gets there from
 * its own task.  The access point sends message 1 of the 4-way
 * handshake right after its association response, often before RUN:
 * the receive path had no running interface then and dropped it
 * (rx_drop.down).  In about half the joins on the machine no resent
 * message 1 got through either, the access point deauthenticated
 * (reason 4 or 15) a few seconds later and the next joins timed out in
 * authentication (runs J1 in docs/hardware.md).
 *
 * The newest EAPOL frame that comes while a station vap exists but is
 * not in RUN is kept (one per interface entry, copied into an mbuf; an
 * access point is in RUN before any EAPOL, so only a station keeps
 * one).  Entering RUN queues a task
 * that passes it up if it is younger than CYWFM_EAPOL_HOLD_MS; older
 * ones, and one still kept when the vap goes, are freed.  The frame is
 * kept in the interface entry (struct cywfmIf, T54) under sc->txMtx
 * with the rest of the interface state; it is
 * passed up from the task inside the network epoch, never under the
 * com lock that the state change holds.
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
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_data.h"
#include "cywfm_var.h"

#define	CYWFM_EAPOL_HOLD_MS	2000

SYSCTL_DECL(_hw_cywfm);
static u_int	cywfmEapolHeld, cywfmEapolPassed, cywfmEapolStale;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_eapol_held, CTLFLAG_RD,
    &cywfmEapolHeld, 0, "EAPOL frames received before RUN and kept");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_eapol_passed, CTLFLAG_RD,
    &cywfmEapolPassed, 0, "Kept EAPOL frames passed up on entering RUN");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_eapol_stale, CTLFLAG_RD,
    &cywfmEapolStale, 0, "Kept EAPOL frames freed: too old, replaced "
    "or the vap went");

static struct task cywfmEapolTask;

/* Take the frame kept on interface ifc out, under sc->txMtx. */
static struct mbuf *
cywfmEapolTake(struct cywfmSoftc *sc, struct cywfmIf *ifc, sbintime_t *at)
{
	struct mbuf *m;

	mtx_assert(&sc->txMtx, MA_OWNED);
	m = ifc->eapolHeld;
	*at = ifc->eapolHeldAt;
	ifc->eapolHeld = NULL;
	return (m);
}

/* Inside the epoch: pass the frame kept on slot up if still wanted. */
static void
cywfmEapolRunSlot(struct cywfmSoftc *sc, u_int slot)
{
	struct ieee80211vap *vap;
	struct mbuf *m;
	sbintime_t at, age;
	bool portOpen;

	mtx_lock(&sc->txMtx);
	m = cywfmEapolTake(sc, &sc->ifs[slot], &at);
	mtx_unlock(&sc->txMtx);
	if (m == NULL)
		return;
	vap = cywfmIfRunningSlot(sc, slot, &portOpen);
	age = getsbinuptime() - at;
	if (vap == NULL || age > CYWFM_EAPOL_HOLD_MS * SBT_1MS) {
		m_freem(m);
		atomic_add_int(&cywfmEapolStale, 1);
		return;
	}
	m->m_pkthdr.rcvif = vap->iv_ifp;
	if_inc_counter(vap->iv_ifp, IFCOUNTER_IPACKETS, 1);
	atomic_add_int(&cywfmEapolPassed, 1);
	printf("cywfm: EAPOL frame from before RUN passed up after %ju ms\n",
	    (uintmax_t)sbttoms(age));
	ieee80211_vap_deliver_data(vap, m);
}

/* From the task queue: every kept frame (station entries only). */
static void
cywfmEapolRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct epoch_tracker et;
	u_int i;

	NET_EPOCH_ENTER(et);
	for (i = 0; i < CYWFM_IF_MAX; i++)
		cywfmEapolRunSlot(sc, i);
	NET_EPOCH_EXIT(et);
}

/* At load, with cywfmIfInit(). */
void
cywfmEapolInit(struct cywfmSoftc *sc)
{
	u_int i;

	TASK_INIT(&cywfmEapolTask, 0, cywfmEapolRun, sc);
	atomic_store_int(&cywfmEapolHeld, 0);
	atomic_store_int(&cywfmEapolPassed, 0);
	atomic_store_int(&cywfmEapolStale, 0);
	for (i = 0; i < CYWFM_IF_MAX; i++) {
		sc->ifs[i].eapolHeld = NULL;
		sc->ifs[i].eapolHeldAt = 0;
	}
}

/*
 * From the poll thread, with no running interface on slot: keep the
 * packet if it is EAPOL and the slot has a station vap.  True when
 * kept.
 */
bool
cywfmEapolHold(struct cywfmSoftc *sc, u_int slot, const uint8_t *pkt,
    size_t len)
{
	struct cywfmIf *ifc = &sc->ifs[slot];
	struct mbuf *m, *old;

	if (!cywfmDataIsEapol(pkt, len))
		return (false);
	m = m_get2(len + ETHER_ALIGN, M_NOWAIT, MT_DATA, M_PKTHDR);
	if (m == NULL)
		return (false);
	m->m_data += ETHER_ALIGN;
	memcpy(mtod(m, uint8_t *), pkt, len);
	m->m_len = m->m_pkthdr.len = len;
	mtx_lock(&sc->txMtx);
	/* Station vaps only: an access point is in RUN before any EAPOL. */
	if (ifc->vap == NULL || ifc->vap->iv_opmode != IEEE80211_M_STA) {
		mtx_unlock(&sc->txMtx);
		m_freem(m);
		return (false);
	}
	old = ifc->eapolHeld;
	ifc->eapolHeld = m;
	ifc->eapolHeldAt = getsbinuptime();
	mtx_unlock(&sc->txMtx);
	if (old != NULL) {
		m_freem(old);
		atomic_add_int(&cywfmEapolStale, 1);
	}
	atomic_add_int(&cywfmEapolHeld, 1);
	return (true);
}

/* Under sc->txMtx, ifc entering RUN: pass a kept frame up soon. */
void
cywfmEapolRelease(struct cywfmSoftc *sc, struct cywfmIf *ifc)
{

	mtx_assert(&sc->txMtx, MA_OWNED);
	if (ifc->eapolHeld != NULL)
		taskqueue_enqueue(taskqueue_thread, &cywfmEapolTask);
}

/*
 * Under sc->txMtx, when the vap of ifc changes: a kept frame is not
 * wanted; the caller frees it outside the lock.
 */
struct mbuf *
cywfmEapolForget(struct cywfmSoftc *sc, struct cywfmIf *ifc)
{
	sbintime_t at;

	return (cywfmEapolTake(sc, ifc, &at));
}

/* At unload, after net80211 is gone: no task runs afterwards. */
void
cywfmEapolDetach(struct cywfmSoftc *sc)
{
	struct mbuf *m;
	u_int i;

	taskqueue_drain(taskqueue_thread, &cywfmEapolTask);
	for (i = 0; i < CYWFM_IF_MAX; i++) {
		mtx_lock(&sc->txMtx);
		m = cywfmEapolForget(sc, &sc->ifs[i]);
		mtx_unlock(&sc->txMtx);
		if (m != NULL) {
			m_freem(m);
			atomic_add_int(&cywfmEapolStale, 1);
		}
	}
}
