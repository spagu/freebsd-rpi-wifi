/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Link statistics and country code for the firmware; layouts in
 * cywfm_wllink.h.  No kernel dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wllink.h"

#define	CYWFM_WL_RATE_MAX	127	/* largest 802.11 rate code */
#define	CYWFM_WL_DBM_MIN	(-127)
#define	CYWFM_WL_TXPWR_OVERRIDE	0x80000000u
#define	CYWFM_WL_HALF_DBM_MAX	127	/* net80211 keeps it in an int8_t */

/* Upper case letter for c, or 0 when c is not a letter. */
static char
upperLetter(char c)
{

	if (c >= 'a' && c <= 'z')
		return ((char)(c - 'a' + 'A'));
	return (c >= 'A' && c <= 'Z' ? c : 0);
}

/*
 * The country structure for two letters (the firmware knows more
 * countries than net80211 has codes for, so only the letters are
 * checked); the revision is the firmware's default.
 */
enum cywfmWlResult
cywfmWlCountry(const char *cc, uint8_t *buf, size_t bufSize, size_t *outLen)
{
	char a, b;

	if (bufSize < CYWFM_WL_COUNTRY_LEN)
		return (CYWFM_WL_NO_ROOM);
	if (cc == NULL || (a = upperLetter(cc[0])) == 0 ||
	    (b = upperLetter(cc[1])) == 0 || cc[2] != '\0')
		return (CYWFM_WL_UNSUPPORTED);
	memset(buf, 0, CYWFM_WL_COUNTRY_LEN);
	buf[0] = buf[8] = (uint8_t)a;
	buf[1] = buf[9] = (uint8_t)b;
	memset(buf + 4, 0xff, 4);
	*outLen = CYWFM_WL_COUNTRY_LEN;
	return (CYWFM_WL_OK);
}

/* The country of an answer as printable text (for the log). */
enum cywfmWlResult
cywfmWlCountryGet(const uint8_t *buf, size_t len, char cc[3])
{
	size_t i;

	if (len < CYWFM_WL_COUNTRY_LEN)
		return (CYWFM_WL_SHORT);
	for (i = 0; i < 2; i++)
		cc[i] = (buf[i] >= 0x20 && buf[i] < 0x7f) ? (char)buf[i] : '?';
	cc[2] = '\0';
	return (CYWFM_WL_OK);
}

/* Signed dBm from an answer; false when it is not a level. */
bool
cywfmWlDbm(uint32_t raw, int *dbm)
{
	int32_t v = (int32_t)raw;

	if (v > 0 || v < CYWFM_WL_DBM_MIN)
		return (false);
	*dbm = v;
	return (true);
}

/* Rate code of net80211 from a rate in 500 kbit/s; false for none. */
bool
cywfmWlRate(uint32_t raw, uint8_t *dot11Rate)
{

	if (raw == 0)
		return (false);
	*dot11Rate = raw > CYWFM_WL_RATE_MAX ? CYWFM_WL_RATE_MAX :
	    (uint8_t)raw;
	return (true);
}

/*
 * Power limit in half dBm (net80211's unit for ic_maxpower) from the
 * "qtxpower" answer in quarter dBm; false when there is none (0) or it
 * does not fit.
 */
bool
cywfmWlTxPower(uint32_t raw, int *halfDbm)
{
	uint32_t half = (raw & ~CYWFM_WL_TXPWR_OVERRIDE) / 2;

	if (half == 0 || half > CYWFM_WL_HALF_DBM_MAX)
		return (false);
	*halfDbm = (int)half;
	return (true);
}

static uint32_t
cntLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

/*
 * A "counters" answer of len bytes in the flat form: *cntLen is the
 * length the structure gives for itself.  Another version, or a
 * length that does not match the version, is refused.
 */
enum cywfmWlResult
cywfmWlCounters(const uint8_t *buf, size_t len, size_t *cntLen)
{
	static const struct {
		uint16_t	version;
		uint16_t	len;
	} flat[] = { { 6, 740 }, { 7, 744 }, { 8, 804 }, { 10, 848 } };
	unsigned version, total;
	size_t i;

	if (len < CYWFM_WL_CNT_FIRST)
		return (CYWFM_WL_SHORT);
	version = (unsigned)buf[0] | (unsigned)buf[1] << 8;
	total = (unsigned)buf[2] | (unsigned)buf[3] << 8;
	for (i = 0; i < sizeof(flat) / sizeof(flat[0]); i++) {
		if (flat[i].version != version)
			continue;
		if (flat[i].len != total)
			return (CYWFM_WL_BAD_LEN);
		if (total > len)
			return (CYWFM_WL_SHORT);
		*cntLen = total;
		return (CYWFM_WL_OK);
	}
	return (CYWFM_WL_BAD_VERSION);
}

/*
 * The 32-bit words from offset 4 to cntLen that differ between two
 * checked reads: up to outMax of them go to out, in offset order.
 * Returns how many differ, which may be more than outMax.
 */
size_t
cywfmWlCountersDiff(const uint8_t *before, const uint8_t *after,
    size_t cntLen, struct cywfmWlCntDelta *out, size_t outMax)
{
	size_t off, n = 0;
	uint32_t a, b;

	for (off = CYWFM_WL_CNT_FIRST; off + 4 <= cntLen; off += 4) {
		a = cntLe32(before + off);
		b = cntLe32(after + off);
		if (a == b)
			continue;
		if (n < outMax) {
			out[n].off = (uint16_t)off;
			out[n].delta = b - a;
		}
		n++;
	}
	return (n);
}
