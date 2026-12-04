/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the net80211 com cywfm0 and its vap (iteration 9b; access
 * point).
 *
 * Station-only FullMAC glue (docs/net80211-design.md): the firmware
 * scans, joins and roams; net80211 keeps the state machine, the scan
 * cache and the interface wlanN that ifconfig and wpa_supplicant use.
 * `ifconfig wlan0 create wlandev cywfm0` creates the one station vap,
 * `... wlanmode hostap` one access point vap instead (cywfm_ap.c,
 * docs/hostap-net80211.md).  Beside a station, one access point vap
 * gets a second firmware interface (cywfm_iface.c) and runs on the
 * station's channel (cywfm_wlstate.c, cywfm_apfollow.c).  With
 * hw.cywfm.monitor 1 or 3 one monitor vap alone (cywfm_monvap.c);
 * other combinations and modes are refused.  The iv_newstate wrapper of every
 * vap is in cywfm_wlstate.c.
 * Every hostap step below is guarded by the vap's mode: a station vap
 * takes the same path as before.  There is no newbus device: net80211
 * finds the com by its name.
 *
 * Attach (stage "net80211"): the channel list comes from the firmware
 * (GET_VALID_CHANNELS), or from the fixed lists of cywfm_wlscan.c when
 * the firmware does not answer; 2.4 GHz channels are 802.11b/g, 5 GHz
 * channels 802.11a.  With hw.cywfm.ap_wide 1 (cywfm_wide.c) also
 * HT20, and at 5 GHz HT40 and VHT80 as far as the firmware lists them;
 * a station vap keeps no HT or VHT flags either way.
 *
 * The firmware's country comes from hw.cywfm.country or `ifconfig wlan0
 * country` (cywfm_country.c); net80211's regdomain starts as that
 * country, claimed before ieee80211_ifattach() (cywfm_wlcc.h), so
 * a create without `country` leaves the attach table alone.  Signal,
 * noise and rate are read while the vap runs (cywfm_link.c).
 *
 * Interface up and down (ic_parent) send UP and DOWN to the firmware.
 * Scanning is in cywfm_scan.c.  Frames: net80211 hands ic_transmit
 * 802.3 frames (IEEE80211_C_8023ENCAP), which go to the transmit queue
 * (cywfm_ifnet.c); 802.11 management frames (ic_raw_xmit) are dropped,
 * the firmware sends its own.  Joins run in the firmware
 * (cywfm_assoc.c), keys go into the chip (cywfm_keys.c), the WPA
 * handshake runs in wpa_supplicant.
 *
 * Lifetime: the event task reaches the vap through cywfmWlVapHold(),
 * which holds cywfmWlSx shared; removing the vap takes it exclusive, so
 * no event handler still uses the vap when it goes.  An ioctl on wlanN
 * holds the ifnet, not the vap: the wrapper in cywfm_keys.c counts its
 * calls in the gate of cywfm_wlgate.c (cywfmWlIoEnter() and
 * cywfmWlIoExit(), leaf mutex cywfmWlIoMtx), and cywfmWlVapDelete()
 * closes the gate and waits until no call is inside before it frees
 * the vap.  The wait has no bound: one line after 5 s.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/epoch.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_regdomain.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wide.h"
#include "cywfm_wlchan.h"
#include "cywfm_wlgate.h"
#include "cywfm_wlscan.h"
#include "cywfm_wlvap.h"

#define	CYWFM_COM_NAME		"cywfm0"
/* Room for 64 channel numbers: well inside one control frame. */
#define	CYWFM_CHAN_ANSWER	(4 + 4 * CYWFM_WL_CHAN_MAX)

static struct ieee80211com cywfmIc;
static struct sx cywfmWlSx;
/*
 * The ioctl gate: leaf mutex, never held with another driver lock; the
 * only sleep under it is msleep() on itself (cywfmWlGateWait()).  It lives
 * as long as the module image (MTX_SYSINIT, like cywfmLifeSx): an ioctl
 * thread that read if_ioctl before if_dead() may still take it after the
 * detach.
 */
static struct mtx cywfmWlIoMtx;
MTX_SYSINIT(cywfmWlIoMtx, &cywfmWlIoMtx, "cywfm vap io", MTX_DEF);
static struct cywfmWlGate cywfmWlIoGate;
CTASSERT(CYWFM_WL_GATE_SLOTS == CYWFM_IF_MAX);
static bool	cywfmWlUp;		/* ifattach done */
static volatile u_int cywfmWlGoing;	/* detach started: no table changes */

MALLOC_DECLARE(M_CYWFM);
SYSCTL_DECL(_hw_cywfm);
/* Only the country task writes them (cywfmWlChannelsApply()). */
static u_int	cywfmChanWrites;
static u_int	cywfmChanMoves;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, chan_table_writes, CTLFLAG_RD,
    &cywfmChanWrites, 0,
    "Channel table rewritten after a country change (it differed)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, chan_table_moves, CTLFLAG_RD,
    &cywfmChanMoves, 0,
    "Of those, rewrites that moved channels: a reader running at the "
    "same time could miss one");

SYSCTL_UINT(_hw_cywfm, OID_AUTO, ioctl_refused, CTLFLAG_RD,
    &cywfmSc.ioctlRefused, 0,
    "Ioctls on a wlan interface refused while its vap was being destroyed");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, vap_delete_waits, CTLFLAG_RD,
    &cywfmSc.vapDeleteWaits, 0,
    "Vap destroys that found at least one ioctl in progress");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, vap_delete_wait_ms, CTLFLAG_RD,
    &cywfmSc.vapDeleteWaitMs, 0, "The longest such wait, ms");

static uint8_t	cywfmCh2g[CYWFM_WL_CHAN_MAX];
static uint8_t	cywfmCh5g[CYWFM_WL_CHAN_MAX];
static size_t	cywfmN2g, cywfmN5g;
static bool	cywfmCh5Fw;		/* the 5 GHz list is the firmware's */

/* Channel list from the firmware, else the fixed one; then the wide
 * channels the firmware permits (cywfmWideRead(), ap_wide 1 only). */
void
cywfmWlChannels(struct cywfmSoftc *sc)
{
	uint8_t buf[CYWFM_CHAN_ANSWER];
	enum cywfmWlResult res;
	int32_t status;
	size_t len;
	int error;

	/* The first word tells the firmware how many numbers fit. */
	memset(buf, 0, sizeof(buf));
	cywfmBcdcPutLe32(buf, CYWFM_WL_CHAN_MAX);
	error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_GET_VALID_CHANNELS, false,
	    buf, sizeof(buf), sizeof(buf), buf, sizeof(buf), &len, &status);
	res = error == 0 ? cywfmWlChanList(buf, len, cywfmCh2g, &cywfmN2g,
	    cywfmCh5g, &cywfmN5g) : CYWFM_WL_SHORT;
	cywfmCh5Fw = res == CYWFM_WL_OK;
	if (res == CYWFM_WL_OK) {
		printf("cywfm: channels from the firmware: %zu at 2.4 GHz, "
		    "%zu at 5 GHz\n", cywfmN2g, cywfmN5g);
	} else {
		cywfmWlChanDefault(cywfmCh2g, &cywfmN2g, cywfmCh5g, &cywfmN5g);
		printf("cywfm: no channel list from the firmware (errno %d, "
		    "%s); fixed list: %zu at 2.4 GHz, %zu at 5 GHz\n", error,
		    cywfmWlResultName(res), cywfmN2g, cywfmN5g);
	}
	cywfmWideRead(sc, cywfmCh5g, cywfmN5g);
}

/* False while the 5 GHz channels are the fixed list (wide channels review). */
bool
cywfmWlChan5Listed(void)
{

	return (cywfmCh5Fw);
}

static void
cywfmWlRadioCaps(struct ieee80211com *ic __unused, int maxchans,
    int *nchans, struct ieee80211_channel chans[])
{
	uint8_t bands[IEEE80211_MODE_BYTES];
	int cbw;

	*nchans = 0;
	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11B);
	setbit(bands, IEEE80211_MODE_11G);
	(void)cywfmWideBands(bands, false);
	(void)ieee80211_add_channel_list_2ghz(chans, maxchans, nchans,
	    cywfmCh2g, (int)cywfmN2g, bands, 0);
	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11A);
	cbw = cywfmWideBands(bands, true);
	(void)ieee80211_add_channel_list_5ghz(chans, maxchans, nchans,
	    cywfmCh5g, (int)cywfmN5g, bands, cbw);
	cywfmWideFilter(chans, nchans);
}

/*
 * After the firmware took a new country (cywfm_country.c, from the task
 * queue): net80211's channel table becomes the firmware's list, as at
 * attach.  ifconfig(8) builds the table it hands to ic_setregdomain from
 * ic_getradiocaps, i.e. from the previous country's list cut down by its
 * regdomain.xml, so channels the new country adds were missing and
 * channels it drops stayed (run C1 in docs/hardware.md: US to DE gave
 * 11 + 24 channels for the firmware's 13 + 19).  Each channel keeps the
 * regulatory power limit regdomain.xml gave its frequency
 * (cywfmCountryRegPower(); 0 when it gave none).  As in
 * ieee80211_setregdomain(): the vap's desired channel is looked up again
 * and its scan cache flushed, for every vap (multi-vap: two at most).  Skipped
 * while any vap is past INIT (it points into the table) and once the
 * com is going away.
 *
 * ifconfig(8) reads the table without the com lock
 * (IEEE80211_IOC_CHANINFO, ieee80211_ioctl_getchaninfo()), so
 * `ifconfig wlan0 channel 6` right after a create with a country could
 * read it while it changed (run ap5).  The `country` ioctl
 * returns only after this task (cywfmKeysIoctl() waits), so a later
 * command reads the final table.  The new table is still built aside,
 * sorted as net80211 sorts, and written in one copy, only when it
 * differs; the line and hw.cywfm.chan_table_moves say whether the copy
 * could hide a channel from a reader running at the same time.
 */
void
cywfmWlChannelsApply(void)
{
	struct ieee80211com *ic = &cywfmIc;
	struct ieee80211_channel *c, *chans, key;
	struct ieee80211vap *vap;
	enum cywfmWlChanTable cmp;
	uint32_t desflags[CYWFM_IF_MAX];
	uint16_t desfreq[CYWFM_IF_MAX];
	char name[IFNAMSIZ];
	int i, n, nchans;

	if (atomic_load_acq_int(&cywfmWlGoing) != 0)
		return;
	/* Built outside the com lock: the power lookup takes its own. */
	chans = malloc(sizeof(ic->ic_channels), M_CYWFM, M_WAITOK | M_ZERO);
	cywfmWlRadioCaps(ic, IEEE80211_CHAN_MAX, &nchans, chans);
	for (i = 0; i < nchans; i++) {
		c = &chans[i];
		c->ic_maxregpower = cywfmCountryRegPower(c->ic_freq);
		c->ic_maxpower = 2 * c->ic_maxregpower;
	}
	/* In net80211's order: its own sort in ieee80211_chan_init() then
	 * moves nothing, and the comparison sees only real moves. */
	ieee80211_sort_channels(chans, nchans);
	memset(&key, 0, sizeof(key));
	key.ic_flags = IEEE80211_CHAN_ALLTURBO;
	key.ic_freq = UINT16_MAX;
	key.ic_ieee = UINT8_MAX;
	IEEE80211_LOCK(ic);
	/* Every vap in INIT (two of them at most), desired channels. */
	n = 0;
	TAILQ_FOREACH(vap, &ic->ic_vaps, iv_next) {
		if (vap->iv_state != IEEE80211_S_INIT || n == CYWFM_IF_MAX) {
			/* Copied under the lock: a destroy may free the vap
			 * once it is dropped (review of the country claim). */
			strlcpy(name, if_name(vap->iv_ifp), sizeof(name));
			IEEE80211_UNLOCK(ic);
			free(chans, M_CYWFM);
			printf("cywfm: channel table kept: %s is in use\n",
			    name);
			return;
		}
		desfreq[n] = vap->iv_des_chan != IEEE80211_CHAN_ANYC ?
		    vap->iv_des_chan->ic_freq : 0;
		desflags[n++] = vap->iv_des_chan != IEEE80211_CHAN_ANYC ?
		    vap->iv_des_chan->ic_flags : 0;
	}
	/* Identity of an entry: as ieee80211_find_channel() compares. */
	cmp = cywfmWlChanTableCmp(ic->ic_channels, (size_t)ic->ic_nchans,
	    chans, (size_t)nchans, sizeof(*chans), (const uint8_t *)&key,
	    __offsetof(struct ieee80211_channel, ic_maxregpower));
	if (cmp == CYWFM_WL_CHT_SAME) {
		IEEE80211_UNLOCK(ic);
		free(chans, M_CYWFM);
		printf("cywfm: channel table from the firmware: %d channels, "
		    "%s\n", nchans, cywfmWlChanTableName(cmp));
		return;
	}
	/* Entries, then the count, then the old tail: never empty. */
	memcpy(ic->ic_channels, chans, sizeof(*chans) * (size_t)nchans);
	n = ic->ic_nchans;
	ic->ic_nchans = nchans;
	if (n > nchans)
		memset(&ic->ic_channels[nchans], 0,
		    sizeof(*chans) * (size_t)(n - nchans));
	ieee80211_chan_init(ic);
	n = 0;
	TAILQ_FOREACH(vap, &ic->ic_vaps, iv_next) {
		ieee80211_scan_flush(vap);
		if (desfreq[n] != 0) {
			c = ieee80211_find_channel(ic, desfreq[n], desflags[n]);
			vap->iv_des_chan = c != NULL ? c : IEEE80211_CHAN_ANYC;
		}
		n++;
	}
	cywfmChanWrites++;
	if (cmp == CYWFM_WL_CHT_LAYOUT)	/* TAIL: nothing kept moved */
		cywfmChanMoves++;
	IEEE80211_UNLOCK(ic);
	free(chans, M_CYWFM);
	printf("cywfm: channel table from the firmware: %d channels, %s\n",
	    nchans, cywfmWlChanTableName(cmp));
}

/* The vap for an event handler, or NULL; release with the next call. */
struct ieee80211vap *
cywfmWlVapHold(struct cywfmSoftc *sc)
{

	sx_slock(&cywfmWlSx);
	return (sc->ifs[CYWFM_IF_PRIMARY].vap);
}

/*
 * The access point vap for an event handler or task, or NULL: slot 0's
 * when it is hostap (one vap, as before multi-vap), else slot 1's, which is
 * always hostap.  Release with cywfmWlVapRelease().
 */
struct ieee80211vap *
cywfmWlVapHoldAp(struct cywfmSoftc *sc)
{
	struct ieee80211vap *vap;

	sx_slock(&cywfmWlSx);
	vap = sc->ifs[CYWFM_IF_PRIMARY].vap;
	if (vap == NULL || vap->iv_opmode != IEEE80211_M_HOSTAP)
		vap = sc->ifs[CYWFM_IF_SECOND].vap;
	return (vap);
}

/* Every slot's vap (NULL: none) with one hold; release as above. */
void
cywfmWlVapsHold(struct cywfmSoftc *sc, struct ieee80211vap *vaps[CYWFM_IF_MAX])
{
	u_int i;

	sx_slock(&cywfmWlSx);
	for (i = 0; i < CYWFM_IF_MAX; i++)
		vaps[i] = sc->ifs[i].vap;
}

void
cywfmWlVapRelease(struct cywfmSoftc *sc __unused)
{

	sx_sunlock(&cywfmWlSx);
}

/*
 * The wrapper of every wlanN calls this first: the gate slot of the
 * interface, or -1 when its vap is being destroyed or is not ours.  Takes
 * cywfmWlIoMtx with no driver lock held; touches no vap.
 */
int
cywfmWlIoEnter(if_t ifp)
{
	int slot;

	mtx_lock(&cywfmWlIoMtx);
	slot = cywfmWlGateEnter(&cywfmWlIoGate, ifp);
	if (slot < 0)
		cywfmSc.ioctlRefused++;
	mtx_unlock(&cywfmWlIoMtx);
	return (slot);
}

/* The wrapper is done with the vap; wakes the destroy that waits. */
void
cywfmWlIoExit(int slot)
{

	mtx_lock(&cywfmWlIoMtx);
	if (cywfmWlGateExit(&cywfmWlIoGate, slot))
		wakeup(&cywfmWlIoGate);
	mtx_unlock(&cywfmWlIoMtx);
}

/* Before the interface is visible: its ioctls may come from now on. */
static void
cywfmWlIoOpen(u_int slot, if_t ifp)
{
	bool ok;

	mtx_lock(&cywfmWlIoMtx);
	ok = cywfmWlGateOpen(&cywfmWlIoGate, slot, ifp);
	mtx_unlock(&cywfmWlIoMtx);
	if (!ok)
		printf("cywfm: ioctl gate slot %u still in use at create "
		    "(driver bug)\n", slot);
}

/*
 * First step of the destroy, no lock held: refuse new ioctls on the
 * interface and wait until those in progress have left.  The wait has no
 * bound, because freeing the vap under an ioctl is the fault it prevents;
 * after CYWFM_WL_GATE_LOG_MS it prints one line (not hot path).  Nothing
 * inside the gate may take ifnet_detach_sxlock, and every wait an ioctl can
 * be in must end without the destroy (docs/development.md, Locks).
 */
static void
cywfmWlGateWait(struct cywfmSoftc *sc, struct ieee80211vap *vap, u_int slot)
{
	char name[IFNAMSIZ];
	sbintime_t start;
	u_int calls, waitedMs;
	bool logged;

	strlcpy(name, if_name(vap->iv_ifp), sizeof(name));
	start = getsbinuptime();
	waitedMs = 0;
	logged = false;
	mtx_lock(&cywfmWlIoMtx);
	calls = cywfmWlGateClose(&cywfmWlIoGate, slot);
	if (calls != 0)
		sc->vapDeleteWaits++;
	for (;;) {
		switch (cywfmWlGateWaitStep(cywfmWlIoGate.ent[slot].calls,
		    waitedMs, logged)) {
		case CYWFM_WL_GATE_LOG:
			logged = true;
			printf("cywfm: %s destroy waits for %u ioctl(s) in "
			    "progress\n", name, cywfmWlIoGate.ent[slot].calls);
			break;
		case CYWFM_WL_GATE_WAIT:
			break;
		case CYWFM_WL_GATE_DONE:
			goto done;
		}
		(void)msleep(&cywfmWlIoGate, &cywfmWlIoMtx, 0, "cywfmio",
		    MAX(1, hz * CYWFM_WL_GATE_PAUSE_MS / 1000));
		waitedMs = (u_int)sbttoms(getsbinuptime() - start);
	}
done:
	cywfmWlGateDone(&cywfmWlIoGate, slot);
	if (calls != 0 && waitedMs > sc->vapDeleteWaitMs)
		sc->vapDeleteWaitMs = waitedMs;
	mtx_unlock(&cywfmWlIoMtx);
	if (logged || (cywfmDebug && waitedMs > 0))
		printf("cywfm: %s destroy waited %u ms for ioctl(s)\n", name,
		    waitedMs);
}

static struct ieee80211vap *
cywfmWlVapCreate(struct ieee80211com *ic, const char name[IFNAMSIZ],
    int unit, enum ieee80211_opmode opmode, int flags,
    const uint8_t bssid[IEEE80211_ADDR_LEN],
    const uint8_t mac[IEEE80211_ADDR_LEN])
{
	struct cywfmSoftc *sc = ic->ic_softc;
	uint8_t addr[IEEE80211_ADDR_LEN];
	struct ieee80211vap *vap;
	struct cywfmVap *cv;
	int slot;

	slot = cywfmIfaceSlotFor(ic, opmode);	/* refusals logged */
	if (slot < 0)
		return (NULL);
	if (slot == CYWFM_IF_PRIMARY && opmode == IEEE80211_M_HOSTAP &&
	    !cywfmApVapCheck(ic, flags, mac))
		return (NULL);
	if (slot == CYWFM_IF_SECOND && cywfmIfaceCreate(sc, flags, mac,
	    addr) != 0)
		return (NULL);
	cv = malloc(sizeof(*cv), M_80211_VAP, M_WAITOK | M_ZERO);
	cv->slot = (u_int)slot;
	vap = &cv->vap;
	if (ieee80211_vap_setup(ic, vap, name, unit, opmode, flags,
	    bssid) != 0) {
		if (slot == CYWFM_IF_SECOND)
			cywfmIfaceRemove(sc, false);
		free(cv, M_80211_VAP);
		return (NULL);
	}
	cywfmWideVapSta(vap, true);	/* A station stays legacy */
	cv->newstate = vap->iv_newstate;
	vap->iv_newstate = cywfmWlNewState;
	cywfmKeysVap(vap);
	cywfmWlIoOpen((u_int)slot, vap->iv_ifp);	/* before it is visible */
	/* The firmware scans all channels at once (cywfm_scan.c). */
	vap->iv_flags_ext |= IEEE80211_FEXT_SCAN_OFFLOAD;
	if (opmode == IEEE80211_M_HOSTAP) {
		cywfmApVapSetup(vap);
		cywfmApLiveVap(vap);	/* hidessid without a restart */
	}
	/* The second vap is entered first: its keys must not reach slot 0. */
	if (slot == CYWFM_IF_SECOND) {
		sx_xlock(&cywfmWlSx);	/* as the delete: holders see it */
		cywfmIfSetVap(sc, slot, vap);
		sx_xunlock(&cywfmWlSx);
	}
	/* The address the access point must keep (cywfm_wlstate.c). */
	IEEE80211_ADDR_COPY(cv->addr, slot == CYWFM_IF_SECOND ? addr : mac);
	ieee80211_vap_attach(vap, ieee80211_media_change,
	    ieee80211_media_status, cv->addr);
	ic->ic_opmode = opmode;		/* HOSTAP while an AP exists */
	sx_xlock(&cywfmWlSx);
	if (slot == CYWFM_IF_PRIMARY)
		cywfmIfSetVap(sc, slot, vap);
	sx_xunlock(&cywfmWlSx);
	cywfmMonVapSet(vap, true);	/* monitor vap only */
	printf("cywfm: %s created on %s\n", if_name(vap->iv_ifp),
	    CYWFM_COM_NAME);
	return (vap);
}

static void
cywfmWlVapDelete(struct ieee80211vap *vap)
{
	struct cywfmSoftc *sc = vap->iv_ic->ic_softc;
	u_int slot = ((struct cywfmVap *)vap)->slot;

	cywfmWlGateWait(sc, vap, slot);	/* no ioctl in the vap after this */
	cywfmMonVapSet(vap, false);	/* before the epoch wait */
	sx_xlock(&cywfmWlSx);
	cywfmIfSetVap(sc, slot, NULL);
	sx_xunlock(&cywfmWlSx);
	cywfmApRetryCancel(vap);	/* no second check after this */
	/* A packet on its way up through the vap has arrived. */
	NET_EPOCH_WAIT();
	ieee80211_vap_detach(vap);
	if (slot == CYWFM_IF_SECOND) {
		/* The station stays (docs/multi-vap.md 2.1). */
		vap->iv_ic->ic_opmode = IEEE80211_M_STA;
		cywfmIfaceRemove(sc, atomic_load_acq_int(&cywfmWlGoing) != 0);
	} else if (atomic_load_acq_int(&cywfmWlGoing) == 0) {
		/*
		 * wlan0 destroyed while wlan1 exists (net80211 cannot
		 * refuse a delete): the access point stays as it is, nothing
		 * follows; a new vap is refused until wlan1 goes, since the
		 * first vap must be the station (cywfm_ifacerule.c).
		 */
		sx_slock(&cywfmWlSx);
		if (sc->ifs[CYWFM_IF_SECOND].vap != NULL)
			printf("cywfm: station removed while %s exists: the "
			    "access point stays on its channel and follows no "
			    "station; a new interface is refused until it is "
			    "destroyed\n",
			    if_name(sc->ifs[CYWFM_IF_SECOND].vap->iv_ifp));
		sx_sunlock(&cywfmWlSx);
	}
	free(vap, M_80211_VAP);
}

/* Interface up or down: the radio follows. */
static void
cywfmWlParent(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;
	bool up = ic->ic_nrunning > 0;
	int error;

	cywfmMonRadio(sc, up);		/* SET_MONITOR 0 before DOWN */
	if (up)
		cywfmMonVapChannel(ic);	/* monitor vap only */
	error = cywfmCmdSetInt(sc, up ? CYWFM_BCDC_CMD_UP :
	    CYWFM_BCDC_CMD_DOWN, 1);
	/* SET_MONITOR after an UP that took; else nothing is armed. */
	if (up && error == 0)
		cywfmMonVapStart(sc);
	/* Rare; timed, to set it against flow control changes. */
	printf("cywfm: radio %s at %ju ms: errno %d\n", up ? "up" : "down",
	    (uintmax_t)sbttoms(sbinuptime()), error);
	if (up)
		ieee80211_start_all(ic);
}

/*
 * An 802.3 frame with its node reference in rcvif.  A hostap vap first
 * applies the per-station port rule (cywfm_apdata.c).
 */
static int
cywfmWlTransmit(struct ieee80211com *ic, struct mbuf *m)
{
	struct ieee80211_node *ni;
	size_t len = m->m_pkthdr.len;
	bool ap;
	int error;

	ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
	ap = ni->ni_vap->iv_opmode == IEEE80211_M_HOSTAP;
	/* net80211 frees the frame and the node on an error. */
	if (ap && !cywfmApTxAdmit(ic->ic_softc, ni, m))
		return (EACCES);
	m->m_pkthdr.rcvif = NULL;
	error = cywfmIfEnqueue(ic->ic_softc, ni->ni_vap, m);
	if (error != 0) {
		m->m_pkthdr.rcvif = (struct ifnet *)ni;
		return (error);
	}
	if (ap)
		cywfmApTxDone(ni, len);
	ieee80211_free_node(ni);
	return (0);
}

/* 802.11 management frames: the firmware makes its own. */
static int
cywfmWlRawXmit(struct ieee80211_node *ni, struct mbuf *m,
    const struct ieee80211_bpf_params *params __unused)
{
	struct cywfmSoftc *sc = ni->ni_ic->ic_softc;

	sc->rawDropped++;
	m_freem(m);
	ieee80211_free_node(ni);
	return (0);
}

static void
cywfmWlSetChannel(struct ieee80211com *ic)
{

	/*
	 * The firmware picks the channel of the network it joins; only a
	 * monitor vap sets one.
	 */
	cywfmMonVapChannel(ic);
}

int
cywfmWlAttach(struct cywfmSoftc *sc)
{
	struct ieee80211com *ic = &cywfmIc;

	atomic_store_rel_int(&cywfmWlGoing, 0);
	cywfmCountryInit(sc);
	cywfmWlChannels(sc);
	sx_init(&cywfmWlSx, "cywfm vap");
	memset(&cywfmWlIoGate, 0, sizeof(cywfmWlIoGate));
	memset(ic, 0, sizeof(*ic));
	ic->ic_softc = sc;
	ic->ic_name = CYWFM_COM_NAME;
	ic->ic_opmode = IEEE80211_M_STA;
	ic->ic_phytype = IEEE80211_T_OFDM;
	ic->ic_caps = IEEE80211_C_STA | IEEE80211_C_HOSTAP |
	    IEEE80211_C_8023ENCAP | IEEE80211_C_WPA;
	cywfmKeysAttach(sc, ic);
	cywfmWideCaps(ic);		/* ap_wide 1 only */
	cywfmMonVapCaps(ic);		/* hw.cywfm.monitor only */
	IEEE80211_ADDR_COPY(ic->ic_macaddr, sc->mac);
	cywfmWlRadioCaps(ic, IEEE80211_CHAN_MAX, &ic->ic_nchans,
	    ic->ic_channels);
	cywfmCountryClaim(ic);		/* before ifconfig can see it */
	ieee80211_ifattach(ic);
	cywfmMonVapAttach(ic);		/* radiotap, before any vap */
	ic->ic_vap_create = cywfmWlVapCreate;
	ic->ic_vap_delete = cywfmWlVapDelete;
	ic->ic_parent = cywfmWlParent;
	ic->ic_transmit = cywfmWlTransmit;
	ic->ic_raw_xmit = cywfmWlRawXmit;
	ic->ic_getradiocaps = cywfmWlRadioCaps;
	ic->ic_set_channel = cywfmWlSetChannel;
	ic->ic_update_mcast = cywfmMcastUpdate;
	ic->ic_update_promisc = cywfmOffloadPromisc;	/* station offloads */
	cywfmApAttach(sc);
	cywfmApFollowAttach(sc);
	cywfmIfaceAttach(sc);
	cywfmApKickAttach(sc, ic);	/* after ifattach: ic_send_mgmt */
	cywfmScanAttach(ic);
	cywfmAssocAttach(sc);
	cywfmLinkAttach(ic);
	cywfmOffloadAttach(sc);		/* station offloads */
	cywfmCountryAttach(ic);
	cywfmWlUp = true;
	printf("cywfm: net80211 device %s, address %s, %d channels; create "
	    "with: ifconfig wlan0 create wlandev %s\n", CYWFM_COM_NAME,
	    sc->macText, ic->ic_nchans, CYWFM_COM_NAME);
	return (0);
}

/*
 * With the poll thread still running: the vap goes down (DOWN to the
 * firmware), then the com.  The event task has stopped already.
 */
void
cywfmWlDetach(struct cywfmSoftc *sc)
{

	if (!cywfmWlUp)
		return;
	/* A country task still queued must not touch the com after this. */
	atomic_store_rel_int(&cywfmWlGoing, 1);
	cywfmCountryDrain();
	ieee80211_ifdetach(&cywfmIc);
	cywfmMonVapDetach();		/* monitor vap */
	cywfmEapolDetach(sc);
	cywfmScanDetach(sc);
	cywfmAssocDetach(sc);
	cywfmLinkDetach(sc);
	cywfmOffloadDetach(sc);		/* station offloads */
	cywfmCountryDetach(sc);
	cywfmKeysDetach(sc);
	cywfmApKickDetach(sc);
	cywfmApFollowDetach();
	cywfmApDetach(sc);
	cywfmIfaceDetach(sc);
	sx_destroy(&cywfmWlSx);
	cywfmWlUp = false;
	printf("cywfm: net80211 device detached, %ju packets sent, %ju "
	    "received, %u management frames dropped\n",
	    (uintmax_t)sc->dataStats.txPackets,
	    (uintmax_t)sc->dataStats.rxPackets, sc->rawDropped);
}
