/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: between the two kernel files of the station offloads (T61):
 * cywfm_offload.c decides what is wanted (tunables, vap state,
 * addresses of the interface), cywfm_offloadfw.c brings the firmware
 * there with the plans of cywfm_wlofl.c.
 */

#ifndef _CYWFM_OFFLOAD_H_
#define	_CYWFM_OFFLOAD_H_

#include "cywfm_wlofl.h"

struct cywfmSoftc;

/* What the firmware should run now; all false: nothing. */
struct cywfmOflWant {
	bool			arp;
	bool			nd;
	bool			filter;
	uint32_t		keepMs;		/* 0: off */
	struct cywfmWlOflAddrs	v4;
	struct cywfmWlOflAddrs	v6;
};

/* Counters, read by sysctl (cywfm_offload.c). */
struct cywfmOflStats {
	u_int	v4;		/* IPv4 addresses in the firmware's table */
	u_int	v6;		/* IPv6 addresses in the firmware's table */
	u_int	plans;		/* plans sent */
	u_int	errors;		/* plans the firmware refused */
	u_int	over;		/* tables cut at 8 addresses */
	u_int	ndAbsent;	/* 1: the firmware answered "unsupported" to ND */
};

extern struct cywfmOflStats cywfmOflStats;

/* From the offload task only (one at a time). */
void	cywfmOflApply(struct cywfmSoftc *sc, const struct cywfmOflWant *w,
	    bool entered);
bool	cywfmOflAnyOn(void);

#endif /* _CYWFM_OFFLOAD_H_ */
