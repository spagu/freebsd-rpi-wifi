/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: receive order of the frames on function 2, called from the
 * poll thread for every frame and subframe (cywfmRxDispatch()).  The
 * tracker is cywfm_sdpcmseq.c; this file counts its results in the
 * hw.cywfm.rx_seq_* counters and logs them.
 *
 * Two log budgets per load.  The results that need no action (a frame
 * early, a number shared with an early frame) take CYWFM_SEQ_LOG lines
 * in the short form.  The results counted as lost or seen before take
 * their own CYWFM_SEQ_LOG_BAD lines, which the others cannot use up, in
 * a long form that carries what reconstructs the case: the frame's place
 * in its poll and in its aggregate, the numbers held as early before it
 * and the two frames before it, followed by a line with the last
 * CYWFM_SEQ_RING frames the tracker saw (cywfm_seqring.c), this one
 * last, so that the order of arrival is in the log whatever the budget
 * of the early and shared lines left.  hw.cywfm.debug 1 lifts both caps,
 * as it does for the per-frame log.  docs/glom.md, section 5 (G2).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_sdpcm.h"
#include "cywfm_sdpcmseq.h"
#include "cywfm_seqring.h"
#include "cywfm_var.h"

#define	CYWFM_SEQ_LOG		32	/* early and shared lines per load */
#define	CYWFM_SEQ_LOG_BAD	32	/* lost and seen-before lines */

static u_int	cywfmSeqLogged;		/* zero again at each cywfmInit() */
static u_int	cywfmSeqBadLogged;

/* cywfmInit(): the log budgets of a new load. */
void
cywfmRxSeqReset(void)
{

	cywfmSeqLogged = 0;
	cywfmSeqBadLogged = 0;
}

/* A lost or seen-before frame, with what was held when it came. */
static void
cywfmRxSeqLogBad(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr,
    enum cywfmSdpcmOrder order, unsigned lost,
    const struct cywfmSdpcmSeq *before)
{
	char place[56], held[64], ring[CYWFM_SEQ_RING_TEXT];
	int n;

	if (sc->rxGlomSubs != 0)
		snprintf(place, sizeof(place), "subframe %u of %u (descriptor "
		    "%u, superframe %u)", sc->rxGlomSub, sc->rxGlomSubs,
		    sc->rxGlomDescSeq, sc->rxGlomSuperSeq);
	else
		strlcpy(place, "single frame", sizeof(place));
	if (before->earlySet)
		n = snprintf(held, sizeof(held), "%u %s and %u more",
		    before->early, cywfmSdpcmChanName(before->earlyChan),
		    before->moreCount);
	else
		n = snprintf(held, sizeof(held), "none");
	if (before->earlyPassed && n > 0 && (size_t)n < sizeof(held))
		snprintf(held + n, sizeof(held) - n, ", %u %s stepped over",
		    before->passed, cywfmSdpcmChanName(before->passedChan));
	printf("cywfm: rx seq %u %s, expected %u, %u lost: %s, %u bytes, "
	    "frame %u of its poll, %s, held %s, after %u %s and %u %s\n",
	    hdr->seq, cywfmSdpcmOrderName(order), before->next, lost,
	    cywfmSdpcmChanName(hdr->chan), hdr->len, sc->rxPollFrames, place,
	    held, sc->rxPrevSeq, cywfmSdpcmChanName(sc->rxPrevChan),
	    sc->rxPrev2Seq, cywfmSdpcmChanName(sc->rxPrev2Chan));
	cywfmSeqRingText(&sc->rxSeqRing, ring, sizeof(ring));
	printf("cywfm: rx seq %u, the last %u frames: %s\n", hdr->seq,
	    sc->rxSeqRing.count, ring);
}

/*
 * Note the sequence number of a received frame, count and log the
 * result, and remember the frame as the one before the next.  Returns
 * true when the frame was out of order.
 */
bool
cywfmRxSeqNote(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr)
{
	struct cywfmSdpcmSeq before = sc->rxSeq;
	struct cywfmSeqRingEnt ent;
	enum cywfmSdpcmOrder order;
	unsigned lost;
	bool bad;

	order = cywfmSdpcmSeqNote(&sc->rxSeq, hdr->seq, hdr->chan, &lost);
	ent.seq = hdr->seq;
	ent.chan = hdr->chan;
	ent.sub = sc->rxGlomSubs != 0 ? sc->rxGlomSub : 0;
	ent.subs = sc->rxGlomSubs;
	ent.order = (uint8_t)order;
	ent.lost = (uint8_t)MIN(lost, 255);
	cywfmSeqRingAdd(&sc->rxSeqRing, &ent);
	bad = order == CYWFM_SDPCM_SEQ_LOST || order == CYWFM_SDPCM_SEQ_BACK ||
	    order == CYWFM_SDPCM_SEQ_OVERFLOW;
	if (order != CYWFM_SDPCM_SEQ_OK) {
		sc->rxBadSeq++;
		sc->rxSeqLost += lost;
		if (order == CYWFM_SDPCM_SEQ_EARLY)
			sc->rxSeqEarly++;
		else if (order == CYWFM_SDPCM_SEQ_BACK)
			sc->rxSeqBack++;
		else if (order == CYWFM_SDPCM_SEQ_SHARED)
			sc->rxSeqShared++;
		else if (order == CYWFM_SDPCM_SEQ_OVERFLOW)
			sc->rxSeqOverflow++;
	}
	if (bad && (cywfmSeqBadLogged < CYWFM_SEQ_LOG_BAD || cywfmDebug)) {
		cywfmSeqBadLogged++;
		cywfmRxSeqLogBad(sc, hdr, order, lost, &before);
	} else if (!bad && order != CYWFM_SDPCM_SEQ_OK &&
	    (cywfmSeqLogged < CYWFM_SEQ_LOG || cywfmDebug)) {
		cywfmSeqLogged++;
		printf("cywfm: rx seq %u %s, expected %u, %u lost: %s, %u "
		    "bytes, frame %u of its poll, after %s, %u bytes\n",
		    hdr->seq, cywfmSdpcmOrderName(order), before.next, lost,
		    cywfmSdpcmChanName(hdr->chan), hdr->len,
		    sc->rxPollFrames, cywfmSdpcmChanName(sc->rxPrevChan),
		    sc->rxPrevLen);
	}
	sc->rxPrev2Seq = sc->rxPrevSeq;
	sc->rxPrev2Chan = sc->rxPrevChan;
	sc->rxPrevSeq = hdr->seq;
	sc->rxPrevChan = hdr->chan;
	sc->rxPrevLen = hdr->len;
	return (order != CYWFM_SDPCM_SEQ_OK);
}
