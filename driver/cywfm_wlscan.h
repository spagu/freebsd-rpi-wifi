/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Scan results and the channel list for net80211, with no kernel
 * dependencies, compiled into the kernel module and into the host tests
 * (tests/test_wlscan.c).
 *
 * Scan result: the data of an ESCAN_RESULT event (cywfm_event.h), all
 * little endian:
 *
 *   fixed part, 12 bytes
 *     0-3  buffer length: these 12 bytes plus the BSS descriptions
 *     4-7  version        8-9  sync ID of the request
 *     10-11 number of BSS descriptions: 1, or 0 in the event that ends
 *           the scan
 *   BSS description, version 109
 *     0-3 version, 4-7 length, 8-13 BSSID, 14-15 beacon interval,
 *     16-17 capability, 18 SSID length, 19-50 SSID, 52-55 rate count,
 *     56-71 rates, 72-73 chanspec, 74-75 ATIM window, 76 DTIM period,
 *     78-79 RSSI (dBm), 80 noise (dBm), 88 control channel,
 *     116-117 offset of the information elements, 120-123 their length
 *
 * cywfmWlEscan() checks every field it uses against the record: these
 * are bytes from the air, relayed by the firmware.  cywfmWlFrame()
 * turns a checked record into the 802.11 probe response that net80211
 * parses (ieee80211_parse_beacon()): SSID, rates and channel from the
 * record, then the information elements of the record except those
 * four, each element only if it fits and is at least as long as
 * net80211 reads.  A record whose elements run past their end is
 * refused.
 *
 * Channel list: the answer to GET_VALID_CHANNELS, a 32-bit count and
 * that many 32-bit channel numbers.
 *
 * The layout is the one OpenBSD bwfm(4) and Linux brcmfmac use; this
 * code is written from that description.
 */

#ifndef _CYWFM_WLSCAN_H_
#define	_CYWFM_WLSCAN_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_WL_ADDR_LEN	6
#define	CYWFM_WL_SSID_MAX	32
#define	CYWFM_WL_RATES_MAX	15	/* net80211 IEEE80211_RATE_MAXSIZE */
#define	CYWFM_WL_RATES_FW	16	/* room for rates in the record */
#define	CYWFM_WL_ESCAN_FIXED	12
#define	CYWFM_WL_BSS_VERSION	109
#define	CYWFM_WL_BSS_FIXED	124	/* fields up to the element length */
#define	CYWFM_WL_HDR_LEN	24	/* 802.11 management header */
#define	CYWFM_WL_BODY_FIXED	12	/* time stamp, interval, capability */
/* Frame size: headers and the four built elements, plus the rest. */
#define	CYWFM_WL_FRAME_FIXED	(CYWFM_WL_HDR_LEN + CYWFM_WL_BODY_FIXED + \
				    2 + CYWFM_WL_SSID_MAX + 2 + 8 + 2 + 7 + 3)
#define	CYWFM_WL_FRAME_MAX	(CYWFM_WL_FRAME_FIXED + 2048)
#define	CYWFM_WL_CHAN_MAX	64	/* channels kept per band */
#define	CYWFM_WL_NOISE_DEFAULT	(-95)	/* dBm, when the firmware says 0 */
/*
 * Noise floors measured on the Pi 3 Model B are -92 dBm (-95 is the
 * default above); a floor above this (dBm) is not a measurement
 * (cywfmWlNoiseOdd()).
 */
#define	CYWFM_WL_NOISE_ODD_MIN	(-40)

enum cywfmWlBand {
	CYWFM_WL_BAND_2G = 0,
	CYWFM_WL_BAND_5G
};

enum cywfmWlResult {
	CYWFM_WL_OK = 0,
	CYWFM_WL_SHORT,		/* shorter than its fixed part */
	CYWFM_WL_BAD_LEN,	/* lengths inside do not add up */
	CYWFM_WL_BAD_VERSION,	/* BSS description not version 109 */
	CYWFM_WL_BAD_SSID,	/* SSID longer than 32 bytes */
	CYWFM_WL_BAD_RATES,	/* no rates, or more than the record holds */
	CYWFM_WL_BAD_CHAN,	/* control channel in no band */
	CYWFM_WL_BAD_IE,	/* an element runs past the end */
	CYWFM_WL_NO_ROOM,	/* does not fit the output buffer */
	CYWFM_WL_BAD_KEY,	/* key index or length wrong (cywfm_wlkey.c) */
	CYWFM_WL_UNSUPPORTED,	/* security the driver does not offer */
	CYWFM_WL_NO_IE,		/* RSN or WPA element not delivered yet */
	CYWFM_WL_PAIR_DIFF,	/* mixed: pairwise lists the firmware cannot give */
	CYWFM_WL_NO_SSID	/* AP start: SSID not set yet (empty) */
};

/* The firmware's status for "busy" (a scan is running or a join is). */
#define	CYWFM_WL_FW_BUSY	(-16)

/* A checked BSS description. */
struct cywfmWlBss {
	uint8_t		bssid[CYWFM_WL_ADDR_LEN];
	uint16_t	bintval;	/* TU */
	uint16_t	capinfo;
	uint8_t		ssidLen;
	uint8_t		ssid[CYWFM_WL_SSID_MAX];
	uint8_t		nRates;		/* at most CYWFM_WL_RATES_MAX */
	uint8_t		rates[CYWFM_WL_RATES_MAX];
	uint16_t	chanspec;
	uint8_t		chan;		/* control channel */
	enum cywfmWlBand band;
	int		rssi;		/* dBm */
	int		noise;		/* dBm, 0: not reported */
	size_t		ieOff;		/* elements, from the start of data */
	size_t		ieLen;
};

enum cywfmWlResult cywfmWlEscan(const uint8_t *data, size_t len,
	    uint16_t *syncId, uint16_t *bssCount, struct cywfmWlBss *bss);
enum cywfmWlResult cywfmWlFrame(const struct cywfmWlBss *bss,
	    const uint8_t *data, uint8_t *buf, size_t bufSize,
	    size_t *outLen);
void	cywfmWlSignal(int rssiDbm, int noiseDbm, int *rssi, int *nf);
bool	cywfmWlNoiseOdd(int noiseDbm);
bool	cywfmWlBandOf(unsigned chan, enum cywfmWlBand *band);
enum cywfmWlResult cywfmWlChanList(const uint8_t *buf, size_t len,
	    uint8_t *ch2g, size_t *n2g, uint8_t *ch5g, size_t *n5g);
void	cywfmWlChanDefault(uint8_t *ch2g, size_t *n2g, uint8_t *ch5g,
	    size_t *n5g);
const char *cywfmWlResultName(enum cywfmWlResult result);

/* True for the results a BSS start waits on, not a refusal: NO_IE and
 * NO_SSID (hostapd brings the vap up before it sets either). */
bool cywfmWlResultWaits(enum cywfmWlResult result);
bool	cywfmWlScanBusy(const uint8_t *req, size_t len, int32_t status);

/*
 * What ic_scan_curchan does with a scan net80211 asks for: send the escan,
 * the scan was sent already (the flag is taken), or cancel net80211's scan
 * because a firmware join runs (cywfm_scan.c).
 */
enum cywfmWlScanAct {
	CYWFM_WL_SCAN_SEND = 0,
	CYWFM_WL_SCAN_SENT,
	CYWFM_WL_SCAN_CANCEL
};
enum cywfmWlScanAct cywfmWlScanGo(bool joining, uint32_t busyOwner);

#endif /* _CYWFM_WLSCAN_H_ */
