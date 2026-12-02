/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* The last frames of the receive order tracker; see cywfm_seqring.h. */

#ifndef _KERNEL
#include <stdio.h>
#endif

#include "cywfm_seqring.h"

/* Add a frame, dropping the oldest once the ring is full. */
void
cywfmSeqRingAdd(struct cywfmSeqRing *ring, const struct cywfmSeqRingEnt *ent)
{

	ring->ent[ring->head] = *ent;
	ring->head = (uint8_t)((ring->head + 1) % CYWFM_SEQ_RING);
	if (ring->count < CYWFM_SEQ_RING)
		ring->count++;
}

/* The tracker's result in one word, as the ring text shows it. */
const char *
cywfmSeqRingOrder(unsigned order)
{

	switch (order) {
	case CYWFM_SDPCM_SEQ_OK:
		return ("ok");
	case CYWFM_SDPCM_SEQ_EARLY:
		return ("early");
	case CYWFM_SDPCM_SEQ_LOST:
		return ("lost");
	case CYWFM_SDPCM_SEQ_BACK:
		return ("back");
	case CYWFM_SDPCM_SEQ_SHARED:
		return ("shared");
	case CYWFM_SDPCM_SEQ_OVERFLOW:
		return ("overflow");
	}
	return ("?");
}

/*
 * The frames oldest first, one "<seq> <channel>[ <sub>/<subs>] <result>
 * [<lost>]" each, separated by ", ".  Text that does not fit is cut, the
 * buffer always ends in a NUL; returns the length of the text in it.
 */
size_t
cywfmSeqRingText(const struct cywfmSeqRing *ring, char *buf, size_t len)
{
	const struct cywfmSeqRingEnt *e;
	char place[12], lost[8];
	size_t used = 0;
	unsigned i, at;
	int n;

	if (len == 0)
		return (0);
	buf[0] = '\0';
	at = ring->count < CYWFM_SEQ_RING ? 0 : ring->head;
	for (i = 0; i < ring->count && used < len - 1; i++) {
		e = &ring->ent[(at + i) % CYWFM_SEQ_RING];
		place[0] = lost[0] = '\0';
		if (e->subs != 0)
			snprintf(place, sizeof(place), " %u/%u", e->sub,
			    e->subs);
		if (e->order == CYWFM_SDPCM_SEQ_LOST)
			snprintf(lost, sizeof(lost), " %u", e->lost);
		n = snprintf(buf + used, len - used, "%s%u %s%s %s%s",
		    i == 0 ? "" : ", ", e->seq, cywfmSdpcmChanName(e->chan),
		    place, cywfmSeqRingOrder(e->order), lost);
		used += (size_t)n;
	}
	return (used < len ? used : len - 1);
}
