/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the group and static WEP keys of a vap, sent again in one go
 * (T40, T47, T48).
 *
 * A station join with WEP (cywfm_assoc.c) and every access point BSS
 * start (cywfm_ap.c) send the vap's keys after UP: net80211 may name
 * the WEP transmit key after the keys reached iv_key_set, and the
 * firmware drops WEP keys at DOWN (docs/hostap-firmware-security.md,
 * section 3).  cywfmKeysGroupCopy() copies them with the com lock held;
 * cywfmKeysGroupSend() sends them inline with the lock dropped (it may
 * sleep) as "wsec_key" entries (cywfmWlKey()): the index of the slot,
 * no address, the primary flag on the WEP transmit key and on every
 * group key, as the key task does for one key (cywfm_keys.c).
 * cywfmKeysGroupQueue() hands the same entries to the key task instead,
 * for the second send after an access point start (T46b).
 *
 * Key bytes never reach the log; callers clear their copy with
 * explicit_bzero().
 *
 * T62: a TKIP group key of hostapd (WPA-PSK, WPA/WPA2 mixed) is copied
 * with its MIC keys and sent unswapped (an access point's order,
 * cywfm_wlkey.h).  Compiled, never run.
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

#include "cywfm_var.h"
#include "cywfm_wlif.h"
#include "cywfm_wlkey.h"

#define	CYWFM_GKEY_AES_LEN	16	/* AES-CCM group key */
#define	CYWFM_GKEY_TKIP_LEN	32	/* TKIP: key, then both MIC keys */

/*
 * Copy the keys of the four group slots of vap, com lock held: WEP
 * keys of 13 bytes at most, and unless wepOnly the AES-CCM and TKIP
 * group keys (T62: TKIP with its MIC keys, 32 bytes of wk_key, as
 * cywfmKeyQueue() takes them); the transmit key index and the vap's
 * role too.
 */
void
cywfmKeysGroupCopy(struct ieee80211vap *vap, bool wepOnly,
    struct cywfmGroupKeys *g)
{
	const struct ieee80211_key *k;
	size_t len;
	u_int i;

	memset(g, 0, sizeof(*g));
	for (i = 0; i < CYWFM_WL_WEP_NKEY; i++) {
		k = &vap->iv_nw_keys[i];
		len = k->wk_keylen;
		switch (k->wk_cipher->ic_cipher) {
		case IEEE80211_CIPHER_WEP:
			if (len > CYWFM_WL_WEP104_LEN)
				continue;
			g->algo[i] = cywfmWlWepAlgo(len);
			break;
		case IEEE80211_CIPHER_AES_CCM:
			if (wepOnly || len != CYWFM_GKEY_AES_LEN)
				continue;
			g->algo[i] = CYWFM_WL_ALGO_AES;
			break;
		case IEEE80211_CIPHER_TKIP:
			/* wk_keylen counts the temporal key alone (16). */
			if (wepOnly || len != CYWFM_GKEY_AES_LEN)
				continue;
			g->algo[i] = CYWFM_WL_ALGO_TKIP;
			len = CYWFM_GKEY_TKIP_LEN;
			break;
		default:
			continue;
		}
		g->len[i] = len;
		memcpy(g->key[i], k->wk_key, len);
	}
	g->tx = vap->iv_def_txkey;
	g->ap = vap->iv_opmode == IEEE80211_M_HOSTAP;
}

/* A static WEP key: only its transmit slot carries the primary flag. */
static bool
cywfmKeysGroupWep(enum cywfmWlAlgo algo)
{

	return (algo == CYWFM_WL_ALGO_WEP40 || algo == CYWFM_WL_ALGO_WEP104);
}

/*
 * Send the copied keys in slot order, com lock not held; who names the
 * caller in the log ("join", "ap").  The first error ends the run; a
 * key cywfmWlKey() refuses gives EINVAL.
 */
int
cywfmKeysGroupSend(struct cywfmSoftc *sc, const struct cywfmGroupKeys *g,
    const char *who)
{

	return (cywfmKeysGroupSendIf(sc, 0, CYWFM_WLIF_PLAIN, g, who));
}

/* cywfmKeysGroupSend() on firmware interface ifIdx for bsscfg bss (T54). */
int
cywfmKeysGroupSendIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
    const struct cywfmGroupKeys *g, const char *who)
{
	uint8_t buf[CYWFM_WL_KEY_LEN];
	bool wep, primary;
	size_t len;
	u_int i;
	int error = 0;

	for (i = 0; i < CYWFM_WL_WEP_NKEY && error == 0; i++) {
		if (g->len[i] == 0)
			continue;
		wep = cywfmKeysGroupWep(g->algo[i]);
		primary = !wep || i == g->tx;
		/* WEP slots are named 1-4 as in ifconfig, group keys 0-3. */
		if (cywfmWlKey(buf, sizeof(buf), i, g->algo[i], g->key[i],
		    g->len[i], NULL, primary, g->ap, &len) != CYWFM_WL_OK) {
			printf("cywfm: %s: %s key %u: %zu bytes refused\n", who,
			    wep ? "WEP" : "group", wep ? i + 1 : i, g->len[i]);
			return (EINVAL);
		}
		error = cywfmVarSetIf(sc, ifIdx, bss, "wsec_key", buf, len);
		explicit_bzero(buf, sizeof(buf));
		printf("cywfm: %s: %s key %u (%s), %zu bytes: errno %d\n", who,
		    wep ? "WEP" : "group", wep ? i + 1 : i, !wep ?
		    (g->algo[i] == CYWFM_WL_ALGO_TKIP ? "TKIP" : "AES-CCM") :
		    primary ? "transmit" : "receive", g->len[i], error);
	}
	return (error);
}

/*
 * Queue the copied keys to the key task (cywfm_keys.c) in slot order,
 * with the same flags as cywfmKeysGroupSend(): a key net80211 hands
 * over later is queued behind them and so is the one that stays.  Any
 * context that may take a leaf mutex; the number of keys not queued.
 */
u_int
cywfmKeysGroupQueue(struct ieee80211vap *vap,
    const struct cywfmGroupKeys *g)
{
	u_int i, lost = 0;

	for (i = 0; i < CYWFM_WL_WEP_NKEY; i++)
		if (g->len[i] != 0 && cywfmKeyPut(vap, i, g->algo[i],
		    g->key[i], g->len[i], NULL,
		    !cywfmKeysGroupWep(g->algo[i]) || i == g->tx, true) == 0)
			lost++;
	return (lost);
}

/*
 * After the steps of an access point start (cywfm_ap.c): the group keys
 * again, com lock taken for the copy into g, then queued to the key
 * task (T46b): a key hostapd sets later is queued behind them, so an
 * older copy cannot go out over it.  A key hostapd set after the
 * snapshot went out through the key task somewhere between the steps,
 * so it may be gone; twice is harmless.  net80211's task, com lock not
 * held.
 */
void
cywfmKeysGroupAgain(struct ieee80211vap *vap, struct cywfmGroupKeys *g)
{
	struct ieee80211com *ic = vap->iv_ic;
	u_int lost;

	IEEE80211_LOCK(ic);
	cywfmKeysGroupCopy(vap, false, g);
	IEEE80211_UNLOCK(ic);
	lost = cywfmKeysGroupQueue(vap, g);
	if (lost != 0)
		printf("cywfm: ap: %u group keys not queued after the start\n",
		    lost);
}
