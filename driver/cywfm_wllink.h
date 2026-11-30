/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Link statistics and country code for the firmware, with no kernel
 * dependencies, compiled into the kernel module and into the host
 * tests (tests/test_wllink.c).  All structures little endian.
 *
 * Country ("country" variable, wl_country_t, 12 bytes)
 *   0-3 abbreviation (two letters, NUL, NUL), 4-7 revision (signed;
 *   -1: the firmware's default for the country), 8-11 country code
 *   (the same two letters, NUL, NUL)
 * The answer to a get has the same layout.
 *
 * Link statistics, each a 32-bit word of an answer:
 *   GET_RSSI (127), GET_PHY_NOISE (135): signed dBm, 0 when the
 *   firmware has no value;
 *   GET_RATE (12): current rate in units of 500 kbit/s, the same unit
 *   as the 802.11 rate codes of net80211;
 *   "chanspec" variable: decoded by cywfmWlChanspecChan()
 *   (cywfm_wlchan.h, the chanspec layout);
 *   "qtxpower" variable: transmit power limit of the current channel
 *   in quarter dBm in bits 0-30, bit 31 set when the limit was forced
 *   by hand (ignored here).  The firmware applies its regulatory
 *   tables (CLM) to it, so it is the effective limit.
 *
 * Frame counters ("counters" variable, T43c): the flat form of
 *   versions 6, 7, 8 and 10 (wl_cnt_ver_six_t to wl_cnt_ver_ten_t):
 *   16-bit version at 0, 16-bit length of the whole structure at 2
 *   (740, 744, 804 or 848 bytes), then 32-bit counters from offset 4
 *   (docs/sysctl.md, "The counters answer").  cywfmWlCounters()
 *   checks a read; cywfmWlCountersDiff() lists the words that changed
 *   between two reads of the same version, with their offsets.
 *
 * The layouts are the ones OpenBSD bwfm(4) and Linux brcmfmac use;
 * this code is written from that description.  Answers come from a
 * device: every value is checked before use.
 */

#ifndef _CYWFM_WLLINK_H_
#define	_CYWFM_WLLINK_H_

#include "cywfm_wlchan.h"

#define	CYWFM_WL_COUNTRY_LEN	12
#define	CYWFM_WL_CNT_MAX	848	/* longest flat form: version 10 */
#define	CYWFM_WL_CNT_FIRST	4	/* offset of the first counter */

/* A counter that changed between two reads. */
struct cywfmWlCntDelta {
	uint16_t	off;		/* byte offset in the structure */
	uint32_t	delta;		/* after - before, modulo 2^32 */
};

enum cywfmWlResult cywfmWlCountry(const char *cc, uint8_t *buf,
	    size_t bufSize, size_t *outLen);
enum cywfmWlResult cywfmWlCountryGet(const uint8_t *buf, size_t len,
	    char cc[3]);
bool	cywfmWlDbm(uint32_t raw, int *dbm);
bool	cywfmWlRate(uint32_t raw, uint8_t *dot11Rate);
bool	cywfmWlTxPower(uint32_t raw, int *halfDbm);
enum cywfmWlResult cywfmWlCounters(const uint8_t *buf, size_t len,
	    size_t *cntLen);
size_t	cywfmWlCountersDiff(const uint8_t *before, const uint8_t *after,
	    size_t cntLen, struct cywfmWlCntDelta *out, size_t outMax);

#endif /* _CYWFM_WLLINK_H_ */
