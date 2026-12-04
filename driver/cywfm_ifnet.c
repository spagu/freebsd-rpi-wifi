/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the transmit queue between net80211 and the poll thread
 * (iteration 8, attached to net80211 in iteration 9b).
 *
 * Each vap (cywfm_wlan.c) owns a network interface wlanN and an
 * interface entry (struct cywfmIf, cywfm_ifstate.c; slot 0 for the
 * only vap of a single-interface run); packets pass only while the vap
 * is in state RUN.  net80211 hands ic_transmit 802.3 frames
 * (IEEE80211_C_8023ENCAP); cywfmIfEnqueue() puts them into the queue of
 * the frame's vap and wakes the poll thread, which sends them when the
 * chip has a credit and the firmware has not stopped the data fifo
 * (cywfm_datapath.c).  The queues share one limit (CYWFM_TXQ_MAX
 * packets in all), the credit and the flow control mask; the poll
 * thread takes from them in turn (cywfmIfTxNext()), so with one vap the
 * order is that of its queue alone.  A refused packet stays with the
 * caller, which frees it (net80211 does on an error from ic_transmit).
 * Leaving RUN and removing the vap drop what is queued for it; every
 * packet is counted once, as sent or dropped with its reason
 * (cywfm_data.c).
 *
 * Key gate: wpa_supplicant reports the station connected as soon as
 * its key ioctls return, while the key still waits for the key task
 * (cywfm_keys.c).  A packet that reached the firmware before the
 * pairwise key stopped its data path for good on the machine.  So when
 * a pairwise key is queued, the packets queued so far (message 4 of the
 * handshake) may still leave, later ones wait until the key is in the
 * chip (cywfm_ifstate.c).
 *
 * Port: until the pairwise key is in the chip, a station on a network
 * with privacy passes up only EAPOL frames (cywfmIfRunning() tells the
 * receive path); an open network passes everything from RUN on.
 *
 * Lifetime: everything here is under sc->txMtx, a leaf lock; the
 * transmit path touches an interface only under it.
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

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_data.h"
#include "cywfm_var.h"

SYSCTL_DECL(_hw_cywfm);
SYSCTL_U64(_hw_cywfm, OID_AUTO, tx_packets, CTLFLAG_RD,
    &cywfmSc.dataStats.txPackets, 0, "Packets given to the chip");
SYSCTL_U64(_hw_cywfm, OID_AUTO, tx_bytes, CTLFLAG_RD,
    &cywfmSc.dataStats.txBytes, 0, "Bytes of those packets");
SYSCTL_U64(_hw_cywfm, OID_AUTO, rx_packets, CTLFLAG_RD,
    &cywfmSc.dataStats.rxPackets, 0, "Packets passed to the stack");
SYSCTL_U64(_hw_cywfm, OID_AUTO, rx_bytes, CTLFLAG_RD,
    &cywfmSc.dataStats.rxBytes, 0, "Bytes of those packets");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, tx_queued, CTLFLAG_RD,
    &cywfmSc.dataStats.txQueued, 0, "Packets in the transmit queue");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, tx_queue_peak, CTLFLAG_RD,
    &cywfmSc.dataStats.txQueuePeak, 0, "Most packets queued at once");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, flow_stops, CTLFLAG_RD,
    &cywfmSc.dataStats.flowStops, 0, "Firmware stopped the data fifo");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, flow_starts, CTLFLAG_RD,
    &cywfmSc.dataStats.flowStarts, 0, "Firmware started it again");
SYSCTL_U8(_hw_cywfm, OID_AUTO, fc_mask, CTLFLAG_RD, &cywfmSc.fcMask, 0,
    "Flow control mask from the chip");

static SYSCTL_NODE(_hw_cywfm, OID_AUTO, tx_drop, CTLFLAG_RD | CTLFLAG_MPSAFE,
    0, "Packets not sent, by reason");
#define	CYWFM_TXD_SYSCTL(name, idx, descr)				\
	SYSCTL_UINT(_hw_cywfm_tx_drop, OID_AUTO, name, CTLFLAG_RD,	\
	    &cywfmSc.dataStats.txDrop[idx], 0, descr)
CYWFM_TXD_SYSCTL(down, CYWFM_TXD_DOWN, "Interface not running");
CYWFM_TXD_SYSCTL(short, CYWFM_TXD_SHORT, "Below an Ethernet header");
CYWFM_TXD_SYSCTL(long, CYWFM_TXD_LONG, "Above 1518 bytes");
CYWFM_TXD_SYSCTL(queue_full, CYWFM_TXD_QFULL, "Transmit queue full");
/*
 * The drops of queue_full by cause, read without the poll thread's
 * ownership (cywfmIfEnqueue()); they add up to queue_full.
 */
#define	CYWFM_TXFULL_SYSCTL(name, idx, descr)				\
	SYSCTL_UINT(_hw_cywfm_tx_drop, OID_AUTO, name, CTLFLAG_RD,	\
	    &cywfmSc.dataStats.txFullWhy[idx], 0, descr)
CYWFM_TXFULL_SYSCTL(queue_full_credit, CYWFM_TXFULL_CREDIT,
    "Queue full, of those: the credit window was shut");
CYWFM_TXFULL_SYSCTL(queue_full_flow, CYWFM_TXFULL_FLOW,
    "Queue full, of those: flow control held the priority");
CYWFM_TXFULL_SYSCTL(queue_full_round, CYWFM_TXFULL_ROUND,
    "Queue full, of those: the gate was open, the poll thread not round yet");
CYWFM_TXD_SYSCTL(bus, CYWFM_TXD_BUS, "Transfer to the chip failed");
CYWFM_TXD_SYSCTL(flush, CYWFM_TXD_FLUSH, "Queued when leaving RUN");
CYWFM_TXD_SYSCTL(port, CYWFM_TXD_PORT,
    "Access point: not EAPOL, to a station not authorised");

static SYSCTL_NODE(_hw_cywfm, OID_AUTO, rx_drop, CTLFLAG_RD | CTLFLAG_MPSAFE,
    0, "Received packets not passed up, by reason");
#define	CYWFM_RXD_SYSCTL(name, idx, descr)				\
	SYSCTL_UINT(_hw_cywfm_rx_drop, OID_AUTO, name, CTLFLAG_RD,	\
	    &cywfmSc.dataStats.rxDrop[idx], 0, descr)
CYWFM_RXD_SYSCTL(header, CYWFM_RXD_HDR, "BCDC header refused");
CYWFM_RXD_SYSCTL(short, CYWFM_RXD_SHORT, "Below an Ethernet header");
CYWFM_RXD_SYSCTL(long, CYWFM_RXD_LONG, "Above 1518 bytes");
CYWFM_RXD_SYSCTL(event, CYWFM_RXD_EVENT, "Firmware event type as data");
CYWFM_RXD_SYSCTL(no_mbuf, CYWFM_RXD_NOMBUF, "No mbuf");
CYWFM_RXD_SYSCTL(down, CYWFM_RXD_DOWN, "Interface not running");
CYWFM_RXD_SYSCTL(port, CYWFM_RXD_PORT,
    "Not EAPOL before the pairwise key, or from a station not authorised");
CYWFM_RXD_SYSCTL(no_node, CYWFM_RXD_NONODE,
    "Access point: source is no associated station");
CYWFM_RXD_SYSCTL(no_if, CYWFM_RXD_NOIF,
    "On a firmware interface the driver has not");
CYWFM_RXD_SYSCTL(monitor, CYWFM_RXD_MONITOR,
    "802.3 payload while a monitor vap runs: no Ethernet input");

/* Under sc->txMtx: drop every packet queued on interface ifc. */
void
cywfmIfFlush(struct cywfmSoftc *sc, struct cywfmIf *ifc)
{
	struct mbuf *m;

	mtx_assert(&sc->txMtx, MA_OWNED);
	while ((m = mbufq_dequeue(&ifc->txQ)) != NULL) {
		cywfmDataTxDone(&sc->dataStats, m->m_pkthdr.len,
		    CYWFM_TXD_FLUSH);
		if (ifc->ifp != NULL)
			if_inc_counter(ifc->ifp, IFCOUNTER_OQDROPS, 1);
		m_freem(m);
	}
	ifc->txGateLeft = 0;
}

/* Under sc->txMtx: may the next packet queued on ifc leave? */
static bool
cywfmIfTxMayPass(struct cywfmSoftc *sc, const struct cywfmIf *ifc)
{

	mtx_assert(&sc->txMtx, MA_OWNED);
	return (mbufq_len(&ifc->txQ) > 0 &&
	    (!ifc->txGate || ifc->txGateLeft > 0));
}

/*
 * Under sc->txMtx: the slot whose packet goes next, -1 when none may.
 * The search starts after the slot served last, so that interfaces take
 * turns; with one queue in use it is always that one.
 */
static int
cywfmIfTxPick(struct cywfmSoftc *sc)
{
	u_int i, slot;

	mtx_assert(&sc->txMtx, MA_OWNED);
	for (i = 0; i < CYWFM_IF_MAX; i++) {
		slot = (sc->txNextSlot + i) % CYWFM_IF_MAX;
		if (cywfmIfTxMayPass(sc, &sc->ifs[slot]))
			return ((int)slot);
	}
	return (-1);
}

/* True when a packet waits and the key gate lets it pass. */
bool
cywfmIfTxPending(struct cywfmSoftc *sc)
{
	bool pending;

	mtx_lock(&sc->txMtx);
	pending = cywfmIfTxPick(sc) >= 0;
	mtx_unlock(&sc->txMtx);
	return (pending);
}

/*
 * The next packet for the chip, or NULL (none, or held by the gates);
 * *slot is the entry it came from, *ifIdx the firmware interface it
 * goes to.
 */
struct mbuf *
cywfmIfTxNext(struct cywfmSoftc *sc, u_int *slot, uint8_t *ifIdx)
{
	struct cywfmIf *ifc;
	struct mbuf *m = NULL;
	int s;

	mtx_lock(&sc->txMtx);
	s = cywfmIfTxPick(sc);
	if (s >= 0) {
		ifc = &sc->ifs[s];
		m = mbufq_dequeue(&ifc->txQ);
		if (ifc->txGate)
			ifc->txGateLeft--;
		*slot = (u_int)s;
		*ifIdx = ifc->ifIdx;
		sc->txNextSlot = (u_int)(s + 1) % CYWFM_IF_MAX;
	}
	mtx_unlock(&sc->txMtx);
	return (m);
}

/*
 * Queue an 802.3 frame of vap for the chip and wake the poll thread.
 * Returns 0 when the queue took the frame, else the errno for the
 * caller, which keeps the frame.  A vap without an entry is down.
 */
int
cywfmIfEnqueue(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    struct mbuf *m)
{
	struct cywfmIf *ifc;
	enum cywfmTxDrop drop;
	int slot;

	mtx_lock(&sc->txMtx);
	slot = cywfmIfSlotLocked(sc, vap);
	ifc = slot >= 0 ? &sc->ifs[slot] : NULL;
	drop = cywfmDataTxAdmit(&sc->dataStats, m->m_pkthdr.len,
	    ifc != NULL && ifc->ifRunning, CYWFM_TXQ_MAX);
	/* Cannot fail: each queue's limit is the one admitted against. */
	if (drop == CYWFM_TXD_NONE)
		(void)mbufq_enqueue(&ifc->txQ, m);
	/*
	 * The class of a full queue, in the section that counted the drop.
	 * The credit, the window and the mask are the poll thread's: a stale
	 * byte moves one drop into a neighbouring class and nothing else.
	 */
	if (drop == CYWFM_TXD_QFULL)
		sc->dataStats.txFullWhy[cywfmDataFullWhy(sc->txSeq,
		    sc->txWindow, sc->fcMask, CYWFM_DATA_PRIO)]++;
	mtx_unlock(&sc->txMtx);
	switch (drop) {
	case CYWFM_TXD_NONE:
		break;
	case CYWFM_TXD_DOWN:
		return (ENETDOWN);
	case CYWFM_TXD_QFULL:
		return (ENOBUFS);
	default:
		return (EMSGSIZE);
	}
	/* Poll now, not at the next tick. */
	mtx_lock(&sc->pollMtx);
	wakeup(&sc->pollStop);
	mtx_unlock(&sc->pollMtx);
	return (0);
}

/* Under sc->txMtx: count a packet sent or lost on the slot's interface. */
void
cywfmIfTxCount(struct cywfmSoftc *sc, u_int slot, size_t len, bool sent)
{
	struct ifnet *ifp = sc->ifs[slot].ifp;

	mtx_assert(&sc->txMtx, MA_OWNED);
	if (ifp == NULL)
		return;
	if (sent) {
		if_inc_counter(ifp, IFCOUNTER_OPACKETS, 1);
		if_inc_counter(ifp, IFCOUNTER_OBYTES, len);
	} else
		if_inc_counter(ifp, IFCOUNTER_OERRORS, 1);
}

/*
 * A frame net80211 handed over and the driver refused before the queue
 * (access point port rule, cywfm_apdata.c): counted under sc->txMtx.
 */
void
cywfmIfTxRefused(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
    enum cywfmTxDrop drop)
{
	struct ifnet *ifp;
	int slot;

	mtx_lock(&sc->txMtx);
	slot = cywfmIfSlotLocked(sc, vap);
	ifp = slot >= 0 ? sc->ifs[slot].ifp : NULL;
	sc->dataStats.txDrop[drop]++;
	if (ifp != NULL)
		if_inc_counter(ifp, IFCOUNTER_OQDROPS, 1);
	mtx_unlock(&sc->txMtx);
}
