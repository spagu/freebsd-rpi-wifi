/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Data path with no kernel dependencies, compiled into the kernel module
 * and into the host tests (tests/test_data.c): the BCDC data header,
 * the checks of a packet in each direction, the gate that decides when
 * a packet may go to the chip, and the counters.
 *
 * A network packet travels in the payload of an SDPCM frame on the data
 * channel (cywfm_sdpcm.h), after a 4-byte BCDC data header:
 *
 *   0    flags: protocol version in bits 4-7: 2 on the event and
 *        control channels; data frames from firmware 7.45.286 carry 0
 *        there (seen on the machine for EAPOL), so the data path does not
 *        check it, as OpenBSD bwfm(4) does not
 *   1    priority (802.1D, bits 0-2)
 *   2    interface index in bits 0-3
 *   3    data offset: 4-byte words between this header and the packet
 *        (signals the firmware puts there; the host sends none)
 *
 * then the Ethernet frame (destination, source, type, data), without
 * the frame check sequence.  Event frames carry the same header
 * (cywfm_event.c).
 *
 * Flow control.  Two mechanisms gate the transmit side:
 *
 *   credit   every received frame carries the highest sequence number
 *            the chip takes (cywfm_sdpcm.c); data and control frames
 *            share it.
 *   fifo     the firmware stops and starts precedences through the flow
 *            control mask, in each received header and in the mailbox
 *            (bit 2 of the mailbox word, mask in bits 24-31).  A packet
 *            of priority p uses precedence p, except priorities 0 (best
 *            effort) and 2, which swap, as in brcmfmac.
 *
 * The layout is the one OpenBSD bwfm(4) and Linux brcmfmac use; this
 * code is written from that description.  Packets come from a device
 * and from the network stack: every length is checked before use.
 */

#ifndef _CYWFM_DATA_H_
#define	_CYWFM_DATA_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#include "cywfm_sdpcm.h"

#define	CYWFM_BDC_LEN		4
#define	CYWFM_BDC_VER		2
#define	CYWFM_BDC_PRIO_MASK	0x07
#define	CYWFM_BDC_IF_MASK	0x0f
/* Where the packet starts in a frame the host sends. */
#define	CYWFM_DATA_TX_OFF	(CYWFM_SDPCM_HDR_LEN + CYWFM_BDC_LEN)
#define	CYWFM_ETHER_HDR		14
#define	CYWFM_ETHER_MAX		1518	/* header, 1500 bytes, VLAN tag */
#define	CYWFM_ETHERTYPE_BRCM	0x886c	/* firmware events */
#define	CYWFM_ETHERTYPE_EAPOL	0x888e	/* the WPA handshake */
/* EAPOL-Key (IEEE 802.11-2016, 12.7.2): packet type, descriptor, info. */
#define	CYWFM_EAPOL_TYPE_KEY	3
#define	CYWFM_EAPOL_KEY_MIN	(CYWFM_ETHER_HDR + 7)	/* up to key info */
#define	CYWFM_EAPOL_KI_PAIRWISE	0x0008	/* Key Type: pairwise */
#define	CYWFM_EAPOL_KI_INSTALL	0x0040
#define	CYWFM_EAPOL_KI_ACK	0x0080
#define	CYWFM_EAPOL_KI_MIC	0x0100
#define	CYWFM_EAPOL_KI_SECURE	0x0200
#define	CYWFM_MBOX_FC		0x00000004u	/* mailbox: new flow mask */
#define	CYWFM_MBOX_FC_SHIFT	24
/* The priority the driver sends every packet at: best effort. */
#define	CYWFM_DATA_PRIO		0

enum cywfmDataResult {
	CYWFM_DATA_OK = 0,
	CYWFM_DATA_SHORT,	/* shorter than the headers */
	CYWFM_DATA_BAD_OFFSET,	/* data offset past the frame */
	CYWFM_DATA_LONG,	/* packet above CYWFM_ETHER_MAX */
	CYWFM_DATA_FW_EVENT,	/* firmware event type on the data channel */
	CYWFM_DATA_NO_ROOM,	/* does not fit the output buffer */
	CYWFM_DATA_BAD_IF	/* interface index above 15 */
};

/* Decoded BCDC data header. */
struct cywfmBdcHdr {
	uint8_t		version;	/* bits 4-7 of the flags */
	uint8_t		prio;
	uint8_t		ifIdx;
	size_t		pktOff;		/* packet start, from the header */
};

/* Why a packet did not reach its destination. */
enum cywfmTxDrop {
	CYWFM_TXD_NONE = -1,
	CYWFM_TXD_DOWN = 0,	/* interface not running or detaching */
	CYWFM_TXD_SHORT,	/* below an Ethernet header */
	CYWFM_TXD_LONG,		/* above CYWFM_ETHER_MAX */
	CYWFM_TXD_QFULL,	/* transmit queue full */
	CYWFM_TXD_BUS,		/* the transfer to the chip failed */
	CYWFM_TXD_FLUSH,	/* still queued at stop or detach */
	CYWFM_TXD_PORT,		/* AP: not EAPOL, station not authorised */
	CYWFM_TXD_NUM
};

enum cywfmRxDrop {
	CYWFM_RXD_NONE = -1,
	CYWFM_RXD_HDR = 0,	/* BCDC header refused */
	CYWFM_RXD_SHORT,	/* below an Ethernet header */
	CYWFM_RXD_LONG,		/* above CYWFM_ETHER_MAX */
	CYWFM_RXD_EVENT,	/* firmware event type on the data channel */
	CYWFM_RXD_NOMBUF,	/* no mbuf */
	CYWFM_RXD_DOWN,		/* no interface, or not running */
	CYWFM_RXD_PORT,		/* not EAPOL before the pairwise key, or
				   (AP) from a station not authorised */
	CYWFM_RXD_NONODE,	/* AP: source is no associated station */
	CYWFM_RXD_NOIF,		/* firmware interface the driver has not */
	CYWFM_RXD_MONITOR,	/* 802.3 payload for a monitor vap */
	CYWFM_RXD_NUM
};

/*
 * Why the transmit queue is full when a packet is dropped
 * (cywfmDataFullWhy()): the head packet waits for flow control, for a
 * credit, or for the poll thread to come round.
 */
enum cywfmTxFullWhy {
	CYWFM_TXFULL_FLOW = 0,
	CYWFM_TXFULL_CREDIT,
	CYWFM_TXFULL_ROUND,
	CYWFM_TXFULL_NUM
};

/* Counters of the data path. */
struct cywfmDataStats {
	uint64_t	txPackets;	/* given to the chip */
	uint64_t	txBytes;	/* Ethernet bytes of those */
	uint64_t	rxPackets;	/* passed to the stack */
	uint64_t	rxBytes;
	unsigned int	txQueued;	/* in the transmit queue now */
	unsigned int	txQueuePeak;
	unsigned int	txDrop[CYWFM_TXD_NUM];
	unsigned int	txFullWhy[CYWFM_TXFULL_NUM];	/* of txDrop QFULL */
	unsigned int	rxDrop[CYWFM_RXD_NUM];
	unsigned int	flowStops;	/* the firmware stopped the data fifo */
	unsigned int	flowStarts;
};

enum cywfmDataResult cywfmBdcParse(const uint8_t *buf, size_t len,
	    struct cywfmBdcHdr *hdr);
enum cywfmDataResult cywfmDataTxFrame(uint8_t *buf, size_t bufSize,
	    uint8_t seq, uint8_t ifIdx, uint8_t prio, size_t pktLen,
	    size_t *frameLen);
enum cywfmDataResult cywfmDataRxPacket(const uint8_t *buf, size_t len,
	    size_t *off, size_t *pktLen, uint8_t *ifIdx);
uint8_t	cywfmDataPrec(uint8_t prio);
bool	cywfmDataGate(uint8_t txSeq, uint8_t window, uint8_t fcMask,
	    uint8_t prio);
enum cywfmTxFullWhy cywfmDataFullWhy(uint8_t txSeq, uint8_t txWindow,
	    uint8_t fcMask, uint8_t prio);
int	cywfmDataPollWait(bool rxMore, bool txPending, bool gateOpen,
	    bool flowStopped, int idleTicks, int busyTicks);
int	cywfmDataFlow(struct cywfmDataStats *st, uint8_t oldMask,
	    uint8_t newMask, uint8_t prio);
bool	cywfmDataMboxFc(uint32_t mbox, uint8_t *fcMask);
bool	cywfmDataIsEapol(const uint8_t *pkt, size_t len);
const char *cywfmDataEapolKeyName(const uint8_t *pkt, size_t len);
enum cywfmTxDrop cywfmDataTxAdmit(struct cywfmDataStats *st, size_t pktLen,
	    bool running, unsigned int qMax);
void	cywfmDataTxDone(struct cywfmDataStats *st, size_t pktLen,
	    enum cywfmTxDrop drop);
void	cywfmDataRxDone(struct cywfmDataStats *st, size_t pktLen,
	    enum cywfmRxDrop drop);
enum cywfmRxDrop cywfmDataRxDrop(enum cywfmDataResult res);
const char *cywfmDataResultName(enum cywfmDataResult result);

#endif /* _CYWFM_DATA_H_ */
