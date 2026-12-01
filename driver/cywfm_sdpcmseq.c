/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Receive order of SDPCM frames; see cywfm_sdpcmseq.h.  Distances count
 * modulo 256, so every rule holds across the wrap from 255 to 0.
 */

#include "cywfm_sdpcmseq.h"

/*
 * Distance of a received sequence number from the expected one, modulo
 * 256: 0 in order, positive for that many numbers skipped, negative for
 * a number seen before.
 */
int
cywfmSdpcmSeqGap(uint8_t expected, uint8_t got)
{

	return ((int8_t)(uint8_t)(got - expected));
}

/* The nearest early number is gone: the nearest of the others follows. */
static void
seqPromote(struct cywfmSdpcmSeq *t)
{
	unsigned i, best = 0;

	if (t->moreCount == 0) {
		t->earlySet = false;
		return;
	}
	for (i = 1; i < t->moreCount; i++)
		if (cywfmSdpcmSeqGap(t->next, t->more[i]) <
		    cywfmSdpcmSeqGap(t->next, t->more[best]))
			best = i;
	t->early = t->more[best];
	t->earlyChan = t->moreChan[best];
	t->moreCount--;
	t->more[best] = t->more[t->moreCount];
	t->moreChan[best] = t->moreChan[t->moreCount];
}

/* Hold seq as early; the caller has checked that there is room. */
static void
seqHold(struct cywfmSdpcmSeq *t, uint8_t seq, uint8_t chan)
{
	uint8_t far = seq, farChan = chan;

	if (t->earlySet && cywfmSdpcmSeqGap(t->next, seq) <
	    cywfmSdpcmSeqGap(t->next, t->early)) {
		far = t->early;
		farChan = t->earlyChan;
	}
	if (t->earlySet) {
		t->more[t->moreCount] = far;
		t->moreChan[t->moreCount] = farChan;
		t->moreCount++;
		if (far == seq)
			return;
	}
	t->early = seq;
	t->earlyChan = chan;
	t->earlySet = true;
}

static bool
seqHeld(const struct cywfmSdpcmSeq *t, uint8_t seq)
{
	unsigned i;

	for (i = 0; i < t->moreCount; i++)
		if (t->more[i] == seq)
			return (true);
	return (t->earlySet && t->early == seq);
}

/*
 * Give up the held numbers before seq, which skips past them: they are
 * among the numbers counted lost, so the caller subtracts them.  Only
 * called while a number is held (a frame ahead is held otherwise).
 */
static unsigned
seqDropBefore(struct cywfmSdpcmSeq *t, uint8_t seq)
{
	int gap = cywfmSdpcmSeqGap(t->next, seq);
	unsigned i = 0, n = 0;

	while (i < t->moreCount) {
		if (cywfmSdpcmSeqGap(t->next, t->more[i]) >= gap) {
			i++;
			continue;
		}
		n++;
		t->moreCount--;
		t->more[i] = t->more[t->moreCount];
		t->moreChan[i] = t->moreChan[t->moreCount];
	}
	/* The nearest: before seq whenever one of the others is. */
	if (cywfmSdpcmSeqGap(t->next, t->early) < gap) {
		n++;
		seqPromote(t);
	}
	return (n);
}

/* Step over the held numbers whose turn has come. */
static void
seqStep(struct cywfmSdpcmSeq *t)
{

	while (t->earlySet && t->next == t->early) {
		if (!t->passedCtl && t->earlyChan == CYWFM_SDPCM_CHAN_CONTROL) {
			t->passedCtl = true;
			t->passedCtlSeq = t->early;
		}
		t->passed = t->early;
		t->passedChan = t->earlyChan;
		t->earlyPassed = true;
		t->next++;
		seqPromote(t);
	}
}

/*
 * A control frame ahead and the table full: take it as the position and
 * remember the numbers before it that are not held as late ones.
 */
static void
seqOverflow(struct cywfmSdpcmSeq *t, uint8_t seq, int gap)
{
	unsigned dropped = seqDropBefore(t, seq);

	t->lateLo = t->next;
	t->lateSpan = (uint8_t)gap;
	t->lateLeft = (uint8_t)((unsigned)gap - dropped);
	t->next = (uint8_t)(seq + 1);
	seqStep(t);
}

/*
 * Note the sequence number of a received frame and say how it stands to
 * the ones before it.  The firmware numbers frames when it queues them
 * and lets a control frame pass queued data frames (seen on the Pi Zero
 * 2 W: number 203 before 200 to 202, docs/boards.md).  Such a frame
 * is held as early; the numbers before it then arrive in order and the
 * held one is stepped over.  The first frame ahead of its turn is held
 * whatever its channel; while one is held, only a control frame is held
 * as well (up to CYWFM_SDPCM_SEQ_MORE more), because only control frames
 * are known to pass.  Any other frame ahead gives up the numbers still
 * missing before it, counted in *lost.
 *
 * The words of the result:
 *   ok       the number expected, or a late number of an overflow;
 *   early    ahead of its turn and held, the numbers before it follow;
 *   lost     numbers before it never came (*lost of them) and it is not
 *            a control frame that could be held;
 *   back     a number seen before (or held, before its turn);
 *   shared   the number of the early control frame, on another channel;
 *   overflow a control frame ahead while the table is full.  Nothing is
 *            declared lost: the frame is taken as the position (next
 *            follows it), the held numbers before it are given up, and
 *            the numbers between the old position and it that were not
 *            held are remembered as a window of late numbers.  Each
 *            frame that falls in the window is ok and uses one up, so
 *            the late numbers are not counted back.  The window cannot
 *            tell a held number repeated from a late one; it is gone
 *            when used up, replaced by the next overflow, or when the
 *            position has moved half the number space past it.
 *
 * With aggregated receive the firmware lets control frames pass an
 * aggregate it is still filling; the subframes and the descriptor then
 * take the numbers between them, and the control frames carry their own
 * numbers (any number of them, several seen in a row).  A control frame
 * numbered one short instead (it carries the number of the frame before
 * it, and its own never comes) has also been seen (Zero 2 W, glom_rx 1,
 * docs/glom.md, section 2).  So the frame right after the held numbers
 * were stepped over may carry the first control frame's number among
 * them on another channel: it shares the number, nothing is lost or
 * repeated, and the control frames are taken to hold one number more,
 * which is stepped over as well.  Two control frames that pass one
 * aggregate after its last subframe are stepped over in one note: the
 * second carries the first one's own number, the number after it never
 * comes.  Once per note, so once per run of control frames.  The same
 * number on the control channel, any other stepped-over number, or a
 * held number before its turn, is a repeat.
 */
enum cywfmSdpcmOrder
cywfmSdpcmSeqNote(struct cywfmSdpcmSeq *track, uint8_t seq, uint8_t chan,
    unsigned *lost)
{
	int gap = cywfmSdpcmSeqGap(track->next, seq);
	bool passed = track->passedCtl;

	*lost = 0;
	if (track->lateLeft != 0 &&
	    (uint8_t)(track->next - track->lateLo) >= CYWFM_SDPCM_SEQ_LATE_AGE)
		track->lateLeft = 0;
	track->earlyPassed = track->passedCtl = false;
	if (passed && seq == track->passedCtlSeq &&
	    chan != CYWFM_SDPCM_CHAN_CONTROL) {
		track->next++;
		seqStep(track);
		return (CYWFM_SDPCM_SEQ_SHARED);
	}
	if (gap < 0 && track->lateLeft != 0 &&
	    (uint8_t)(seq - track->lateLo) < track->lateSpan) {
		track->lateLeft--;
		return (CYWFM_SDPCM_SEQ_OK);
	}
	if (gap < 0 || seqHeld(track, seq))
		return (CYWFM_SDPCM_SEQ_BACK);
	if (gap > 0 && (!track->earlySet || (chan == CYWFM_SDPCM_CHAN_CONTROL &&
	    track->moreCount < CYWFM_SDPCM_SEQ_MORE))) {
		seqHold(track, seq, chan);
		return (CYWFM_SDPCM_SEQ_EARLY);
	}
	if (gap > 0 && chan == CYWFM_SDPCM_CHAN_CONTROL) {
		seqOverflow(track, seq, gap);
		return (CYWFM_SDPCM_SEQ_OVERFLOW);
	}
	if (gap > 0)
		*lost = (unsigned)gap - seqDropBefore(track, seq);
	track->next = (uint8_t)(seq + 1);
	seqStep(track);
	return (gap > 0 ? CYWFM_SDPCM_SEQ_LOST : CYWFM_SDPCM_SEQ_OK);
}

const char *
cywfmSdpcmOrderName(enum cywfmSdpcmOrder order)
{

	switch (order) {
	case CYWFM_SDPCM_SEQ_OK:
		return ("in order");
	case CYWFM_SDPCM_SEQ_EARLY:
		return ("early");
	case CYWFM_SDPCM_SEQ_LOST:
		return ("after lost frames");
	case CYWFM_SDPCM_SEQ_BACK:
		return ("seen before");
	case CYWFM_SDPCM_SEQ_SHARED:
		return ("shared with the early frame");
	case CYWFM_SDPCM_SEQ_OVERFLOW:
		return ("past the held numbers");
	}
	return ("unknown");
}
