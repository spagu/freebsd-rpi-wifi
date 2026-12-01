/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: TKIP Michael failures to net80211 (docs/hostap-firmware-security.md,
 * section 6).
 *
 * The firmware checks the Michael MIC itself and reports a failure with
 * event MIC_ERROR (17); cywfmEventMic() (cywfm_event.c, host tested)
 * turns it into the source and destination net80211 wants.  Here the
 * event goes to the vap of its interface (slot, by bsscfg: multi-vap) and on
 * to ieee80211_notify_michael_failure(), which counts it in the vap's
 * is_rx_tkipmic and sends RTM_IEEE80211_MICHAEL on the routing socket.
 * wpa_supplicant (station) and hostapd (access point) take it from
 * there (driver_bsd.c, bsd_wireless_event_receive()) and run the
 * countermeasures of IEEE 802.11-2020 12.5.2.4 themselves: a Michael
 * failure report, and after a second failure within 60 s the
 * deauthentication and 60 s without TKIP.
 *
 * Only while the vap holds a TKIP group key: TKIP pairwise keys come
 * with a TKIP group key (WPA, and WPA/WPA2 mixed), and neither daemon
 * checks the cipher before it starts countermeasures, so a stray event
 * on a CCMP, WEP or open network is logged and goes no further.
 *
 * Context: the event task (cywfm_events.c), no lock held on entry; the
 * vaps are held with cywfmWlVapsHold() (cywfmWlSx).  The net80211 call
 * needs no lock and does not sleep (rt_ieee80211msg() allocates with
 * M_NOWAIT); the key ciphers are read without the key lock, as
 * cywfmKeysGroupCopy() reads them.  Compiled, never run.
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

#include "cywfm_event.h"
#include "cywfm_var.h"

/* The index of the vap's TKIP group key, or -1: no TKIP in use. */
static int
cywfmMicTkipKey(const struct ieee80211vap *vap)
{
	int i;

	for (i = 0; i < IEEE80211_WEP_NKID; i++)
		if (vap->iv_nw_keys[i].wk_cipher->ic_cipher ==
		    IEEE80211_CIPHER_TKIP)
			return (i);
	return (-1);
}

/*
 * Event MIC_ERROR on the interface of slot.  The key index reported is
 * that of the TKIP group key for a group failure, 0 (the pairwise key's
 * ID in WPA) for a pairwise one; the daemons only log it.
 */
void
cywfmMicEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
    int slot)
{
	struct ieee80211vap *vaps[CYWFM_IF_MAX], *vap;
	struct ieee80211_frame wh;
	struct cywfmEventMic mic;
	int key;

	cywfmWlVapsHold(sc, vaps);
	vap = vaps[slot];
	if (vap == NULL || !cywfmEventMic(&e->ev, vap->iv_myaddr, &mic)) {
		printf("cywfm: event MIC error on bsscfg %u: no interface, "
		    "dropped\n", e->ev.bssIdx);
		goto out;
	}
	key = cywfmMicTkipKey(vap);
	printf("cywfm: %s: MIC error (Michael), %s key, from %6D, flags 0x%x: "
	    "%s\n", if_name(vap->iv_ifp), mic.group ? "group" : "pairwise",
	    mic.src, ":", e->ev.flags, key < 0 ? "no TKIP key, not reported" :
	    "reported to net80211");
	if (key < 0)
		goto out;
	memset(&wh, 0, sizeof(wh));
	IEEE80211_ADDR_COPY(wh.i_addr1, mic.dst);
	IEEE80211_ADDR_COPY(wh.i_addr2, mic.src);
	ieee80211_notify_michael_failure(vap, &wh,
	    mic.group ? (ieee80211_keyix)key : 0);
out:
	cywfmWlVapRelease(sc);
}
