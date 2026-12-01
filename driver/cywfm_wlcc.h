/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Country claimed at attach, with no kernel dependencies
 * (tests/test_wlcc.c).  cywfm_country.c copies the claim into
 * net80211's ic_regdomain before ieee80211_ifattach().
 *
 * ifconfig(8) sends its default regdomain (FCC, US) when it creates
 * wlanN unless the driver set ic_regdomain.regdomain or .country
 * (setdefregdomain(), sbin/ifconfig/ifieee80211.c 6037-6072 of 15.1).
 * That request made the first create after a load rewrite the channel
 * table once for US and once more for a `country` argument.  So:
 *
 *  - hw.cywfm.country set (two characters): as before the country
 *    claim, SKU_DEBUG (net80211 does not limit, the firmware does) and
 *    the letters as typed; no number;
 *  - otherwise the firmware's own country, when regdomain.xml of 15.1
 *    has a number for its two letters: SKU_DEBUG, that ISO 3166 number
 *    (the value of net80211's CTRY_*; ifconfig(8) prints the country
 *    from it) and the letters;
 *  - otherwise (world or vendor codes such as XX, X0, 00, a country
 *    regdomain.xml lacks, or no answer): nothing, ic_regdomain stays 0
 *    and ifconfig(8) sends its default as before the country claim.
 *
 * location is ' ' (anywhere), the value ieee80211_regdomain_attach()
 * gives an unclaimed regdomain (ieee80211_regdomain.c 70-73).
 */

#ifndef _CYWFM_WLCC_H_
#define	_CYWFM_WLCC_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_WL_CC_SKU_DEBUG	0x1ff	/* net80211 SKU_DEBUG */
#define	CYWFM_WL_CC_ANYWHERE	' '	/* ic_regdomain.location: both */
#define	CYWFM_WL_CC_ROWS	105	/* two-letter countries of regdomain.xml */

/* Where the claim came from; hw.cywfm.country_claim. */
enum cywfmWlCcFrom {
	CYWFM_WL_CC_NONE = 0,		/* firmware country not readable */
	CYWFM_WL_CC_TUNABLE,		/* hw.cywfm.country */
	CYWFM_WL_CC_FIRMWARE,		/* the firmware's country */
	CYWFM_WL_CC_UNKNOWN,		/* firmware code without a number */
};

/* The fields of net80211's struct ieee80211_regdomain set at attach. */
struct cywfmWlCcClaim {
	uint16_t	regdomain;
	uint16_t	country;
	char		location;
	char		isocc[2];
};

/* A row of the table: two letters and the ISO 3166 number. */
struct cywfmWlCcRow {
	char		cc[3];
	uint16_t	iso;
};

uint16_t cywfmWlCcIso(const char *cc);
const struct cywfmWlCcRow *cywfmWlCcTable(size_t *n);
enum cywfmWlCcFrom cywfmWlCcDecide(const char *tun, const char *fw,
	    struct cywfmWlCcClaim *out);
const char *cywfmWlCcFromName(enum cywfmWlCcFrom from);

#endif /* _CYWFM_WLCC_H_ */
