/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: data frames, from the poll thread only (iteration 8).
 *
 * Receive: the payload of a data channel frame loses its BCDC header
 * (cywfm_data.c checks it and the packet length), goes into one mbuf
 * whose data start 2 bytes in, so that the IP header after the 14-byte
 * Ethernet header is aligned, and up through the station vap
 * (ieee80211_vap_deliver_data(), 802.3 as it is) inside the network
 * epoch and with no lock held.  A packet that arrives while the vap is
 * not in state RUN is dropped and counted, and so is a packet other
 * than EAPOL before the pairwise key is in the chip (cywfm_ifnet.c).
 * A hostap vap applies the per-station rules of cywfm_apdata.c instead
 * of that port (T46).
 *
 * Transmit: after the control slot, up to CYWFM_TX_BOUND packets per
 * poll leave the queue, each only while the gate is open: the chip has
 * a credit and the firmware has not stopped the fifo of best-effort
 * traffic (cywfmDataGate()), and the key gate lets it pass
 * (cywfm_ifnet.c).  The packet is copied into the transmit
 * buffer behind the frame headers and freed before the transfer, so a
 * failed transfer loses the packet but no mbuf.  Every packet goes out
 * at priority 0 (best effort) on the firmware interface its queue
 * belongs to (T54: 0, the primary, in a single-interface run).
 *
 * T54 (docs/multi-vap.md section 3.3 item 6): a received packet goes to
 * the interface entry of its BCDC interface index (sc->ifMap,
 * cywfm_ifstate.c); one on an interface the driver has not is dropped
 * (rx_drop.no_if).  The index of a received packet, and of a sent one,
 * is logged the first time it is not 0 in each direction.
 *
 * A round that ends with packets waiting for a credit is followed by a
 * short sleep (hw.cywfm.poll_tx_ms), not a whole poll interval: the
 * credit comes back in the header of the next frame.  Packets held by
 * the flow control mask wait the whole interval (hw.cywfm.poll_ms).
 *
 * Monitor probe M3 (T64c, cywfm_mon.c): while hw.cywfm.mon_set has
 * sent a value other than 0, cywfmMonRx() looks at each payload first
 * and drops the ones that are not 802.3 for this station; unarmed (and
 * always with hw.cywfm.mon_probe 0) it returns false at once.  The 802.3
 * ones it leaves are dropped here when the slot holds a monitor vap
 * (rx_drop.monitor): no Ethernet input on a monitor vap.
 *
 * Flow control: every received header and some mailbox words carry the
 * firmware's flow control mask; cywfmFlowSet() keeps it and counts the
 * stops and starts of the data fifo.  A stop that holds queued packets
 * of a station for hw.cywfm.fc_stall_ms ends in a re-join
 * (cywfm_fcguard.c).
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

#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_chip.h"
#include "cywfm_data.h"
#include "cywfm_var.h"

#define	CYWFM_TX_BOUND		16	/* packets sent per poll */
#define	CYWFM_DATA_PRIO		0	/* best effort */
#define	CYWFM_DATA_LOG		8	/* refusals and flow changes logged */

static u_int	cywfmDataLogged;	/* zero again at each cywfmInit() */
static bool	cywfmDataIfSeen[2];	/* rx, tx: an index other than 0 */

/* cywfmInit(): the log limit and the "first index seen" latches. */
void
cywfmDataReset(void)
{

	cywfmDataLogged = 0;
	cywfmDataIfSeen[0] = cywfmDataIfSeen[1] = false;
}

/*
 * Log once per direction (0 receive, 1 transmit) the first BCDC
 * interface index other than 0; poll thread only.
 */
static void
cywfmDataIfNote(int dir, uint8_t ifIdx)
{

	if (ifIdx == 0 || cywfmDataIfSeen[dir])
		return;
	cywfmDataIfSeen[dir] = true;
	printf("cywfm: %s data on firmware interface %u (first one other "
	    "than 0)\n", dir == 0 ? "rx" : "tx", ifIdx);
}

static bool
cywfmDataLog(void)
{

	if (cywfmDataLogged >= CYWFM_DATA_LOG && !cywfmDebug)
		return (false);
	cywfmDataLogged++;
	return (true);
}

/*
 * With hw.cywfm.debug, for a packet that came or went before the
 * pairwise key (a few frames a join): which handshake message it is, and
 * when, with the flow control mask at that time.
 */
void
cywfmDataEapolNote(struct cywfmSoftc *sc, const char *dir,
    const uint8_t *pkt, size_t len)
{
	const char *name;

	name = cywfmDataEapolKeyName(pkt, len);
	if (name != NULL)
		printf("cywfm: EAPOL %s %s at %ju ms, flow control mask %#x\n",
		    name, dir, (uintmax_t)sbttoms(sbinuptime()), sc->fcMask);
}

/* A data channel payload of len bytes. */
void
cywfmDataInput(struct cywfmSoftc *sc, const uint8_t *buf, size_t len)
{
	struct epoch_tracker et;
	enum cywfmDataResult res;
	struct ieee80211vap *vap;
	enum cywfmRxDrop drop;
	struct ifnet *ifp;
	struct mbuf *m;
	size_t off, pktLen;
	uint8_t ifIdx;
	bool portOpen;
	int slot;

	/* Monitor probe M3 (T64c): only while armed, see cywfm_mon.c. */
	if (cywfmMonRx(sc, buf, len))
		return;
	NET_EPOCH_ENTER(et);
	res = cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx);
	if (res != CYWFM_DATA_OK) {
		/* Counted on the primary, as before T54. */
		vap = cywfmIfRunningSlot(sc, CYWFM_IF_PRIMARY, &portOpen);
		ifp = vap != NULL ? vap->iv_ifp : NULL;
		cywfmDataRxDone(&sc->dataStats, 0, cywfmDataRxDrop(res));
		if (ifp != NULL)
			if_inc_counter(ifp, IFCOUNTER_IERRORS, 1);
		/* The BCDC header only: never packet bytes. */
		if (cywfmDataLog())
			printf("cywfm: rx data: %zu bytes refused: %s, header "
			    "%02x %02x %02x %02x\n", len,
			    cywfmDataResultName(res), len > 0 ? buf[0] : 0,
			    len > 1 ? buf[1] : 0, len > 2 ? buf[2] : 0,
			    len > 3 ? buf[3] : 0);
		goto out;
	}
	cywfmDataIfNote(0, ifIdx);
	vap = cywfmIfRunning(sc, ifIdx, &portOpen, &slot);
	if (slot < 0) {
		cywfmDataRxDone(&sc->dataStats, 0, CYWFM_RXD_NOIF);
		goto out;
	}
	ifp = vap != NULL ? vap->iv_ifp : NULL;
	if (ifp == NULL) {
		/* An EAPOL frame before RUN is kept (cywfm_eapol.c). */
		if (cywfmEapolHold(sc, (u_int)slot, buf + off, pktLen))
			cywfmDataRxDone(&sc->dataStats, pktLen, CYWFM_RXD_NONE);
		else
			cywfmDataRxDone(&sc->dataStats, 0, CYWFM_RXD_DOWN);
		goto out;
	}
	/*
	 * T64d: a monitor vap takes 802.11 frames (cywfm_monvap.c), never
	 * Ethernet input; what the hook left here is 802.3 for this station.
	 */
	if (vap->iv_opmode == IEEE80211_M_MONITOR)
		drop = CYWFM_RXD_MONITOR;
	else if (vap->iv_opmode == IEEE80211_M_HOSTAP)
		drop = cywfmApInput(vap, buf + off, pktLen);
	else
		drop = !portOpen && !cywfmDataIsEapol(buf + off, pktLen) ?
		    CYWFM_RXD_PORT : CYWFM_RXD_NONE;
	if (drop != CYWFM_RXD_NONE) {
		cywfmDataRxDone(&sc->dataStats, 0, drop);
		goto out;
	}
	if (!portOpen && cywfmDebug)
		cywfmDataEapolNote(sc, "received", buf + off, pktLen);
	m = m_get2(pktLen + ETHER_ALIGN, M_NOWAIT, MT_DATA, M_PKTHDR);
	if (m == NULL) {
		cywfmDataRxDone(&sc->dataStats, 0, CYWFM_RXD_NOMBUF);
		if_inc_counter(ifp, IFCOUNTER_IQDROPS, 1);
		goto out;
	}
	m->m_data += ETHER_ALIGN;
	memcpy(mtod(m, uint8_t *), buf + off, pktLen);
	m->m_len = m->m_pkthdr.len = pktLen;
	m->m_pkthdr.rcvif = ifp;
	cywfmDataRxDone(&sc->dataStats, pktLen, CYWFM_RXD_NONE);
	if_inc_counter(ifp, IFCOUNTER_IPACKETS, 1);
	ieee80211_vap_deliver_data(vap, m);
out:
	NET_EPOCH_EXIT(et);
}

/*
 * Ticks the poll thread may sleep now (cywfmDataPollWait()); counts the
 * rounds that end with a packet waiting for the chip.
 */
int
cywfmTxWait(struct cywfmSoftc *sc, int idleTicks, int busyTicks)
{
	bool pending, open, stopped;

	pending = cywfmIfTxPending(sc);
	open = cywfmDataGate(sc->txSeq, sc->txWindow, sc->fcMask,
	    CYWFM_DATA_PRIO);
	stopped = (sc->fcMask & (1u << cywfmDataPrec(CYWFM_DATA_PRIO))) != 0;
	if (pending && !open)
		sc->txWaits++;
	return (cywfmDataPollWait(sc->rxMore, pending, open, stopped,
	    idleTicks, busyTicks));
}

/* Send queued packets while the gate is open. */
int
cywfmTxData(struct cywfmSoftc *sc)
{
	uint8_t *buf = (uint8_t *)sc->txBuf;
	struct mbuf *m;
	size_t pktLen, frameLen, xfer;
	enum cywfmDataResult res;
	uint8_t ifIdx;
	u_int slot;
	int error, n;
	bool preKey;

	for (n = 0; n < CYWFM_TX_BOUND; n++) {
		if (!cywfmDataGate(sc->txSeq, sc->txWindow, sc->fcMask,
		    CYWFM_DATA_PRIO))
			return (0);
		m = cywfmIfTxNext(sc, &slot, &ifIdx);
		if (m == NULL)
			return (0);
		cywfmDataIfNote(1, ifIdx);
		pktLen = m->m_pkthdr.len;
		res = cywfmDataTxFrame(buf, sizeof(sc->txBuf), sc->txSeq, ifIdx,
		    CYWFM_DATA_PRIO, pktLen, &frameLen);
		if (res == CYWFM_DATA_OK)
			m_copydata(m, 0, pktLen, buf + CYWFM_DATA_TX_OFF);
		m_freem(m);
		error = res == CYWFM_DATA_OK ? 0 : EMSGSIZE;
		if (error == 0) {
			xfer = cywfmSdpcmXferLen(frameLen, CYWFM_F2_BLOCK_SIZE);
			memset(buf + frameLen, 0, xfer - frameLen);
			error = cywfmF2Rw(sc, true, buf, xfer);
		}
		/* The vap may have gone during the transfer: count under lock. */
		mtx_lock(&sc->txMtx);
		cywfmDataTxDone(&sc->dataStats, pktLen, error == 0 ?
		    CYWFM_TXD_NONE : CYWFM_TXD_BUS);
		cywfmIfTxCount(sc, slot, pktLen, error == 0);
		preKey = !sc->ifs[slot].portOpen;
		mtx_unlock(&sc->txMtx);
		if (error == 0 && preKey && cywfmDebug)
			cywfmDataEapolNote(sc, "sent", buf + CYWFM_DATA_TX_OFF,
			    pktLen);
		if (error != 0) {
			printf("cywfm: tx data seq %u: error %d\n", sc->txSeq,
			    error);
			return (error);
		}
		sc->txSeq++;
		sc->txFrames++;
	}
	return (0);
}

/* A new flow control mask from a frame header or the mailbox. */
void
cywfmFlowSet(struct cywfmSoftc *sc, uint8_t mask)
{
	int change;

	if (mask == sc->fcMask)
		return;
	change = cywfmDataFlow(&sc->dataStats, sc->fcMask, mask,
	    CYWFM_DATA_PRIO);
	if (cywfmDataLog())
		printf("cywfm: flow control mask %#x -> %#x%s at %ju ms, "
		    "tx %ju rx %ju\n", sc->fcMask, mask, change < 0 ?
		    ", data stopped" : change > 0 ? ", data started" : "",
		    (uintmax_t)sbttoms(sbinuptime()),
		    (uintmax_t)sc->dataStats.txPackets,
		    (uintmax_t)sc->dataStats.rxPackets);
	sc->fcMask = mask;
}
