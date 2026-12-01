/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * BCDC command codec; see cywfm_bcdc.h for the layout.  Fields are read
 * and written byte by byte, so the code does not depend on the host's
 * byte order or on the alignment of the buffer.
 */

#ifdef _KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "cywfm_bcdc.h"

/*
 * Firmware error codes (status field) and the errno each maps to.  The
 * numbers are the firmware's "BCME" list as bwfm(4) and brcmfmac name
 * it; a code outside the table maps to EIO.
 */
static const struct {
	int32_t		status;
	int		error;
	const char	*name;
} bcdcStatus[] = {
	{ -1, EIO, "error" },
	{ -2, EINVAL, "bad argument" },
	{ -3, EINVAL, "bad option" },
	{ -4, ENETDOWN, "not up" },
	{ -5, EBUSY, "not down" },
	{ -6, EINVAL, "not an access point" },
	{ -7, EINVAL, "not a station" },
	{ -8, EINVAL, "bad key index" },
	{ -9, ENETDOWN, "radio off" },
	{ -10, EINVAL, "band not locked" },
	{ -11, EIO, "no clock" },
	{ -12, EINVAL, "bad rate set" },
	{ -13, EINVAL, "bad band" },
	{ -14, ENOBUFS, "buffer too short" },
	{ -15, EMSGSIZE, "buffer too long" },
	{ -16, EBUSY, "busy" },
	{ -17, ENOTCONN, "not associated" },
	{ -18, EINVAL, "bad SSID length" },
	{ -19, EINVAL, "channel out of range" },
	{ -20, EINVAL, "bad channel" },
	{ -21, EINVAL, "bad address" },
	{ -22, ENOMEM, "no resource" },
	{ -23, EOPNOTSUPP, "unsupported" },
	{ -24, EINVAL, "bad length" },
	{ -25, EAGAIN, "not ready" },
	{ -26, EPERM, "not permitted" },
	{ -27, ENOMEM, "no memory" },
	{ -28, EISCONN, "associated" },
	{ -29, ERANGE, "out of range" },
	{ -30, ENOENT, "not found" },
};

#define	BCDC_NSTATUS	(sizeof(bcdcStatus) / sizeof(bcdcStatus[0]))

uint32_t
cywfmBcdcGetLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

void
cywfmBcdcPutLe32(uint8_t *p, uint32_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

/*
 * Write a command into buf: header, dataLen bytes of data, zeros up to
 * the announced buffer length msgLen (room for the answer), for firmware
 * interface ifIdx (0: the primary, as every command before multi-vap; at most
 * CYWFM_BCDC_IF_MAX), status 0.  A buffer longer than a command carries
 * (CYWFM_BCDC_TX_MAX) goes out cut there, its length field unchanged;
 * the data itself must fit.  *outLen is the number of bytes to send.
 */
enum cywfmBcdcResult
cywfmBcdcBuild(uint8_t *buf, size_t bufSize, uint32_t cmd, bool set,
    uint8_t ifIdx, uint16_t id, const uint8_t *data, size_t dataLen,
    size_t msgLen, size_t *outLen)
{
	uint32_t flags;
	size_t sendLen;

	if (ifIdx > CYWFM_BCDC_IF_MAX)
		return (CYWFM_BCDC_BAD_IF);
	if (dataLen > msgLen || msgLen > CYWFM_BCDC_MSG_MAX ||
	    dataLen > CYWFM_BCDC_TX_MAX - CYWFM_BCDC_HDR_LEN)
		return (CYWFM_BCDC_BAD_LEN);
	sendLen = msgLen;
	if (sendLen > CYWFM_BCDC_TX_MAX - CYWFM_BCDC_HDR_LEN)
		sendLen = CYWFM_BCDC_TX_MAX - CYWFM_BCDC_HDR_LEN;
	if (sendLen > bufSize || bufSize - sendLen < CYWFM_BCDC_HDR_LEN)
		return (CYWFM_BCDC_NO_ROOM);
	flags = (uint32_t)id << CYWFM_BCDC_ID_SHIFT |
	    (uint32_t)ifIdx << CYWFM_BCDC_IF_SHIFT;
	if (set)
		flags |= CYWFM_BCDC_FLAG_SET;
	cywfmBcdcPutLe32(buf, cmd);
	cywfmBcdcPutLe32(buf + 4, (uint32_t)msgLen);
	cywfmBcdcPutLe32(buf + 8, flags);
	cywfmBcdcPutLe32(buf + 12, 0);
	if (dataLen > 0)
		memcpy(buf + CYWFM_BCDC_HDR_LEN, data, dataLen);
	memset(buf + CYWFM_BCDC_HDR_LEN + dataLen, 0, sendLen - dataLen);
	*outLen = CYWFM_BCDC_HDR_LEN + sendLen;
	return (CYWFM_BCDC_OK);
}

/*
 * The buffer to try after the firmware answered msgLen bytes with
 * "buffer too short" (-14): twice as long, at most CYWFM_BCDC_MSG_MAX;
 * 0 when msgLen is already that long.  The firmware does not say how
 * long the buffer must be.
 */
size_t
cywfmBcdcGrowLen(size_t msgLen)
{

	if (msgLen >= CYWFM_BCDC_MSG_MAX)
		return (0);
	if (msgLen == 0 || msgLen > CYWFM_BCDC_MSG_MAX / 2)
		return (CYWFM_BCDC_MSG_MAX);
	return (msgLen * 2);
}

/*
 * Decode the header of an answer of len bytes.  *dataLen is the part
 * of the buffer that both the header announces and the frame holds; an
 * answer cut short by the frame still parses, the caller checks that
 * it holds what it needs.
 */
enum cywfmBcdcResult
cywfmBcdcParse(const uint8_t *buf, size_t len, struct cywfmBcdcHdr *hdr,
    size_t *dataLen)
{
	size_t avail;

	if (len < CYWFM_BCDC_HDR_LEN)
		return (CYWFM_BCDC_SHORT);
	hdr->cmd = cywfmBcdcGetLe32(buf);
	hdr->len = cywfmBcdcGetLe32(buf + 4);
	hdr->flags = cywfmBcdcGetLe32(buf + 8);
	hdr->status = (int32_t)cywfmBcdcGetLe32(buf + 12);
	hdr->id = (uint16_t)(hdr->flags >> CYWFM_BCDC_ID_SHIFT);
	hdr->ifIdx = (uint8_t)((hdr->flags & CYWFM_BCDC_IF_MASK) >>
	    CYWFM_BCDC_IF_SHIFT);
	avail = len - CYWFM_BCDC_HDR_LEN;
	*dataLen = hdr->len < avail ? hdr->len : avail;
	return (CYWFM_BCDC_OK);
}

/*
 * Whether a parsed answer belongs to request id.  An answer that comes
 * after its request timed out carries an older ID and does not match
 * the next request.  The command field is not compared: the firmware
 * (7.45.286) answers a set with command 0 (docs/hardware.md, run C1),
 * and bwfm(4) and brcmfmac match on the ID alone too.
 */
enum cywfmBcdcResult
cywfmBcdcMatch(const struct cywfmBcdcHdr *hdr, uint16_t id)
{

	return (hdr->id == id ? CYWFM_BCDC_OK : CYWFM_BCDC_WRONG_ID);
}

/* errno for a parsed answer: 0 when the firmware reports success. */
int
cywfmBcdcErrno(const struct cywfmBcdcHdr *hdr)
{
	size_t i;

	if (hdr->status == 0)
		return ((hdr->flags & CYWFM_BCDC_FLAG_ERROR) != 0 ? EIO : 0);
	for (i = 0; i < BCDC_NSTATUS; i++) {
		if (bcdcStatus[i].status == hdr->status)
			return (bcdcStatus[i].error);
	}
	return (EIO);
}

const char *
cywfmBcdcStatusName(int32_t status)
{
	size_t i;

	if (status == 0)
		return ("ok");
	for (i = 0; i < BCDC_NSTATUS; i++) {
		if (bcdcStatus[i].status == status)
			return (bcdcStatus[i].name);
	}
	return ("unknown");
}

const char *
cywfmBcdcResultName(enum cywfmBcdcResult result)
{

	switch (result) {
	case CYWFM_BCDC_OK:
		return ("ok");
	case CYWFM_BCDC_SHORT:
		return ("shorter than the header");
	case CYWFM_BCDC_NO_ROOM:
		return ("no room");
	case CYWFM_BCDC_BAD_LEN:
		return ("data longer than the buffer");
	case CYWFM_BCDC_BAD_NAME:
		return ("bad variable name");
	case CYWFM_BCDC_WRONG_ID:
		return ("other request ID");
	case CYWFM_BCDC_BAD_IF:
		return ("interface index above 15");
	default:
		return ("unknown result");
	}
}

/* A variable name: 1 to CYWFM_BCDC_NAME_MAX - 1 printable bytes. */
static size_t
varNameLen(const char *name)
{
	size_t n;

	for (n = 0; n < CYWFM_BCDC_NAME_MAX; n++) {
		if (name[n] == '\0')
			return (n);
		if (name[n] <= ' ' || name[n] > '~')
			return (0);
	}
	return (0);
}

/* Write the buffer of a variable command: name, NUL, value. */
enum cywfmBcdcResult
cywfmBcdcVar(uint8_t *buf, size_t bufSize, const char *name,
    const uint8_t *value, size_t valueLen, size_t *outLen)
{
	size_t n;

	n = varNameLen(name);
	if (n == 0)
		return (CYWFM_BCDC_BAD_NAME);
	if (bufSize < n + 1 || bufSize - (n + 1) < valueLen)
		return (CYWFM_BCDC_NO_ROOM);
	memcpy(buf, name, n + 1);
	if (valueLen > 0)
		memcpy(buf + n + 1, value, valueLen);
	*outLen = n + 1 + valueLen;
	return (CYWFM_BCDC_OK);
}

/*
 * Write one chunk of the regulatory blob: download header, then len
 * bytes of data.  The first chunk carries the begin flag, the last one
 * the end flag (one chunk may carry both); the CRC is not used (0).
 */
enum cywfmBcdcResult
cywfmBcdcClmChunk(uint8_t *buf, size_t bufSize, const uint8_t *data,
    size_t len, bool first, bool last, size_t *outLen)
{
	uint16_t flags;

	if (bufSize < CYWFM_CLM_HDR_LEN || bufSize - CYWFM_CLM_HDR_LEN < len)
		return (CYWFM_BCDC_NO_ROOM);
	flags = CYWFM_CLM_HANDLER_VER;
	if (first)
		flags |= CYWFM_CLM_FLAG_BEGIN;
	if (last)
		flags |= CYWFM_CLM_FLAG_END;
	putLe16(buf, flags);
	putLe16(buf + 2, CYWFM_CLM_TYPE);
	cywfmBcdcPutLe32(buf + 4, (uint32_t)len);
	cywfmBcdcPutLe32(buf + 8, 0);
	if (len > 0)
		memcpy(buf + CYWFM_CLM_HDR_LEN, data, len);
	*outLen = CYWFM_CLM_HDR_LEN + len;
	return (CYWFM_BCDC_OK);
}

/*
 * Copy a string the firmware sent into dst, always NUL-terminated.  The
 * copy ends at the first NUL or after srcLen bytes; a line break inside
 * becomes "; ", other bytes outside printable ASCII become '?', and
 * trailing blanks and line breaks are dropped.  Returns the length.
 */
size_t
cywfmBcdcString(char *dst, size_t dstSize, const uint8_t *src,
    size_t srcLen)
{
	size_t i, n, end;

	if (dstSize == 0)
		return (0);
	end = 0;
	for (i = 0, n = 0; i < srcLen && src[i] != '\0'; i++) {
		if (src[i] == '\n' || src[i] == '\r') {
			if (n == 0 || dst[n - 1] == ' ')
				continue;
			if (n + 2 >= dstSize)
				break;
			dst[n++] = ';';
			dst[n++] = ' ';
			continue;
		}
		if (n + 1 >= dstSize)
			break;
		dst[n++] = (src[i] >= ' ' && src[i] <= '~') ? (char)src[i] :
		    '?';
		if (src[i] != ' ')
			end = n;
	}
	dst[end] = '\0';
	return (end);
}
