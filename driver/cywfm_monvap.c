/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: monitor vap M4 (T64d, docs/monitor-mode.md section 8).
 *
 *   hw.cywfm.monitor  loader tunable, 0 by default.  0 keeps the module
 *                     as before: no IEEE80211_C_MONITOR, no radiotap, a
 *                     monitor vap refused (cywfm_ifacerule.c).  1 or 3
 *                     is the word SET_MONITOR (108) sends; any other
 *                     value counts as 0
 *
 * With 1 or 3: the com announces IEEE80211_C_MONITOR and gets a radiotap
 * header of flags, rate, channel and signal (cywfm_monrtap.c);
 * `ifconfig wlan0 create wlandev cywfm0 wlanmode monitor` makes one
 * monitor vap, alone.
 * When the interface goes up the chanspec of ic_curchan is set, then UP, then
 * SET_MONITOR through the M3 path of cywfm_mon.c, which arms the receive
 * hook; going down, a vap destroy and the unload send SET_MONITOR 0
 * there too (one path, one lock: cywfmMonSx).  An armed hook gives
 * every payload that is not 802.3 for this station to cywfmMonVapRx():
 * parsed in the format of the chip table (cywfm_chip.h, taken at attach)
 * and counted (cywfm_monframe.c), copied into an mbuf (BARE: without its
 * FCS and with 0 over the firmware's signal bytes; RXSTS: without the
 * receive status header, FCS kept), its fields put in the radiotap
 * header, and fed to ieee80211_input_mimo_all(), which runs
 * monitor_input() and the bpf tap.  M3's log (mon_probe) still shows the
 * bytes as received.
 *
 * Locks: none new.  cywfmMonVapOn and cywfmMonIc are read by the poll
 * thread inside the net epoch; the vap delete clears the flag before
 * its NET_EPOCH_WAIT().  The counters of frames are the poll thread's,
 * chanSets and chanErrors net80211's channel task's.  The receive
 * radiotap header is the poll thread's alone, the channel field too:
 * the attach clears ic_rxchan, so ieee80211_radiotap_chan_change()
 * leaves the header alone (ieee80211_radiotap.c:165 of the 15.1 tree),
 * and the channel task publishes the channel set as one 32-bit word,
 * cywfmMonRtapChan (store release, load acquire), which the poll thread
 * writes into the header before each tap, unless an RXSTS frame brings
 * its own.  No frequency of one channel with the flags of another.
 * cywfmMonFmt is set at attach, before any vap.  No logging in the
 * receive path.
 *
 * The chanspec of a channel set has the width of the net80211 channel
 * (cywfmWideChanOf(), the access point's helper): 40 and 80 MHz exist in
 * net80211's table only with hw.cywfm.ap_wide 1 (cywfm_widechan.c).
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

#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_radiotap.h>

#include "cywfm_monframe.h"
#include "cywfm_var.h"
#include "cywfm_wide.h"

#define	CYWFM_MON_FMT_TEXT_LEN	48	/* hw.cywfm.mon.format, NUL included */

/* The layout cywfmMonRtapBuild() writes. */
struct cywfmMonRtapHdr {
	struct ieee80211_radiotap_header h;
	uint8_t		flags;
	uint8_t		rate;		/* receive header only */
	uint16_t	freq;
	uint16_t	chanFlags;
	int8_t		signal;		/* receive header only */
	uint8_t		pad2;
} __packed __aligned(8);
CTASSERT(sizeof(struct cywfmMonRtapHdr) == CYWFM_MON_RTAP_LEN);

static int	cywfmMonVapTun;			/* hw.cywfm.monitor */
static volatile u_int cywfmMonVapOn;		/* a monitor vap exists */
static struct ieee80211com *cywfmMonIc;		/* com, while attached */
static u_int	cywfmMonVapChan;		/* channel number set */
static volatile u_int cywfmMonRtapChan;		/* radiotap word of it */
static int	cywfmMonVapChanErr;		/* errno of the last set */
static uint8_t	cywfmMonFmt;			/* CYWFM_MON_FMT_*, attach */
static char	cywfmMonFmtText[CYWFM_MON_FMT_TEXT_LEN] = "none";
static struct cywfmMonRtapHdr cywfmMonRtapRx, cywfmMonRtapTx;
static struct cywfmMonVapStats cywfmMonVs;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, monitor, CTLFLAG_RDTUN, &cywfmMonVapTun, 0,
    "Monitor vap (T64d): 0 off, 1 or 3 the SET_MONITOR word");
static SYSCTL_NODE(_hw_cywfm, OID_AUTO, mon, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
    "Monitor vap: frames handed to net80211");
#define	CYWFM_MON_UINT(name, field, descr)				\
	SYSCTL_UINT(_hw_cywfm_mon, OID_AUTO, name, CTLFLAG_RD,		\
	    &cywfmMonVs.field, 0, descr)
CYWFM_MON_UINT(delivered, results[CYWFM_MONF_OK], "Parsed, given to net80211");
CYWFM_MON_UINT(empty, results[CYWFM_MONF_EMPTY], "No frame after the headers");
CYWFM_MON_UINT(too_long, results[CYWFM_MONF_LONG], "Above 11454 bytes");
CYWFM_MON_UINT(bad_version, results[CYWFM_MONF_BAD_VERSION],
    "802.11 protocol version not 0");
CYWFM_MON_UINT(trunc, results[CYWFM_MONF_TRUNC],
    "Shorter than the header of its type");
CYWFM_MON_UINT(hdr_short, results[CYWFM_MONF_HDR_SHORT],
    "Shorter than the receive status header (43455)");
CYWFM_MON_UINT(hdr_len, results[CYWFM_MONF_HDR_LEN],
    "Receive status length not the frame's (43455)");
CYWFM_MON_UINT(hdr_err, hdrErr,
    "Delivered, receive status error word not 0 (43455)");
CYWFM_MON_UINT(hdr_chan_other, hdrChanOther,
    "Delivered, receive status channel not the set one (43455)");
CYWFM_MON_UINT(mgmt, types[CYWFM_MONF_MGMT], "Management frames delivered");
CYWFM_MON_UINT(ctrl, types[CYWFM_MONF_CTRL], "Control frames delivered");
CYWFM_MON_UINT(data, types[CYWFM_MONF_DATA], "Data frames delivered");
CYWFM_MON_UINT(ext, types[CYWFM_MONF_EXT], "Extension frames delivered");
CYWFM_MON_UINT(len_max, lenMax, "Longest frame delivered, FCS included");
CYWFM_MON_UINT(ctl10, ctl10, "ACK or CTS of 10 bytes (no FCS)");
CYWFM_MON_UINT(ctl14, ctl14, "ACK or CTS of 14 bytes (FCS)");
CYWFM_MON_UINT(beacon_bcast, beaconBcast, "Beacons, address 1 broadcast");
CYWFM_MON_UINT(beacon_odd, beaconOdd, "Beacons, address 1 not broadcast");
CYWFM_MON_UINT(signal, signal, "Delivered with a signal in range");
CYWFM_MON_UINT(no_signal, noSignal, "Delivered without a signal in range");
CYWFM_MON_UINT(chan_same, chanSame, "Beacons of the set channel");
CYWFM_MON_UINT(chan_other, chanOther, "Beacons of another channel");
CYWFM_MON_UINT(no_mbuf, noMbuf, "Dropped: no mbuf or rx tag");
CYWFM_MON_UINT(chan_sets, chanSets, "chanspec sets for the monitor vap");
CYWFM_MON_UINT(chan_errors, chanErrors, "chanspec sets refused");
SYSCTL_U64(_hw_cywfm_mon, OID_AUTO, bytes, CTLFLAG_RD, &cywfmMonVs.bytes, 0,
    "Bytes delivered, FCS included");
SYSCTL_INT(_hw_cywfm_mon, OID_AUTO, chan_errno, CTLFLAG_RD,
    &cywfmMonVapChanErr, 0, "errno of the last chanspec set");
SYSCTL_STRING(_hw_cywfm_mon, OID_AUTO, format, CTLFLAG_RD, cywfmMonFmtText,
    sizeof(cywfmMonFmtText), "Monitor frame format of the chip");

/* The SET_MONITOR word of hw.cywfm.monitor, 0: off. */
int
cywfmMonVapMode(void)
{

	return (cywfmMonModeOk(cywfmMonVapTun) ? cywfmMonVapTun : 0);
}

/* Before ieee80211_ifattach(): the capability bit, nothing with 0. */
void
cywfmMonVapCaps(struct ieee80211com *ic)
{

	if (cywfmMonVapMode() != 0)
		ic->ic_caps |= IEEE80211_C_MONITOR;
	else if (cywfmMonVapTun != 0)
		printf("cywfm: hw.cywfm.monitor %d ignored: 0, 1 or 3\n",
		    cywfmMonVapTun);
}

/*
 * After ieee80211_ifattach(), before any vap: the radiotap headers, which
 * every vap set up later taps (ieee80211_radiotap_vattach()).
 */
void
cywfmMonVapAttach(struct ieee80211com *ic)
{
	const struct cywfmChipInfo *chip;
	struct cywfmSoftc *sc = ic->ic_softc;

	atomic_store_rel_int(&cywfmMonVapOn, 0);
	atomic_store_rel_int(&cywfmMonRtapChan, 0);
	cywfmMonVapChan = 0;
	cywfmMonVapChanErr = 0;
	memset(&cywfmMonVs, 0, sizeof(cywfmMonVs));
	if (cywfmMonVapMode() == 0)
		return;
	/* The chip table's format; a chip without a row gets BARE. */
	chip = cywfmChipById((uint16_t)sc->chipId, (uint8_t)sc->chipRev);
	cywfmMonFmt = chip != NULL ? chip->monFmt : CYWFM_MON_FMT_BARE;
	strlcpy(cywfmMonFmtText, cywfmMonFmtName(cywfmMonFmt),
	    sizeof(cywfmMonFmtText));
	printf("cywfm: monitor frame format: %s\n", cywfmMonFmtText);
	/* Flags, rate and signal are written per frame (cywfm_monrtap.c). */
	(void)cywfmMonRtapBuild((uint8_t *)&cywfmMonRtapRx,
	    sizeof(cywfmMonRtapRx), CYWFM_MON_RTAP_PRESENT, 0, 0);
	(void)cywfmMonRtapBuild((uint8_t *)&cywfmMonRtapTx,
	    sizeof(cywfmMonRtapTx), CYWFM_MON_RTAP_PRESENT_TX, 0, 0);
	ieee80211_radiotap_attach(ic, &cywfmMonRtapTx.h,
	    sizeof(cywfmMonRtapTx), CYWFM_MON_RTAP_PRESENT_TX,
	    &cywfmMonRtapRx.h, sizeof(cywfmMonRtapRx), CYWFM_MON_RTAP_PRESENT);
	/*
	 * One writer of the receive channel field, the poll thread: without
	 * ic_rxchan, ieee80211_radiotap_chan_change() skips the receive
	 * header (ieee80211_radiotap.c:165, 15.1); ic_rxchan is read
	 * nowhere else but in ddb.  The transmit header stays net80211's.
	 */
	ic->ic_rxchan = NULL;
	cywfmMonIc = ic;
}

/* After ieee80211_ifdetach(): its vaps are gone. */
void
cywfmMonVapDetach(void)
{

	cywfmMonIc = NULL;
}

/*
 * Vap create (after it is entered) and delete (first, before the
 * delete's NET_EPOCH_WAIT()); other modes return at once.  A destroyed
 * vap whose interface was not taken down first sends SET_MONITOR 0.
 */
void
cywfmMonVapSet(struct ieee80211vap *vap, bool on)
{

	if (vap->iv_opmode != IEEE80211_M_MONITOR)
		return;
	atomic_store_rel_int(&cywfmMonVapOn, on ? 1 : 0);
	if (!on)
		cywfmMonSetFor(vap->iv_ic->ic_softc, 0,
		    "monitor vap destroyed");
}

/*
 * ic_set_channel and the step before UP: the chanspec of ic_curchan at
 * its width (20 MHz, or HT40 and VHT80 entries of the table), for a
 * monitor vap only, and the radiotap channel the poll thread writes.  A
 * channel the encoder refuses is not sent and counts as EINVAL.
 */
void
cywfmMonVapChannel(struct ieee80211com *ic)
{
	struct ieee80211_channel *c = ic->ic_curchan;
	struct cywfmWlApChan ch;
	uint16_t cs;

	if (atomic_load_acq_int(&cywfmMonVapOn) == 0 || c == NULL ||
	    c == IEEE80211_CHAN_ANYC)
		return;
	/* As ieee80211_radiotap_chan_change() wrote it: 16 bits of flags. */
	atomic_store_rel_int(&cywfmMonRtapChan,
	    cywfmMonRtapChanWord(c->ic_freq, (uint16_t)c->ic_flags));
	cywfmWideChanOf(c, &ch);
	cs = cywfmWlChanspecBw(ch.ctl, ch.centre, ch.band, ch.width);
	cywfmMonVapChanErr = cs != 0 ? cywfmVarSetInt(ic->ic_softc,
	    "chanspec", cs) : EINVAL;
	cywfmMonVs.chanSets++;
	/* A refused set keeps the last channel that took (0: none yet). */
	if (cywfmMonVapChanErr != 0)
		cywfmMonVs.chanErrors++;
	else
		cywfmMonVapChan = ch.ctl;
	if (cywfmDebug)
		printf("cywfm: monitor channel %u, %u MHz, chanspec 0x%04x: "
		    "errno %d\n", ch.ctl, ch.width, cs, cywfmMonVapChanErr);
}

/* After UP: SET_MONITOR with the tunable's word (cywfm_mon.c). */
void
cywfmMonVapStart(struct cywfmSoftc *sc)
{

	if (atomic_load_acq_int(&cywfmMonVapOn) != 0)
		cywfmMonSetFor(sc, cywfmMonVapMode(), "monitor vap up");
}

/*
 * A payload the armed hook classified as cls (header check res), poll
 * thread.  True: it went to the monitor vap, or no mbuf was left for it.
 */
bool
cywfmMonVapRx(const uint8_t *buf, size_t len, enum cywfmMonClass cls,
    enum cywfmDataResult res)
{
	struct ieee80211_rx_stats rxs;
	struct cywfmMonFrameInfo fi;
	enum cywfmMonFrameResult fr;
	struct epoch_tracker et;
	struct mbuf *m;

	if (atomic_load_acq_int(&cywfmMonVapOn) == 0 ||
	    !cywfmMonToVap(cls, res))
		return (false);
	fr = cywfmMonFrameParse(buf, len, cywfmMonFmt, &fi);
	cywfmMonFrameCount(&cywfmMonVs, fr, &fi, buf + fi.off, cywfmMonVapChan);
	if (fr != CYWFM_MONF_OK)
		return (false);
	m = m_devget(__DECONST(char *, buf + fi.off), (int)fi.outLen, 0, NULL,
	    NULL);
	/* BARE: the signal bytes lie in the first mbuf (m_devget()). */
	if (m != NULL && m->m_len >= CYWFM_MONF_SCRUB_LEN)
		cywfmMonFrameScrub(mtod(m, uint8_t *), &fi);
	/*
	 * The rx parameters as ieee80211_input_all() adds them, but here:
	 * it returns without freeing the mbuf when no tag can be allocated
	 * (net80211/ieee80211_input.c line 112, 15.1 tree).
	 */
	memset(&rxs, 0, sizeof(rxs));
	rxs.r_flags = IEEE80211_R_NF | IEEE80211_R_RSSI;
	if (m != NULL && !ieee80211_add_rx_params(m, &rxs)) {
		m_freem(m);
		m = NULL;
	}
	if (m == NULL) {
		cywfmMonVs.noMbuf++;
		return (true);
	}
	NET_EPOCH_ENTER(et);
	/* Again inside the epoch: the vap delete waits for it. */
	if (atomic_load_acq_int(&cywfmMonVapOn) != 0 && cywfmMonIc != NULL) {
		/* Read by the bpf tap inside the call below. */
		cywfmMonRtapFrame((uint8_t *)&cywfmMonRtapRx, &fi,
		    atomic_load_acq_int(&cywfmMonRtapChan));
		(void)ieee80211_input_mimo_all(cywfmMonIc, m);
	} else
		m_freem(m);
	NET_EPOCH_EXIT(et);
	return (true);
}
