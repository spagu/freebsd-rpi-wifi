/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Scan result and channel list codec; see cywfm_wlscan.h for the
 * layout.  Fields are read byte by byte, so the code does not depend on
 * the host's byte order or on the alignment of the buffer.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlscan.h"
#include "cywfm_wlchan.h"

#define	NITEMS(a)	(sizeof(a) / sizeof((a)[0]))

/* 802.11 element IDs this file builds or checks. */
#define	EID_SSID	0
#define	EID_RATES	1
#define	EID_DS		3
#define	EID_XRATES	50
#define	FC0_PROBE_RESP	0x50	/* management, probe response */
#define	RATES_IN_IE	8	/* rates element; the rest in xrates */

/*
 * Shortest body net80211 reads from these elements; a shorter one is
 * left out of the frame.
 */
static const struct {
	uint8_t		id;
	uint8_t		minLen;
} ieMin[] = {
	{ 2, 5 },	/* FH parameters */
	{ 5, 4 },	/* TIM */
	{ 7, 3 },	/* country */
	{ 37, 3 },	/* channel switch announcement */
	{ 40, 6 },	/* quiet */
	{ 42, 1 },	/* ERP */
	{ 45, 26 },	/* HT capabilities */
	{ 48, 2 },	/* RSN */
	{ 61, 22 },	/* HT information */
	{ 113, 7 },	/* mesh configuration */
	{ 191, 12 },	/* VHT capabilities */
	{ 192, 5 },	/* VHT operation */
	{ 221, 4 },	/* vendor: OUI and type */
};

/* Fallback channel lists: the 20 MHz channels of bwfm(4). */
static const uint8_t chan2gDefault[] = {
	1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13
};
static const uint8_t chan5gDefault[] = {
	36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120, 124,
	128, 132, 136, 140, 144, 149, 153, 157, 161, 165
};

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

/* The band of a 20 MHz channel number; false for none. */
bool
cywfmWlBandOf(unsigned chan, enum cywfmWlBand *band)
{

	if (chan >= 1 && chan <= 14) {
		*band = CYWFM_WL_BAND_2G;
		return (true);
	}
	if (chan >= 32 && chan <= 196) {
		*band = CYWFM_WL_BAND_5G;
		return (true);
	}
	return (false);
}

/*
 * Decode the data of an ESCAN_RESULT event, len bytes.  *bssCount is
 * the number of BSS descriptions: 0 in the event that ends the scan,
 * else 1 and *bss gets the checked fields of the description.
 */
enum cywfmWlResult
cywfmWlEscan(const uint8_t *data, size_t len, uint16_t *syncId,
    uint16_t *bssCount, struct cywfmWlBss *bss)
{
	const uint8_t *bi;
	uint32_t bufLen, biLen, ieOff, ieLen, nRates;
	unsigned ctl;
	enum cywfmWlBand csBand;

	if (len < CYWFM_WL_ESCAN_FIXED)
		return (CYWFM_WL_SHORT);
	bufLen = getLe32(data);
	*syncId = getLe16(data + 8);
	*bssCount = getLe16(data + 10);
	if (bufLen < CYWFM_WL_ESCAN_FIXED || bufLen > len)
		return (CYWFM_WL_BAD_LEN);
	if (*bssCount == 0)
		return (CYWFM_WL_OK);
	/* One description per event, filling the rest of the buffer. */
	if (*bssCount != 1)
		return (CYWFM_WL_BAD_LEN);
	if (bufLen < CYWFM_WL_ESCAN_FIXED + CYWFM_WL_BSS_FIXED)
		return (CYWFM_WL_SHORT);
	bi = data + CYWFM_WL_ESCAN_FIXED;
	biLen = getLe32(bi + 4);
	if (biLen != bufLen - CYWFM_WL_ESCAN_FIXED)
		return (CYWFM_WL_BAD_LEN);
	if (getLe32(bi) != CYWFM_WL_BSS_VERSION)
		return (CYWFM_WL_BAD_VERSION);
	ieOff = getLe16(bi + 116);
	ieLen = getLe32(bi + 120);
	if (ieOff < CYWFM_WL_BSS_FIXED || ieOff > biLen ||
	    ieLen > biLen - ieOff)
		return (CYWFM_WL_BAD_LEN);
	if (bi[18] > CYWFM_WL_SSID_MAX)
		return (CYWFM_WL_BAD_SSID);
	nRates = getLe32(bi + 52);
	if (nRates == 0 || nRates > CYWFM_WL_RATES_FW)
		return (CYWFM_WL_BAD_RATES);
	/*
	 * Offset 88 is 0 for a BSS without HT elements (measured: TKIP and
	 * WEP networks, logs pi5-ap3-b1c and pi5-ap3-b2c); the control
	 * channel then comes from the chanspec, as Linux brcmfmac does
	 * (read in source: cfg80211.c:3412, brcmf_inform_single_bss).
	 */
	ctl = bi[88];
	if (ctl == 0 && cywfmWlChanspecChan(getLe16(bi + 72), &ctl,
	    &csBand) != CYWFM_WL_OK)
		return (CYWFM_WL_BAD_CHAN);
	if (!cywfmWlBandOf(ctl, &bss->band))
		return (CYWFM_WL_BAD_CHAN);

	memcpy(bss->bssid, bi + 8, CYWFM_WL_ADDR_LEN);
	bss->bintval = getLe16(bi + 14);
	bss->capinfo = getLe16(bi + 16);
	bss->ssidLen = bi[18];
	memcpy(bss->ssid, bi + 19, CYWFM_WL_SSID_MAX);
	/* net80211 keeps at most 15 rates: the lowest ones come first. */
	bss->nRates = (uint8_t)(nRates < CYWFM_WL_RATES_MAX ? nRates :
	    CYWFM_WL_RATES_MAX);
	memcpy(bss->rates, bi + 56, bss->nRates);
	bss->chanspec = getLe16(bi + 72);
	bss->rssi = (int16_t)getLe16(bi + 78);
	bss->noise = (int8_t)bi[80];
	bss->chan = (uint8_t)ctl;
	bss->ieOff = CYWFM_WL_ESCAN_FIXED + ieOff;
	bss->ieLen = ieLen;
	return (CYWFM_WL_OK);
}

/* Whether an element of the record goes into the frame. */
static bool
cywfmWlKeepIe(uint8_t id, uint8_t len)
{
	size_t i;

	if (id == EID_SSID || id == EID_RATES || id == EID_DS ||
	    id == EID_XRATES)
		return (false);		/* built from the record */
	for (i = 0; i < NITEMS(ieMin); i++) {
		if (ieMin[i].id == id)
			return (len >= ieMin[i].minLen);
	}
	return (true);
}

static uint8_t *
cywfmWlPutIe(uint8_t *p, uint8_t id, const uint8_t *body, uint8_t len)
{

	p[0] = id;
	p[1] = len;
	memcpy(p + 2, body, len);
	return (p + 2 + len);
}

/*
 * Build the probe response of a checked record into buf.  data is the
 * event data the record was decoded from.  The 802.11 header carries
 * the BSSID as transmitter and BSSID; time stamp and sequence number
 * are zero, which net80211 does not use for a scan entry.
 */
enum cywfmWlResult
cywfmWlFrame(const struct cywfmWlBss *bss, const uint8_t *data,
    uint8_t *buf, size_t bufSize, size_t *outLen)
{
	const uint8_t *ie, *end;
	uint8_t *p;
	uint8_t ch = bss->chan;

	if (bufSize < CYWFM_WL_FRAME_FIXED + bss->ieLen)
		return (CYWFM_WL_NO_ROOM);
	memset(buf, 0, CYWFM_WL_HDR_LEN + CYWFM_WL_BODY_FIXED);
	buf[0] = FC0_PROBE_RESP;
	memset(buf + 4, 0xff, CYWFM_WL_ADDR_LEN);		/* receiver */
	memcpy(buf + 10, bss->bssid, CYWFM_WL_ADDR_LEN);	/* sender */
	memcpy(buf + 16, bss->bssid, CYWFM_WL_ADDR_LEN);	/* BSSID */
	p = buf + CYWFM_WL_HDR_LEN + 8;			/* after time stamp */
	p[0] = (uint8_t)bss->bintval;
	p[1] = (uint8_t)(bss->bintval >> 8);
	p[2] = (uint8_t)bss->capinfo;
	p[3] = (uint8_t)(bss->capinfo >> 8);
	p += 4;
	p = cywfmWlPutIe(p, EID_SSID, bss->ssid, bss->ssidLen);
	p = cywfmWlPutIe(p, EID_RATES, bss->rates, bss->nRates < RATES_IN_IE ?
	    bss->nRates : RATES_IN_IE);
	if (bss->nRates > RATES_IN_IE)
		p = cywfmWlPutIe(p, EID_XRATES, bss->rates + RATES_IN_IE,
		    bss->nRates - RATES_IN_IE);
	p = cywfmWlPutIe(p, EID_DS, &ch, 1);

	ie = data + bss->ieOff;
	end = ie + bss->ieLen;
	/* One byte left over is padding, as net80211 also takes it. */
	while (end - ie > 1) {
		if (ie[1] > end - ie - 2)
			return (CYWFM_WL_BAD_IE);
		if (cywfmWlKeepIe(ie[0], ie[1]))
			p = cywfmWlPutIe(p, ie[0], ie + 2, ie[1]);
		ie += 2 + ie[1];
	}
	*outLen = (size_t)(p - buf);
	return (CYWFM_WL_OK);
}

/*
 * Signal for net80211: *rssi in 0.5 dB steps above the noise floor
 * (what ifconfig shows as rssi / 2 + noise), *nf the noise floor in
 * dBm.  A noise of 0 means the firmware did not measure it.
 */
void
cywfmWlSignal(int rssiDbm, int noiseDbm, int *rssi, int *nf)
{
	int v;

	*nf = noiseDbm < 0 ? noiseDbm : CYWFM_WL_NOISE_DEFAULT;
	v = 2 * (rssiDbm - *nf);
	*rssi = v < 0 ? 0 : v > 127 ? 127 : v;
}

/*
 * Whether a noise floor of a scan record is no measurement: 0 means
 * not reported and is fine; above CYWFM_WL_NOISE_ODD_MIN (-40 dBm, far
 * above any noise floor of the radio, which sits near -90) it is
 * counted (hw.cywfm.scan_noise_odd).  The value itself goes to net80211
 * unchanged.
 */
bool
cywfmWlNoiseOdd(int noiseDbm)
{

	return (noiseDbm != 0 && noiseDbm > CYWFM_WL_NOISE_ODD_MIN);
}

static void
cywfmWlChanAdd(uint8_t *list, size_t *n, uint8_t chan)
{
	size_t i;

	for (i = 0; i < *n; i++) {
		if (list[i] == chan)
			return;
	}
	if (*n < CYWFM_WL_CHAN_MAX)
		list[(*n)++] = chan;
}

/*
 * Split the answer to GET_VALID_CHANNELS (len bytes) into the 2.4 GHz
 * and the 5 GHz channels, each list without repeats and at most
 * CYWFM_WL_CHAN_MAX long; numbers in no band are skipped.  An answer
 * with no usable channel is refused.
 */
enum cywfmWlResult
cywfmWlChanList(const uint8_t *buf, size_t len, uint8_t *ch2g, size_t *n2g,
    uint8_t *ch5g, size_t *n5g)
{
	enum cywfmWlBand band;
	uint32_t count, chan, i;

	*n2g = *n5g = 0;
	if (len < 4)
		return (CYWFM_WL_SHORT);
	count = getLe32(buf);
	if (count > (len - 4) / 4)
		return (CYWFM_WL_BAD_LEN);
	for (i = 0; i < count; i++) {
		chan = getLe32(buf + 4 + 4 * i);
		if (!cywfmWlBandOf(chan, &band))
			continue;
		if (band == CYWFM_WL_BAND_2G)
			cywfmWlChanAdd(ch2g, n2g, (uint8_t)chan);
		else
			cywfmWlChanAdd(ch5g, n5g, (uint8_t)chan);
	}
	return (*n2g + *n5g > 0 ? CYWFM_WL_OK : CYWFM_WL_BAD_CHAN);
}

/* The fixed lists, when the firmware does not give its own. */
void
cywfmWlChanDefault(uint8_t *ch2g, size_t *n2g, uint8_t *ch5g, size_t *n5g)
{

	memcpy(ch2g, chan2gDefault, sizeof(chan2gDefault));
	*n2g = NITEMS(chan2gDefault);
	memcpy(ch5g, chan5gDefault, sizeof(chan5gDefault));
	*n5g = NITEMS(chan5gDefault);
}

const char *
cywfmWlResultName(enum cywfmWlResult result)
{

	switch (result) {
	case CYWFM_WL_OK:
		return ("ok");
	case CYWFM_WL_SHORT:
		return ("too short");
	case CYWFM_WL_BAD_LEN:
		return ("lengths do not add up");
	case CYWFM_WL_BAD_VERSION:
		return ("BSS description not version 109");
	case CYWFM_WL_BAD_SSID:
		return ("SSID too long");
	case CYWFM_WL_BAD_RATES:
		return ("rate set empty or too long");
	case CYWFM_WL_BAD_CHAN:
		return ("no channel");
	case CYWFM_WL_BAD_IE:
		return ("element past the end");
	case CYWFM_WL_NO_ROOM:
		return ("no room");
	case CYWFM_WL_BAD_KEY:
		return ("key index or length wrong");
	case CYWFM_WL_UNSUPPORTED:
		return ("security not supported");
	case CYWFM_WL_NO_IE:
		return ("element not delivered yet");
	case CYWFM_WL_NO_SSID:
		return ("SSID not set yet");
	case CYWFM_WL_PAIR_DIFF:
		return ("pairwise ciphers of the WPA and RSN elements differ "
		    "or list two");
	default:
		return ("unknown result");
	}
}

/* A start that waits for hostapd, no refusal. */
bool
cywfmWlResultWaits(enum cywfmWlResult result)
{

	return (result == CYWFM_WL_NO_IE || result == CYWFM_WL_NO_SSID);
}

/*
 * Is this firmware answer the normal "busy" to a scan request?  req is
 * the request of a variable command (name, NUL, value), len its length,
 * status the firmware's status.  True only for the variable "escan"
 * answered with CYWFM_WL_FW_BUSY.  While a join runs the supplicant asks
 * for scans and the firmware refuses each; that is not a fault.
 */
bool
cywfmWlScanBusy(const uint8_t *req, size_t len, int32_t status)
{
	static const char name[] = "escan";

	if (status != CYWFM_WL_FW_BUSY || req == NULL || len < sizeof(name))
		return (false);
	return (memcmp(req, name, sizeof(name)) == 0);
}

/*
 * A join runs: no escan goes out, whatever the flag says (a taken flag
 * then is a state that should not exist; the scan is cancelled all the
 * same).  Else a taken flag means this scan went out already.
 */
enum cywfmWlScanAct
cywfmWlScanGo(bool joining, uint32_t busyOwner)
{

	if (joining)
		return (CYWFM_WL_SCAN_CANCEL);
	return (busyOwner != 0 ? CYWFM_WL_SCAN_SENT : CYWFM_WL_SCAN_SEND);
}
