/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The firmware's channel word (chanspec) and its list of wide channels,
 * with no kernel dependencies, compiled into the kernel module and into
 * the host tests (tests/test_wlchan.c).  Design: docs/hostap-wide-dfs.md
 * ("wide x.y" below), sections 1 and 2.
 *
 * Chanspec, 802.11ac layout (GET_VERSION answers 2; wide 1), 16 bits:
 *   0-7   channel; the centre channel for 40 and 80 MHz
 *   8-10  sideband: index of the control 20 MHz channel, lowest first
 *         (0-1 at 40 MHz, 0-3 at 80, 0-7 at 160)
 *   11-13 width: 0x1000 20, 0x1800 40, 0x2000 80, 0x2800 160 MHz
 *         (0x3000 80+80, refused here)
 *   14-15 band: 0x0000 2.4 GHz, 0xc000 5 GHz
 * A wider channel spans n 20 MHz channels 4 numbers apart, the lowest
 * centre - 2 * (n - 1).  In a firmware variable the chanspec travels in
 * a 32-bit little-endian word; the upper 16 bits are ignored.
 *
 * "chanspecs" answer (wide 2): a 32-bit count, then count 32-bit
 * words, one chanspec each: every chanspec the firmware accepts in the
 * country in force.  "per_chan_info" answer: a 32-bit word of flags
 * for one 20 MHz channel (docs/hostap-dfs.md): radar (0x8) means the
 * firmware runs its channel availability check and radar detection
 * there; inactive after radar (0x10), and passive (0x20) without
 * radar, mean the firmware does not permit an access point there.
 *
 * The layouts are the ones Linux brcmfmac (brcmu_d11.h, d11.c) and
 * OpenBSD bwfm(4) use; this code is written from that description.
 * Answers come from a device: every value is checked before use.
 */

#ifndef _CYWFM_WLCHAN_H_
#define	_CYWFM_WLCHAN_H_

#include "cywfm_wlscan.h"

#define	CYWFM_WL_CHSPEC_CHAN	0x00ff
#define	CYWFM_WL_CHSPEC_SB	0x0700
#define	CYWFM_WL_CHSPEC_SB_SHIFT	8
#define	CYWFM_WL_CHSPEC_BW	0x3800
#define	CYWFM_WL_CHSPEC_BW_20	0x1000
#define	CYWFM_WL_CHSPEC_BW_40	0x1800
#define	CYWFM_WL_CHSPEC_BW_80	0x2000
#define	CYWFM_WL_CHSPEC_BW_160	0x2800
#define	CYWFM_WL_CHSPEC_BAND	0xc000
#define	CYWFM_WL_CHSPEC_BAND_5G	0xc000

#define	CYWFM_WL_CHSPEC_LAYOUT_AC 2	/* GET_VERSION: 802.11ac layout */
#define	CYWFM_WL_CHAN_NUM	256	/* channel numbers 0-255 */
#define	CYWFM_WL_CHANSPECS_MAX	512	/* words of a "chanspecs" answer */
#define	CYWFM_WL_CHANSPECS_LEN	(4 + 4 * CYWFM_WL_CHANSPECS_MAX)

/* "bw_cap" answer (input: band 1 = 5 GHz, 2 = 2.4 GHz), wide 2. */
#define	CYWFM_WL_BWCAP_BAND_5G	1
#define	CYWFM_WL_BWCAP_20	0x1
#define	CYWFM_WL_BWCAP_40	0x2
#define	CYWFM_WL_BWCAP_80	0x4

/* "per_chan_info" flags (Linux brcmu_wifi.h WL_CHAN_*). */
#define	CYWFM_WL_CHINFO_RADAR	0x08
#define	CYWFM_WL_CHINFO_INACTIVE 0x10
#define	CYWFM_WL_CHINFO_PASSIVE	0x20

/* Per 5 GHz control channel (struct cywfmWlWide bits[]). */
#define	CYWFM_WL_WIDE_40U	0x01	/* 40 MHz, the other half above */
#define	CYWFM_WL_WIDE_40D	0x02	/* 40 MHz, the other half below */
#define	CYWFM_WL_WIDE_80	0x04	/* 80 MHz, centre in centre80[] */
#define	CYWFM_WL_WIDE_NOAP	0x08	/* inactive, or passive without radar */
#define	CYWFM_WL_WIDE_RADAR	0x10	/* radar: the firmware's DFS runs */

/* What the firmware lists, per 5 GHz channel number. */
struct cywfmWlWide {
	uint8_t		bits[CYWFM_WL_CHAN_NUM];	/* CYWFM_WL_WIDE_* */
	uint8_t		centre80[CYWFM_WL_CHAN_NUM];
	unsigned	n20, n40, n80;	/* chanspecs of the answer, both bands */
	unsigned	nOther;		/* 160, 80+80, undecodable: skipped */
	unsigned	nNoAp;		/* channels marked CYWFM_WL_WIDE_NOAP */
	unsigned	nRadar;		/* channels marked CYWFM_WL_WIDE_RADAR */
};

/* Values read at attach; -1: not answered (wide 2). */
struct cywfmWlWideFw {
	int64_t		layout;		/* GET_VERSION */
	int64_t		nmode, vhtmode;
	int64_t		bwCap5;		/* "bw_cap" for 5 GHz */
	int64_t		mimoBwCap;	/* fallback without bw_cap */
	int64_t		rxchain;	/* logged only: one stream (W6) */
	bool		dualband;	/* the chip has 5 GHz channels */
};

/* What the driver offers net80211 (cywfmWlWideCapsOf()). */
struct cywfmWlWideCaps {
	bool		ht;		/* HT20 at both bands */
	bool		ht40;		/* HT40 at 5 GHz */
	bool		vht;		/* VHT20/40/80 at 5 GHz */
};

/* The chanspec of control channel ctl inside a channel of width MHz
 * (20, 40, 80) around centre (= ctl at 20 MHz); 0 when ctl is not one
 * of its 20 MHz channels, for a width over 40 at 2.4 GHz, for 160,
 * 80+80, channel 0, a centre over 255 or an unknown band (wide 1). */
uint16_t cywfmWlChanspecBw(unsigned ctl, unsigned centre,
	    enum cywfmWlBand band, unsigned width);

/* Decode a chanspec: control channel, centre, width (20-160 MHz) and
 * band.  CYWFM_WL_OK, or CYWFM_WL_BAD_CHAN for 80+80, a width without
 * a code, a sideband beyond the width, channel 0 or an unknown band. */
enum cywfmWlResult cywfmWlChanspecDecode(uint32_t chanspec, unsigned *ctl,
	    unsigned *centre, unsigned *width, enum cywfmWlBand *band);

/* The control (primary) channel and band of a chanspec, the one
 * net80211 shows; errors as cywfmWlChanspecDecode(). */
enum cywfmWlResult cywfmWlChanspecChan(uint32_t chanspec, unsigned *chan,
	    enum cywfmWlBand *band);

/* Split a "chanspecs" answer of len bytes into *w (cleared first):
 * per 5 GHz control channel the 40 and 80 MHz entries, counts of all.
 * SHORT under 4 bytes; BAD_LEN when the count exceeds the answer. */
enum cywfmWlResult cywfmWlChanspecs(const uint8_t *buf, size_t len,
	    struct cywfmWlWide *w);

/* True when the firmware listed control channel ctl at width MHz
 * around centre; 20 MHz: when centre is ctl (the 20 MHz list is
 * GET_VALID_CHANNELS). */
bool	cywfmWlWideHas(const struct cywfmWlWide *w, unsigned ctl,
	    unsigned centre, unsigned width);

/* Record the "per_chan_info" answer of 5 GHz channel chan, replacing
 * the marks it had: RADAR for the radar flag; NOAP for inactive, or
 * passive without radar.  info < 0 (not answered): RADAR for 52-144,
 * so the start waits for the firmware's DFS status.  True when NOAP. */
bool	cywfmWlWideInfo(struct cywfmWlWide *w, unsigned chan, int64_t info);

/* What to offer from the values read (wide 3, 5): HT with nmode 1;
 * 40 MHz at 5 GHz with HT, dual band, layout 2 and the 40 MHz bit of
 * bw_cap (mimo_bw_cap 1 or 2 when bw_cap was not answered); VHT with
 * 40 MHz, vhtmode 1 and the 80 MHz bit of bw_cap. */
void	cywfmWlWideCapsOf(const struct cywfmWlWideFw *fw,
	    struct cywfmWlWideCaps *caps);

/*
 * A channel table the country task built against net80211's table
 * (cywfmWlChannelsApply()).  ifconfig(8) reads net80211's table without
 * the com lock (IEEE80211_IOC_CHANINFO), so only a rewrite whose
 * identities move can show it a table without a channel both versions
 * have.  Both tables are sorted by frequency (ieee80211_chan_init()
 * sorts), so a channel added below the last one moves those above it.
 */
enum cywfmWlChanTable {
	CYWFM_WL_CHT_SAME = 0,	/* every byte equal: nothing to write */
	CYWFM_WL_CHT_VALUES,	/* same identities in place, other fields not */
	CYWFM_WL_CHT_TAIL,	/* same identities in place, entries added or
				   removed after the last common one */
	CYWFM_WL_CHT_LAYOUT	/* an entry moved, or one changed before the
				   end of the shorter table */
};

/* Compare tables of curN and nextN entries of size bytes; the first
 * keyLen bytes of an entry (keyLen <= size), ANDed with keyMask[], are
 * its identity: for net80211 the flags its lookups compare
 * (IEEE80211_CHAN_ALLTURBO), the frequency and the number, so marks
 * such as DFS or passive from regdomain.xml are values. */
enum cywfmWlChanTable cywfmWlChanTableCmp(const void *cur, size_t curN,
	    const void *next, size_t nextN, size_t size,
	    const uint8_t *keyMask, size_t keyLen);

/* Words for the log line of a table change. */
const char *cywfmWlChanTableName(enum cywfmWlChanTable t);

#endif /* _CYWFM_WLCHAN_H_ */
