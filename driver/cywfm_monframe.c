/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor vap M4 (T64d): parse and count the 802.11 frames the firmware
 * hands over after SET_MONITOR, in either format; see cywfm_monframe.h.
 * Fields are read byte by byte, so neither byte order nor alignment
 * matters.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_monframe.h"

#define	CYWFM_MONF_FC_TODS	0x01
#define	CYWFM_MONF_FC_FROMDS	0x02
#define	CYWFM_MONF_SUB_BEACON	8
#define	CYWFM_MONF_SUB_CTS	12
#define	CYWFM_MONF_SUB_ACK	13
#define	CYWFM_MONF_QOS		0x08	/* data subtype bit */
#define	CYWFM_MONF_BEACON_IES	36	/* header 24, fixed fields 12 */
#define	CYWFM_MONF_IE_DS	3	/* DS Parameter Set */

/* The least header of a frame of this type and subtype (IEEE 802.11). */
static size_t
cywfmMonFrameHdrLen(uint8_t type, uint8_t subtype, uint8_t fcFlags)
{
	size_t n;

	switch (type) {
	case CYWFM_MONF_MGMT:
		return (CYWFM_MONF_HDR_MGMT);
	case CYWFM_MONF_CTRL:
		return (subtype == CYWFM_MONF_SUB_CTS ||
		    subtype == CYWFM_MONF_SUB_ACK ? CYWFM_MONF_HDR_CTL_SHORT :
		    CYWFM_MONF_HDR_CTL);
	case CYWFM_MONF_DATA:
		n = CYWFM_MONF_HDR_MGMT;
		if ((fcFlags & (CYWFM_MONF_FC_TODS | CYWFM_MONF_FC_FROMDS)) ==
		    (CYWFM_MONF_FC_TODS | CYWFM_MONF_FC_FROMDS))
			n += CYWFM_MONF_ADDR4_LEN;
		if ((subtype & CYWFM_MONF_QOS) != 0)
			n += CYWFM_MONF_QOS_LEN;
		return (n);
	default:
		return (CYWFM_MONF_FC_LEN);	/* extension */
	}
}

/*
 * The 802.11 frame in a data channel payload of len bytes (BCDC header
 * first) in format fmt (cywfm_chip.h).  On CYWFM_MONF_OK *fi says where
 * it lies and what it is.
 */
enum cywfmMonFrameResult
cywfmMonFrameParse(const uint8_t *buf, size_t len, uint8_t fmt,
    struct cywfmMonFrameInfo *fi)
{
	enum cywfmMonFrameResult res;
	size_t off, n;
	int v;

	memset(fi, 0, sizeof(*fi));
	fi->fmt = fmt;
	if (len < CYWFM_BDC_LEN)
		return (CYWFM_MONF_SHORT);
	if (buf[0] >> 4 != CYWFM_BDC_VER)
		return (CYWFM_MONF_NOT_BCDC);
	off = CYWFM_BDC_LEN + (size_t)buf[3] * 4;
	if (off > len)
		return (CYWFM_MONF_BAD_OFFSET);
	if (fmt == CYWFM_MON_FMT_RXSTS) {
		res = cywfmMonHdrParse(buf + off, len - off, fi);
		if (res != CYWFM_MONF_OK)
			return (res);
		off += CYWFM_MONH_LEN;
	}
	n = len - off;
	if (n == 0)
		return (CYWFM_MONF_EMPTY);
	if (n > CYWFM_MONF_MAX)
		return (CYWFM_MONF_LONG);
	if ((buf[off] & 0x03) != 0)
		return (CYWFM_MONF_BAD_VERSION);
	fi->off = off;
	fi->len = n;
	fi->type = (buf[off] >> 2) & 0x03;
	fi->subtype = buf[off] >> 4;
	fi->fcFlags = n > 1 ? buf[off + 1] : 0;
	fi->hdrLen = cywfmMonFrameHdrLen(fi->type, fi->subtype, fi->fcFlags);
	if (n < fi->hdrLen)
		return (CYWFM_MONF_TRUNC);
	/* RXSTS: the frame as received, its FCS right (run mon3). */
	if (fmt == CYWFM_MON_FMT_RXSTS) {
		fi->outLen = n;
		return (CYWFM_MONF_OK);
	}
	/* A frame too short for its header and an FCS has none to strip. */
	fi->outLen = n >= fi->hdrLen + CYWFM_MONF_FCS_LEN ?
	    n - CYWFM_MONF_FCS_LEN : n;
	if (n >= 4) {
		/* Bytes 2-3: an int16 the firmware wrote, little endian. */
		v = buf[off + 2] | buf[off + 3] << 8;
		if (v >= 0x8000)
			v -= 0x10000;
		if (v >= CYWFM_MONF_SIG_MIN && v <= CYWFM_MONF_SIG_MAX) {
			fi->hasSignal = true;
			fi->signal = (int8_t)v;
		}
	}
	return (CYWFM_MONF_OK);
}

const char *
cywfmMonFrameResultName(enum cywfmMonFrameResult res)
{
	static const char *const names[CYWFM_MONF_NRESULTS] = {
		"ok", "shorter than the BCDC header", "BCDC version not 2",
		"data offset past the payload", "no frame after the headers",
		"frame above 11454 bytes", "802.11 protocol version not 0",
		"shorter than the header of its type",
		"shorter than the receive status header",
		"receive status length not the frame's"
	};

	return ((unsigned)res < CYWFM_MONF_NRESULTS ? names[res] :
	    "unknown result");
}

/*
 * The channel of the DS Parameter Set element of a beacon of len bytes
 * (frame control first), 0 when it has none.  A trailing FCS is walked
 * like an element and ends the walk when it does not fit.
 */
unsigned int
cywfmMonBeaconChan(const uint8_t *frame, size_t len)
{
	size_t i;

	for (i = CYWFM_MONF_BEACON_IES; i + 2 <= len; i += 2 +
	    (size_t)frame[i + 1]) {
		if (i + 2 + frame[i + 1] > len)
			break;
		if (frame[i] == CYWFM_MONF_IE_DS && frame[i + 1] == 1)
			return (frame[i + 2]);
	}
	return (0);
}

/*
 * Count a frame of result res; for an OK frame fi and frame (its frame
 * control first) give the layout facts the board session reads, and
 * curChan the channel net80211 set (0: unknown).
 */
void
cywfmMonFrameCount(struct cywfmMonVapStats *st, enum cywfmMonFrameResult res,
    const struct cywfmMonFrameInfo *fi, const uint8_t *frame,
    unsigned int curChan)
{
	static const uint8_t bcast[6] = {
		0xff, 0xff, 0xff, 0xff, 0xff, 0xff
	};
	unsigned int chan;

	if ((unsigned)res >= CYWFM_MONF_NRESULTS)
		return;
	st->results[res]++;
	if (res != CYWFM_MONF_OK)
		return;
	st->types[fi->type]++;
	st->bytes += fi->len;
	if (fi->len > st->lenMax)
		st->lenMax = (unsigned int)fi->len;
	if (fi->hasSignal)
		st->signal++;
	else
		st->noSignal++;
	if (fi->hdrErr)
		st->hdrErr++;
	if (fi->chan != 0 && curChan != 0 && fi->chan != curChan)
		st->hdrChanOther++;
	if (fi->type == CYWFM_MONF_CTRL && (fi->subtype == CYWFM_MONF_SUB_CTS ||
	    fi->subtype == CYWFM_MONF_SUB_ACK)) {
		if (fi->len == 10)
			st->ctl10++;
		else if (fi->len == 14)
			st->ctl14++;
	}
	if (fi->type != CYWFM_MONF_MGMT || fi->subtype != CYWFM_MONF_SUB_BEACON)
		return;
	/* Address 1 after frame control and the 2 duration bytes. */
	if (memcmp(frame + 4, bcast, sizeof(bcast)) == 0)
		st->beaconBcast++;
	else
		st->beaconOdd++;
	chan = cywfmMonBeaconChan(frame, fi->len);
	if (chan != 0 && curChan != 0) {
		if (chan == curChan)
			st->chanSame++;
		else
			st->chanOther++;
	}
}

/*
 * BARE: write 0 over bytes 2-3 of a parsed frame (frame control first),
 * signal or not: the firmware wrote them over the duration on every
 * frame of zm1, and the duration is gone (docs/monitor-mode.md 8.3).
 * RXSTS frames keep their duration.
 */
void
cywfmMonFrameScrub(uint8_t *frame, const struct cywfmMonFrameInfo *fi)
{

	if (fi->fmt != CYWFM_MON_FMT_BARE || fi->outLen < CYWFM_MONF_SCRUB_LEN)
		return;
	frame[2] = 0;
	frame[3] = 0;
}

/*
 * Should a payload the probe classified as cls (header check result
 * res) go to the monitor vap?  Frames that are not 802.3 for this
 * station: a destination that is not ours, or a length that 802.3
 * refuses (an ACK without FCS is 10 bytes, a long A-MSDU above 1518).
 */
bool
cywfmMonToVap(enum cywfmMonClass cls, enum cywfmDataResult res)
{

	if (cls == CYWFM_MON_NOT_OURS)
		return (true);
	return (cls == CYWFM_MON_REFUSED &&
	    (res == CYWFM_DATA_SHORT || res == CYWFM_DATA_LONG));
}

/* hw.cywfm.monitor: 0 off, else the SET_MONITOR word (1 or 3). */
bool
cywfmMonModeOk(int mode)
{

	return (mode != 0 && cywfmMonValueOk(mode));
}
