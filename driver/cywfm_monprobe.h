/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor probe M3 (T64c, docs/monitor-mode.md): the rules of the
 * hw.cywfm.mon_set control and the classes of data channel frames it
 * counts while command 108 (SET_MONITOR) may be on.  Kernel-independent,
 * so the host tests reach it (tests/test_monprobe.c); the sysctls, the
 * command and the receive hook are in cywfm_mon.c.
 *
 * A frame is classified before the normal receive path sees it, and only
 * while the probe is armed:
 *
 *   ETHER     a BCDC version 2 header, an 802.3 packet the header checks
 *             of cywfmDataRxPacket() take, its destination this
 *             station's address or a group address: what the normal path
 *             expects; it goes on unchanged
 *   REFUSED   the header checks refuse it (short, data offset past the
 *             frame, longer than CYWFM_ETHER_MAX, firmware event type);
 *             the normal path drops and counts it in rx_drop as before
 *   NOT_BCDC  the version bits of the BCDC flags are not 2 (Linux
 *             bcdc.c refuses such a frame as "non-BCDC packet")
 *   NOT_OURS  the header checks take it, but the destination is neither
 *             this station nor a group address: an 802.11 frame read as
 *             802.3 lands here, its first byte (frame control, protocol
 *             version 0) never has the group bit
 *
 * NOT_BCDC and NOT_OURS are dropped by the probe and never reach
 * net80211.
 */

#ifndef _CYWFM_MONPROBE_H_
#define	_CYWFM_MONPROBE_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#include "cywfm_data.h"

#define	CYWFM_MON_MAC_LEN	6
#define	CYWFM_MON_DUMP		48	/* bytes of a frame in its log line */
#define	CYWFM_MON_LOG_BURST	8	/* log lines per window */
#define	CYWFM_MON_LOG_MS	1000	/* the window */

enum cywfmMonClass {
	CYWFM_MON_ETHER,
	CYWFM_MON_REFUSED,
	CYWFM_MON_NOT_BCDC,
	CYWFM_MON_NOT_OURS,
	CYWFM_MON_NUM
};

/* Why a write of hw.cywfm.mon_set is refused, or CYWFM_MON_SET_OK. */
enum cywfmMonSetResult {
	CYWFM_MON_SET_OK,
	CYWFM_MON_SET_OFF,	/* hw.cywfm.mon_probe is not 1 */
	CYWFM_MON_SET_VALUE,	/* not 0, 1 or 3 */
	CYWFM_MON_SET_GOING,	/* the module unloads */
	CYWFM_MON_SET_DOWN,	/* the interface is down */
	CYWFM_MON_SET_AP	/* an access point BSS runs */
};

/* The fields of one frame that its log line shows. */
struct cywfmMonFrame {
	size_t		len;		/* payload, BCDC header included */
	uint8_t		flags;		/* BCDC byte 0: version, checksum */
	uint8_t		prio;		/* byte 1 */
	uint8_t		flags2;		/* byte 2: firmware interface */
	uint8_t		dataOff;	/* byte 3, in 32-bit words */
	enum cywfmDataResult res;	/* of the header checks */
};

/* Log lines of the current window; poll thread only. */
struct cywfmMonRate {
	uint64_t	windowMs;	/* start of the window */
	unsigned int	inWindow;	/* lines logged in it */
	unsigned int	skipped;	/* not logged since the last line */
};

struct cywfmMonStats {
	uint64_t	bytes;		/* of the counted frames */
	unsigned int	frames[CYWFM_MON_NUM];	/* ETHER stays 0 */
	unsigned int	unlogged;	/* counted, no log line */
};

bool	cywfmMonValueOk(int val);
enum cywfmMonSetResult cywfmMonSetCheck(bool probeOn, bool going,
	    bool radioUp, bool apUp, int val);
int	cywfmMonSetErrno(enum cywfmMonSetResult res);
const char *cywfmMonSetName(enum cywfmMonSetResult res);
enum cywfmMonClass cywfmMonClassify(const uint8_t *buf, size_t len,
	    const uint8_t mac[CYWFM_MON_MAC_LEN], struct cywfmMonFrame *f);
const char *cywfmMonClassName(enum cywfmMonClass cls);
bool	cywfmMonDrops(enum cywfmMonClass cls);
void	cywfmMonCount(struct cywfmMonStats *st, enum cywfmMonClass cls,
	    size_t len);
bool	cywfmMonRateTake(struct cywfmMonRate *r, uint64_t nowMs,
	    unsigned int *skipped);

#endif /* _CYWFM_MONPROBE_H_ */
