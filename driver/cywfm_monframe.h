/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor vap M4 (T64d, docs/monitor-mode.md section 8): the parser of a
 * data channel payload that carries an 802.11 frame, its counters and
 * the receive radiotap header.  Kernel-independent, host-tested in
 * tests/test_monframe.c; the kernel side is cywfm_monvap.c.  The chip
 * table says which of two formats the firmware uses (cywfm_chip.h).
 *
 * BARE, the BCM43430 family (measured on the Zero 2 W, runs zr1, zm1
 * and zm2, docs/monitor-mode.md 7.5 and 8.2): a 4-byte BCDC header
 * (20 00 00 00) and then the frame, frame control first, ending in its
 * FCS.  The firmware writes a little-endian int16 over bytes 2-3 (the
 * place of Duration/ID): a signal level in dBm (-98 to -66 measured), or
 * 0.  The FCS covers the duration the sender wrote, which is lost: every
 * frame of runs zm1 and zm2 verifies with one value searched in bytes
 * 2-3, and none with what the firmware left there unless the duration
 * was 0 (docs/monitor-mode.md 8.3).  So the frame net80211 gets has 0 in
 * bytes 2-3 and no FCS, and the receive radiotap header carries flags
 * without FCS, the channel net80211 set and the signal.
 *
 *   payload:  BCDC (4) | data offset (4 * byte 3) | 802.11 frame | FCS
 *
 * RXSTS, the CYW43455 (measured on the Pi 4, run mon3): a 64-byte
 * receive status header before the frame, which arrives as received:
 * duration real, FCS right on 3023 of 3023 frames.  The header and its
 * checks are in cywfm_monhdr.c.  The frame goes on with its FCS; the
 * radiotap header says so and carries the rate, the channel and the
 * signal of the header.  The poll thread alone writes the receive
 * radiotap channel, for both formats (cywfm_monrtap.c).
 *
 *   payload:  BCDC (4) | data offset | status (64) | 802.11 frame | FCS
 */

#ifndef _CYWFM_MONFRAME_H_
#define	_CYWFM_MONFRAME_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#include "cywfm_chip.h"
#include "cywfm_data.h"
#include "cywfm_monprobe.h"

/* Longest MPDU of 802.11ac (11454 octets, header and FCS included). */
#define	CYWFM_MONF_MAX		11454
#define	CYWFM_MONF_FCS_LEN	4

/* 802.11 frame types (frame control bits 2-3). */
#define	CYWFM_MONF_MGMT		0
#define	CYWFM_MONF_CTRL		1
#define	CYWFM_MONF_DATA		2
#define	CYWFM_MONF_EXT		3
#define	CYWFM_MONF_NTYPES	4

/* Least header lengths of IEEE 802.11 frames (cywfmMonFrameHdrLen()). */
#define	CYWFM_MONF_HDR_MGMT	24	/* management, and data without more */
#define	CYWFM_MONF_HDR_CTL_SHORT 10	/* CTS, ACK: FC, duration, addr1 */
#define	CYWFM_MONF_HDR_CTL	16	/* other control: addr1 and addr2 */
#define	CYWFM_MONF_ADDR4_LEN	6	/* address 4 of a data frame */
#define	CYWFM_MONF_QOS_LEN	2	/* QoS control of a data frame */
#define	CYWFM_MONF_FC_LEN	2	/* frame control: extension frames */

/* Bytes 0-3 of a BARE frame: frame control, then the signal at 2-3. */
#define	CYWFM_MONF_SCRUB_LEN	4

/*
 * Radiotap: receive header FLAGS, RATE, CHANNEL and DBM_ANTSIGNAL (15
 * bytes, padded to 16); the transmit header has neither rate nor signal.
 */
#define	CYWFM_MON_RTAP_LEN	16
#define	CYWFM_MON_RTAP_RATE	(1u << 2)	/* RATE */
#define	CYWFM_MON_RTAP_SIGNAL	(1u << 5)	/* DBM_ANTSIGNAL */
#define	CYWFM_MON_RTAP_PRESENT_TX ((1u << 1) | (1u << 3))
#define	CYWFM_MON_RTAP_PRESENT	(CYWFM_MON_RTAP_PRESENT_TX |		\
	    CYWFM_MON_RTAP_RATE | CYWFM_MON_RTAP_SIGNAL)
#define	CYWFM_MON_RTAP_FLAGS_OFF 8	/* flags */
#define	CYWFM_MON_RTAP_RATE_OFF	9	/* rate, 500 kbit/s */
#define	CYWFM_MON_RTAP_CHAN_OFF	10	/* frequency, then channel flags */
#define	CYWFM_MON_RTAP_SIG_OFF	14	/* the int8 signal in the header */
#define	CYWFM_MON_RTAP_F_FCS	0x10	/* flags: the frame ends in its FCS */

/* Channel flags of radiotap (radiotap.org, field Channel). */
#define	CYWFM_MON_RTAP_CH_CCK	0x0020
#define	CYWFM_MON_RTAP_CH_OFDM	0x0040
#define	CYWFM_MON_RTAP_CH_2GHZ	0x0080
#define	CYWFM_MON_RTAP_CH_5GHZ	0x0100

/* The receive status header of format RXSTS (cywfm_monhdr.c). */
#define	CYWFM_MONH_LEN		64

/*
 * Bytes 2-3 of a frame are taken as a signal in dBm when the int16 lies
 * in this range (an int8 radiotap field; 0 and above are not a level).
 */
#define	CYWFM_MONF_SIG_MIN	(-128)
#define	CYWFM_MONF_SIG_MAX	(-1)

enum cywfmMonFrameResult {
	CYWFM_MONF_OK,
	CYWFM_MONF_SHORT,	/* no whole BCDC header */
	CYWFM_MONF_NOT_BCDC,	/* BCDC version not 2 */
	CYWFM_MONF_BAD_OFFSET,	/* data offset past the payload */
	CYWFM_MONF_EMPTY,	/* zero bytes after the headers */
	CYWFM_MONF_LONG,	/* above CYWFM_MONF_MAX */
	CYWFM_MONF_BAD_VERSION,	/* 802.11 protocol version not 0 */
	CYWFM_MONF_TRUNC,	/* shorter than the header of its type */
	CYWFM_MONF_HDR_SHORT,	/* RXSTS: no whole status header */
	CYWFM_MONF_HDR_LEN,	/* RXSTS: its length not the frame's */
	CYWFM_MONF_NRESULTS
};

/* One parsed frame. */
struct cywfmMonFrameInfo {
	size_t		off;		/* of frame control in the payload */
	size_t		len;		/* of the frame, FCS included */
	size_t		outLen;		/* passed on: BARE without the FCS */
	size_t		hdrLen;		/* least header of its type */
	uint8_t		fmt;		/* CYWFM_MON_FMT_BARE or _RXSTS */
	uint8_t		type;		/* CYWFM_MONF_MGMT .. EXT */
	uint8_t		subtype;
	uint8_t		fcFlags;	/* frame control byte 1 */
	bool		hasSignal;	/* a signal in range */
	int8_t		signal;		/* dBm, when hasSignal */
	/* RXSTS only: from the receive status header. */
	bool		hdrErr;		/* its error word not 0 */
	uint8_t		rate;		/* 500 kbit/s, 0: none (HT, or BARE) */
	unsigned int	chan;		/* control channel, 0: none */
	uint16_t	freq;		/* MHz of chan */
	uint16_t	chanFlags;	/* radiotap channel flags */
};

/* Counters of the monitor vap: poll thread only, except chan*. */
struct cywfmMonVapStats {
	unsigned int	results[CYWFM_MONF_NRESULTS];	/* OK: delivered */
	unsigned int	types[CYWFM_MONF_NTYPES];	/* of OK frames */
	uint64_t	bytes;		/* of OK frames */
	unsigned int	lenMax;		/* longest OK frame */
	unsigned int	ctl10;		/* ACK or CTS of 10 bytes: no FCS */
	unsigned int	ctl14;		/* ACK or CTS of 14 bytes: FCS */
	unsigned int	beaconBcast;	/* beacon, address 1 broadcast */
	unsigned int	beaconOdd;	/* beacon, address 1 not broadcast */
	unsigned int	signal;		/* OK frame with a signal */
	unsigned int	noSignal;	/* OK frame without one */
	unsigned int	chanSame;	/* beacon DS channel = set channel */
	unsigned int	chanOther;	/* beacon DS channel another one */
	unsigned int	hdrChanOther;	/* RXSTS: header channel not set one */
	unsigned int	hdrErr;		/* RXSTS: header error word not 0 */
	unsigned int	noMbuf;		/* no mbuf or rx tag, OK frame */
	unsigned int	chanSets;	/* chanspec sent by ic_set_channel */
	unsigned int	chanErrors;	/* of those, refused */
};

enum cywfmMonFrameResult cywfmMonFrameParse(const uint8_t *buf, size_t len,
	    uint8_t fmt, struct cywfmMonFrameInfo *fi);
const char *cywfmMonFrameResultName(enum cywfmMonFrameResult res);
unsigned int cywfmMonBeaconChan(const uint8_t *frame, size_t len);
void	cywfmMonFrameCount(struct cywfmMonVapStats *st,
	    enum cywfmMonFrameResult res, const struct cywfmMonFrameInfo *fi,
	    const uint8_t *frame, unsigned int curChan);
void	cywfmMonFrameScrub(uint8_t *frame, const struct cywfmMonFrameInfo *fi);
bool	cywfmMonToVap(enum cywfmMonClass cls, enum cywfmDataResult res);
bool	cywfmMonModeOk(int mode);

/* cywfm_monhdr.c */
enum cywfmMonFrameResult cywfmMonHdrParse(const uint8_t *hdr, size_t len,
	    struct cywfmMonFrameInfo *fi);
uint16_t cywfmMonChanFreq(unsigned int chan, bool band5);
const char *cywfmMonFmtName(uint8_t fmt);

/* cywfm_monrtap.c */
size_t	cywfmMonRtapBuild(uint8_t *buf, size_t size, uint32_t present,
	    uint16_t freq, uint16_t chanFlags);
uint32_t cywfmMonRtapChanWord(uint16_t freq, uint16_t chanFlags);
void	cywfmMonRtapFrame(uint8_t *hdr, const struct cywfmMonFrameInfo *fi,
	    uint32_t setChan);

#ifdef _KERNEL
/* cywfm_monvap.c: the poll thread's hand-off (from cywfm_mon.c) */
bool	cywfmMonVapRx(const uint8_t *buf, size_t len, enum cywfmMonClass cls,
	    enum cywfmDataResult res);
#endif

#endif /* _CYWFM_MONFRAME_H_ */
