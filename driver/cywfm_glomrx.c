/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: aggregated receive frames in the poll thread (T57), behind the
 * loader tunable hw.cywfm.glom_rx.
 *
 * Off (0, the default): bus:txglom stays 0 and a frame on the glom
 * channel is counted and dropped as before (cywfm_frame.c).  On (1):
 * the first settings ask the firmware for aggregates (bus:txglom = 1),
 * and after a descriptor has gone through the ordinary receive path
 * (its sequence number, credits and hw.cywfm.rx_glom) this file reads
 * the superframe that follows into its own buffer, checks it whole
 * (cywfm_glom.c) and hands every subframe to the same dispatch as a
 * single frame, with the credit window and the flow control mask of the
 * superframe's headers.  A refused aggregate is counted, its reason
 * kept in hw.cywfm.rx_glom_last_error, and dropped; headers that fail
 * end the frame on the chip side (RF_TERM), so the next read starts at
 * the next frame.  Wire format and sources: docs/glom.md.
 *
 * Only the poll thread calls cywfmGlomRx(); the buffer is allocated by
 * cywfmPollStart() before the thread exists and freed by cywfmPollStop()
 * after it is gone, so the state here needs no lock.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_chip.h"
#include "cywfm_glom.h"
#include "cywfm_var.h"

#define	CYWFM_GLOM_LOG		8	/* aggregates logged after start */

MALLOC_DECLARE(M_CYWFM);

static int	cywfmGlomRxTun;
static u_int	cywfmGlomAggs;
static u_int	cywfmGlomSubs;
static u_int	cywfmGlomErrors;
static u_int	cywfmGlomLogged;
static char	cywfmGlomLastError[48] = "none";
static uint8_t	*cywfmGlomBuf;		/* CYWFM_GLOM_MAX_SUPER bytes */
static struct cywfmGlomSub cywfmGlomSubv[CYWFM_GLOM_MAX_SUB];

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, glom_rx, CTLFLAG_RDTUN, &cywfmGlomRxTun, 0,
    "1: take aggregated receive frames, bus:txglom = 1 (loader tunable)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_glom_aggregates, CTLFLAG_RD,
    &cywfmGlomAggs, 0, "Aggregates (superframes) taken");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_glom_subframes, CTLFLAG_RD,
    &cywfmGlomSubs, 0, "Subframes taken from aggregates");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, rx_glom_errors, CTLFLAG_RD,
    &cywfmGlomErrors, 0, "Aggregates refused and dropped");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, rx_glom_last_error, CTLFLAG_RD,
    cywfmGlomLastError, sizeof(cywfmGlomLastError),
    "Why the last aggregate was refused");

/*
 * Hook of cywfmFwSettings(): bus:txglom follows the tunable.  The name
 * is the chip's view: its transmit is the host's receive.
 */
void
cywfmGlomSetting(const char *name, uint32_t *value, const char **reason)
{

	if (cywfmGlomRxTun == 0 || strcmp(name, "bus:txglom") != 0)
		return;
	*value = 1;
	*reason = "aggregated receive frames taken (hw.cywfm.glom_rx)";
}

/* cywfmInit(): the counters and the log budget of a new load. */
void
cywfmGlomRxReset(void)
{

	cywfmGlomAggs = cywfmGlomSubs = cywfmGlomErrors = 0;
	cywfmGlomLogged = 0;
	strlcpy(cywfmGlomLastError, "none", sizeof(cywfmGlomLastError));
}

/* Hook of cywfmPollStart(), before the thread exists. */
void
cywfmGlomRxStart(void)
{

	if (cywfmGlomRxTun == 0 || cywfmGlomBuf != NULL)
		return;
	cywfmGlomBuf = malloc(CYWFM_GLOM_MAX_SUPER, M_CYWFM, M_WAITOK);
	cywfmGlomLogged = 0;
	printf("cywfm: aggregated receive on, up to %d subframes in %d "
	    "bytes\n", CYWFM_GLOM_MAX_SUB, CYWFM_GLOM_MAX_SUPER);
}

/* Hook of cywfmPollStop(), after the thread is gone. */
void
cywfmGlomRxStop(void)
{

	free(cywfmGlomBuf, M_CYWFM);
	cywfmGlomBuf = NULL;
}

/* Count a refused aggregate and say why, the first few times. */
static void
cywfmGlomRefuse(const struct cywfmSdpcmHdr *desc, enum cywfmGlomResult res)
{

	cywfmGlomErrors++;
	strlcpy(cywfmGlomLastError, cywfmGlomResultName(res),
	    sizeof(cywfmGlomLastError));
	if (cywfmGlomLogged < CYWFM_GLOM_LOG || cywfmDebug) {
		cywfmGlomLogged++;
		printf("cywfm: rx glom: descriptor seq %u, %u bytes, refused: "
		    "%s\n", desc->seq, desc->len, cywfmGlomResultName(res));
	}
}

/*
 * After the descriptor hdr at frame (whole, in the receive buffer), read
 * and pass on the superframe.  Returns 0 when it was taken or there was
 * none to take, EIO when it was refused, the bus error when a read
 * failed.  With the tunable off it does nothing, and the superframe
 * comes to the ordinary path, which drops it.
 */
int
cywfmGlomRx(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr,
    const uint8_t *frame)
{
	struct cywfmSdpcmHdr super, sub;
	struct cywfmGlomDesc desc;
	enum cywfmGlomResult res;
	uint8_t *buf = cywfmGlomBuf;
	size_t readLen;
	unsigned i;
	int error;

	if (buf == NULL)
		return (0);
	/* The table runs from the end of both headers, as [L] and [O]. */
	res = cywfmGlomDescParse(frame + CYWFM_SDPCM_HDR_LEN,
	    hdr->len - CYWFM_SDPCM_HDR_LEN, &desc);
	if (res != CYWFM_GLOM_OK) {
		cywfmGlomRefuse(hdr, res);
		return (0);
	}
	error = cywfmF2Rw(sc, false, buf, CYWFM_SDPCM_HDR_LEN);
	if (error != 0)
		return (error);
	res = cywfmGlomSuper(&desc, buf, CYWFM_SDPCM_HDR_LEN,
	    CYWFM_F2_BLOCK_SIZE, &super);
	if (res != CYWFM_GLOM_OK) {
		cywfmGlomRefuse(hdr, res);
		if (res == CYWFM_GLOM_SUPER_MISSING)
			return (0);
		cywfmRxTerminate(sc);
		return (EIO);
	}
	readLen = cywfmGlomReadLen(&desc, &super);
	error = cywfmF2Rw(sc, false, buf + CYWFM_SDPCM_HDR_LEN,
	    readLen - CYWFM_SDPCM_HDR_LEN);
	if (error != 0)
		return (error);
	res = cywfmGlomSplit(&desc, &super, buf, readLen, cywfmGlomSubv);
	if (res != CYWFM_GLOM_OK) {
		cywfmGlomRefuse(hdr, res);
		return (EIO);
	}
	if (cywfmGlomLogged < CYWFM_GLOM_LOG || cywfmDebug) {
		cywfmGlomLogged++;
		printf("cywfm: rx glom: descriptor seq %u offset %u, "
		    "superframe seq %u, %u bytes (table %zu, read %zu), "
		    "%u subframes, seq %u to %u\n", hdr->seq, hdr->dataOff,
		    super.seq, super.len, desc.total, readLen, desc.count,
		    cywfmGlomSubv[0].hdr.seq,
		    cywfmGlomSubv[desc.count - 1].hdr.seq);
	}
	/* Its place in the aggregate, for the order log (cywfm_rxseq.c). */
	sc->rxGlomSubs = (uint8_t)desc.count;
	sc->rxGlomDescSeq = hdr->seq;
	sc->rxGlomSuperSeq = super.seq;
	for (i = 0; i < desc.count; i++) {
		sc->rxGlomSub = (uint8_t)(i + 1);
		sub = cywfmGlomSubv[i].hdr;
		/* Credits of the superframe, as [L]; a subframe's are not. */
		sub.window = super.window;
		sub.fcMask = super.fcMask;
		cywfmRxDispatch(sc, &sub, buf + cywfmGlomSubv[i].off,
		    cywfmGlomSubv[i].len);
	}
	sc->rxGlomSubs = 0;
	cywfmGlomAggs++;
	cywfmGlomSubs += desc.count;
	return (0);
}
