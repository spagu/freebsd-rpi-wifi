/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlapsec.c and driver/cywfm_wlapcfg.c:
 * the security of a BSS (open, WEP with each authentication type,
 * WPA2-PSK from hostapd's RSN element, every refused or malformed
 * element), and the exact step lists of a BSS start (open, WEP, WPA2,
 * each variant flag) and stop (nothing saved, everything saved).
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_wlapcfg.h"

static int failures;

int	wlapcfg2Run(void);	/* test_wlapcfg2.c: T54 plans */
int	wlapcfg3Run(void);	/* test_wlapcfg3.c: T62 WPA-PSK, mixed */
int	wlapcfg4Run(void);	/* test_wlapcfg4.c: the start gate */
int	wlapcfg5Run(void);	/* test_wlapcfg5.c: the lost up's retry */

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

#define	C	CYWFM_WL_AP_OP_CMD
#define	V	CYWFM_WL_AP_OP_VAR

/* hostapd's element for wpa=2, rsn_pairwise=CCMP, WPA-PSK, WMM. */
static const uint8_t rsnIe[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0
};

struct exp {
	enum cywfmWlApOp op;
	uint32_t	cmd;
	const char	*name;
	uint32_t	val;
	bool		soft;
};

static void
setBss(struct cywfmWlApBss *b, const uint8_t *ie, size_t ieLen)
{

	memset(b, 0, sizeof(*b));
	memcpy(b->ssid, "T46", 3);
	b->ssidLen = 3;
	b->ch.ctl = b->ch.centre = 6;
	b->ch.width = 20;
	b->regulatory = -1;
	b->rsnIe = ie;
	b->rsnIeLen = ieLen;
	b->privacy = ie != NULL;
	b->wpa2 = ie != NULL;
}

/* plan must hold exactly the n steps of e. */
static void
expect(const struct cywfmWlApPlan *plan, const struct exp *e, size_t n,
    int line)
{
	const struct cywfmWlApStep *s;
	size_t i;

	if (plan->n != n) {
		printf("FAIL line %d: %zu steps, want %zu\n", line, plan->n, n);
		failures++;
		return;
	}
	for (i = 0; i < n; i++) {
		s = &plan->step[i];
		if (s->op != e[i].op || s->cmd != e[i].cmd ||
		    s->val != e[i].val || s->soft != e[i].soft ||
		    (e[i].name == NULL) != (s->name == NULL) ||
		    (s->name != NULL && strcmp(s->name, e[i].name) != 0)) {
			printf("FAIL line %d: step %zu\n", line, i);
			failures++;
		}
	}
}

#define	EXPECT(plan, e)	expect(plan, e, sizeof(e) / sizeof(e[0]), __LINE__)

static enum cywfmWlResult
secOf(const uint8_t *ie, size_t len, struct cywfmWlApSec *sec)
{
	struct cywfmWlApBss b;

	setBss(&b, ie, len);
	return (cywfmWlApSecurity(&b, sec));
}

static void
testSecurity(void)
{
	struct cywfmWlApBss b;
	struct cywfmWlApSec sec;

	setBss(&b, NULL, 0);
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_OPEN && sec.set.wsec == 0 &&
	    sec.set.auth == 0 && sec.set.wpaAuth == 0 && sec.mfp == 0);
	CHECK(sec.wmeBssDisable == CYWFM_WL_AP_UNKNOWN);
	b.privacy = true;
	b.auth = CYWFM_WL_AUTH_SHARED;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_WEP && sec.set.wsec == 1 &&
	    sec.set.auth == 1 && sec.set.wpaAuth == 0);
	b.auth = CYWFM_WL_AUTH_AUTO;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK && sec.set.auth == 2);
	b.auth = (enum cywfmWlAuth)9;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_UNSUPPORTED);
	b.auth = CYWFM_WL_AUTH_OPEN;
	b.wpa1 = true;
	/* T62: WPA1 is offered; hostapd's element has not come yet. */
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_NO_IE);
	CHECK(secOf(rsnIe, sizeof(rsnIe), &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_WPA2 && sec.set.wsec == 4 &&
	    sec.set.wpaAuth == 0x80 && sec.set.auth == 0 && sec.mfp == 0);
	CHECK(sec.wmeBssDisable == 0);
	setBss(&b, rsnIe, sizeof(rsnIe));
	b.wpa1 = true;
	b.wmeOffAlways = true;
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_OK);
	CHECK(sec.sec == CYWFM_WL_SEC_WPA2 && sec.wmeBssDisable == 1);
}

/* The hostapd element with byte i replaced by v, cut to len bytes. */
static enum cywfmWlResult
rsnWith(size_t i, uint8_t v, size_t len, uint8_t bodyLen)
{
	struct cywfmWlApSec sec;
	uint8_t ie[sizeof(rsnIe)];

	memcpy(ie, rsnIe, sizeof(ie));
	ie[i] = v;
	ie[1] = bodyLen;
	return (secOf(ie, len, &sec));
}

static void
testRsn(void)
{
	static const uint8_t twoPw[] = { 48, 16, 1, 0, 0x00, 0x0f, 0xac, 4,
	    2, 0, 0x00, 0x0f, 0xac, 4, 0x00, 0x0f, 0xac, 2 };
	static const uint8_t noCaps[] = { 48, 18, 1, 0, 0x00, 0x0f, 0xac, 4,
	    1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 2 };
	struct cywfmWlApBss b;
	struct cywfmWlApSec sec;
	size_t n = sizeof(rsnIe);

	setBss(&b, NULL, 0);
	b.privacy = b.wpa2 = true;
	/* Privacy and the flag set, the element not delivered: a wait. */
	CHECK(cywfmWlApSecurity(&b, &sec) == CYWFM_WL_NO_IE);
	CHECK(secOf(rsnIe, 0, &sec) == CYWFM_WL_NO_IE);
	CHECK(secOf(rsnIe, 1, &sec) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(0, 221, n, 20) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(0, 48, n, 21) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(2, 2, n, 20) == CYWFM_WL_BAD_IE);		/* version */
	CHECK(rsnWith(0, 48, n, 1) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(0, 48, n, 2) == CYWFM_WL_UNSUPPORTED);	/* AKM 1 */
	CHECK(rsnWith(0, 48, n, 5) == CYWFM_WL_BAD_IE);		/* group */
	CHECK(rsnWith(7, 2, n, 20) == CYWFM_WL_UNSUPPORTED);	/* TKIP */
	CHECK(rsnWith(0, 48, n, 6) == CYWFM_WL_UNSUPPORTED);	/* AKM 1 */
	CHECK(rsnWith(0, 48, n, 7) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(8, 0, n, 20) == CYWFM_WL_BAD_IE);		/* 0 suites */
	CHECK(rsnWith(0, 48, n, 11) == CYWFM_WL_BAD_IE);
	CHECK(rsnWith(13, 2, n, 20) == CYWFM_WL_UNSUPPORTED);	/* TKIP */
	CHECK(rsnWith(19, 1, n, 20) == CYWFM_WL_UNSUPPORTED);	/* 802.1X */
	CHECK(rsnWith(19, 6, n, 20) == CYWFM_WL_UNSUPPORTED);	/* SHA256 */
	CHECK(rsnWith(16, 0x50, n, 20) == CYWFM_WL_UNSUPPORTED);	/* OUI */
	CHECK(rsnWith(20, 0x80, n, 20) == CYWFM_WL_UNSUPPORTED);	/* MFPC */
	CHECK(rsnWith(20, 0x40, n, 20) == CYWFM_WL_UNSUPPORTED);	/* MFPR */
	CHECK(rsnWith(0, 48, n, 19) == CYWFM_WL_BAD_IE);	/* caps cut */
	CHECK(secOf(twoPw, sizeof(twoPw), &sec) == CYWFM_WL_UNSUPPORTED);
	CHECK(secOf(noCaps, sizeof(noCaps), &sec) == CYWFM_WL_OK);
	CHECK(sec.wmeBssDisable == 1);
}

static const struct exp openStart[] = {
	{ V, 0, "mpc", 0, true }, { V, 0, "arp_ol", 0, true },
	{ V, 0, "arpoe", 0, true }, { V, 0, "ndoe", 0, true },
	{ C, 76, NULL, 100, false }, { C, 78, NULL, 2, false },
	{ C, 3, NULL, 1, false }, { V, 0, "apsta", 0, true },
	{ C, 20, NULL, 1, false }, { C, 118, NULL, 1, false },
	{ V, 0, "chanspec", 0x1006, false }, { C, 2, NULL, 1, false },
	{ C, 22, NULL, 0, false }, { C, 134, NULL, 0, false },
	{ V, 0, "mfp", 0, true }, { C, 165, NULL, 0, false },
	{ CYWFM_WL_AP_OP_SSID, 26, NULL, 0, false },
	{ V, 0, "closednet", 0, false }, { V, 0, "ap_isolate", 0, true }
};

static void
testOpen(void)
{
	struct cywfmWlApPlan plan;
	struct cywfmWlApBss b;

	setBss(&b, NULL, 0);
	b.bintval = 100;
	b.dtim = 2;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, openStart);
	CHECK(cywfmBcdcGetLe32(plan.ssidParams) == 3);
	CHECK(memcmp(plan.ssidParams + 4, "T46", 3) == 0);
	CHECK(plan.ssidParams[36] == 0 && plan.ssidParams[41] == 0);
	CHECK(cywfmBcdcGetLe32(plan.ssidParams + 44) == 0);
}

static const struct exp wepStart[] = {
	{ V, 0, "mpc", 0, true }, { V, 0, "arp_ol", 0, true },
	{ V, 0, "arpoe", 0, true }, { V, 0, "ndoe", 0, true },
	{ C, 47, NULL, 1, true },
	{ C, 3, NULL, 1, false }, { V, 0, "apsta", 0, true },
	{ C, 20, NULL, 1, false }, { C, 118, NULL, 1, false },
	{ V, 0, "chanspec", 0xd024, false }, { C, 2, NULL, 1, false },
	{ V, 0, "auth", 1, false }, { V, 0, "wsec", 1, false },
	{ V, 0, "mfp", 0, true }, { V, 0, "wpa_auth", 0, false },
	{ CYWFM_WL_AP_OP_KEYS, 0, NULL, 0, false },
	{ C, 236, NULL, 2, true },
	{ CYWFM_WL_AP_OP_SSID, 26, NULL, 0, false },
	{ V, 0, "closednet", 1, false }, { V, 0, "ap_isolate", 1, false }
};

static void
testWep(void)
{
	struct cywfmWlApPlan plan;
	struct cywfmWlApBss b;

	setBss(&b, NULL, 0);
	b.privacy = true;
	b.auth = CYWFM_WL_AUTH_SHARED;
	b.wepTxKey = 2;
	b.ch.ctl = b.ch.centre = 36;
	b.ch.band = CYWFM_WL_BAND_5G;
	b.ch.dualband = true;
	b.hidden = true;
	b.isolate = true;
	b.regulatory = 1;
	b.secVars = true;
	b.bssidBcast = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, wepStart);
	CHECK(plan.ssidParams[36] == 0xff && plan.ssidParams[41] == 0xff);
	b.wepTxKey = 4;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_KEY && plan.n == 0);
}

static const struct exp wpa2Sec[] = {
	{ V, 0, "wme_bss_disable", 0, false },
	{ C, 22, NULL, 0, false }, { C, 134, NULL, 4, false },
	{ V, 0, "mfp", 0, false }, { C, 165, NULL, 0x80, false },
	{ CYWFM_WL_AP_OP_KEYS, 0, NULL, 0, false },
	{ CYWFM_WL_AP_OP_SSID, 26, NULL, 0, false }
};

static void
testWpa2(void)
{
	struct cywfmWlApPlan plan, part;
	struct cywfmWlApBss b;

	setBss(&b, rsnIe, sizeof(rsnIe));
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_OK);
	CHECK(plan.n == 19 && plan.step[9].cmd == 2);
	memset(&part, 0, sizeof(part));
	memcpy(part.step, plan.step + 10, 7 * sizeof(plan.step[0]));
	part.n = 7;
	EXPECT(&part, wpa2Sec);
}

static void
testStartBad(void)
{
	struct cywfmWlApPlan plan;
	struct cywfmWlApBss b;

	setBss(&b, NULL, 0);
	b.ch.ctl = 52;
	b.ch.centre = 54;
	b.ch.width = 40;		/* not listed: no wide list */
	b.ch.band = CYWFM_WL_BAND_5G;
	b.ch.dualband = true;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_UNSUPPORTED);
	CHECK(plan.n == 0);
	setBss(&b, NULL, 0);
	b.bintval = 0x10000;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_LEN);
	b.bintval = 0;
	b.dtim = 256;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_LEN);
	b.dtim = 0;
	b.ssidLen = 0;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_NO_SSID && plan.n == 0);
	b.ssidLen = 33;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_SSID);
	/*
	 * T74: an empty SSID is a wait whatever else is missing, so that
	 * no refusal is counted for a start hostapd has not finished.
	 */
	setBss(&b, NULL, 0);
	b.privacy = true;
	b.wpa2 = true;			/* element not delivered yet */
	b.ssidLen = 0;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_NO_SSID && plan.n == 0);
	setBss(&b, rsnIe, 3);		/* unreadable element */
	b.ssidLen = 0;
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_NO_SSID);
	setBss(&b, NULL, 0);
	b.ssidLen = 33;			/* over-long stays a refusal */
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_SSID);
	setBss(&b, rsnIe, 3);
	CHECK(cywfmWlApConfig(&b, &plan) == CYWFM_WL_BAD_IE);
}

static const struct exp stopBare[] = {
	{ CYWFM_WL_AP_OP_WAIT, 0, NULL, 400, true },
	{ V, 0, "closednet", 0, true },
	{ CYWFM_WL_AP_OP_SSID, 26, NULL, 0, true },
	{ C, 3, NULL, 1, true }, { C, 118, NULL, 0, true },
	{ C, 2, NULL, 1, true }, { V, 0, "mpc", 1, true }
};

static const struct exp stopFull[] = {
	{ CYWFM_WL_AP_OP_WAIT, 0, NULL, 400, true },
	{ V, 0, "closednet", 0, true },
	{ CYWFM_WL_AP_OP_SSID, 26, NULL, 0, true },
	{ C, 3, NULL, 1, true }, { C, 118, NULL, 0, true },
	{ C, 47, NULL, 0, true },
	{ C, 2, NULL, 1, true }, { V, 0, "mpc", 1, true },
	{ V, 0, "arp_ol", 9, true }, { V, 0, "arpoe", 1, true },
	{ V, 0, "ndoe", 1, true }, { V, 0, "mfp", 1, true },
	{ V, 0, "wme_bss_disable", 0, true }
};

static void
testStop(void)
{
	struct cywfmWlApSaved s = { -1, -1, -1, -1, -1, -1 };
	struct cywfmWlApPlan plan;
	size_t i;
	int zero = 1;

	CHECK(cywfmWlApConfigStop(&s, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, stopBare);
	for (i = 0; i < sizeof(plan.ssidParams); i++)
		zero &= plan.ssidParams[i] == 0;
	CHECK(zero);
	s.regulatory = 0x100000000LL;	/* not a 32-bit value: skipped */
	CHECK(cywfmWlApConfigStop(&s, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, stopBare);
	s = (struct cywfmWlApSaved){ 9, 1, 1, 1, 0, 0 };
	CHECK(cywfmWlApConfigStop(&s, &plan) == CYWFM_WL_OK);
	EXPECT(&plan, stopFull);
}

int
main(void)
{

	testSecurity();
	testRsn();
	testOpen();
	testWep();
	testWpa2();
	testStartBad();
	testStop();
	failures += wlapcfg2Run();
	failures += wlapcfg3Run();
	failures += wlapcfg4Run();
	failures += wlapcfg5Run();
	if (failures != 0) {
		printf("test_wlapcfg: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_wlapcfg: all tests passed\n");
	return (0);
}
