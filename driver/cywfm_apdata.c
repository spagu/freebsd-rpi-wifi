/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, the data path of a hostap vap (T46, T47;
 * docs/hostap-net80211.md, sections 4.1 and 4.2).
 *
 * The firmware hands up 802.3 frames with the station as source and
 * takes 802.3 frames whose destination picks the station; group frames
 * go to every station.  The station-mode port (sc->portOpen) is one
 * flag for the one access point; here the port is per node:
 * IEEE80211_NODE_AUTH, set at the join of an open or WEP station and by
 * hostapd's MLME_AUTHORIZE for WPA2 (cywfm_wlap.h, the pass rules).
 *
 * Receive (cywfmApInput()): the poll thread, inside the network epoch,
 * no lock held; the node lookup takes the node table lock.  The caller
 * delivers the frame up through ieee80211_vap_deliver_data(), so
 * net80211's own bridge (hostap_deliver_data()) is bypassed: the
 * firmware forwards between stations (ap_isolate, -apbridge), design
 * 4.1, unverified.  Transmit (cywfmApTxAdmit()): from ic_transmit, the
 * node in hand.  Each node counts its data frames and bytes for
 * IEEE80211_IOC_STA_STATS and has its inactivity count refreshed.
 * Compiled, never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_data.h"
#include "cywfm_var.h"
#include "cywfm_wlap.h"

/*
 * A frame of len bytes (an Ethernet header at least, checked by the
 * caller) from a station: CYWFM_RXD_NONE when it may go up, else the
 * drop reason (design 4.1 steps 1-4).
 */
enum cywfmRxDrop
cywfmApInput(struct ieee80211vap *vap, const uint8_t *pkt, size_t len)
{
	const struct ether_header *eh = (const struct ether_header *)pkt;
	struct ieee80211_node *ni;
	enum cywfmRxDrop drop = CYWFM_RXD_NONE;

	if (ETHER_IS_MULTICAST(eh->ether_shost))
		return (CYWFM_RXD_NONODE);
	ni = ieee80211_find_vap_node(&vap->iv_ic->ic_sta, vap,
	    eh->ether_shost);
	if (ni == NULL)
		return (CYWFM_RXD_NONODE);
	if (ni == vap->iv_bss)
		drop = CYWFM_RXD_NONODE;	/* our own address */
	else if (!cywfmWlApRxPass(ieee80211_node_is_authorized(ni) != 0,
	    cywfmDataIsEapol(pkt, len)))
		drop = CYWFM_RXD_PORT;
	else {
		ni->ni_inact = ni->ni_inact_reload;
		IEEE80211_NODE_STAT(ni, rx_data);
		IEEE80211_NODE_STAT_ADD(ni, rx_bytes, len);
	}
	ieee80211_free_node(ni);
	return (drop);
}

/*
 * May net80211's frame m for node ni join the transmit queue (design
 * 4.2)?  Group frames (iv_bss), EAPOL and frames to an authorised
 * station do; a refused one is counted as tx_drop.port.
 */
bool
cywfmApTxAdmit(struct cywfmSoftc *sc, struct ieee80211_node *ni,
    const struct mbuf *m)
{

	if (cywfmWlApTxPass(ni == ni->ni_vap->iv_bss,
	    ieee80211_node_is_authorized(ni) != 0,
	    (m->m_flags & M_EAPOL) != 0))
		return (true);
	cywfmIfTxRefused(sc, ni->ni_vap, CYWFM_TXD_PORT);
	return (false);
}

/* A frame of len bytes for ni went into the transmit queue. */
void
cywfmApTxDone(struct ieee80211_node *ni, size_t len)
{

	if (ni == ni->ni_vap->iv_bss)
		return;
	IEEE80211_NODE_STAT(ni, tx_data);
	IEEE80211_NODE_STAT_ADD(ni, tx_bytes, len);
}
