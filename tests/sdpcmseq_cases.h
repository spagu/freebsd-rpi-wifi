/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Frame sequences for the receive order tracker (driver/cywfm_sdpcmseq.c)
 * beyond the ones captured on the boards, used by test_sdpcmseq2.c.  The
 * wire order they follow is in docs/glom.md, section 2: a control frame
 * passes queued single frames with its own number (T36), or passes an
 * aggregate the firmware is still filling with the number of the frame
 * numbered before it (the aggregate's last subframe, or a control frame
 * just before it), and its own number never comes (TM1, TM4).  Each
 * case gives the counts the tracker must reach.
 *
 * A case marked "wire" follows from those rules: the tracker must count
 * nothing lost or repeated.  A case marked "candidate" is a sequence the
 * rules do not decide; the counts are what the tracker does, and a board
 * run (the lost and seen-before log lines) must say whether it occurs.
 * A case marked "loss" has a frame that never came or came twice.
 */

#ifndef _SDPCMSEQ_CASES_H_
#define	_SDPCMSEQ_CASES_H_

#include "cywfm_sdpcmseq.h"

struct seqFrame {
	uint8_t		seq;
	uint8_t		chan;
};

struct seqCase {
	const char		*name;
	uint8_t			start;		/* the number expected first */
	const struct seqFrame	*frames;
	unsigned		count;
	unsigned		early, lost, back, shared;
};

#define	C(n)	{ (n), CYWFM_SDPCM_CHAN_CONTROL }
#define	E(n)	{ (n), CYWFM_SDPCM_CHAN_EVENT }
#define	D(n)	{ (n), CYWFM_SDPCM_CHAN_DATA }
#define	G(n)	{ (n), CYWFM_SDPCM_CHAN_GLOM }
#define	SEQ(...)	(const struct seqFrame[]){ __VA_ARGS__ },	\
	sizeof((const struct seqFrame[]){ __VA_ARGS__ }) /		\
	sizeof(struct seqFrame)

static const struct seqCase seqCases[] = {
	/* wire: two control frames pass one aggregate. */
	{ "two controls, one aggregate", 100,
	    SEQ(C(104), C(108), G(100), D(101), D(102), D(103), D(104),
	    D(106), D(107), D(108), G(110), D(111)), 2, 0, 0, 2 },
	/* wire: a control frame of the T36 kind is held when another
	   passes the aggregate after the single frames. */
	{ "T36 control, then one passing an aggregate", 20,
	    SEQ(C(23), C(28), D(20), D(21), D(22), G(24), D(25), D(26),
	    D(27), D(28), G(30), D(31)), 2, 0, 0, 1 },
	/* wire: the early number belongs to the aggregate after next. */
	{ "early number two aggregates ahead", 50,
	    SEQ(C(60), G(50), D(51), D(52), D(53), D(54), G(55), D(56),
	    D(57), D(58), D(59), D(60), G(62), D(63)), 1, 0, 0, 1 },
	/* wire: the held number is 255, the one never sent 0. */
	{ "held 255 at the wrap", 250,
	    SEQ(C(255), G(250), D(251), D(252), D(253), D(254), D(255),
	    G(1), D(2)), 1, 0, 0, 1 },
	/* wire: two control frames, the aggregate across the wrap. */
	{ "two controls across the wrap", 250,
	    SEQ(C(253), C(2), G(250), D(251), D(252), D(253), D(255), D(0),
	    D(1), D(2), G(4), D(5)), 2, 0, 0, 2 },
	/* loss: 40 and 41 never come, then a control frame passes. */
	{ "lost, then a control frame", 40,
	    SEQ(D(42), C(47), D(43), D(44), D(45), D(46), D(48)),
	    2, 2, 0, 0 },
	/* loss: a frame twice while two control frames are held. */
	{ "repeat while two are held", 30,
	    SEQ(C(33), C(37), D(30), D(31), D(31), D(32), D(34), D(35),
	    D(36), D(38)), 2, 0, 1, 0 },
	/* candidate: an event frame ahead while a control is held. */
	{ "event frame passes one, control held", 60,
	    SEQ(C(65), E(61), D(60), D(62), D(63), D(64), D(66)),
	    1, 1, 1, 0 },
	/* candidate: the same, the event frame held first. */
	{ "event frame, then a control frame", 60,
	    SEQ(E(63), C(65), D(60), D(61), D(62), D(64), D(66)),
	    2, 0, 0, 0 },
	/* candidate: the control frame after the aggregate whose last
	   subframe has its number. */
	{ "control after its aggregate", 70,
	    SEQ(G(70), D(71), D(72), C(72), G(74), D(75)), 1, 1, 1, 0 },
	/* candidate: the same, the aggregate going on past the hole. */
	{ "control after the hole", 70,
	    SEQ(G(70), D(71), D(72), D(74), D(75), C(72), G(76)),
	    1, 1, 1, 0 },
	/* candidate: the control frame has the descriptor's number and the
	   first subframe the one after it. */
	{ "control with the descriptor's number", 80,
	    SEQ(C(83), D(80), D(81), D(82), G(83), D(84), D(85)),
	    1, 0, 1, 1 },
	/* wire (TM4): two control frames pass an aggregate after its last
	   subframe; 190 shares the subframe's number, 191 carries 190's
	   own, 192 never comes.  The tracker of 0.21.17-t70 counted 1 lost
	   and 1 repeated, as logged. */
	{ "TM4: two controls after the last subframe", 187,
	    SEQ(C(190), C(191), G(187), D(188), D(189), D(190), G(193),
	    D(194), D(195)), 2, 0, 0, 1 },
	{ "TM4, the controls in the other order", 187,
	    SEQ(C(191), C(190), G(187), D(188), D(189), D(190), G(193),
	    D(194), D(195)), 2, 0, 0, 1 },
	{ "TM4 across the wrap", 252,
	    SEQ(C(255), C(0), G(252), D(253), D(254), D(255), G(2), D(3)),
	    2, 0, 0, 1 },
	/* candidate, ruled out by TM4: one control frame one past the last
	   subframe gives the lost line alone, not the seen-before line. */
	{ "one control one past the last subframe", 187,
	    SEQ(C(191), G(187), D(188), D(189), D(190), G(193), D(194),
	    D(195)), 2, 1, 0, 0 },
	/* candidate: gives both TM4 lines, but 190 would then be the hidden
	   number of control 189. */
	{ "controls 189 and 191", 187,
	    SEQ(C(189), C(191), G(187), D(188), D(189), D(190), G(193),
	    D(194), D(195)), 3, 1, 1, 1 },
	/* candidate: gives both TM4 lines; a number is shared with a control
	   frame only, so the event frame's is a repeat. */
	{ "event 190, then control 191", 187,
	    SEQ(E(190), C(191), G(187), D(188), D(189), D(190), G(193),
	    D(194), D(195)), 3, 1, 1, 0 },
	/* loss: a data frame with the second control frame's number. */
	{ "the second control's number on data", 187,
	    SEQ(C(190), C(191), G(187), D(188), D(189), D(191), G(193),
	    D(194)), 3, 1, 1, 0 },
	/* loss: the shared number twice. */
	{ "the shared number twice", 187,
	    SEQ(C(190), C(191), G(187), D(188), D(189), D(190), D(190),
	    G(193)), 2, 0, 1, 1 },
};

#undef C
#undef E
#undef D
#undef G
#undef SEQ

#endif /* _SDPCMSEQ_CASES_H_ */
