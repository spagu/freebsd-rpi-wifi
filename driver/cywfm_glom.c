/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Parser of aggregated receive frames; see cywfm_glom.h for the layout
 * and docs/glom.md for the sources.  The order of use is: the
 * descriptor's table (cywfmGlomDescParse), the superframe's headers
 * (cywfmGlomSuper), how much of it to read (cywfmGlomReadLen), then
 * every subframe at once (cywfmGlomSplit).  A superframe is taken whole
 * or not at all: a subframe that disagrees with the table puts the
 * others in doubt too.  Bytes are read one by one, so neither the
 * host's byte order nor the buffer's alignment matters.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_glom.h"

/* Blocks of blockSize (not 0) that len bytes take. */
static size_t
blocksOf(size_t len, size_t blockSize)
{

	return ((len + blockSize - 1) / blockSize);
}

/*
 * Decode the table of a descriptor: len bytes after its two headers.
 * desc holds a valid table only on CYWFM_GLOM_OK.
 */
enum cywfmGlomResult
cywfmGlomDescParse(const uint8_t *table, size_t len,
    struct cywfmGlomDesc *desc)
{
	size_t i, n, total;
	uint16_t sub;

	if (len == 0)
		return (CYWFM_GLOM_DESC_EMPTY);
	if ((len & 1) != 0)
		return (CYWFM_GLOM_DESC_ODD);
	n = len / 2;
	if (n > CYWFM_GLOM_MAX_SUB)
		return (CYWFM_GLOM_TOO_MANY);
	total = 0;
	for (i = 0; i < n; i++) {
		sub = (uint16_t)(table[2 * i] | table[2 * i + 1] << 8);
		/* The first one holds the superframe's headers as well. */
		if (sub < (i == 0 ? 2 : 1) * CYWFM_SDPCM_HDR_LEN)
			return (CYWFM_GLOM_SUB_SHORT);
		desc->subLen[i] = sub;
		total += sub;
	}
	/* At most 32 entries of 65535: no overflow before this check. */
	if (total > CYWFM_GLOM_MAX_SUPER)
		return (CYWFM_GLOM_TOO_LONG);
	desc->count = (unsigned)n;
	desc->total = total;
	return (CYWFM_GLOM_OK);
}

/*
 * Check the headers of the superframe that follows a descriptor: the
 * first bufLen bytes of it (at least the two headers).  Its length,
 * rounded up to whole blocks of blockSize, must be the table's sum
 * rounded the same way, and its data offset must leave the first
 * subframe's headers inside the first table entry.
 */
enum cywfmGlomResult
cywfmGlomSuper(const struct cywfmGlomDesc *desc, const uint8_t *buf,
    size_t bufLen, size_t blockSize, struct cywfmSdpcmHdr *hdr)
{
	enum cywfmSdpcmResult res;

	res = cywfmSdpcmParse(buf, bufLen, CYWFM_GLOM_MAX_SUPER, hdr);
	if (res == CYWFM_SDPCM_EMPTY)
		return (CYWFM_GLOM_SUPER_MISSING);
	if (res != CYWFM_SDPCM_OK)
		return (CYWFM_GLOM_SUPER_HDR);
	if (hdr->chan != CYWFM_SDPCM_CHAN_GLOM || hdr->glomDesc)
		return (CYWFM_GLOM_SUPER_CHAN);
	if (blockSize == 0 || blocksOf(hdr->len, blockSize) !=
	    blocksOf(desc->total, blockSize))
		return (CYWFM_GLOM_SUPER_LEN);
	if ((size_t)hdr->dataOff + CYWFM_SDPCM_HDR_LEN > desc->subLen[0])
		return (CYWFM_GLOM_SUPER_OFFSET);
	return (CYWFM_GLOM_OK);
}

/*
 * Bytes of the superframe to read, its headers included: the longer of
 * its own length and the table's sum, in whole words.  Both are at most
 * CYWFM_GLOM_MAX_SUPER, a multiple of 4, so the result is too.
 */
size_t
cywfmGlomReadLen(const struct cywfmGlomDesc *desc,
    const struct cywfmSdpcmHdr *super)
{
	size_t len;

	len = desc->total > super->len ? desc->total : super->len;
	return (cywfmSdpcmXferLen(len, 0));
}

/*
 * Find every subframe in the superframe of bufLen bytes at buf and
 * check its headers.  Subframe i has the room of table entry i, the
 * first one less the superframe's headers.  subs (desc->count entries)
 * is complete only on CYWFM_GLOM_OK.
 */
enum cywfmGlomResult
cywfmGlomSplit(const struct cywfmGlomDesc *desc,
    const struct cywfmSdpcmHdr *super, const uint8_t *buf, size_t bufLen,
    struct cywfmGlomSub *subs)
{
	struct cywfmGlomSub *s;
	size_t start, end, room;
	unsigned i;

	end = 0;
	for (i = 0; i < desc->count; i++) {
		s = &subs[i];
		start = i == 0 ? super->dataOff : end;
		end += desc->subLen[i];
		if (end > bufLen)
			return (CYWFM_GLOM_TRUNCATED);
		/* Kept by cywfmGlomSuper and cywfmGlomDescParse; checked
		   again, because the room comes from the chip. */
		if (end < start + CYWFM_SDPCM_HDR_LEN)
			return (CYWFM_GLOM_SUB_SHORT);
		room = end - start;
		if (cywfmSdpcmParse(buf + start, room, CYWFM_SDPCM_MAX_FRAME,
		    &s->hdr) != CYWFM_SDPCM_OK)
			return (CYWFM_GLOM_SUB_HDR);
		if (s->hdr.len > room)
			return (CYWFM_GLOM_SUB_LONG);
		if (s->hdr.chan != CYWFM_SDPCM_CHAN_DATA &&
		    s->hdr.chan != CYWFM_SDPCM_CHAN_EVENT)
			return (CYWFM_GLOM_SUB_CHAN);
		s->off = start + s->hdr.dataOff;
		s->len = (size_t)s->hdr.len - s->hdr.dataOff;
	}
	return (CYWFM_GLOM_OK);
}

const char *
cywfmGlomResultName(enum cywfmGlomResult result)
{
	static const char *const names[] = {
		[CYWFM_GLOM_OK] = "ok",
		[CYWFM_GLOM_DESC_EMPTY] = "descriptor without a length",
		[CYWFM_GLOM_DESC_ODD] = "descriptor of an odd length",
		[CYWFM_GLOM_TOO_MANY] = "more subframes than the limit",
		[CYWFM_GLOM_SUB_SHORT] = "subframe length below its headers",
		[CYWFM_GLOM_TOO_LONG] = "aggregate above the limit",
		[CYWFM_GLOM_SUPER_MISSING] = "no superframe after the "
		    "descriptor",
		[CYWFM_GLOM_SUPER_HDR] = "superframe headers refused",
		[CYWFM_GLOM_SUPER_CHAN] = "superframe not on the glom channel",
		[CYWFM_GLOM_SUPER_LEN] = "superframe length not the table's",
		[CYWFM_GLOM_SUPER_OFFSET] = "superframe data offset too large",
		[CYWFM_GLOM_TRUNCATED] = "subframe past the superframe",
		[CYWFM_GLOM_SUB_HDR] = "subframe headers refused",
		[CYWFM_GLOM_SUB_LONG] = "subframe longer than its entry",
		[CYWFM_GLOM_SUB_CHAN] = "subframe not data or event",
	};

	if ((size_t)result >= sizeof(names) / sizeof(names[0]))
		return ("unknown result");
	return (names[result]);
}
