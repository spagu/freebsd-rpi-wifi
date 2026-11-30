/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for T62 in driver/cywfm_wlapsec.c and
 * driver/cywfm_wlapcfg.c: an access point with WPA-PSK (WPA1 alone,
 * from hostapd's WPA element) and with WPA/WPA2 mixed (both elements):
 * the security values, the exact security steps of the start, and every
 * refused or malformed element.  Called from test_wlapcfg.c.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlapcfg.h"

int	wlapcfg3Run(void);

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* hostapd's WPA element for wpa=1, wpa_pairwise=TKIP, WPA-PSK. */
static const uint8_t wpaIe[] = {
	221, 22, 0x00, 0x50, 0xf2, 1, 1, 0, 0x00, 0x50, 0xf2, 2,
	1, 0, 0x00, 0x50, 0xf2, 2, 1, 0, 0x00, 0x50, 0xf2, 2
};

/* The RSN element of wpa=3, wpa_pairwise=TKIP, rsn_pairwise=CCMP: the
 * group cipher is the weaker one, TKIP. */
static const uint8_t mixRsn[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 2, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0
};

/* hostapd's elements with two pairwise ciphers in each (wpa_pairwise=
 * CCMP TKIP, rsn_pairwise=CCMP TKIP): hostapd writes CCMP first, the
 * firmware's own elements list TKIP first (Pi 5 run v4b, T73). */
static const uint8_t wpaTwo[] = {
	221, 26, 0x00, 0x50, 0xf2, 1, 1, 0, 0x00, 0x50, 0xf2, 2,
	2, 0, 0x00, 0x50, 0xf2, 4, 0x00, 0x50, 0xf2, 2,
	1, 0, 0x00, 0x50, 0xf2, 2
};
static const uint8_t rsnTwo[] = {
	48, 24, 1, 0, 0x00, 0x0f, 0xac, 2, 2, 0, 0x00, 0x0f, 0xac, 4,
	0x00, 0x0f, 0xac, 2, 1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0
};

static void
bssWpa(struct cywfmWlApBss *b, const uint8_t *wpa, size_t wpaLen,
    const uint8_t *rsn, size_t rsnLen)
{

	memset(b, 0, sizeof(*b));
	memcpy(b->ssid, "T62", 3);
	b->ssidLen = 3;
	b->ch.ctl = b->ch.centre = 6;
	b->ch.width = 20;
	b->regulatory = -1;
	b->privacy = b->wpa1 = true;
	b->wpa2 = rsn != NULL;
	b->wpaIe = wpa;
	b->wpaIeLen = wpaLen;
	b->rsnIe = rsn;
	b->rsnIeLen = rsnLen;
}

/* The WPA1-only result for the element wpa with byte i set to v. */
static enum cywfmWlResult
wpaWith(size_t i, uint8_t v, size_t len, struct cywfmWlApSec *sec)
{
	struct cywfmWlApBss b;
	uint8_t ie[sizeof(wpaIe)];

	memcpy(ie, wpaIe, sizeof(ie));
	if (i < sizeof(ie))
		ie[i] = v;
	bssWpa(&b, ie, len, NULL, 0);
	return (cywfmWlApSecurity(&b, sec));
}

static void
testWpa1(void)
{
	struct cywfmWlApSec sec;
	size_t n = sizeof(wpaIe);

	CHECK(wpaWith(n, 0, n, &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_WPA && sec.set.wsec == 2 &&
	    sec.set.wpaAuth == 0x04 && sec.set.auth == 0 && sec.mfp == 0 &&
	    sec.set.handshake);
	CHECK(sec.wmeBssDisable == CYWFM_WL_AP_UNKNOWN);
	/* CCMP pairwise (wpa_pairwise=CCMP): group TKIP still, wsec 6. */
	CHECK(wpaWith(17, 4, n, &sec) == CYWFM_WL_OK && sec.set.wsec == 6);
	CHECK(wpaWith(11, 4, n, &sec) == CYWFM_WL_OK && sec.set.wsec == 6);
	/* Refused ciphers and AKMs. */
	CHECK(wpaWith(11, 1, n, &sec) == CYWFM_WL_UNSUPPORTED);	/* WEP-40 */
	CHECK(wpaWith(17, 5, n, &sec) == CYWFM_WL_UNSUPPORTED);	/* WEP-104 */
	CHECK(wpaWith(23, 1, n, &sec) == CYWFM_WL_UNSUPPORTED);	/* 802.1X */
	CHECK(wpaWith(20, 0xac, n, &sec) == CYWFM_WL_UNSUPPORTED);	/* OUI */
	/* Malformed: not a WPA element, cut, other version. */
	CHECK(wpaWith(0, 48, n, &sec) == CYWFM_WL_BAD_IE);
	CHECK(wpaWith(5, 2, n, &sec) == CYWFM_WL_BAD_IE);	/* WME */
	CHECK(wpaWith(3, 0x51, n, &sec) == CYWFM_WL_BAD_IE);	/* OUI */
	CHECK(wpaWith(6, 2, n, &sec) == CYWFM_WL_BAD_IE);	/* version */
	CHECK(wpaWith(1, 3, n, &sec) == CYWFM_WL_BAD_IE);	/* short */
	CHECK(wpaWith(1, 4, n, &sec) == CYWFM_WL_BAD_IE);	/* no version */
	CHECK(wpaWith(n, 0, 5, &sec) == CYWFM_WL_BAD_IE);
	CHECK(wpaWith(n, 0, n - 1, &sec) == CYWFM_WL_BAD_IE);
	CHECK(wpaWith(12, 0, n, &sec) == CYWFM_WL_BAD_IE);	/* 0 suites */
	CHECK(wpaWith(1, 9, n, &sec) == CYWFM_WL_BAD_IE);	/* group cut */
	/* Absent fields: group and pairwise TKIP, but the AKM 802.1X. */
	CHECK(wpaWith(1, 6, n, &sec) == CYWFM_WL_UNSUPPORTED);
	CHECK(wpaWith(1, 10, n, &sec) == CYWFM_WL_UNSUPPORTED);
	CHECK(wpaWith(1, 16, n, &sec) == CYWFM_WL_UNSUPPORTED);
	CHECK(wpaWith(1, 12, n, &sec) == CYWFM_WL_BAD_IE);	/* list cut */
	CHECK(wpaWith(1, 11, n, &sec) == CYWFM_WL_BAD_IE);	/* count cut */
	CHECK(wpaWith(n, 0, 0, &sec) == CYWFM_WL_NO_IE);	/* empty: not delivered */
}

/* The WPA element with capabilities: 0 is fine, 802.11w bits are not. */
static void
testWpaCaps(void)
{
	struct cywfmWlApBss b;
	struct cywfmWlApSec sec;
	uint8_t ie[sizeof(wpaIe) + 2];

	memcpy(ie, wpaIe, sizeof(wpaIe));
	ie[1] = 24;
	ie[24] = 0;
	ie[25] = 0;
	bssWpa(&b, ie, sizeof(ie), NULL, 0);
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK);
	ie[24] = 0x80;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_UNSUPPORTED);
	ie[1] = 23;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_BAD_IE);
	bssWpa(&b, NULL, 0, NULL, 0);
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_NO_IE);
}

static void
testMixed(void)
{
	struct cywfmWlApBss b;
	struct cywfmWlApSec sec;
	uint8_t rsn[sizeof(mixRsn)];
	uint8_t wpa[sizeof(wpaIe)];

	/* T73: wpa_pairwise=TKIP, rsn_pairwise=CCMP (the Pi 5 run v4b):
	 * wsec 6 would list TKIP and CCMP in both elements, hostapd's own
	 * list TKIP and CCMP: the client fails at message 3: refused. */
	bssWpa(&b, wpaIe, sizeof(wpaIe), mixRsn, sizeof(mixRsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_PAIR_DIFF);
	/* Two ciphers in each element: the firmware's order differs. */
	bssWpa(&b, wpaTwo, sizeof(wpaTwo), rsnTwo, sizeof(rsnTwo));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_PAIR_DIFF);
	/* The same single pairwise cipher in both, TKIP: expressible. */
	memcpy(rsn, mixRsn, sizeof(rsn));
	rsn[13] = 2;
	bssWpa(&b, wpaIe, sizeof(wpaIe), rsn, sizeof(rsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_WPA2 && sec.set.wsec == 2 &&
	    sec.set.wpaAuth == 0x84 && sec.mfp == 0 && sec.wmeBssDisable == 0);
	b.wmeOffAlways = true;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK &&
	    sec.wmeBssDisable == 1);
	/* CCMP in both, group CCMP: expressible, wsec 4. */
	memcpy(wpa, wpaIe, sizeof(wpa));
	wpa[11] = wpa[17] = 4;
	rsn[7] = rsn[13] = 4;
	bssWpa(&b, wpa, sizeof(wpa), rsn, sizeof(rsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK &&
	    sec.set.wsec == 4 && sec.set.wpaAuth == 0x84);
	/* The same CCMP pairwise but a TKIP group: wsec 6 would list both. */
	wpa[11] = 2;
	rsn[7] = 2;
	bssWpa(&b, wpa, sizeof(wpa), rsn, sizeof(rsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_PAIR_DIFF);
	/* The two group ciphers must agree: one group key. */
	bssWpa(&b, wpaIe, sizeof(wpaIe), mixRsn, sizeof(mixRsn));
	memcpy(rsn, mixRsn, sizeof(rsn));
	rsn[7] = 4;
	b.rsnIe = rsn;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_UNSUPPORTED);
	/* Without the WPA element: WPA2 alone, TKIP refused as before. */
	bssWpa(&b, NULL, 0, mixRsn, sizeof(mixRsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_UNSUPPORTED);
	/* A bad element of either kind. */
	bssWpa(&b, wpaIe, 4, mixRsn, sizeof(mixRsn));
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_BAD_IE);
	bssWpa(&b, wpaIe, sizeof(wpaIe), mixRsn, 3);
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_BAD_IE);
	bssWpa(&b, wpaIe, sizeof(wpaIe), NULL, 0);
	b.wpa2 = true;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_NO_IE);
}

/* The security steps (11-18) of a start: kind, command or name, value,
 * soft. */
static bool
steps(const struct cywfmWlApPlan *p, size_t from, const char *const *want,
    const uint32_t *val, size_t n)
{
	const struct cywfmWlApStep *s;
	char name[16];
	size_t i;

	for (i = 0; i < n; i++) {
		s = &p->step[from + i];
		if (s->op == CYWFM_WL_AP_OP_VAR)
			snprintf(name, sizeof(name), "%s", s->name);
		else
			snprintf(name, sizeof(name), "%d:%u", (int)s->op, s->cmd);
		if (strcmp(name, want[i]) != 0 || s->val != val[i] || s->soft) {
			printf("FAIL %s: step %zu is %s %u\n", __FILE__,
			    from + i, name, s->val);
			return (false);
		}
	}
	return (true);
}

static void
testPlans(void)
{
	static const char *const wpa1Want[] = { "1:22", "1:134", "mfp",
	    "1:165", "4:0", "3:26" };
	static const uint32_t wpa1Val[] = { 0, 2, 0, 0x04, 0, 0 };
	static const char *const mixWant[] = { "wme_bss_disable", "auth",
	    "wsec", "mfp", "wpa_auth", "4:0", "3:26" };
	static const uint32_t mixVal[] = { 0, 0, 2, 0, 0x84, 0, 0 };
	struct cywfmWlApPlan plan;
	struct cywfmWlApBss b;
	uint8_t rsn[sizeof(mixRsn)];

	/* WPA-PSK: no wme_bss_disable, mfp a hard step as for WPA2. */
	bssWpa(&b, wpaIe, sizeof(wpaIe), NULL, 0);
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	CHECK(plan.n == 18 && plan.step[9].cmd == 2);
	CHECK(steps(&plan, 10, wpa1Want, wpa1Val, 6));
	/* Mixed, security as variables (hw.cywfm.ap_sec_vars=1). */
	memcpy(rsn, mixRsn, sizeof(rsn));
	rsn[13] = 2;		/* TKIP pairwise in both elements */
	bssWpa(&b, wpaIe, sizeof(wpaIe), rsn, sizeof(rsn));
	b.secVars = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	CHECK(plan.n == 19 && steps(&plan, 10, mixWant, mixVal, 7));
	/* Pairwise lists the firmware cannot give: refused, plan empty. */
	bssWpa(&b, wpaIe, sizeof(wpaIe), mixRsn, sizeof(mixRsn));
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_PAIR_DIFF &&
	    plan.n == 0);
	/* A refused element leaves the plan empty. */
	bssWpa(&b, wpaIe, 3, NULL, 0);
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_IE && plan.n == 0);
}

int
wlapcfg3Run(void)
{

	testWpa1();
	testWpaCaps();
	testMixed();
	testPlans();
	return (failures);
}
