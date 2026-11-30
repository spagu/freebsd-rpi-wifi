/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Country claimed at attach; rules in cywfm_wlcc.h.  No kernel
 * dependencies: tested on the host.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlcc.h"

/*
 * The <country> entries of lib/lib80211/regdomain.xml of FreeBSD 15.1
 * whose id is two letters (DEBUG, F2, J1-J5 and K2 left out), sorted by
 * the letters.  ifconfig(8) names a country by this number
 * (print_regdomain(), lib80211_country_findbycc()), so a number it
 * does not know would print as a bare number.
 */
static const struct cywfmWlCcRow cywfmWlCcRows[CYWFM_WL_CC_ROWS] = {
	{ "AE", 784 }, { "AL", 8 }, { "AM", 51 }, { "AR", 32 },
	{ "AT", 40 }, { "AU", 36 }, { "AZ", 31 }, { "BD", 50 },
	{ "BE", 56 }, { "BG", 100 }, { "BH", 48 }, { "BN", 96 },
	{ "BO", 68 }, { "BR", 76 }, { "BY", 112 }, { "BZ", 84 },
	{ "CA", 124 }, { "CH", 756 }, { "CL", 152 }, { "CN", 156 },
	{ "CO", 170 }, { "CR", 188 }, { "CY", 196 }, { "CZ", 203 },
	{ "DE", 276 }, { "DK", 208 }, { "DO", 214 }, { "DZ", 12 },
	{ "EC", 218 }, { "EE", 233 }, { "EG", 818 }, { "ES", 724 },
	{ "FI", 246 }, { "FR", 250 }, { "GB", 826 }, { "GE", 268 },
	{ "GR", 300 }, { "GT", 320 }, { "HK", 344 }, { "HN", 340 },
	{ "HR", 191 }, { "HU", 348 }, { "ID", 360 }, { "IE", 372 },
	{ "IL", 376 }, { "IN", 356 }, { "IR", 364 }, { "IS", 352 },
	{ "IT", 380 }, { "JM", 388 }, { "JO", 400 }, { "JP", 392 },
	{ "KP", 408 }, { "KR", 410 }, { "KW", 414 }, { "KZ", 398 },
	{ "LB", 422 }, { "LI", 438 }, { "LK", 144 }, { "LT", 440 },
	{ "LU", 442 }, { "LV", 428 }, { "MA", 504 }, { "MC", 492 },
	{ "MK", 807 }, { "MO", 446 }, { "MT", 470 }, { "MX", 484 },
	{ "MY", 458 }, { "NL", 528 }, { "NO", 578 }, { "NP", 524 },
	{ "NZ", 554 }, { "OM", 512 }, { "PA", 591 }, { "PE", 604 },
	{ "PH", 608 }, { "PK", 586 }, { "PL", 616 }, { "PR", 630 },
	{ "PT", 620 }, { "QA", 634 }, { "RO", 642 }, { "RU", 643 },
	{ "SA", 682 }, { "SE", 752 }, { "SG", 702 }, { "SI", 705 },
	{ "SK", 703 }, { "SV", 222 }, { "SY", 760 }, { "TH", 764 },
	{ "TN", 788 }, { "TR", 792 }, { "TT", 780 }, { "TW", 158 },
	{ "UA", 804 }, { "US", 840 }, { "UY", 858 }, { "UZ", 860 },
	{ "VE", 862 }, { "VN", 704 }, { "YE", 887 }, { "ZA", 710 },
	{ "ZW", 716 },
};

/* The table, for the test of its order. */
const struct cywfmWlCcRow *
cywfmWlCcTable(size_t *n)
{

	*n = CYWFM_WL_CC_ROWS;
	return (cywfmWlCcRows);
}

/*
 * ISO 3166 number of two upper-case letters as the firmware gives them
 * (cywfmWlCountryGet()); 0 when regdomain.xml has none.  Read once per
 * attach, so a plain search.
 */
uint16_t
cywfmWlCcIso(const char *cc)
{
	size_t i;

	if (cc == NULL || cc[0] == '\0' || cc[1] == '\0' || cc[2] != '\0')
		return (0);
	for (i = 0; i < CYWFM_WL_CC_ROWS; i++)
		if (cywfmWlCcRows[i].cc[0] == cc[0] &&
		    cywfmWlCcRows[i].cc[1] == cc[1])
			return (cywfmWlCcRows[i].iso);
	return (0);
}

/*
 * The claim for net80211 from the tunable (tun, may be NULL or empty)
 * and the firmware's country after the tunable was sent (fw, NULL when
 * it was not readable).  out is all zero when nothing is claimed.
 */
enum cywfmWlCcFrom
cywfmWlCcDecide(const char *tun, const char *fw, struct cywfmWlCcClaim *out)
{
	uint16_t iso;

	memset(out, 0, sizeof(*out));
	if (tun != NULL && tun[0] != '\0' && tun[1] != '\0') {
		out->regdomain = CYWFM_WL_CC_SKU_DEBUG;
		out->location = CYWFM_WL_CC_ANYWHERE;
		out->isocc[0] = tun[0];
		out->isocc[1] = tun[1];
		return (CYWFM_WL_CC_TUNABLE);
	}
	if (fw == NULL)
		return (CYWFM_WL_CC_NONE);
	iso = cywfmWlCcIso(fw);
	if (iso == 0)
		return (CYWFM_WL_CC_UNKNOWN);
	out->regdomain = CYWFM_WL_CC_SKU_DEBUG;
	out->country = iso;
	out->location = CYWFM_WL_CC_ANYWHERE;
	out->isocc[0] = fw[0];
	out->isocc[1] = fw[1];
	return (CYWFM_WL_CC_FIRMWARE);
}

/* Text of a source, for the attach line. */
const char *
cywfmWlCcFromName(enum cywfmWlCcFrom from)
{

	switch (from) {
	case CYWFM_WL_CC_NONE:
		return ("firmware country not readable");
	case CYWFM_WL_CC_TUNABLE:
		return ("hw.cywfm.country");
	case CYWFM_WL_CC_FIRMWARE:
		return ("firmware country");
	case CYWFM_WL_CC_UNKNOWN:
		return ("firmware country without a net80211 code");
	}
	return ("?");
}
