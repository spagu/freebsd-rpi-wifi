/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point channels wider than 20 MHz (T53, kernel only;
 * docs/hostap-wide-dfs.md, "wide x" below).
 *
 *   cywfm_wide.c      hw.cywfm.ap_wide, the firmware reads at attach and
 *                     after a country change, the com's HT and VHT
 *                     capabilities, the kept copy of the firmware's list
 *   cywfm_widechan.c  the channel table (bands, filter, NOHOSTAP), the
 *                     station vap's flags, the channel of a BSS start
 *                     and the chanspec read back after it
 *
 * With hw.cywfm.ap_wide 0 (the default) nothing here reads from the
 * firmware or changes the com, the table or a vap: the module behaves
 * as 0.18.1, 20 MHz channels only.
 */

#ifndef _CYWFM_WIDE_H_
#define	_CYWFM_WIDE_H_

#include "cywfm_wlap.h"

struct cywfmSoftc;
struct ieee80211com;
struct ieee80211vap;
struct ieee80211_channel;

/* cywfm_wide.c */
bool	cywfmWideOn(void);
void	cywfmWideRead(struct cywfmSoftc *sc, const uint8_t *ch5g, size_t n5g);
void	cywfmWideCaps(struct ieee80211com *ic);
void	cywfmWideCapsGet(struct cywfmWlWideCaps *caps);
bool	cywfmWideCopy(struct cywfmWlWide *out);
int64_t	cywfmWideInfoRead(struct cywfmSoftc *sc, struct cywfmWlWide *w,
	    unsigned chan);

/* cywfm_widechan.c */
int	cywfmWideBands(uint8_t *bands, bool band5);
void	cywfmWideFilter(struct ieee80211_channel *chans, int *nchans);
void	cywfmWideVapSta(struct ieee80211vap *vap, bool create);
void	cywfmWideChanOf(const struct ieee80211_channel *c,
	    struct cywfmWlApChan *ch);
void	cywfmWideApChan(struct ieee80211com *ic, struct cywfmWlApChan *ch,
	    struct cywfmWlWide *wide);
void	cywfmWideApCheck(struct cywfmSoftc *sc, uint8_t ifIdx, uint16_t sent);

#endif /* _CYWFM_WIDE_H_ */
