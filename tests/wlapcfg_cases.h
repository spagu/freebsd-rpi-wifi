/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The access point plans of a single-interface run (bsscfg 0), written
 * out as text: one line per step (op, command, name, value, soft) and
 * one line with the SET_SSID parameters in hex.  tests/test_wlapcfg2.c
 * compares this text with fixtures/wlapcfg-primary.inc, which was
 * written by the same code against cywfm_wlapcfg.c as it was before
 * the second interface was added (tests/Makefile, target wlapcfg-golden): the plans of
 * interface 0 must stay byte for byte what they were.
 */

#ifndef _WLAPCFG_CASES_H_
#define	_WLAPCFG_CASES_H_

#include <stdio.h>
#include <string.h>

#include "cywfm_wlapcfg.h"

#define	WLAPCFG_CASES	9

/* hostapd's element for wpa=2, rsn_pairwise=CCMP, WPA-PSK, WMM. */
static const uint8_t casesRsnIe[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0
};

static struct cywfmWlWide casesWide;

/* The start of case n into b (n < 7); the stops are cases 7 and 8. */
static void
casesBss(unsigned n, struct cywfmWlApBss *b)
{

	memset(b, 0, sizeof(*b));
	memcpy(b->ssid, "T46", 3);
	b->ssidLen = 3;
	b->ch.ctl = b->ch.centre = 6;
	b->ch.width = 20;
	b->regulatory = -1;
	switch (n) {
	case 0:
		b->bintval = 100;
		b->dtim = 2;
		break;
	case 1:
		b->ch.ctl = b->ch.centre = 11;
		b->hidden = b->isolate = true;
		b->regulatory = 0;
		break;
	case 2:
	case 3:
		b->privacy = true;
		b->auth = n == 2 ? CYWFM_WL_AUTH_SHARED : CYWFM_WL_AUTH_AUTO;
		b->wepTxKey = n == 2 ? 2 : 0;
		b->ch.ctl = b->ch.centre = 36;
		b->ch.band = CYWFM_WL_BAND_5G;
		b->ch.dualband = true;
		b->secVars = b->bssidBcast = n == 2;
		b->regulatory = n == 2 ? 1 : -1;
		break;
	default:
		b->privacy = b->wpa2 = true;
		b->rsnIe = casesRsnIe;
		b->rsnIeLen = sizeof(casesRsnIe);
		if (n == 5) {
			b->secVars = b->wmeOffAlways = true;
			b->ch.ctl = b->ch.centre = 149;
			b->ch.band = CYWFM_WL_BAND_5G;
			b->ch.dualband = true;
		}
		if (n == 6) {
			memset(&casesWide, 0, sizeof(casesWide));
			casesWide.bits[36] = CYWFM_WL_WIDE_40U;
			b->ch.ctl = 36;
			b->ch.centre = 38;
			b->ch.width = 40;
			b->ch.band = CYWFM_WL_BAND_5G;
			b->ch.dualband = true;
			b->ch.wide = &casesWide;
		}
		break;
	}
}

/* The plan of case n: starts 0-6, the stop with nothing saved, with all. */
static enum cywfmWlResult
casesPlan(unsigned n, struct cywfmWlApPlan *plan)
{
	struct cywfmWlApSaved s = { -1, -1, -1, -1, -1, -1 };
	struct cywfmWlApBss b;

	if (n >= 7) {
		if (n == 8)
			s = (struct cywfmWlApSaved){ 9, 1, 1, 1, 0, 0 };
		return (cywfmWlApConfigStop(&s, plan));
	}
	casesBss(n, &b);
	return (cywfmWlApConfig(&b, plan));
}

/* The plan as text into out (size bytes); the length written. */
static size_t
casesText(const struct cywfmWlApPlan *plan, char *out, size_t size)
{
	const struct cywfmWlApStep *s;
	size_t i, len = 0;

	out[0] = '\0';
	for (i = 0; i < plan->n && len < size; i++) {
		s = &plan->step[i];
		len += (size_t)snprintf(out + len, size - len, "%d %u %s %u %d\n",
		    (int)s->op, s->cmd, s->name != NULL ? s->name : "-", s->val,
		    (int)s->soft);
	}
	for (i = 0; i < sizeof(plan->ssidParams) && len < size; i++)
		len += (size_t)snprintf(out + len, size - len, "%02x",
		    plan->ssidParams[i]);
	if (len < size)
		len += (size_t)snprintf(out + len, size - len, "\n");
	return (len);
}

#endif /* _WLAPCFG_CASES_H_ */
