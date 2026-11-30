/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * SDPCM frame codec; see cywfm_sdpcm.h for the layout.  Fields are read
 * and written byte by byte, so the code does not depend on the host's
 * byte order or on the alignment of the buffer.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_sdpcm.h"

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | (p[1] << 8)));
}

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

/*
 * Decode and check both headers at the start of buf (bufLen bytes, at
 * least the two headers).  Checks only what the headers say about
 * themselves; whether the whole frame is in the buffer is
 * cywfmSdpcmPayload's question, because the receive path reads the
 * headers before the rest.  hdr is filled only on CYWFM_SDPCM_OK.
 */
enum cywfmSdpcmResult
cywfmSdpcmParse(const uint8_t *buf, size_t bufLen, size_t maxFrame,
    struct cywfmSdpcmHdr *hdr)
{
	const uint8_t *sw = buf + CYWFM_SDPCM_HW_LEN;
	uint16_t len, check;

	if (bufLen < CYWFM_SDPCM_HDR_LEN)
		return (CYWFM_SDPCM_TRUNCATED);
	len = getLe16(buf);
	check = getLe16(buf + 2);
	if (len == 0 && check == 0)
		return (CYWFM_SDPCM_EMPTY);
	if ((uint16_t)(len ^ check) != 0xffff)
		return (CYWFM_SDPCM_BAD_CHECK);
	if (len < CYWFM_SDPCM_HDR_LEN)
		return (CYWFM_SDPCM_SHORT);
	if (len > maxFrame)
		return (CYWFM_SDPCM_LONG);
	if (sw[3] < CYWFM_SDPCM_HDR_LEN || sw[3] > len)
		return (CYWFM_SDPCM_BAD_OFFSET);
	hdr->len = len;
	hdr->seq = sw[0];
	hdr->chan = sw[1] & CYWFM_SDPCM_CHAN_MASK;
	hdr->glomDesc = (sw[1] & CYWFM_SDPCM_GLOM_DESC) != 0;
	hdr->nextLen = sw[2];
	hdr->dataOff = sw[3];
	hdr->fcMask = sw[4];
	hdr->window = sw[5];
	return (CYWFM_SDPCM_OK);
}

/*
 * Whether a parsed frame keeps to the limit of its channel: a control
 * frame up to CYWFM_SDPCM_CTL_MAX_FRAME (long firmware answers), every
 * other frame up to CYWFM_SDPCM_MAX_FRAME.  The receive path parses
 * with the larger limit, then refuses by channel.
 */
enum cywfmSdpcmResult
cywfmSdpcmChanFits(const struct cywfmSdpcmHdr *hdr)
{
	size_t limit;

	limit = hdr->chan == CYWFM_SDPCM_CHAN_CONTROL ?
	    CYWFM_SDPCM_CTL_MAX_FRAME : CYWFM_SDPCM_MAX_FRAME;
	return (hdr->len > limit ? CYWFM_SDPCM_LONG : CYWFM_SDPCM_OK);
}

/*
 * Where the payload of a parsed frame lies, once bufLen bytes of it are
 * in the buffer.  The payload may be empty (a frame that only carries a
 * new credit window).
 */
enum cywfmSdpcmResult
cywfmSdpcmPayload(const struct cywfmSdpcmHdr *hdr, size_t bufLen,
    size_t *off, size_t *len)
{

	if (bufLen < hdr->len)
		return (CYWFM_SDPCM_TRUNCATED);
	*off = hdr->dataOff;
	*len = (size_t)hdr->len - hdr->dataOff;
	return (CYWFM_SDPCM_OK);
}

/*
 * Write a frame into buf: both headers, data offset right after them,
 * then the payload.  The reserved bytes and the fields only the chip
 * sets are zero.  A payload already in place, right after the headers,
 * is left where it is (the data path builds its frames that way).
 */
enum cywfmSdpcmResult
cywfmSdpcmBuild(uint8_t *buf, size_t bufSize, uint8_t seq, uint8_t chan,
    const uint8_t *payload, size_t payloadLen, size_t *frameLen)
{
	size_t len;

	if (payloadLen > CYWFM_SDPCM_MAX_FRAME - CYWFM_SDPCM_HDR_LEN)
		return (CYWFM_SDPCM_LONG);
	len = CYWFM_SDPCM_HDR_LEN + payloadLen;
	if (len > bufSize)
		return (CYWFM_SDPCM_NO_ROOM);
	memset(buf, 0, CYWFM_SDPCM_HDR_LEN);
	putLe16(buf, (uint16_t)len);
	putLe16(buf + 2, (uint16_t)~len);
	buf[CYWFM_SDPCM_HW_LEN + 0] = seq;
	buf[CYWFM_SDPCM_HW_LEN + 1] = chan & CYWFM_SDPCM_CHAN_MASK;
	buf[CYWFM_SDPCM_HW_LEN + 3] = CYWFM_SDPCM_HDR_LEN;
	if (payloadLen > 0 && payload != buf + CYWFM_SDPCM_HDR_LEN)
		memcpy(buf + CYWFM_SDPCM_HDR_LEN, payload, payloadLen);
	*frameLen = len;
	return (CYWFM_SDPCM_OK);
}

/*
 * Bytes to transfer for a frame of frameLen bytes: whole words, and with
 * a block size, a frame longer than one block in whole blocks.  The
 * padding follows the frame; the length in the header stays the real
 * one.  Receive uses whole words too (block size 0): a read that ends
 * inside a word returned wrong last bytes on the machine (T19).
 */
size_t
cywfmSdpcmXferLen(size_t frameLen, size_t blockSize)
{
	size_t len;

	len = (frameLen + CYWFM_SDPCM_TX_ALIGN - 1) &
	    ~(size_t)(CYWFM_SDPCM_TX_ALIGN - 1);
	if (blockSize != 0 && len > blockSize)
		len = (len + blockSize - 1) / blockSize * blockSize;
	return (len);
}

/*
 * True while the chip has a credit for sequence number txSeq: window is
 * the highest number it takes, and the distance counts modulo 256.
 */
bool
cywfmSdpcmCanSend(uint8_t txSeq, uint8_t window)
{
	uint8_t credit = (uint8_t)(window - txSeq);

	return (credit != 0 && (credit & 0x80) == 0);
}

/*
 * The window to keep from a received header.  One that would allow
 * more than CYWFM_SDPCM_WINDOW_MAX frames is taken as damaged and
 * replaced by two credits, as brcmfmac does.
 */
uint8_t
cywfmSdpcmWindow(uint8_t txSeq, uint8_t window)
{

	if ((uint8_t)(window - txSeq) > CYWFM_SDPCM_WINDOW_MAX)
		return ((uint8_t)(txSeq + 2));
	return (window);
}

const char *
cywfmSdpcmChanName(uint8_t chan)
{

	switch (chan) {
	case CYWFM_SDPCM_CHAN_CONTROL:
		return ("control");
	case CYWFM_SDPCM_CHAN_EVENT:
		return ("event");
	case CYWFM_SDPCM_CHAN_DATA:
		return ("data");
	case CYWFM_SDPCM_CHAN_GLOM:
		return ("glom");
	case CYWFM_SDPCM_CHAN_TEST:
		return ("test");
	default:
		return ("unknown");
	}
}

const char *
cywfmSdpcmResultName(enum cywfmSdpcmResult result)
{

	switch (result) {
	case CYWFM_SDPCM_OK:
		return ("ok");
	case CYWFM_SDPCM_EMPTY:
		return ("no frame");
	case CYWFM_SDPCM_BAD_CHECK:
		return ("length complement wrong");
	case CYWFM_SDPCM_SHORT:
		return ("length below the headers");
	case CYWFM_SDPCM_LONG:
		return ("length above the limit");
	case CYWFM_SDPCM_BAD_OFFSET:
		return ("data offset outside the frame");
	case CYWFM_SDPCM_TRUNCATED:
		return ("frame truncated");
	case CYWFM_SDPCM_NO_ROOM:
		return ("no room for the frame");
	default:
		return ("unknown result");
	}
}
