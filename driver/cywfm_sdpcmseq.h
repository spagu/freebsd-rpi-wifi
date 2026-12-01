/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Receive order of SDPCM frames by their sequence numbers, with no
 * kernel dependencies, compiled into the kernel module and into the
 * host tests (tests/test_sdpcmseq.c).  The rules and the wire order
 * behind them: docs/glom.md, section 2.
 */

#ifndef _CYWFM_SDPCMSEQ_H_
#define	_CYWFM_SDPCMSEQ_H_

#include "cywfm_sdpcm.h"

/*
 * Numbers held as early besides the nearest one (control frames only).
 * Five control answers have been seen to pass one aggregate whose
 * subframes took the numbers between them; 15 more keep a scan of the
 * table to a handful of byte compares per frame.
 */
#define	CYWFM_SDPCM_SEQ_MORE	15

/* Numbers the position may move past a late window before it is dropped. */
#define	CYWFM_SDPCM_SEQ_LATE_AGE	128

/*
 * Receive order: the number expected next; the nearest number that came
 * early and its channel; further early numbers of control frames, in no
 * order; if earlyPassed, the last number the frame before stepped over,
 * and if passedCtl, the first control frame's number among them; after an
 * overflow, the window of numbers that may still come late: lateSpan
 * numbers from lateLo, of which lateLeft are still to come.
 */
struct cywfmSdpcmSeq {
	uint8_t		next;
	uint8_t		early;
	uint8_t		earlyChan;
	bool		earlySet;
	bool		earlyPassed;
	bool		passedCtl;
	uint8_t		passed;
	uint8_t		passedChan;
	uint8_t		passedCtlSeq;
	uint8_t		lateLo;
	uint8_t		lateSpan;
	uint8_t		lateLeft;
	uint8_t		moreCount;
	uint8_t		more[CYWFM_SDPCM_SEQ_MORE];
	uint8_t		moreChan[CYWFM_SDPCM_SEQ_MORE];
};

enum cywfmSdpcmOrder {
	CYWFM_SDPCM_SEQ_OK,
	CYWFM_SDPCM_SEQ_EARLY,	/* ahead of its turn, kept in mind */
	CYWFM_SDPCM_SEQ_LOST,	/* numbers before it never came */
	CYWFM_SDPCM_SEQ_BACK,	/* a number received before */
	CYWFM_SDPCM_SEQ_SHARED,	/* the early frame's number, other channel */
	CYWFM_SDPCM_SEQ_OVERFLOW /* control frame ahead, no room to hold it */
};

int	cywfmSdpcmSeqGap(uint8_t expected, uint8_t got);
enum cywfmSdpcmOrder cywfmSdpcmSeqNote(struct cywfmSdpcmSeq *track,
	    uint8_t seq, uint8_t chan, unsigned *lost);
const char *cywfmSdpcmOrderName(enum cywfmSdpcmOrder order);

#endif /* _CYWFM_SDPCMSEQ_H_ */
