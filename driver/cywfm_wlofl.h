/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Offloads of a running station (T61, docs/fw-offloads.md sections
 * 2-4): the firmware variables of ARP and neighbour discovery offload,
 * the packet filter and the keep-alive, as plans of variable writes,
 * with no kernel dependencies (tests/test_wlofl.c).  The kernel glue
 * (cywfm_offload.c) sends each step with cywfmVarSet() in plan order.
 *
 * ARP offload: "arp_ol" (mode bits below), "arpoe" (on/off), the host
 * table "arp_hostip_clear" (no value) and "arp_hostip" (one IPv4
 * address, 4 bytes, network order) per address; at most 8 addresses.
 * Neighbour discovery offload: "ndoe" (on/off), "nd_hostip_clear" (no
 * value) and "nd_hostip" (one IPv6 address, 16 bytes) per address; at
 * most 8.  The table is always cleared and written whole.
 *
 * Packet filter ("pkt_filter_add", 12 bytes fixed part):
 *   0-3 id, 4-7 type (0: pattern match), 8-11 negate match,
 *   12-15 offset in the frame (0: first byte of the Ethernet header),
 *   16-19 size n, then n bytes of mask and n bytes of pattern.
 * "pkt_filter_enable": id and enable (32 bits each).
 * "pkt_filter_delete": the id (32 bits).
 * "pkt_filter_mode": 32 bits; 1 is taken to mean "forward only frames
 * that match an enabled filter" (unverified, docs/fw-offloads.md).
 *
 * Keep-alive ("mkeep_alive", 11 bytes fixed part, packed):
 *   0-1 version (1), 2-3 length of the fixed part (11), 4-7 period in
 *   ms (0: off), 8-9 length of the frame data, 10 id (0-3), then data.
 * No data: the firmware sends a null data frame.
 *
 * Layouts: Linux brcmfmac fwil_types.h and the public host driver
 * header whd_wlioctl.h; this code is written from that description.
 */

#ifndef _CYWFM_WLOFL_H_
#define	_CYWFM_WLOFL_H_

#include "cywfm_wlscan.h"	/* kernel or host types, enum cywfmWlResult */

#define	CYWFM_WL_OFL_ADDR_MAX	8	/* host table entries, ARP and ND */
#define	CYWFM_WL_OFL_V4_LEN	4
#define	CYWFM_WL_OFL_V6_LEN	16
#define	CYWFM_WL_OFL_STEP_MAX	12
#define	CYWFM_WL_OFL_VAL_MAX	48	/* largest value: a 14-byte filter */

/* Bits of "arp_ol". */
#define	CYWFM_WL_ARP_OL_AGENT		0x1
#define	CYWFM_WL_ARP_OL_SNOOP		0x2
#define	CYWFM_WL_ARP_OL_HOST_AUTO_REPLY	0x4
#define	CYWFM_WL_ARP_OL_PEER_AUTO_REPLY	0x8
/* The mode Linux sets for a station. */
#define	CYWFM_WL_ARP_OL_STA	(CYWFM_WL_ARP_OL_AGENT |		\
				    CYWFM_WL_ARP_OL_PEER_AUTO_REPLY)

#define	CYWFM_WL_PKTF_FIXED	20	/* filter up to the mask */
#define	CYWFM_WL_PKTF_ID_BASE	100	/* ids of the module's filters */
#define	CYWFM_WL_PKTF_FORWARD	1	/* "pkt_filter_mode" of the plan */
#define	CYWFM_WL_KEEP_FIXED	11
#define	CYWFM_WL_KEEP_VERSION	1
#define	CYWFM_WL_KEEP_MS_MIN	1000
#define	CYWFM_WL_KEEP_MS_MAX	3600000

/* What a plan does. */
enum cywfmWlOflOp {
	CYWFM_WL_OFL_OFF = 0,	/* clear the table, switch the offload off */
	CYWFM_WL_OFL_ON,	/* switch on, then write the table */
	CYWFM_WL_OFL_ADDRS	/* already on: write the table again */
};

/* One variable write. */
struct cywfmWlOflStep {
	const char	*name;
	uint8_t		val[CYWFM_WL_OFL_VAL_MAX];
	size_t		len;
};

struct cywfmWlOflPlan {
	size_t			n;
	struct cywfmWlOflStep	step[CYWFM_WL_OFL_STEP_MAX];
};

/* Addresses of the interface, in the order they were added. */
struct cywfmWlOflAddrs {
	size_t		n;
	bool		over;		/* more than CYWFM_WL_OFL_ADDR_MAX */
	uint8_t		a[CYWFM_WL_OFL_ADDR_MAX][CYWFM_WL_OFL_V6_LEN];
};

void	cywfmWlOflAddrsInit(struct cywfmWlOflAddrs *t);
void	cywfmWlOflAddrAdd(struct cywfmWlOflAddrs *t, const uint8_t *addr,
	    size_t len);
bool	cywfmWlOflAddrsSame(const struct cywfmWlOflAddrs *a,
	    const struct cywfmWlOflAddrs *b);

enum cywfmWlResult cywfmWlOflArpPlan(struct cywfmWlOflPlan *plan,
	    enum cywfmWlOflOp op, uint32_t mode,
	    const struct cywfmWlOflAddrs *v4);
enum cywfmWlResult cywfmWlOflNdPlan(struct cywfmWlOflPlan *plan,
	    enum cywfmWlOflOp op, const struct cywfmWlOflAddrs *v6);

enum cywfmWlResult cywfmWlPktFilter(uint8_t *buf, size_t bufSize,
	    uint32_t id, bool negate, uint32_t offset, const uint8_t *mask,
	    const uint8_t *pattern, size_t n, size_t *outLen);
size_t	cywfmWlOflFilterCount(void);
enum cywfmWlResult cywfmWlOflFilterPlan(struct cywfmWlOflPlan *plan,
	    bool on, uint32_t mode);

enum cywfmWlResult cywfmWlKeepAlive(uint8_t *buf, size_t bufSize,
	    uint8_t id, uint32_t periodMs, const uint8_t *data, size_t dataLen,
	    size_t *outLen);
uint32_t cywfmWlKeepAliveMs(int tunable);

/* Why the station offloads may run or not (T61b); GO: they may. */
enum cywfmWlOflGate {
	CYWFM_WL_OFL_G_GO = 0,
	CYWFM_WL_OFL_G_NOT_RUN,	/* no station vap in RUN */
	CYWFM_WL_OFL_G_AP,	/* an access point start owns the variables */
	CYWFM_WL_OFL_G_PROMISC	/* the station interface is promiscuous */
};

enum cywfmWlOflGate cywfmWlOflGateOf(bool staRun, bool apOwns, bool promisc);

/* An answer to an ND offload step that says the firmware lacks the feature. */
bool	cywfmWlOflNdAbsent(int error);

#endif /* _CYWFM_WLOFL_H_ */
