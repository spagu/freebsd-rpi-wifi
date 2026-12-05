/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: keys in the chip (iteration 10).
 *
 * wpa_supplicant runs the WPA2 handshake and hands the keys to
 * net80211, which calls iv_key_set and iv_key_delete.  The firmware
 * encrypts and decrypts (net80211 is told that the hardware does AES-CCM
 * and TKIP with its MIC), so a key only has to reach the chip.  The
 * hooks may not sleep: they build the "wsec_key" entry (cywfm_wlkey.c)
 * into a queue of CYWFM_KEYQ_LEN and return; a task sends it.
 *
 * The pairwise key goes out only after the packets queued before it
 * have left, so message 4 of the handshake leaves unencrypted; packets
 * queued after it wait until the key is in the chip (the key gate of
 * cywfm_ifnet.c).
 * Once the pairwise key is in the chip, the receive path passes all
 * packets up, not only EAPOL (cywfm_ifnet.c).
 *
 * Static WEP keys (`ifconfig wlan0 wepkey`, or wpa_supplicant
 * with key_mgmt=NONE) sit in the four group slots of the vap and take
 * the same path as a group key: index of the slot, no address, the
 * primary flag on the transmit key (iv_def_txkey).  net80211 may set
 * the transmit key after the key itself, so the join sends all WEP keys
 * again (cywfm_assoc.c).  There is no handshake: the key gate and the
 * port do not wait for them.
 *
 * Key bytes are never logged; debug output names the kind of key, its
 * index and its cipher.  Queue entries are cleared once sent.
 *
 * Not compiled and not run on a board for WEP.
 *
 * 802.11w (hw.cywfm.mfp=1, read at load; not run on a board): the
 * chip is said to do BIP-CMAC-128 too, so wpa_supplicant negotiates
 * management frame protection.  It installs the IGTK at index 4 or 5,
 * which net80211 of FreeBSD 15 refuses (IEEE80211_WEP_NKID is 4) and
 * has no BIP cipher for.  The firmware does BIP itself, so the key only
 * has to reach the chip: cywfmKeysIoctl() wraps the ioctl handler of
 * wlanN, takes the set and delete requests for those two indexes and
 * queues them like any other key; everything else goes on to
 * ieee80211_ioctl().  docs/net80211-design.md, section 9.
 *
 * Access point (docs/hostap-net80211.md section 2.4): the same
 * wrapper is on every hostap vap.  hostapd's pairwise key carries the
 * station's address (wk_macaddr) and takes the path above; its group
 * key is a group slot.  MLME_AUTHORIZE and UNAUTHORIZE call no driver
 * method in net80211, so after ieee80211_ioctl() has taken one the
 * wrapper hands it to cywfmApAuthorize() (cywfm_apkick.c).  The IGTK
 * interception above stays with station vaps.  Every vap has
 * the wrapper: a `country` request waits there for the country task
 * (docs/hostap-net80211.md 1.2).  An access point on the
 * second interface sends its keys as "bsscfg:wsec_key" on its own
 * interface, with its own key gate and port (cywfmIfTarget()).
 *
 * TKIP: a station's two MIC keys are swapped into the firmware's
 * order, an access point's go in as hostapd gave them (cywfm_wlkey.h).
 * Compiled for the access point, never run; the station's TKIP path has
 * never met a TKIP network either.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/priv.h>
#include <sys/proc.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_ioctl.h>

#include "cywfm_var.h"
#include "cywfm_wlif.h"
#include "cywfm_wlkey.h"

#define	CYWFM_KEYQ_LEN		8
#define	CYWFM_KEY_DRAIN_MS	200	/* most a pairwise key waits */
#define	CYWFM_KEY_IGTK_LEN	16	/* BIP-CMAC-128 */

SYSCTL_DECL(_hw_cywfm);
int cywfmMfp = 0;
SYSCTL_INT(_hw_cywfm, OID_AUTO, mfp, CTLFLAG_RDTUN, &cywfmMfp, 0,
    "1: offer 802.11w (BIP in the chip, IGTK through the module); "
    "read at load");

struct cywfmKeyOp {
	uint8_t		buf[CYWFM_WL_KEY_LEN];
	size_t		len;
	bool		set;
	bool		pairwise;
	u_int		index;
	enum cywfmWlAlgo algo;
	u_int		slot;		/* interface entry: port and gate */
	uint8_t		ifIdx;		/* firmware interface */
	int		bss;		/* bsscfg prefix, or CYWFM_WLIF_PLAIN */
};

static struct mtx cywfmKeyMtx;
static struct task cywfmKeyTask;
static struct cywfmKeyOp cywfmKeyQ[CYWFM_KEYQ_LEN];
static u_int	cywfmKeyHead, cywfmKeyCount;
static const uint8_t cywfmKeyNoAddr[IEEE80211_ADDR_LEN];

static const char *
cywfmKeyAlgoName(enum cywfmWlAlgo algo)
{

	switch (algo) {
	case CYWFM_WL_ALGO_AES:
		return ("AES-CCM");
	case CYWFM_WL_ALGO_TKIP:
		return ("TKIP");
	case CYWFM_WL_ALGO_WEP40:
		return ("WEP-40");
	case CYWFM_WL_ALGO_WEP104:
		return ("WEP-104");
	default:
		return ("none");
	}
}

/*
 * Queue one "wsec_key" entry: pairwise when peer is not NULL, else the
 * group key, WEP key or IGTK of that index, with the primary flag when
 * primary.  1 when queued, else 0.  Any context that may take a leaf
 * mutex; also cywfmKeysGroupQueue() (cywfm_keygroup.c).
 */
int
cywfmKeyPut(struct ieee80211vap *vap, u_int index, enum cywfmWlAlgo algo,
    const uint8_t *key, size_t keyLen, const uint8_t *peer, bool primary,
    bool set)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	struct cywfmKeyOp *op;
	uint8_t ifIdx;
	u_int slot;
	int bss;

	/*
	 * Multi-vap: "bsscfg:wsec_key" on the vap's own interface beside slot
	 * 0; the second interface gone: dropped, success for net80211.
	 */
	if (!cywfmIfTarget(sc, vap, &slot, &ifIdx, &bss)) {
		printf("cywfm: key: index %u of a removed interface dropped\n",
		    index);
		return (1);
	}
	mtx_lock(&cywfmKeyMtx);
	if (cywfmKeyCount == CYWFM_KEYQ_LEN) {
		mtx_unlock(&cywfmKeyMtx);
		printf("cywfm: key: queue full\n");
		return (0);
	}
	op = &cywfmKeyQ[(cywfmKeyHead + cywfmKeyCount) % CYWFM_KEYQ_LEN];
	/* Hostapd's TKIP MIC halves go in as given (cywfm_wlkey.h). */
	if (cywfmWlKey(op->buf, sizeof(op->buf), index, algo, key,
	    keyLen, peer, primary, vap->iv_opmode == IEEE80211_M_HOSTAP,
	    &op->len) != CYWFM_WL_OK) {
		mtx_unlock(&cywfmKeyMtx);
		printf("cywfm: key: index %u, %zu bytes refused\n", index,
		    keyLen);
		return (0);
	}
	op->set = set;
	op->pairwise = peer != NULL;
	op->index = index;
	op->algo = algo;
	op->slot = slot;
	op->ifIdx = ifIdx;
	op->bss = bss;
	cywfmKeyCount++;
	mtx_unlock(&cywfmKeyMtx);
	if (set && peer != NULL)
		cywfmIfTxGateClose(sc, slot);
	taskqueue_enqueue(taskqueue_thread, &cywfmKeyTask);
	return (1);
}

/* Queue the entry for k; 1 when queued (net80211's success), else 0. */
static int
cywfmKeyQueue(struct ieee80211vap *vap, const struct ieee80211_key *k,
    bool set)
{
	const uint8_t *peer = NULL;
	enum cywfmWlAlgo algo = CYWFM_WL_ALGO_OFF;
	size_t keyLen = 0;
	bool group, primary;
	u_int index = 0;

	group = k >= &vap->iv_nw_keys[0] &&
	    k < &vap->iv_nw_keys[IEEE80211_WEP_NKID];
	if (group)
		index = (u_int)(k - &vap->iv_nw_keys[0]);
	else if (!IEEE80211_ADDR_EQ(k->wk_macaddr, cywfmKeyNoAddr))
		peer = k->wk_macaddr;
	else
		peer = vap->iv_bss->ni_bssid;
	primary = group;
	if (set) {
		switch (k->wk_cipher->ic_cipher) {
		case IEEE80211_CIPHER_AES_CCM:
			algo = CYWFM_WL_ALGO_AES;
			keyLen = 16;
			break;
		case IEEE80211_CIPHER_TKIP:
			algo = CYWFM_WL_ALGO_TKIP;
			keyLen = 32;	/* with both MIC keys */
			break;
		case IEEE80211_CIPHER_WEP:
			/* Group slots only; other lengths refused below. */
			if (!group) {
				printf("cywfm: key: WEP key not in slot 0-3\n");
				return (0);
			}
			keyLen = k->wk_keylen;
			algo = cywfmWlWepAlgo(keyLen);
			primary = index == (u_int)vap->iv_def_txkey;
			break;
		default:
			printf("cywfm: key: cipher %u not supported\n",
			    k->wk_cipher->ic_cipher);
			return (0);
		}
	}
	return (cywfmKeyPut(vap, index, algo, k->wk_key,
	    keyLen, peer, primary, set));
}

static int
cywfmKeySet(struct ieee80211vap *vap, const struct ieee80211_key *k)
{

	return (cywfmKeyQueue(vap, k, true));
}

static int
cywfmKeyDelete(struct ieee80211vap *vap, const struct ieee80211_key *k)
{

	return (cywfmKeyQueue(vap, k, false));
}

/* The IGTK indexes of 802.11w, past net80211's four key slots. */
static bool
cywfmKeyIgtk(u_int index)
{

	return (index == IEEE80211_WEP_NKID ||
	    index == IEEE80211_WEP_NKID + 1);
}

/*
 * An IEEE80211_IOC_WPAKEY or _DELKEY request for an IGTK
 * (hw.cywfm.mfp=1): true when it was one, with the result in *error;
 * false sends the request on to net80211.  The same privilege as
 * net80211's SIOCS80211; the copy of the key is cleared before return.
 */
static bool
cywfmKeyIgtkRequest(struct ieee80211vap *vap, struct ieee80211req *ireq,
    int *error)
{
	struct ieee80211req_del_key dk;
	struct ieee80211req_key ik;
	bool igtk;

	if (ireq->i_type == IEEE80211_IOC_DELKEY &&
	    ireq->i_len == sizeof(dk)) {
		*error = copyin(ireq->i_data, &dk, sizeof(dk));
		if (*error != 0 || !cywfmKeyIgtk(dk.idk_keyix))
			return (*error != 0);
		*error = priv_check(curthread, PRIV_NET80211_VAP_MANAGE);
		if (*error == 0 && cywfmKeyPut(vap, dk.idk_keyix,
		    CYWFM_WL_ALGO_OFF, NULL, 0, NULL, true, false) == 0)
			*error = EIO;
		return (true);
	}
	if (ireq->i_type != IEEE80211_IOC_WPAKEY || ireq->i_len != sizeof(ik))
		return (false);
	*error = copyin(ireq->i_data, &ik, sizeof(ik));
	igtk = *error != 0 || cywfmKeyIgtk(ik.ik_keyix);
	if (*error == 0 && igtk) {
		if (ik.ik_type != IEEE80211_CIPHER_BIP_CMAC_128 ||
		    ik.ik_keylen != CYWFM_KEY_IGTK_LEN)
			*error = EINVAL;
		else
			*error = priv_check(curthread,
			    PRIV_NET80211_VAP_MANAGE);
		if (*error == 0 && cywfmKeyPut(vap, ik.ik_keyix,
		    CYWFM_WL_ALGO_AES, ik.ik_keydata, CYWFM_KEY_IGTK_LEN,
		    NULL, true, true) == 0)
			*error = EIO;
	}
	explicit_bzero(&ik, sizeof(ik));
	return (igtk);
}

/*
 * After a set net80211 took on a hostap vap: hostapd's authorisation
 * of a station (IEEE80211_IOC_MLME, design 2.4) goes to the access
 * point code.  The request is read again from userland: net80211's own
 * copy stays inside ieee80211_ioctl_setmlme(), out of reach here.
 */
static void
cywfmKeyApMlme(const struct ieee80211req *ireq)
{
	struct ieee80211req_mlme mlme;

	if (ireq->i_type != IEEE80211_IOC_MLME ||
	    ireq->i_len != sizeof(mlme) ||
	    copyin(ireq->i_data, &mlme, sizeof(mlme)) != 0)
		return;
	if (mlme.im_op == IEEE80211_MLME_AUTHORIZE ||
	    mlme.im_op == IEEE80211_MLME_UNAUTHORIZE)
		cywfmApAuthorize(mlme.im_macaddr,
		    mlme.im_op == IEEE80211_MLME_AUTHORIZE);
}

/*
 * The ioctl handler of every wlanN (every vap; before: with hw.cywfm.mfp=1 or
 * in hostap mode only).  No lock is held here (ieee80211_ioctl.c 3665-3670), so
 * it may sleep: after a `country` request it waits for the country task
 * (cywfm_country.c), so the request returns to userland with net80211's channel
 * table in its final form.  The ifioctl reference holds the ifnet, not the vap:
 * a destroy or an unload during the call may free the vap.  The whole call
 * therefore runs inside the gate of cywfm_wlgate.c: cywfmWlIoEnter() comes
 * first and refuses with ENXIO once the destroy has closed the gate, without
 * reading the vap; cywfmWlVapDelete() waits until cywfmWlIoExit(), the last
 * thing this function does, has run for every call in progress.  The drain
 * uses only the country task, and data is the ioctl's own copy.  The private
 * requests of external SAE (SIOCG80211 and SIOCS80211 with i_type 0xcf00 to
 * 0xcf03, cywfm_extauth.h) go to cywfmSaeIoctl() first, inside the gate, as
 * the IGTK does below: they may sleep in a firmware command and take only
 * cywfmSaeMtx, a leaf lock, with no driver lock held.
 */
static int
cywfmKeysIoctl(if_t ifp, u_long cmd, caddr_t data)
{
	struct ieee80211vap *vap;
	struct ieee80211req *ireq = (struct ieee80211req *)data;
	bool hostap;
	int error, slot;

	slot = cywfmWlIoEnter(ifp);
	if (slot < 0)
		return (ENXIO);
	vap = if_getsoftc(ifp);
	hostap = vap->iv_opmode == IEEE80211_M_HOSTAP;
	/* The private requests of external SAE (hw.cywfm.sae, cywfm_sae.c). */
	if ((cmd == SIOCG80211 || cmd == SIOCS80211) &&
	    cywfmSaeIoctl(vap, cmd, ireq, slot, &error))
		goto out;
	/* The IGTK of 802.11w: wpa_supplicant's, station vaps only. */
	if (cmd == SIOCS80211 && cywfmMfp != 0 &&
	    vap->iv_opmode == IEEE80211_M_STA && cywfmKeyIgtkRequest(vap,
	    ireq, &error))
		goto out;
	error = ieee80211_ioctl(ifp, cmd, data);
	if (cmd != SIOCS80211)
		goto out;
	if (error == 0 && hostap)
		cywfmKeyApMlme(ireq);
	if (ireq->i_type == IEEE80211_IOC_REGDOMAIN)
		cywfmCountryDrain();	/* sleeps; the gate holds the vap */
out:
	cywfmWlIoExit(slot);
	return (error);
}

/* Send the queued entries in order. */
static void
cywfmKeyRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct cywfmKeyOp op;
	int error, i;

	for (;;) {
		mtx_lock(&cywfmKeyMtx);
		if (cywfmKeyCount == 0) {
			mtx_unlock(&cywfmKeyMtx);
			return;
		}
		op = cywfmKeyQ[cywfmKeyHead];
		explicit_bzero(&cywfmKeyQ[cywfmKeyHead],
		    sizeof(cywfmKeyQ[0]));
		cywfmKeyHead = (cywfmKeyHead + 1) % CYWFM_KEYQ_LEN;
		cywfmKeyCount--;
		mtx_unlock(&cywfmKeyMtx);
		if (op.set && op.pairwise)
			for (i = 0; i < CYWFM_KEY_DRAIN_MS / 10 &&
			    !cywfmIfTxGatePassed(sc, op.slot); i++)
				pause("cywfmk", MAX(1, hz / 100));
		error = cywfmVarSetIf(sc, op.ifIdx, op.bss, "wsec_key", op.buf,
		    op.len);
		explicit_bzero(op.buf, sizeof(op.buf));
		/* Timed, to set the key commands against flow changes. */
		if (op.set || error != 0 || cywfmDebug)
			printf("cywfm: %s %s key %u (%s) at %ju ms: errno %d\n",
			    op.set ? "install" : "remove",
			    op.pairwise ? "pairwise" : "group", op.index,
			    cywfmKeyAlgoName(op.algo),
			    (uintmax_t)sbttoms(sbinuptime()), error);
		if (op.set && op.pairwise) {
			if (error == 0)
				cywfmIfPortOpen(sc, op.slot);
			cywfmIfTxGateOpen(sc, op.slot);
		}
	}
}

/* Before ieee80211_ifattach(): the ciphers the chip does itself. */
void
cywfmKeysAttach(struct cywfmSoftc *sc, struct ieee80211com *ic)
{

	mtx_init(&cywfmKeyMtx, "cywfm keys", NULL, MTX_DEF);
	TASK_INIT(&cywfmKeyTask, 0, cywfmKeyRun, sc);
	cywfmKeyHead = cywfmKeyCount = 0;
	ieee80211_crypto_set_supported_hardware_ciphers(ic,
	    IEEE80211_CRYPTO_WEP | IEEE80211_CRYPTO_AES_CCM |
	    IEEE80211_CRYPTO_TKIP |
	    IEEE80211_CRYPTO_TKIPMIC |
	    (cywfmMfp != 0 ? IEEE80211_CRYPTO_BIP_CMAC_128 : 0));
	if (cywfmMfp != 0)
		printf("cywfm: 802.11w offered (hw.cywfm.mfp=1)\n");
}

/* For a new vap, after ieee80211_vap_setup() set its ioctl handler. */
void
cywfmKeysVap(struct ieee80211vap *vap)
{

	vap->iv_key_set = cywfmKeySet;
	vap->iv_key_delete = cywfmKeyDelete;
	if_setioctlfn(vap->iv_ifp, cywfmKeysIoctl);
}

/* After ieee80211_ifdetach(), with the poll thread still running. */
void
cywfmKeysDetach(struct cywfmSoftc *sc __unused)
{

	taskqueue_drain(taskqueue_thread, &cywfmKeyTask);
	explicit_bzero(cywfmKeyQ, sizeof(cywfmKeyQ));
	cywfmKeyCount = 0;
	mtx_destroy(&cywfmKeyMtx);
}
