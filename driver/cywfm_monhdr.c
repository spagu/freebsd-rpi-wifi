/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor vap: the 64-byte receive status header the CYW43455 firmware
 * puts before each frame after SET_MONITOR (format RXSTS, cywfm_chip.h).
 * Kernel-independent, host-tested in tests/test_monframe.c.
 *
 * Fields, little endian, no padding between them.  The offsets are
 * measured: run mon3 on the Pi 4 (captures p2.ch11 and p2.ch36, 3023
 * frames), checked frame by frame.  The
 * names are those of the Broadcom DHD per-packet monitor status
 * wl_rxsts_t (bcmdhd include/monitor.h), whose field order this header
 * follows when packed; that file was found by search and not read, so
 * only the fields below are used, each confirmed by the captures:
 *
 *   0  u32  error word            0 on every frame measured
 *   4  u32  PHY type              4 on every frame measured
 *   8  u16  chanspec              0x100b at channel 11, 0xd024 at 36
 *  10  u16  rate, 500 kbit/s      2, 12, 24, 48; 0 for HT frames
 *  12  u8   MCS, 13 u8 HT flags   not used
 *  14  u32  antenna               not used
 *  18  u32  length                frame + 2 when the 802.11 header
 *                                 length is a multiple of 4, else the
 *                                 frame: 3023 of 3023 frames
 *  22  u32  time stamp, us        not used
 *  30  s32  signal, dBm           -89 to -16, 0 on 6 of 3023 frames
 *  34  s32  noise                 0 on every frame measured
 *  58  u16  20 on every frame measured (a width in MHz?); not used
 *  64       frame control of the 802.11 frame, on every frame
 *
 * Linux brcmfmac (drivers/net/wireless/broadcom/brcm80211/brcmfmac,
 * master of 2026-11-30) knows three cases in brcmf_netif_mon_rx()
 * (core.c:434-480): a radiotap header from the firmware (capability
 * "rtap", feature.c:42-43); a hardware receive header, struct
 * wlc_d11rxhdr of 48 bytes (core.c:41-66), then 2 pad bytes when
 * RxStatus1 bit 2 is set and 6 PHY bytes (core.c:37-39, 446-451),
 * chosen only by the firmware ID of two PCIe chips (feature.c:98-107);
 * else the frame with its last 4 bytes cut.  The 43455's header fits
 * none: the frame starts at byte 64 on every frame, not 54 or 56, and
 * bit 2 of bytes 16-17 is 0 on all of them.  The BCM43430's bare frame
 * is the third case, except for the signal over bytes 2-3, which
 * brcmfmac does not read.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_bcdc.h"
#include "cywfm_monframe.h"
#include "cywfm_wlchan.h"

#define	CYWFM_MONH_ERR		0
#define	CYWFM_MONH_CHANSPEC	8
#define	CYWFM_MONH_RATE		10
#define	CYWFM_MONH_FRAMELEN	18
#define	CYWFM_MONH_SIGNAL	30
#define	CYWFM_MONH_PAD		2	/* length beyond the frame, at most */

/* Centre frequency in MHz of a 20 MHz channel (IEEE 802.11 numbering). */
uint16_t
cywfmMonChanFreq(unsigned int chan, bool band5)
{

	if (band5)
		return ((uint16_t)(5000 + 5 * chan));
	if (chan == 14)
		return (2484);
	return ((uint16_t)(2407 + 5 * chan));
}

/* CCK rates in 500 kbit/s: 1, 2, 5.5 and 11 Mbit/s. */
static bool
cywfmMonRateCck(uint8_t rate)
{

	return (rate == 2 || rate == 4 || rate == 11 || rate == 22);
}

/*
 * The status header at hdr, len bytes from it to the end of the payload
 * (header and frame).  Fills the header fields of *fi; CYWFM_MONF_OK
 * when the frame after it can be parsed.
 */
enum cywfmMonFrameResult
cywfmMonHdrParse(const uint8_t *hdr, size_t len, struct cywfmMonFrameInfo *fi)
{
	enum cywfmWlBand band;
	uint32_t flen, v;
	unsigned int chan;
	int32_t sig;
	size_t frame;

	if (len < CYWFM_MONH_LEN)
		return (CYWFM_MONF_HDR_SHORT);
	frame = len - CYWFM_MONH_LEN;
	flen = cywfmBcdcGetLe32(hdr + CYWFM_MONH_FRAMELEN);
	if (flen < frame || flen > frame + CYWFM_MONH_PAD)
		return (CYWFM_MONF_HDR_LEN);
	fi->hdrErr = cywfmBcdcGetLe32(hdr + CYWFM_MONH_ERR) != 0;
	sig = (int32_t)cywfmBcdcGetLe32(hdr + CYWFM_MONH_SIGNAL);
	if (sig >= CYWFM_MONF_SIG_MIN && sig <= CYWFM_MONF_SIG_MAX) {
		fi->hasSignal = true;
		fi->signal = (int8_t)sig;
	}
	v = (uint32_t)hdr[CYWFM_MONH_RATE] |
	    (uint32_t)hdr[CYWFM_MONH_RATE + 1] << 8;
	fi->rate = v <= 0xff ? (uint8_t)v : 0;
	v = (uint32_t)hdr[CYWFM_MONH_CHANSPEC] |
	    (uint32_t)hdr[CYWFM_MONH_CHANSPEC + 1] << 8;
	if (cywfmWlChanspecChan(v, &chan, &band) == CYWFM_WL_OK) {
		fi->chan = chan;
		fi->freq = cywfmMonChanFreq(chan, band == CYWFM_WL_BAND_5G);
		if (band == CYWFM_WL_BAND_5G)
			fi->chanFlags = CYWFM_MON_RTAP_CH_5GHZ |
			    CYWFM_MON_RTAP_CH_OFDM;
		else
			fi->chanFlags = CYWFM_MON_RTAP_CH_2GHZ |
			    (cywfmMonRateCck(fi->rate) ?
			    CYWFM_MON_RTAP_CH_CCK : CYWFM_MON_RTAP_CH_OFDM);
	}
	return (CYWFM_MONF_OK);
}

/* hw.cywfm.mon.format */
const char *
cywfmMonFmtName(uint8_t fmt)
{

	switch (fmt) {
	case CYWFM_MON_FMT_BARE:
		return ("bare frame, signal in bytes 2-3");
	case CYWFM_MON_FMT_RXSTS:
		return ("64-byte receive status header");
	default:
		return ("unknown");
	}
}
