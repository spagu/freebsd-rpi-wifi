/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Aggregated receive frames (glom), with no kernel dependencies in the
 * parser, compiled into the kernel module and into the host tests
 * (tests/test_glom.c).  The wire format is in docs/glom.md:
 *
 *   descriptor  a frame on the glom channel with the descriptor flag;
 *               after the two headers (12 bytes) a table of 16-bit
 *               little-endian lengths, one per subframe, to the end of
 *               the frame
 *   superframe  the next frame, on the glom channel without the flag:
 *               its own two headers, then the subframes back to back,
 *               each as long as its table entry; the first entry
 *               counts the superframe's headers too
 *   subframe    an ordinary frame (both headers, data offset, payload)
 *               on the data or the event channel
 *
 * Every length comes from the chip and is checked against the limits
 * below and against the buffer before a byte is read through it.
 */

#ifndef _CYWFM_GLOM_H_
#define	_CYWFM_GLOM_H_

#include "cywfm_sdpcm.h"

#define	CYWFM_GLOM_MAX_SUB	32	/* subframes per aggregate */
#define	CYWFM_GLOM_MAX_SUPER	32768	/* superframe buffer, bytes */

/* The table of a descriptor. */
struct cywfmGlomDesc {
	uint16_t	subLen[CYWFM_GLOM_MAX_SUB];	/* bytes, as sent */
	unsigned	count;
	size_t		total;		/* sum of subLen */
};

/* One subframe of a checked superframe. */
struct cywfmGlomSub {
	struct cywfmSdpcmHdr hdr;	/* its own headers */
	size_t		off;		/* payload, from the superframe start */
	size_t		len;		/* payload bytes, may be 0 */
};

enum cywfmGlomResult {
	CYWFM_GLOM_OK = 0,
	CYWFM_GLOM_DESC_EMPTY,	/* table without a length */
	CYWFM_GLOM_DESC_ODD,	/* table length not a multiple of 2 */
	CYWFM_GLOM_TOO_MANY,	/* more subframes than CYWFM_GLOM_MAX_SUB */
	CYWFM_GLOM_SUB_SHORT,	/* a length below one header, the first
				   below two */
	CYWFM_GLOM_TOO_LONG,	/* sum above CYWFM_GLOM_MAX_SUPER */
	CYWFM_GLOM_SUPER_MISSING, /* no frame after the descriptor */
	CYWFM_GLOM_SUPER_HDR,	/* superframe headers refused */
	CYWFM_GLOM_SUPER_CHAN,	/* not glom, or flagged as a descriptor */
	CYWFM_GLOM_SUPER_LEN,	/* length disagrees with the table */
	CYWFM_GLOM_SUPER_OFFSET, /* data offset past the first subframe's
				   room */
	CYWFM_GLOM_TRUNCATED,	/* a subframe's room ends outside the buffer */
	CYWFM_GLOM_SUB_HDR,	/* subframe headers refused */
	CYWFM_GLOM_SUB_LONG,	/* subframe longer than its table entry */
	CYWFM_GLOM_SUB_CHAN	/* subframe neither data nor event */
};

enum cywfmGlomResult cywfmGlomDescParse(const uint8_t *table, size_t len,
	    struct cywfmGlomDesc *desc);
enum cywfmGlomResult cywfmGlomSuper(const struct cywfmGlomDesc *desc,
	    const uint8_t *buf, size_t bufLen, size_t blockSize,
	    struct cywfmSdpcmHdr *hdr);
size_t	cywfmGlomReadLen(const struct cywfmGlomDesc *desc,
	    const struct cywfmSdpcmHdr *super);
enum cywfmGlomResult cywfmGlomSplit(const struct cywfmGlomDesc *desc,
	    const struct cywfmSdpcmHdr *super, const uint8_t *buf,
	    size_t bufLen, struct cywfmGlomSub *subs);
const char *cywfmGlomResultName(enum cywfmGlomResult result);

#ifdef _KERNEL
struct cywfmSoftc;

/* cywfm_glomrx.c, hooks of the poll thread and of the first settings */
void	cywfmGlomSetting(const char *name, uint32_t *value,
	    const char **reason);
void	cywfmGlomRxStart(void);
void	cywfmGlomRxStop(void);
int	cywfmGlomRx(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr,
	    const uint8_t *frame);
#endif

#endif /* _CYWFM_GLOM_H_ */
