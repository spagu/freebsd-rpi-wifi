/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * A second firmware interface; see cywfm_wlif.h for the layouts.
 * Fields are read and written byte by byte, so the code does not depend
 * on the host's byte order or on the alignment of the buffer.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_bcdc.h"
#include "cywfm_wlif.h"

/*
 * Write the buffer of a per-BSS variable for bsscfg bssIdx: the prefix,
 * then name, NUL and value as cywfmBcdcVar() writes them, with the
 * index between the NUL and the value.  The name follows the rule of
 * cywfmBcdcVar() (1 to 31 printable bytes).
 */
enum cywfmWlIfResult
cywfmWlIfVar(uint8_t *buf, size_t bufSize, const char *name, uint8_t bssIdx,
    const uint8_t *val, size_t valLen, size_t *outLen)
{
	size_t n;

	if (bssIdx > CYWFM_WLIF_IDX_MAX)
		return (CYWFM_WLIF_BAD_INDEX);
	if (bufSize < CYWFM_WLIF_PREFIX_LEN)
		return (CYWFM_WLIF_NO_ROOM);
	switch (cywfmBcdcVar(buf + CYWFM_WLIF_PREFIX_LEN,
	    bufSize - CYWFM_WLIF_PREFIX_LEN, name, NULL, 0, &n)) {
	case CYWFM_BCDC_OK:
		break;
	case CYWFM_BCDC_BAD_NAME:
		return (CYWFM_WLIF_BAD_NAME);
	default:
		return (CYWFM_WLIF_NO_ROOM);
	}
	n += CYWFM_WLIF_PREFIX_LEN;
	if (bufSize - n < 4 || bufSize - n - 4 < valLen)
		return (CYWFM_WLIF_NO_ROOM);
	memcpy(buf, CYWFM_WLIF_PREFIX, CYWFM_WLIF_PREFIX_LEN);
	cywfmBcdcPutLe32(buf + n, bssIdx);
	if (valLen > 0)
		memcpy(buf + n + 4, val, valLen);
	*outLen = n + 4 + valLen;
	return (CYWFM_WLIF_OK);
}

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

/* Length of the interface_create structure of version ver, 0: none. */
static size_t
createLen(unsigned int ver)
{

	switch (ver) {
	case 1:
	case 2:
		return (20);
	case 3:
		return (CYWFM_WLIF_CREATE_LEN);
	default:
		return (0);
	}
}

/* Offset of the MAC address in the structure of version ver (1-3). */
static size_t
createMacOff(unsigned int ver)
{

	return (ver == 3 ? 12 : 8);
}

/*
 * Write the interface_create request of version ver (1-3) for an
 * access point (ap) or a station with address addr; Linux
 * brcmf_cfg80211_request_sta_if() and _ap_if().  Version 1 has the type
 * in the flags, versions 2 and 3 in iftype.  Fields Linux leaves 0 are
 * 0.  *outLen is the structure's length.
 */
enum cywfmWlIfResult
cywfmWlIfCreate(uint8_t *buf, size_t bufSize, unsigned int ver, bool ap,
    const uint8_t *addr, size_t *outLen)
{
	size_t len = createLen(ver);
	uint32_t flags = CYWFM_WLIF_FLAG_MAC_USE;
	uint8_t type = ap ? CYWFM_WLIF_TYPE_AP : CYWFM_WLIF_TYPE_STA;

	if (len == 0)
		return (CYWFM_WLIF_BAD_VERSION);
	if (bufSize < len)
		return (CYWFM_WLIF_NO_ROOM);
	memset(buf, 0, len);
	putLe16(buf, (uint16_t)ver);
	if (ver == 1 && ap)
		flags |= CYWFM_WLIF_FLAG_AP;
	if (ver == 2)
		buf[14] = type;
	if (ver == 3)
		buf[6] = type;
	cywfmBcdcPutLe32(buf + (ver == 3 ? 8 : 4), flags);
	memcpy(buf + createMacOff(ver), addr, CYWFM_WLIF_ADDR_LEN);
	*outLen = len;
	return (CYWFM_WLIF_OK);
}

/*
 * What the answer of len bytes to a request of version ver holds: the
 * address, and for version 3 the interface index the firmware wrote.
 */
enum cywfmWlIfResult
cywfmWlIfCreateAnswer(const uint8_t *buf, size_t len, unsigned int ver,
    struct cywfmWlIfCreated *out)
{
	size_t need = createLen(ver);

	if (need == 0)
		return (CYWFM_WLIF_BAD_VERSION);
	if (len < need)
		return (CYWFM_WLIF_SHORT);
	memcpy(out->addr, buf + createMacOff(ver), CYWFM_WLIF_ADDR_LEN);
	out->ifIdx = ver == 3 ? buf[24] : -1;
	return (CYWFM_WLIF_OK);
}

/* The version in the answer to the version query: its first word. */
enum cywfmWlIfResult
cywfmWlIfCreateVer(const uint8_t *buf, size_t len, unsigned int *ver)
{

	if (len < 4)
		return (CYWFM_WLIF_SHORT);
	*ver = cywfmBcdcGetLe32(buf);
	return (CYWFM_WLIF_OK);
}

/*
 * Decode the data of an IF event (len bytes).  Refused as Linux
 * brcmf_fweh_handle_if_event() does: an index of 16 or more; also an
 * action other than add, delete, change.  The role is not checked.
 */
enum cywfmWlIfResult
cywfmWlIfEventParse(const uint8_t *data, size_t len,
    struct cywfmWlIfEvent *ev)
{

	if (len < CYWFM_WLIF_EV_LEN)
		return (CYWFM_WLIF_SHORT);
	ev->ifIdx = data[0];
	ev->action = data[1];
	ev->flags = data[2];
	ev->bssIdx = data[3];
	ev->role = data[4];
	if (ev->ifIdx > CYWFM_WLIF_IDX_MAX || ev->bssIdx > CYWFM_WLIF_IDX_MAX)
		return (CYWFM_WLIF_BAD_INDEX);
	if (ev->action < CYWFM_WLIF_ADD || ev->action > CYWFM_WLIF_CHANGE)
		return (CYWFM_WLIF_BAD_ACTION);
	return (CYWFM_WLIF_OK);
}

/*
 * The address of the n-th added interface (0 the first) from the
 * primary's: locally administered, byte 3 XORed with 0xa0, 0xc0 for
 * the next one, alternating.
 */
void
cywfmWlIfMac(const uint8_t *primary, unsigned int n, uint8_t *out)
{

	memcpy(out, primary, CYWFM_WLIF_ADDR_LEN);
	out[0] |= 0x02;
	out[3] ^= n % 2 == 0 ? 0xa0 : 0xc0;
}

/* An address a second interface may take: unicast, locally administered. */
bool
cywfmWlIfMacOk(const uint8_t *addr)
{

	return ((addr[0] & 0x01) == 0 && (addr[0] & 0x02) != 0);
}

const char *
cywfmWlIfActionName(uint8_t action)
{

	switch (action) {
	case CYWFM_WLIF_ADD:
		return ("add");
	case CYWFM_WLIF_DEL:
		return ("delete");
	case CYWFM_WLIF_CHANGE:
		return ("change");
	default:
		return ("unknown");
	}
}

const char *
cywfmWlIfRoleName(uint8_t role)
{
	static const char *const names[] = {
		"station", "access point", "WDS", "P2P GO", "P2P client"
	};

	return (role < sizeof(names) / sizeof(names[0]) ? names[role] :
	    "unknown");
}

const char *
cywfmWlIfResultName(enum cywfmWlIfResult result)
{

	switch (result) {
	case CYWFM_WLIF_OK:
		return ("ok");
	case CYWFM_WLIF_NO_ROOM:
		return ("no room");
	case CYWFM_WLIF_BAD_NAME:
		return ("bad variable name");
	case CYWFM_WLIF_BAD_INDEX:
		return ("index above 15");
	case CYWFM_WLIF_BAD_VERSION:
		return ("interface_create version not 1-3");
	case CYWFM_WLIF_SHORT:
		return ("shorter than the structure");
	case CYWFM_WLIF_BAD_ACTION:
		return ("IF event action not add, delete or change");
	case CYWFM_WLIF_BUSY:
		return ("index of another interface");
	default:
		return ("unknown result");
	}
}
