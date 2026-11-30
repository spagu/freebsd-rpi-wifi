/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Offload plans of a running station (T61); layouts and order in
 * cywfm_wlofl.h and docs/fw-offloads.md.
 */

#ifndef _KERNEL
#include <errno.h>
#include <string.h>
#endif

#include "cywfm_wlofl.h"

/*
 * Packet filter rules: the frames the host keeps.  Unicast frames all
 * pass (rule 0: the group bit of the destination is 0); group frames
 * pass only with an EtherType the FreeBSD stack or wpa_supplicant
 * takes: IPv4, ARP, IPv6, EAPOL.  Any other group frame is the kind
 * ether_input() would drop.
 */
static const uint16_t cywfmWlPktfTypes[] = { 0x0800, 0x0806, 0x86dd,
    0x888e };
#define	CYWFM_WL_PKTF_ETH_LEN	14	/* destination, source, type */

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void
putLe32(uint8_t *p, uint32_t v)
{

	putLe16(p, (uint16_t)v);
	putLe16(p + 2, (uint16_t)(v >> 16));
}

void
cywfmWlOflAddrsInit(struct cywfmWlOflAddrs *t)
{

	memset(t, 0, sizeof(*t));
}

/* Add len (4 or 16) bytes once; past the table's end only mark it. */
void
cywfmWlOflAddrAdd(struct cywfmWlOflAddrs *t, const uint8_t *addr,
    size_t len)
{
	size_t i;

	for (i = 0; i < t->n; i++)
		if (memcmp(t->a[i], addr, len) == 0)
			return;
	if (t->n == CYWFM_WL_OFL_ADDR_MAX) {
		t->over = true;
		return;
	}
	memset(t->a[t->n], 0, sizeof(t->a[t->n]));
	memcpy(t->a[t->n], addr, len);
	t->n++;
}

bool
cywfmWlOflAddrsSame(const struct cywfmWlOflAddrs *a,
    const struct cywfmWlOflAddrs *b)
{

	return (a->n == b->n && memcmp(a->a, b->a, a->n * sizeof(a->a[0])) ==
	    0);
}

static void
cywfmWlOflBytes(struct cywfmWlOflPlan *plan, const char *name,
    const uint8_t *val, size_t len)
{
	struct cywfmWlOflStep *s = &plan->step[plan->n++];

	s->name = name;
	memset(s->val, 0, sizeof(s->val));
	if (len > 0)
		memcpy(s->val, val, len);
	s->len = len;
}

static void
cywfmWlOflInt(struct cywfmWlOflPlan *plan, const char *name, uint32_t v)
{
	uint8_t b[4];

	putLe32(b, v);
	cywfmWlOflBytes(plan, name, b, sizeof(b));
}

/* The host table: cleared, then each address. */
static void
cywfmWlOflTable(struct cywfmWlOflPlan *plan, const char *clear,
    const char *add, const struct cywfmWlOflAddrs *t, size_t len)
{
	size_t i;

	cywfmWlOflBytes(plan, clear, NULL, 0);
	for (i = 0; i < t->n; i++)
		cywfmWlOflBytes(plan, add, t->a[i], len);
}

/* Off: table cleared, then arpoe 0, arp_ol 0 (the order of the start). */
enum cywfmWlResult
cywfmWlOflArpPlan(struct cywfmWlOflPlan *plan, enum cywfmWlOflOp op,
    uint32_t mode, const struct cywfmWlOflAddrs *v4)
{

	plan->n = 0;
	if (op == CYWFM_WL_OFL_OFF) {
		cywfmWlOflBytes(plan, "arp_hostip_clear", NULL, 0);
		cywfmWlOflInt(plan, "arpoe", 0);
		cywfmWlOflInt(plan, "arp_ol", 0);
		return (CYWFM_WL_OK);
	}
	if (v4->n > CYWFM_WL_OFL_ADDR_MAX)
		return (CYWFM_WL_NO_ROOM);
	if (op == CYWFM_WL_OFL_ON) {
		cywfmWlOflInt(plan, "arp_ol", mode);
		cywfmWlOflInt(plan, "arpoe", 1);
	}
	cywfmWlOflTable(plan, "arp_hostip_clear", "arp_hostip", v4,
	    CYWFM_WL_OFL_V4_LEN);
	return (CYWFM_WL_OK);
}

enum cywfmWlResult
cywfmWlOflNdPlan(struct cywfmWlOflPlan *plan, enum cywfmWlOflOp op,
    const struct cywfmWlOflAddrs *v6)
{

	plan->n = 0;
	if (op == CYWFM_WL_OFL_OFF) {
		cywfmWlOflBytes(plan, "nd_hostip_clear", NULL, 0);
		cywfmWlOflInt(plan, "ndoe", 0);
		return (CYWFM_WL_OK);
	}
	if (v6->n > CYWFM_WL_OFL_ADDR_MAX)
		return (CYWFM_WL_NO_ROOM);
	if (op == CYWFM_WL_OFL_ON)
		cywfmWlOflInt(plan, "ndoe", 1);
	cywfmWlOflTable(plan, "nd_hostip_clear", "nd_hostip", v6,
	    CYWFM_WL_OFL_V6_LEN);
	return (CYWFM_WL_OK);
}

/* One "pkt_filter_add" value of type 0 (pattern match). */
enum cywfmWlResult
cywfmWlPktFilter(uint8_t *buf, size_t bufSize, uint32_t id, bool negate,
    uint32_t offset, const uint8_t *mask, const uint8_t *pattern, size_t n,
    size_t *outLen)
{

	if (n == 0 || bufSize < CYWFM_WL_PKTF_FIXED ||
	    (bufSize - CYWFM_WL_PKTF_FIXED) / 2 < n)
		return (CYWFM_WL_NO_ROOM);
	putLe32(buf, id);
	putLe32(buf + 4, 0);
	putLe32(buf + 8, negate ? 1 : 0);
	putLe32(buf + 12, offset);
	putLe32(buf + 16, (uint32_t)n);
	memcpy(buf + CYWFM_WL_PKTF_FIXED, mask, n);
	memcpy(buf + CYWFM_WL_PKTF_FIXED + n, pattern, n);
	*outLen = CYWFM_WL_PKTF_FIXED + 2 * n;
	return (CYWFM_WL_OK);
}

size_t
cywfmWlOflFilterCount(void)
{

	return (1 + sizeof(cywfmWlPktfTypes) / sizeof(cywfmWlPktfTypes[0]));
}

/* Rule i of the table above into a plan step. */
static void
cywfmWlOflRule(struct cywfmWlOflPlan *plan, size_t i)
{
	uint8_t mask[CYWFM_WL_PKTF_ETH_LEN], pat[CYWFM_WL_PKTF_ETH_LEN];
	struct cywfmWlOflStep *s = &plan->step[plan->n++];
	size_t n = 1;

	memset(mask, 0, sizeof(mask));
	memset(pat, 0, sizeof(pat));
	mask[0] = 0x01;			/* group bit of the destination */
	if (i > 0) {
		n = CYWFM_WL_PKTF_ETH_LEN;
		pat[0] = 0x01;
		mask[12] = mask[13] = 0xff;
		pat[12] = (uint8_t)(cywfmWlPktfTypes[i - 1] >> 8);
		pat[13] = (uint8_t)cywfmWlPktfTypes[i - 1];
	}
	s->name = "pkt_filter_add";
	memset(s->val, 0, sizeof(s->val));
	(void)cywfmWlPktFilter(s->val, sizeof(s->val),
	    CYWFM_WL_PKTF_ID_BASE + (uint32_t)i, false, 0, mask, pat, n,
	    &s->len);
}

static void
cywfmWlOflEnable(struct cywfmWlOflPlan *plan, size_t i, bool on)
{
	uint8_t b[8];

	putLe32(b, CYWFM_WL_PKTF_ID_BASE + (uint32_t)i);
	putLe32(b + 4, on ? 1 : 0);
	cywfmWlOflBytes(plan, "pkt_filter_enable", b, sizeof(b));
}

/*
 * On: each rule added and enabled, then "pkt_filter_mode" = mode.  Off:
 * "pkt_filter_mode" = mode (the value read before), then each rule
 * disabled and deleted.  Either way two steps per rule and one more.
 */
enum cywfmWlResult
cywfmWlOflFilterPlan(struct cywfmWlOflPlan *plan, bool on, uint32_t mode)
{
	uint8_t b[4];
	size_t i;

	plan->n = 0;
	if (!on)
		cywfmWlOflInt(plan, "pkt_filter_mode", mode);
	for (i = 0; i < cywfmWlOflFilterCount(); i++) {
		if (on) {
			cywfmWlOflRule(plan, i);
			cywfmWlOflEnable(plan, i, true);
		} else {
			cywfmWlOflEnable(plan, i, false);
			putLe32(b, CYWFM_WL_PKTF_ID_BASE + (uint32_t)i);
			cywfmWlOflBytes(plan, "pkt_filter_delete", b,
			    sizeof(b));
		}
	}
	if (on)
		cywfmWlOflInt(plan, "pkt_filter_mode", mode);
	return (CYWFM_WL_OK);
}

/* One "mkeep_alive" value; period 0 switches entry id off. */
enum cywfmWlResult
cywfmWlKeepAlive(uint8_t *buf, size_t bufSize, uint8_t id, uint32_t periodMs,
    const uint8_t *data, size_t dataLen, size_t *outLen)
{

	if (id > 3 || dataLen > 0xffff ||
	    bufSize < CYWFM_WL_KEEP_FIXED ||
	    bufSize - CYWFM_WL_KEEP_FIXED < dataLen)
		return (CYWFM_WL_NO_ROOM);
	putLe16(buf, CYWFM_WL_KEEP_VERSION);
	putLe16(buf + 2, CYWFM_WL_KEEP_FIXED);
	putLe32(buf + 4, periodMs);
	putLe16(buf + 8, (uint16_t)dataLen);
	buf[10] = id;
	if (dataLen > 0)
		memcpy(buf + CYWFM_WL_KEEP_FIXED, data, dataLen);
	*outLen = CYWFM_WL_KEEP_FIXED + dataLen;
	return (CYWFM_WL_OK);
}

/* hw.cywfm.keepalive_ms to a period: 0 off, else within the limits. */
uint32_t
cywfmWlKeepAliveMs(int tunable)
{

	if (tunable <= 0)
		return (0);
	if (tunable < CYWFM_WL_KEEP_MS_MIN)
		return (CYWFM_WL_KEEP_MS_MIN);
	if (tunable > CYWFM_WL_KEEP_MS_MAX)
		return (CYWFM_WL_KEEP_MS_MAX);
	return ((uint32_t)tunable);
}

/*
 * May the station offloads run now (T61b)?  Only for a station in RUN,
 * not while an access point's BSS owns arp_ol, arpoe and ndoe
 * (cywfm_wlapcfg.c writes them at its start and stop), not while the
 * interface is promiscuous (the host wants every frame).  Checked in
 * that order; the first reason that holds is returned.
 */
enum cywfmWlOflGate
cywfmWlOflGateOf(bool staRun, bool apOwns, bool promisc)
{

	if (!staRun)
		return (CYWFM_WL_OFL_G_NOT_RUN);
	if (apOwns)
		return (CYWFM_WL_OFL_G_AP);
	if (promisc)
		return (CYWFM_WL_OFL_G_PROMISC);
	return (CYWFM_WL_OFL_G_GO);
}

/*
 * Is this answer to a step of the ND offload plan "the firmware has no
 * such feature"?  Only the firmware's "unsupported" (status -23, which
 * cywfm_bcdc.c turns into EOPNOTSUPP) is; every other error is a fault.
 * Used by cywfm_offloadfw.c; docs/fw-offloads.md section 2.
 */
bool
cywfmWlOflNdAbsent(int error)
{

	return (error == EOPNOTSUPP);
}
