/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor vap M4 (T64d): the receive (and transmit) radiotap header of
 * the com, as bytes in little-endian order (radiotap.org):
 *
 *   0  version 0       1  pad          2-3  length 16
 *   4-7  present: FLAGS (bit 1), RATE (bit 2, receive only), CHANNEL
 *        (bit 3), DBM_ANTSIGNAL (bit 5, receive only)
 *   8  flags           9  rate, 500 kbit/s
 *   10-11  frequency, MHz              12-13  channel flags
 *   14  signal, dBm (int8)             15  pad to a multiple of 4
 *
 * net80211 writes the length and present words again at attach
 * (ieee80211_radiotap.c:88-89 of the 15.1 tree) and finds the channel
 * field there once (lines 93-102).  The driver then clears ic_rxchan,
 * so ieee80211_radiotap_chan_change() (lines 163-172), which runs
 * unlocked after every ic_set_channel, leaves the receive header alone:
 * the poll thread is the only writer of the receive channel field, and
 * the channel task only publishes the channel set as one 32-bit word
 * (cywfmMonRtapChanWord(), cywfm_monvap.c).  The attach
 * announces every receive field; per frame the driver clears the bit
 * of a field it has no value for.  The rate is one byte and the channel
 * is 2-byte aligned, so it lies at 10 with or without the rate, and the
 * signal comes last: dropping a bit moves no field and keeps the length.
 *
 * Per frame (cywfmMonRtapFrame()): BARE frames go on without the FCS
 * (flags 0) and with the signal of bytes 2-3; the firmware gives no
 * rate; the channel is the one set.  RXSTS frames keep the FCS (flags
 * FCS) and bring rate, signal and their own channel from the receive
 * status header; one whose chanspec does not decode gets the channel
 * set.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_monframe.h"

static void
cywfmMonPutLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

/*
 * Write the header into buf (size bytes) with the present bits given.
 * Returns its length, 0 when it does not fit.
 */
size_t
cywfmMonRtapBuild(uint8_t *buf, size_t size, uint32_t present, uint16_t freq,
    uint16_t chanFlags)
{

	if (size < CYWFM_MON_RTAP_LEN)
		return (0);
	memset(buf, 0, CYWFM_MON_RTAP_LEN);
	cywfmMonPutLe16(buf + 2, CYWFM_MON_RTAP_LEN);
	cywfmMonPutLe16(buf + 4, (uint16_t)present);
	cywfmMonPutLe16(buf + 6, (uint16_t)(present >> 16));
	cywfmMonPutLe16(buf + CYWFM_MON_RTAP_CHAN_OFF, freq);
	cywfmMonPutLe16(buf + CYWFM_MON_RTAP_CHAN_OFF + 2, chanFlags);
	return (CYWFM_MON_RTAP_LEN);
}

/*
 * The radiotap channel of the channel set as one word: frequency in the
 * low 16 bits, channel flags in the high ones.  One 32-bit store and
 * load hand it from the channel task to the poll thread whole.
 */
uint32_t
cywfmMonRtapChanWord(uint16_t freq, uint16_t chanFlags)
{

	return ((uint32_t)freq | (uint32_t)chanFlags << 16);
}

/*
 * The fields of one parsed frame into a receive header hdr: flags, then
 * rate and signal with their present bits (low byte of the present
 * word) when the frame has them, and the channel: the frame's own, else
 * setChan (cywfmMonRtapChanWord() of the channel set).
 */
void
cywfmMonRtapFrame(uint8_t *hdr, const struct cywfmMonFrameInfo *fi,
    uint32_t setChan)
{

	hdr[CYWFM_MON_RTAP_FLAGS_OFF] = fi->fmt == CYWFM_MON_FMT_RXSTS ?
	    CYWFM_MON_RTAP_F_FCS : 0;
	hdr[CYWFM_MON_RTAP_RATE_OFF] = fi->rate;
	if (fi->rate != 0)
		hdr[4] |= CYWFM_MON_RTAP_RATE;
	else
		hdr[4] &= (uint8_t)~CYWFM_MON_RTAP_RATE;
	if (fi->chan != 0)
		setChan = cywfmMonRtapChanWord(fi->freq, fi->chanFlags);
	cywfmMonPutLe16(hdr + CYWFM_MON_RTAP_CHAN_OFF, (uint16_t)setChan);
	cywfmMonPutLe16(hdr + CYWFM_MON_RTAP_CHAN_OFF + 2,
	    (uint16_t)(setChan >> 16));
	if (fi->hasSignal) {
		hdr[CYWFM_MON_RTAP_SIG_OFF] = (uint8_t)fi->signal;
		hdr[4] |= CYWFM_MON_RTAP_SIGNAL;
	} else {
		hdr[CYWFM_MON_RTAP_SIG_OFF] = 0;
		hdr[4] &= (uint8_t)~CYWFM_MON_RTAP_SIGNAL;
	}
}
