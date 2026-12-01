/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: frames on SDIO function 2, called from the poll thread
 * (cywfm_poll.c, which also holds the lock order).
 *
 * Receive: read the two headers (12 bytes) from the function 2 FIFO,
 * check them (cywfm_sdpcm.c), read the rest of the frame in transfers
 * of one block (cywfmF2Rw), take the credit window and dispatch by
 * channel: a control frame goes to the waiting firmware command
 * (cywfm_ctl.c), an event frame to the event queue (cywfm_events.c), a
 * data frame to the network interface (cywfm_datapath.c).  Every header
 * also carries the flow control mask.  A frame of headers only carries
 * the credit window and nothing else.  A control frame may be up to
 * CYWFM_SDPCM_CTL_MAX_FRAME long (a firmware answer of up to 8 KB,
 * T43d), any other up to CYWFM_SDPCM_MAX_FRAME; the receive buffer
 * holds the longer one.  A header that fails the check ends the frame
 * on the chip side (frame control, RF_TERM) so that the
 * next read starts at the next frame.
 *
 * Aggregated frames: a glom descriptor and the superframe after it
 * arrive on the glom channel; both are read by their length, counted in
 * hw.cywfm.rx_glom and dropped, and the first firmware setting switches
 * the aggregation off (bus:txglom = 0, cywfm_fwinit.c).  With
 * hw.cywfm.glom_rx = 1 a descriptor hands over to cywfm_glomrx.c, which
 * reads the superframe and dispatches its subframes here (T57).
 *
 * Transmit: one control frame at a time from the control slot (data
 * frames: cywfm_datapath.c), only while the chip has a credit, padded
 * to whole words (and to whole blocks beyond one block), sent in
 * transfers of one block.  A command is at most CYWFM_CTL_TX_MAX bytes
 * (1518, as Linux brcmfmac), so its frame takes up to three transfers.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/time.h>

#include "cywfm_chip.h"
#include "cywfm_glom.h"
#include "cywfm_sdio.h"
#include "cywfm_sdpcm.h"
#include "cywfm_var.h"

#define	CYWFM_RX_LOG		8	/* frames logged after start */
#define	CYWFM_RX_REFUSED_LOG	8	/* refused headers logged */
#define	CYWFM_RX_BOUND		16	/* frames read per poll */
#define	CYWFM_RF_TERM_TRIES	100

/* The longest answer fits the receive buffer, a command the transmit. */
CTASSERT(CYWFM_SDPCM_HDR_LEN + CYWFM_BCDC_HDR_LEN + CYWFM_CTL_RX_MAX <=
    CYWFM_SDPCM_CTL_MAX_FRAME);
CTASSERT(CYWFM_SDPCM_HDR_LEN + CYWFM_CTL_TX_MAX <= CYWFM_SDPCM_MAX_FRAME);
/* A byte-mode piece of one block fits the request buffer. */
CTASSERT(CYWFM_F2_BLOCK_SIZE <= CYWFM_XFER_MAX);

static u_int	cywfmRxLogged;	/* zero again at each load */
static u_int	cywfmRxRefused;	/* refused headers logged, same */

/* cywfmInit(): the log budgets of a new load. */
void
cywfmFrameReset(void)
{

	cywfmRxLogged = 0;
	cywfmRxRefused = 0;
}

/*
 * Move len bytes between buf and the function 2 FIFO: in byte-mode
 * transfers of one block, or, with block mode on (sc->f2BlockMax,
 * hw.cywfm.f2_block, T57b), the whole blocks of a longer transfer in
 * one block-mode CMD53 and the rest in byte mode (cywfmCmd53Next()).
 */
int
cywfmF2Rw(struct cywfmSoftc *sc, bool write, uint8_t *buf, size_t len)
{
	struct cywfmCmd53Piece piece;
	int error;

	for (; len > 0; buf += piece.len, len -= piece.len) {
		if (!cywfmCmd53Next(len, CYWFM_F2_BLOCK_SIZE, sc->f2BlockMax,
		    &piece))
			return (EINVAL);
		if (piece.blockMode)
			error = cywfmRwBlocks(sc, write, 2, CYWFM_F2_FIFO_ADDR,
			    buf, piece.count);
		else
			error = cywfmRwExtended(sc, write, 2,
			    CYWFM_F2_FIFO_ADDR, false, buf, piece.len);
		if (error != 0)
			return (error);
	}
	return (0);
}

/* Drop the rest of the frame the chip is sending and wait until gone. */
void
cywfmRxTerminate(struct cywfmSoftc *sc)
{
	uint8_t val, hi, lo;
	int tries;

	val = CYWFM_FRAMECTRL_RF_TERM;
	if (cywfmRwDirect(sc, true, 1, CYWFM_F1_FRAMECTRL, &val) != 0)
		return;
	for (tries = 0; tries < CYWFM_RF_TERM_TRIES; tries++) {
		hi = lo = 0;
		if (cywfmRwDirect(sc, false, 1, CYWFM_F1_RFRAMEBCHI, &hi) != 0 ||
		    cywfmRwDirect(sc, false, 1, CYWFM_F1_RFRAMEBCLO, &lo) != 0)
			return;
		if (hi == 0 && lo == 0)
			return;
	}
	printf("cywfm: rx: frame not dropped, %u bytes left\n",
	    (u_int)hi << 8 | lo);
}

/* Take what a valid frame says and pass it on by channel. */
void
cywfmRxDispatch(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr,
    const uint8_t *payload, size_t payloadLen)
{
	bool badSeq;

	sc->txWindow = cywfmSdpcmWindow(sc->txSeq, hdr->window);
	cywfmFlowSet(sc, hdr->fcMask);
	badSeq = cywfmRxSeqNote(sc, hdr);	/* cywfm_rxseq.c */
	if (hdr->chan <= CYWFM_SDPCM_CHAN_GLOM)
		sc->rxChan[hdr->chan]++;
	else
		sc->rxOther++;

	if (cywfmRxLogged < CYWFM_RX_LOG || cywfmDebug) {
		cywfmRxLogged++;
		printf("cywfm: rx %s%s: %u bytes, payload %zu, seq %u%s, "
		    "window %u\n", cywfmSdpcmChanName(hdr->chan),
		    hdr->glomDesc ? " descriptor" : "", hdr->len, payloadLen,
		    hdr->seq, badSeq ? " (out of order)" : "", hdr->window);
	}
	if (hdr->chan == CYWFM_SDPCM_CHAN_CONTROL && sc->ctlSent != 0) {
		sc->ctlRttUs = (u_int)sbttous(sbinuptime() - sc->ctlSent);
		sc->ctlSent = 0;
		if (cywfmDebug)
			printf("cywfm: control answer %u us after the "
			    "request\n", sc->ctlRttUs);
	}
	if (hdr->chan == CYWFM_SDPCM_CHAN_CONTROL)
		cywfmCtlAnswer(sc, payload, payloadLen);
	else if (hdr->chan == CYWFM_SDPCM_CHAN_EVENT && payloadLen > 0)
		cywfmEvInput(sc, payload, payloadLen);
	else if (hdr->chan == CYWFM_SDPCM_CHAN_DATA && payloadLen > 0)
		cywfmDataInput(sc, payload, payloadLen);
}

/*
 * Read one frame.  Returns 0 for a frame, ENOENT when the chip has
 * none, another error when the frame was refused or the bus failed;
 * *refused is true for a refusal (the bus worked), false otherwise.
 */
static int
cywfmRxFrame(struct cywfmSoftc *sc, bool *refused)
{
	uint8_t *buf = (uint8_t *)sc->rxBuf;
	struct cywfmSdpcmHdr hdr;
	enum cywfmSdpcmResult res;
	size_t off, len;
	int error;

	*refused = false;
	error = cywfmF2Rw(sc, false, buf, CYWFM_SDPCM_HDR_LEN);
	if (error != 0)
		return (error);
	res = cywfmSdpcmParse(buf, CYWFM_SDPCM_HDR_LEN, sizeof(sc->rxBuf),
	    &hdr);
	if (res == CYWFM_SDPCM_EMPTY)
		return (ENOENT);
	if (res == CYWFM_SDPCM_OK)
		res = cywfmSdpcmChanFits(&hdr);
	if (res != CYWFM_SDPCM_OK) {
		if (cywfmRxRefused < CYWFM_RX_REFUSED_LOG || cywfmDebug) {
			if (cywfmRxRefused < CYWFM_RX_REFUSED_LOG)
				cywfmRxRefused++;
			printf("cywfm: rx: header %02x%02x%02x%02x refused: "
			    "%s\n", buf[0], buf[1], buf[2], buf[3],
			    cywfmSdpcmResultName(res));
		}
		cywfmRxTerminate(sc);
		*refused = true;
		return (EIO);
	}
	/* Whole words: the parser keeps hdr.len within the buffer, a word
	   multiple. */
	error = cywfmF2Rw(sc, false, buf + CYWFM_SDPCM_HDR_LEN,
	    cywfmSdpcmXferLen(hdr.len, 0) - CYWFM_SDPCM_HDR_LEN);
	if (error != 0)
		return (error);
	res = cywfmSdpcmPayload(&hdr, hdr.len, &off, &len);
	if (res != CYWFM_SDPCM_OK) {
		*refused = true;
		return (EIO);
	}
	cywfmRxDispatch(sc, &hdr, buf + off, len);
	if (hdr.chan == CYWFM_SDPCM_CHAN_GLOM && hdr.glomDesc) {
		error = cywfmGlomRx(sc, &hdr, buf);
		/* cywfmGlomRx(): EIO is a refusal, any other error the bus. */
		*refused = (error == EIO);
		return (error);
	}
	return (0);
}

/*
 * Read frames until the chip has none left or CYWFM_RX_BOUND were read.
 * *more is true when it stopped at the bound, so more may be waiting.
 * Returns 0, or the error of a frame that failed on the bus, which makes
 * the round a failed poll; a refused frame (rx_errors) is no bus error.
 */
int
cywfmRxDrain(struct cywfmSoftc *sc, bool *more)
{
	bool refused;
	int error, n;

	*more = false;
	for (n = 0; n < CYWFM_RX_BOUND; n++) {
		sc->rxPollFrames = n + 1;
		error = cywfmRxFrame(sc, &refused);
		if (error == ENOENT)
			return (0);
		if (error != 0) {
			sc->rxErrors++;
			return (refused ? 0 : error);
		}
	}
	*more = true;
	return (0);
}

/* Send the frame of the control slot if there is one and a credit. */
int
cywfmTxControl(struct cywfmSoftc *sc)
{
	uint8_t *buf = (uint8_t *)sc->txBuf;
	enum cywfmSdpcmResult res;
	size_t frameLen, xfer;
	int error;

	mtx_lock(&sc->pollMtx);
	if (sc->ctlTxLen == 0 || !cywfmSdpcmCanSend(sc->txSeq,
	    sc->txWindow)) {
		mtx_unlock(&sc->pollMtx);
		return (0);
	}
	res = cywfmSdpcmBuild(buf, sizeof(sc->txBuf), sc->txSeq,
	    CYWFM_SDPCM_CHAN_CONTROL, sc->ctlTx, sc->ctlTxLen, &frameLen);
	sc->ctlTxLen = 0;
	mtx_unlock(&sc->pollMtx);
	if (res != CYWFM_SDPCM_OK)
		return (EINVAL);

	xfer = cywfmSdpcmXferLen(frameLen, CYWFM_F2_BLOCK_SIZE);
	memset(buf + frameLen, 0, xfer - frameLen);
	error = cywfmF2Rw(sc, true, buf, xfer);
	if (error != 0) {
		printf("cywfm: tx control seq %u: error %d\n", sc->txSeq,
		    error);
		return (error);
	}
	if (cywfmRxLogged < CYWFM_RX_LOG || cywfmDebug)
		printf("cywfm: tx control: %zu bytes (%zu sent), seq %u, "
		    "window %u\n", frameLen, xfer, sc->txSeq, sc->txWindow);
	sc->ctlSent = sbinuptime();
	sc->txSeq++;
	sc->txFrames++;
	return (0);
}
