/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Firmware file names and the NVRAM text parser; see cywfm_fw.h.  The
 * NVRAM file comes from outside the module, so every rule is checked
 * and the parser never writes past the output size it is given.
 */

#ifndef _KERNEL
#include <stdio.h>
#include <string.h>
#endif

#include "cywfm_fw.h"

static const char *const fwSuffix[CYWFM_FW_NUM_KINDS] = {
	[CYWFM_FW_CODE] = "bin",
	[CYWFM_FW_CLM] = "clm_blob",
	[CYWFM_FW_NVRAM] = "txt",
};

/*
 * A board name usable inside a file name: printable, no blanks, no
 * slash (it would point into another directory).
 */
bool
cywfmFwBoardValid(const char *board)
{
	const char *p;

	if (board == NULL || *board == '\0')
		return (false);
	for (p = board; *p != '\0'; p++) {
		if (*p <= ' ' || *p > '~' || *p == '/')
			return (false);
	}
	return (true);
}

/*
 * File name of one kind, "<base>.<board>.<suffix>" or, with board NULL,
 * "<base>.<suffix>".  Returns 0, or -1 for an unusable board name or a
 * name that does not fit.
 */
int
cywfmFwName(char *buf, size_t size, const char *base, const char *board,
    enum cywfmFwKind kind)
{
	int n;

	if ((unsigned int)kind >= CYWFM_FW_NUM_KINDS || size == 0)
		return (-1);
	if (board == NULL)
		n = snprintf(buf, size, "%s.%s", base, fwSuffix[kind]);
	else if (cywfmFwBoardValid(board))
		n = snprintf(buf, size, "%s.%s.%s", base, board,
		    fwSuffix[kind]);
	else
		n = -1;
	if (n < 0 || (size_t)n >= size) {
		buf[0] = '\0';
		return (-1);
	}
	return (0);
}

/*
 * Largest packed size of an NVRAM text of srcLen bytes: every line end
 * becomes a NUL, plus one NUL for a last line without a newline, one
 * ending the list, padding to 4 and the trailer.
 */
size_t
cywfmNvramPackedMax(size_t srcLen)
{

	return (((srcLen + 2 + 3) & ~(size_t)3) + 4);
}

static bool
isBlank(uint8_t c)
{

	return (c == ' ' || c == '\t' || c == '\r');
}

/*
 * Check the bytes of one line.  Tab anywhere and a carriage return as
 * the last byte (DOS line ends) are allowed besides printable ASCII.
 */
static bool
lineCharsValid(const uint8_t *line, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++) {
		if (line[i] >= ' ' && line[i] <= '~')
			continue;
		if (line[i] == '\t' || (line[i] == '\r' && i == len - 1))
			continue;
		return (false);
	}
	return (true);
}

/*
 * Pack the NVRAM text src into dst.  A '#' starts a comment that runs
 * to the end of the line; blanks around an entry and blank lines are
 * dropped.  An entry is a key without blanks, '=', and a value that may
 * hold blanks ("NVRAMRev=$Rev: 498373 $").  Returns the number of
 * entries and sets *packedLen, or returns a CYWFM_NVRAM_* code; dst is
 * then undefined.
 */
int
cywfmNvramPack(const uint8_t *src, size_t srcLen, uint8_t *dst,
    size_t dstSize, size_t *packedLen)
{
	size_t pos, start, end, i, out, padded;
	uint32_t token;
	int entries;

	pos = out = 0;
	entries = 0;
	while (pos < srcLen) {
		start = pos;
		while (pos < srcLen && src[pos] != '\n')
			pos++;
		end = pos;
		if (pos < srcLen)
			pos++;		/* the newline */
		if (end - start > CYWFM_NVRAM_MAX_LINE)
			return (CYWFM_NVRAM_LONG_LINE);
		if (!lineCharsValid(src + start, end - start))
			return (CYWFM_NVRAM_BAD_CHAR);

		for (i = start; i < end && src[i] != '#'; i++)
			;
		end = i;
		while (start < end && isBlank(src[start]))
			start++;
		while (end > start && isBlank(src[end - 1]))
			end--;
		if (start == end)
			continue;

		for (i = start; i < end && src[i] != '='; i++) {
			if (isBlank(src[i]))
				return (CYWFM_NVRAM_BAD_ENTRY);
		}
		if (i == start || i == end)
			return (CYWFM_NVRAM_BAD_ENTRY);

		if (end - start + 1 > dstSize - out)
			return (CYWFM_NVRAM_TOO_BIG);
		memcpy(dst + out, src + start, end - start);
		out += end - start;
		dst[out++] = '\0';
		entries++;
	}
	if (entries == 0)
		return (CYWFM_NVRAM_EMPTY);

	padded = (out + 1 + 3) & ~(size_t)3;
	if (padded + 4 > dstSize)
		return (CYWFM_NVRAM_TOO_BIG);
	memset(dst + out, 0, padded - out);
	token = (uint32_t)(padded / 4);
	token = (~token << 16) | (token & 0xffff);
	dst[padded] = token & 0xff;
	dst[padded + 1] = (token >> 8) & 0xff;
	dst[padded + 2] = (token >> 16) & 0xff;
	dst[padded + 3] = (token >> 24) & 0xff;
	*packedLen = padded + 4;
	return (entries);
}

/*
 * Place the code and the packed NVRAM in RAM of ramSize bytes at
 * ramBase.  Returns 0 and fills *lay, or a CYWFM_LAYOUT_* code; *lay is
 * then left alone.
 */
int
cywfmFwLayout(const uint8_t *code, size_t codeLen, size_t nvramLen,
    uint32_t ramBase, uint32_t ramSize, struct cywfmFwLayout *lay)
{
	uint64_t codeXfer;

	if (codeLen < 4)
		return (CYWFM_LAYOUT_SHORT_CODE);
	if (nvramLen == 0 || (nvramLen & 3) != 0)
		return (CYWFM_LAYOUT_BAD_NVRAM);
	if (((ramBase | ramSize) & 3) != 0 ||
	    (uint64_t)ramBase + ramSize > UINT32_MAX + (uint64_t)1)
		return (CYWFM_LAYOUT_BAD_RAM);
	codeXfer = ((uint64_t)codeLen + 3) & ~(uint64_t)3;
	if (nvramLen > ramSize || codeXfer > ramSize - nvramLen)
		return (CYWFM_LAYOUT_NO_FIT);
	lay->codeAddr = ramBase;
	lay->codeLen = (uint32_t)codeLen;
	lay->codeXfer = (uint32_t)codeXfer;
	lay->nvramAddr = (uint32_t)((uint64_t)ramBase + ramSize - nvramLen);
	lay->nvramLen = (uint32_t)nvramLen;
	lay->resetVector = (uint32_t)code[0] | (uint32_t)code[1] << 8 |
	    (uint32_t)code[2] << 16 | (uint32_t)code[3] << 24;
	return (0);
}
