/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The last frames the receive order tracker saw (cywfm_sdpcmseq.c), with
 * no kernel dependencies, compiled into the kernel module and into the
 * host tests (tests/test_sdpcmseq3.c).  cywfm_rxseq.c adds every frame
 * and prints the ring with a lost or seen-before line, so that such a
 * line shows the order of arrival before it whatever the log budgets
 * left (docs/glom.md, section 5, G2).
 */

#ifndef _CYWFM_SEQRING_H_
#define	_CYWFM_SEQRING_H_

#include "cywfm_sdpcmseq.h"

#define	CYWFM_SEQ_RING		8	/* frames kept */
#define	CYWFM_SEQ_RING_TEXT	256	/* room for the text of all of them */

/* One frame: number, channel, place in its aggregate, the result. */
struct cywfmSeqRingEnt {
	uint8_t		seq;
	uint8_t		chan;
	uint8_t		sub;		/* 1-based; 0 for a single frame */
	uint8_t		subs;
	uint8_t		order;		/* enum cywfmSdpcmOrder */
	uint8_t		lost;		/* numbers given up, at most 255 */
};

/* The last CYWFM_SEQ_RING frames, oldest at head once it is full. */
struct cywfmSeqRing {
	struct cywfmSeqRingEnt ent[CYWFM_SEQ_RING];
	uint8_t		head;		/* where the next frame goes */
	uint8_t		count;
};

void	cywfmSeqRingAdd(struct cywfmSeqRing *ring,
	    const struct cywfmSeqRingEnt *ent);
const char *cywfmSeqRingOrder(unsigned order);
size_t	cywfmSeqRingText(const struct cywfmSeqRing *ring, char *buf,
	    size_t len);

#endif /* _CYWFM_SEQRING_H_ */
