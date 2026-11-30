/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * SDPCM framing with no kernel dependencies, compiled into the kernel
 * module and into the host tests (tests/test_sdpcm.c).
 *
 * Every frame on SDIO function 2 starts with two headers, all fields
 * little endian:
 *
 *   hardware header, 4 bytes
 *     0-1  frame length, headers included
 *     2-3  the length's ones' complement
 *   software header, 8 bytes
 *     0    sequence number
 *     1    channel in bits 0-3; bit 7 marks a glom descriptor
 *     2    length of the next frame in 16-byte units (a hint)
 *     3    data offset: where the payload starts, from the frame start
 *     4    flow control mask
 *     5    credit window: highest sequence number the host may send
 *     6-7  reserved
 *
 * A length and complement of zero mean that the chip has no frame.  The
 * layout is the one OpenBSD bwfm(4) and Linux brcmfmac use; this code
 * is written from that description.  Frames come from a device: every
 * field is checked against the frame length and the buffer before use.
 */

#ifndef _CYWFM_SDPCM_H_
#define	_CYWFM_SDPCM_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_SDPCM_HW_LEN	4
#define	CYWFM_SDPCM_SW_LEN	8
#define	CYWFM_SDPCM_HDR_LEN	(CYWFM_SDPCM_HW_LEN + CYWFM_SDPCM_SW_LEN)
#define	CYWFM_SDPCM_MAX_FRAME	2048	/* receive buffer, as brcmfmac */
/*
 * A control frame may be longer: an answer of up to 8192 bytes
 * (CYWFM_BCDC_MSG_MAX) after both headers and the BCDC header, with one
 * 512-byte block left for them and for padding (T43d).  It is read in
 * transfers of one block, as every frame.
 */
#define	CYWFM_SDPCM_CTL_MAX_FRAME	(8192 + 512)
#define	CYWFM_SDPCM_CHAN_MASK	0x0f
#define	CYWFM_SDPCM_GLOM_DESC	0x80	/* flag in software header byte 1 */
#define	CYWFM_SDPCM_WINDOW_MAX	0x40	/* larger windows are bogus */
#define	CYWFM_SDPCM_TX_ALIGN	4	/* transfers are whole words */

/* Channels of the software header. */
enum cywfmSdpcmChan {
	CYWFM_SDPCM_CHAN_CONTROL = 0,	/* firmware commands and answers */
	CYWFM_SDPCM_CHAN_EVENT = 1,	/* firmware events */
	CYWFM_SDPCM_CHAN_DATA = 2,	/* network packets */
	CYWFM_SDPCM_CHAN_GLOM = 3,	/* aggregated frames */
	CYWFM_SDPCM_CHAN_TEST = 15
};

enum cywfmSdpcmResult {
	CYWFM_SDPCM_OK = 0,
	CYWFM_SDPCM_EMPTY,	/* length and complement zero: no frame */
	CYWFM_SDPCM_BAD_CHECK,	/* complement does not match the length */
	CYWFM_SDPCM_SHORT,	/* length below the two headers */
	CYWFM_SDPCM_LONG,	/* length above the frame limit */
	CYWFM_SDPCM_BAD_OFFSET,	/* data offset inside the headers or past
				   the frame */
	CYWFM_SDPCM_TRUNCATED,	/* buffer shorter than the frame */
	CYWFM_SDPCM_NO_ROOM	/* frame does not fit the output buffer */
};

/* Decoded headers of one frame. */
struct cywfmSdpcmHdr {
	uint16_t	len;		/* frame length, headers included */
	uint8_t		seq;
	uint8_t		chan;
	bool		glomDesc;
	uint8_t		nextLen;	/* 16-byte units, 0 if unknown */
	uint8_t		dataOff;
	uint8_t		fcMask;
	uint8_t		window;
};

enum cywfmSdpcmResult cywfmSdpcmParse(const uint8_t *buf, size_t bufLen,
	    size_t maxFrame, struct cywfmSdpcmHdr *hdr);
enum cywfmSdpcmResult cywfmSdpcmChanFits(const struct cywfmSdpcmHdr *hdr);
enum cywfmSdpcmResult cywfmSdpcmPayload(const struct cywfmSdpcmHdr *hdr,
	    size_t bufLen, size_t *off, size_t *len);
enum cywfmSdpcmResult cywfmSdpcmBuild(uint8_t *buf, size_t bufSize,
	    uint8_t seq, uint8_t chan, const uint8_t *payload,
	    size_t payloadLen, size_t *frameLen);
size_t	cywfmSdpcmXferLen(size_t frameLen, size_t blockSize);
bool	cywfmSdpcmCanSend(uint8_t txSeq, uint8_t window);
uint8_t	cywfmSdpcmWindow(uint8_t txSeq, uint8_t window);

const char *cywfmSdpcmChanName(uint8_t chan);
const char *cywfmSdpcmResultName(enum cywfmSdpcmResult result);

#endif /* _CYWFM_SDPCM_H_ */
