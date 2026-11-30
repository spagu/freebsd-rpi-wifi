/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Access point mode: station commands (authorise, association list,
 * sta_info).  Contract and spec references in cywfm_wlap.h.  No kernel
 * dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlap.h"

#define	CYWFM_WL_STAINFO_STATS_VER 3

enum cywfmWlResult
cywfmWlApScbAddr(uint8_t *buf, size_t bufSize, const uint8_t *addr,
    size_t *outLen)
{

	if (bufSize < CYWFM_WL_ADDR_LEN)
		return (CYWFM_WL_NO_ROOM);
	memcpy(buf, addr, CYWFM_WL_ADDR_LEN);
	*outLen = CYWFM_WL_ADDR_LEN;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlApAssocListReq(uint8_t *buf, size_t bufSize, uint32_t capacity,
    size_t *outLen, size_t *msgLen)
{

	if (capacity == 0 || capacity > CYWFM_WL_AP_ASSOC_MAX || bufSize < 4)
		return (CYWFM_WL_NO_ROOM);
	cywfmBcdcPutLe32(buf, capacity);
	*outLen = 4;
	*msgLen = CYWFM_WL_AP_ASSOC_LEN(capacity);
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlApAssocList(const uint8_t *buf, size_t len, uint8_t *addrs,
    size_t max, size_t *count)
{
	uint32_t n;

	*count = 0;
	if (len < 4)
		return (CYWFM_WL_SHORT);
	n = cywfmBcdcGetLe32(buf);
	if (n > CYWFM_WL_AP_ASSOC_MAX || len < CYWFM_WL_AP_ASSOC_LEN(n))
		return (CYWFM_WL_BAD_LEN);
	if (n > max)
		return (CYWFM_WL_NO_ROOM);
	if (n > 0)
		memcpy(addrs, buf + 4, (size_t)n * CYWFM_WL_ADDR_LEN);
	*count = n;
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlApStaInfoReq(uint8_t *buf, size_t bufSize, const uint8_t *addr,
    size_t *outLen)
{

	return (cywfmBcdcVar(buf, bufSize, "sta_info", addr,
	    CYWFM_WL_ADDR_LEN, outLen) == CYWFM_BCDC_OK ? CYWFM_WL_OK :
	    CYWFM_WL_NO_ROOM);
}

/* The counters of version 3 and later, at 52-75. */
static void
cywfmWlApStaStats(const uint8_t *buf, struct cywfmWlApStaInfo *info)
{

	info->haveStats = true;
	info->txPkts = cywfmBcdcGetLe32(buf + 52);
	info->txFailures = cywfmBcdcGetLe32(buf + 56);
	info->rxUcast = cywfmBcdcGetLe32(buf + 60);
	info->rxMcast = cywfmBcdcGetLe32(buf + 64);
	info->txRate = cywfmBcdcGetLe32(buf + 68);
	info->rxRate = cywfmBcdcGetLe32(buf + 72);
}

enum cywfmWlResult
cywfmWlApStaInfo(const uint8_t *buf, size_t len,
    struct cywfmWlApStaInfo *info)
{
	size_t usable;
	uint32_t nRates;

	memset(info, 0, sizeof(*info));
	if (len < 4)
		return (CYWFM_WL_SHORT);
	info->ver = cywfmWlApGetLe16(buf);
	info->len = cywfmWlApGetLe16(buf + 2);
	usable = info->len < len ? info->len : len;
	if (usable < CYWFM_WL_AP_STAINFO_MIN)
		return (CYWFM_WL_SHORT);
	if (info->ver == 0)
		return (CYWFM_WL_BAD_VERSION);
	info->cap = cywfmWlApGetLe16(buf + 4);
	info->flags = cywfmBcdcGetLe32(buf + 8);
	info->idle = cywfmBcdcGetLe32(buf + 12);
	memcpy(info->addr, buf + 16, CYWFM_WL_ADDR_LEN);
	nRates = cywfmBcdcGetLe32(buf + 24);
	info->nRates = (uint8_t)(nRates < CYWFM_WL_RATES_FW ? nRates :
	    CYWFM_WL_RATES_FW);
	memcpy(info->rates, buf + 28, info->nRates);
	info->in = cywfmBcdcGetLe32(buf + 44);
	info->listen = cywfmBcdcGetLe32(buf + 48);
	if (info->ver >= CYWFM_WL_STAINFO_STATS_VER &&
	    usable >= CYWFM_WL_AP_STAINFO_STATS)
		cywfmWlApStaStats(buf, info);
	return (CYWFM_WL_OK);
}
