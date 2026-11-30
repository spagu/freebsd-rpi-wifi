/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlofl.c (T61): the address table
 * (dedupe, overflow, comparison), the ARP and neighbour discovery
 * offload plans (on, addresses again, off, a forged table too long),
 * the packet filter value and its rule set, the keep-alive value and
 * the keepalive_ms limits.  Every step is checked by name, length and
 * bytes.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "cywfm_wlofl.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

/* Step i is name with a 32-bit value v. */
static int
stepInt(const struct cywfmWlOflPlan *p, size_t i, const char *name,
    uint32_t v)
{

	return (i < p->n && strcmp(p->step[i].name, name) == 0 &&
	    p->step[i].len == 4 && getLe32(p->step[i].val) == v);
}

/* Step i is name with len bytes val (none for len 0). */
static int
stepBytes(const struct cywfmWlOflPlan *p, size_t i, const char *name,
    const uint8_t *val, size_t len)
{

	return (i < p->n && strcmp(p->step[i].name, name) == 0 &&
	    p->step[i].len == len &&
	    (len == 0 || memcmp(p->step[i].val, val, len) == 0));
}

static const uint8_t v4a[4] = { 192, 168, 178, 40 };
static const uint8_t v4b[4] = { 10, 0, 0, 1 };
static const uint8_t v6a[16] = { 0xfe, 0x80, 0, 0, 0, 0, 0, 0,
    0x02, 0x11, 0x22, 0xff, 0xfe, 0x33, 0x44, 0x55 };

static void
testAddrs(void)
{
	struct cywfmWlOflAddrs t, u;
	uint8_t a[4] = { 10, 0, 0, 0 };
	int i;

	cywfmWlOflAddrsInit(&t);
	CHECK(t.n == 0 && !t.over);
	cywfmWlOflAddrAdd(&t, v4a, 4);
	cywfmWlOflAddrAdd(&t, v4a, 4);		/* once only */
	cywfmWlOflAddrAdd(&t, v4b, 4);
	CHECK(t.n == 2 && !t.over);
	CHECK(memcmp(t.a[0], v4a, 4) == 0 && t.a[0][4] == 0);
	cywfmWlOflAddrsInit(&u);
	cywfmWlOflAddrAdd(&u, v4a, 4);
	CHECK(!cywfmWlOflAddrsSame(&t, &u));	/* count differs */
	cywfmWlOflAddrAdd(&u, v4a, 4);
	cywfmWlOflAddrAdd(&u, v4a, 4);
	cywfmWlOflAddrAdd(&u, a, 4);
	CHECK(u.n == 2 && !cywfmWlOflAddrsSame(&t, &u));	/* bytes */
	cywfmWlOflAddrsInit(&u);
	cywfmWlOflAddrAdd(&u, v4a, 4);
	cywfmWlOflAddrAdd(&u, v4b, 4);
	CHECK(cywfmWlOflAddrsSame(&t, &u));
	for (i = 0; i < 12; i++) {
		a[3] = (uint8_t)i;
		cywfmWlOflAddrAdd(&t, a, 4);
	}
	CHECK(t.n == CYWFM_WL_OFL_ADDR_MAX && t.over);
	cywfmWlOflAddrsInit(&u);
	cywfmWlOflAddrAdd(&u, v6a, 16);
	CHECK(u.n == 1 && memcmp(u.a[0], v6a, 16) == 0);
}

static void
testArp(void)
{
	struct cywfmWlOflPlan p;
	struct cywfmWlOflAddrs t;

	cywfmWlOflAddrsInit(&t);
	cywfmWlOflAddrAdd(&t, v4a, 4);
	cywfmWlOflAddrAdd(&t, v4b, 4);
	CHECK(cywfmWlOflArpPlan(&p, CYWFM_WL_OFL_ON, CYWFM_WL_ARP_OL_STA,
	    &t) == CYWFM_WL_OK);
	CHECK(p.n == 5);
	CHECK(stepInt(&p, 0, "arp_ol", 0x9));
	CHECK(stepInt(&p, 1, "arpoe", 1));
	CHECK(stepBytes(&p, 2, "arp_hostip_clear", NULL, 0));
	CHECK(stepBytes(&p, 3, "arp_hostip", v4a, 4));
	CHECK(stepBytes(&p, 4, "arp_hostip", v4b, 4));

	CHECK(cywfmWlOflArpPlan(&p, CYWFM_WL_OFL_ADDRS, 0, &t) ==
	    CYWFM_WL_OK);
	CHECK(p.n == 3 && stepBytes(&p, 0, "arp_hostip_clear", NULL, 0));
	CHECK(stepBytes(&p, 2, "arp_hostip", v4b, 4));

	CHECK(cywfmWlOflArpPlan(&p, CYWFM_WL_OFL_OFF, 0, NULL) ==
	    CYWFM_WL_OK);
	CHECK(p.n == 3 && stepBytes(&p, 0, "arp_hostip_clear", NULL, 0));
	CHECK(stepInt(&p, 1, "arpoe", 0) && stepInt(&p, 2, "arp_ol", 0));

	t.n = CYWFM_WL_OFL_ADDR_MAX + 1;		/* forged */
	CHECK(cywfmWlOflArpPlan(&p, CYWFM_WL_OFL_ON, 0, &t) ==
	    CYWFM_WL_NO_ROOM && p.n == 0);
	t.n = CYWFM_WL_OFL_ADDR_MAX;
	CHECK(cywfmWlOflArpPlan(&p, CYWFM_WL_OFL_ON, 0, &t) == CYWFM_WL_OK);
	CHECK(p.n == 11 && p.n <= CYWFM_WL_OFL_STEP_MAX);
}

static void
testNd(void)
{
	struct cywfmWlOflPlan p;
	struct cywfmWlOflAddrs t;

	cywfmWlOflAddrsInit(&t);
	cywfmWlOflAddrAdd(&t, v6a, 16);
	CHECK(cywfmWlOflNdPlan(&p, CYWFM_WL_OFL_ON, &t) == CYWFM_WL_OK);
	CHECK(p.n == 3 && stepInt(&p, 0, "ndoe", 1));
	CHECK(stepBytes(&p, 1, "nd_hostip_clear", NULL, 0));
	CHECK(stepBytes(&p, 2, "nd_hostip", v6a, 16));
	CHECK(cywfmWlOflNdPlan(&p, CYWFM_WL_OFL_ADDRS, &t) == CYWFM_WL_OK);
	CHECK(p.n == 2 && stepBytes(&p, 1, "nd_hostip", v6a, 16));
	CHECK(cywfmWlOflNdPlan(&p, CYWFM_WL_OFL_OFF, NULL) == CYWFM_WL_OK);
	CHECK(p.n == 2 && stepBytes(&p, 0, "nd_hostip_clear", NULL, 0));
	CHECK(stepInt(&p, 1, "ndoe", 0));
	t.n = CYWFM_WL_OFL_ADDR_MAX + 1;
	CHECK(cywfmWlOflNdPlan(&p, CYWFM_WL_OFL_ADDRS, &t) ==
	    CYWFM_WL_NO_ROOM);
	t.n = CYWFM_WL_OFL_ADDR_MAX;
	CHECK(cywfmWlOflNdPlan(&p, CYWFM_WL_OFL_ON, &t) == CYWFM_WL_OK);
	CHECK(p.n == 10);
}

static void
testFilter(void)
{
	static const uint8_t m[2] = { 0xff, 0x0f }, pt[2] = { 0x12, 0x34 };
	static const uint16_t types[] = { 0x0800, 0x0806, 0x86dd, 0x888e };
	uint8_t buf[CYWFM_WL_OFL_VAL_MAX];
	struct cywfmWlOflPlan p;
	const uint8_t *v;
	size_t len, i;

	CHECK(cywfmWlPktFilter(buf, sizeof(buf), 7, true, 30, m, pt, 2,
	    &len) == CYWFM_WL_OK && len == 24);
	CHECK(getLe32(buf) == 7 && getLe32(buf + 4) == 0);
	CHECK(getLe32(buf + 8) == 1 && getLe32(buf + 12) == 30);
	CHECK(getLe32(buf + 16) == 2);
	CHECK(memcmp(buf + 20, m, 2) == 0 && memcmp(buf + 22, pt, 2) == 0);
	CHECK(cywfmWlPktFilter(buf, 19, 7, false, 0, m, pt, 1, &len) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlPktFilter(buf, 23, 7, false, 0, m, pt, 2, &len) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlPktFilter(buf, sizeof(buf), 7, false, 0, m, pt, 0,
	    &len) == CYWFM_WL_NO_ROOM);

	CHECK(cywfmWlOflFilterCount() == 5);
	CHECK(cywfmWlOflFilterPlan(&p, true, CYWFM_WL_PKTF_FORWARD) ==
	    CYWFM_WL_OK);
	CHECK(p.n == 11 && stepInt(&p, 10, "pkt_filter_mode", 1));
	/* Rule 0: unicast, one byte, mask 01 pattern 00. */
	v = p.step[0].val;
	CHECK(strcmp(p.step[0].name, "pkt_filter_add") == 0);
	CHECK(p.step[0].len == 22 && getLe32(v) == CYWFM_WL_PKTF_ID_BASE);
	CHECK(getLe32(v + 8) == 0 && getLe32(v + 16) == 1);
	CHECK(v[20] == 0x01 && v[21] == 0x00);
	for (i = 0; i < 5; i++) {
		v = p.step[2 * i + 1].val;
		CHECK(strcmp(p.step[2 * i + 1].name, "pkt_filter_enable") ==
		    0 && p.step[2 * i + 1].len == 8);
		CHECK(getLe32(v) == CYWFM_WL_PKTF_ID_BASE + i &&
		    getLe32(v + 4) == 1);
	}
	for (i = 1; i < 5; i++) {
		v = p.step[2 * i].val;
		CHECK(p.step[2 * i].len == 48 && getLe32(v + 16) == 14);
		CHECK(getLe32(v) == CYWFM_WL_PKTF_ID_BASE + i);
		CHECK(v[20] == 0x01 && v[32] == 0xff && v[33] == 0xff);
		CHECK(v[34] == 0x01 && v[46] == (types[i - 1] >> 8) &&
		    v[47] == (types[i - 1] & 0xff));
	}

	CHECK(cywfmWlOflFilterPlan(&p, false, 0) == CYWFM_WL_OK);
	CHECK(p.n == 11 && stepInt(&p, 0, "pkt_filter_mode", 0));
	for (i = 0; i < 5; i++) {
		v = p.step[2 * i + 1].val;
		CHECK(strcmp(p.step[2 * i + 1].name, "pkt_filter_enable") ==
		    0 && getLe32(v + 4) == 0);
		CHECK(stepInt(&p, 2 * i + 2, "pkt_filter_delete",
		    CYWFM_WL_PKTF_ID_BASE + (uint32_t)i));
	}
}

static void
testKeepAlive(void)
{
	static const uint8_t d[3] = { 1, 2, 3 };
	uint8_t buf[16];
	size_t len;

	CHECK(cywfmWlKeepAlive(buf, sizeof(buf), 0, 30000, NULL, 0, &len) ==
	    CYWFM_WL_OK && len == 11);
	CHECK(getLe16(buf) == 1 && getLe16(buf + 2) == 11);
	CHECK(getLe32(buf + 4) == 30000 && getLe16(buf + 8) == 0);
	CHECK(buf[10] == 0);
	CHECK(cywfmWlKeepAlive(buf, sizeof(buf), 3, 0, d, 3, &len) ==
	    CYWFM_WL_OK && len == 14);
	CHECK(getLe16(buf + 8) == 3 && buf[10] == 3);
	CHECK(memcmp(buf + 11, d, 3) == 0);
	CHECK(cywfmWlKeepAlive(buf, sizeof(buf), 4, 0, NULL, 0, &len) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlKeepAlive(buf, 10, 0, 0, NULL, 0, &len) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlKeepAlive(buf, 13, 0, 0, d, 3, &len) ==
	    CYWFM_WL_NO_ROOM);
	CHECK(cywfmWlKeepAlive(buf, sizeof(buf), 0, 0, d, 70000, &len) ==
	    CYWFM_WL_NO_ROOM);

	CHECK(cywfmWlKeepAliveMs(0) == 0 && cywfmWlKeepAliveMs(-5) == 0);
	CHECK(cywfmWlKeepAliveMs(10) == CYWFM_WL_KEEP_MS_MIN);
	CHECK(cywfmWlKeepAliveMs(30000) == 30000);
	CHECK(cywfmWlKeepAliveMs(4000000) == CYWFM_WL_KEEP_MS_MAX);
}

/* T61b: the gate of the offload task, every input and the order. */
static void
testGate(void)
{

	CHECK(cywfmWlOflGateOf(true, false, false) == CYWFM_WL_OFL_G_GO);
	CHECK(cywfmWlOflGateOf(false, false, false) == CYWFM_WL_OFL_G_NOT_RUN);
	CHECK(cywfmWlOflGateOf(false, true, true) == CYWFM_WL_OFL_G_NOT_RUN);
	CHECK(cywfmWlOflGateOf(true, true, false) == CYWFM_WL_OFL_G_AP);
	CHECK(cywfmWlOflGateOf(true, true, true) == CYWFM_WL_OFL_G_AP);
	CHECK(cywfmWlOflGateOf(true, false, true) == CYWFM_WL_OFL_G_PROMISC);
}

static void
testNdAbsent(void)
{

	CHECK(cywfmWlOflNdAbsent(EOPNOTSUPP));
	CHECK(!cywfmWlOflNdAbsent(0));
	CHECK(!cywfmWlOflNdAbsent(EBUSY));
	CHECK(!cywfmWlOflNdAbsent(EINVAL));
	CHECK(!cywfmWlOflNdAbsent(ETIMEDOUT));
}

int
main(void)
{

	testAddrs();
	testArp();
	testNd();
	testFilter();
	testKeepAlive();
	testGate();
	testNdAbsent();
	if (failures != 0) {
		printf("test_wlofl: %d failures\n", failures);
		return (1);
	}
	printf("test_wlofl: all passed\n");
	return (0);
}
