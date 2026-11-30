/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_fw.c: firmware file names and the
 * NVRAM parser.  Hand-built texts cover every rule; when the real NVRAM
 * file has been fetched (make firmware, into firmware/), it is parsed
 * too.  The file is not in the repository (docs/findings.md, section 3).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cywfm_fw.h"

#define	REAL_NVRAM	"../firmware/brcmfmac43455-sdio.raspberrypi,4-model-b.txt"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Pack a C string; returns the parser result. */
static int
pack(const char *text, uint8_t *dst, size_t dstSize, size_t *len)
{

	return (cywfmNvramPack((const uint8_t *)text, strlen(text), dst,
	    dstSize, len));
}

/* Whether needle (len bytes) occurs in hay. */
static bool
contains(const uint8_t *hay, size_t hayLen, const char *needle, size_t len)
{
	size_t i;

	for (i = 0; i + len <= hayLen; i++) {
		if (memcmp(hay + i, needle, len) == 0)
			return (true);
	}
	return (false);
}

static uint32_t
trailer(const uint8_t *p)
{

	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 |
	    (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static void
testNames(void)
{
	char buf[CYWFM_FW_NAME_LEN];

	CHECK(cywfmFwName(buf, sizeof(buf), "brcmfmac43455-sdio",
	    "raspberrypi,4-model-b", CYWFM_FW_CODE) == 0 &&
	    strcmp(buf, "brcmfmac43455-sdio.raspberrypi,4-model-b.bin") == 0);
	CHECK(cywfmFwName(buf, sizeof(buf), "brcmfmac43455-sdio", NULL,
	    CYWFM_FW_CLM) == 0 &&
	    strcmp(buf, "brcmfmac43455-sdio.clm_blob") == 0);
	CHECK(cywfmFwName(buf, sizeof(buf), "brcmfmac43455-sdio", NULL,
	    CYWFM_FW_NVRAM) == 0 && strcmp(buf, "brcmfmac43455-sdio.txt") == 0);

	/* Unusable boards, kinds and sizes. */
	CHECK(cywfmFwName(buf, sizeof(buf), "b", "a/b", CYWFM_FW_CODE) == -1 &&
	    buf[0] == '\0');
	CHECK(cywfmFwName(buf, sizeof(buf), "b", "", CYWFM_FW_CODE) == -1);
	CHECK(cywfmFwName(buf, sizeof(buf), "b", NULL,
	    CYWFM_FW_NUM_KINDS) == -1);
	CHECK(cywfmFwName(buf, 0, "b", NULL, CYWFM_FW_CODE) == -1);
	CHECK(cywfmFwName(buf, 6, "b", NULL, CYWFM_FW_CODE) == 0);
	CHECK(cywfmFwName(buf, 5, "b", NULL, CYWFM_FW_CODE) == -1 &&
	    buf[0] == '\0');

	CHECK(cywfmFwBoardValid("raspberrypi,4-model-b"));
	CHECK(!cywfmFwBoardValid(NULL));
	CHECK(!cywfmFwBoardValid(""));
	CHECK(!cywfmFwBoardValid("a b"));
	CHECK(!cywfmFwBoardValid("a\x7f"));
	CHECK(!cywfmFwBoardValid("../x"));
}

static void
testPack(void)
{
	static const uint8_t want[] = "a=1\0bb=x y\0c=\0\0\0\0";
	uint8_t out[64];
	size_t len;

	/* Comments, blanks, DOS line ends, a value with blanks, no final
	 * newline, an empty value. */
	memset(out, 0xee, sizeof(out));
	CHECK(pack("# head\n\n  a=1  # note\r\n\tbb=x y\r\n#=0\nc=", out,
	    sizeof(out), &len) == 3);
	/* 14 bytes of entries, one NUL, padded to 16, then the trailer. */
	CHECK(len == 20);
	CHECK(memcmp(out, want, 16) == 0);
	CHECK(trailer(out + 16) == ((~4u << 16) | 4u));

	/* Entries ending on a word boundary still get a NUL and padding. */
	CHECK(pack("ab=", out, sizeof(out), &len) == 1 && len == 12 &&
	    memcmp(out, "ab=\0\0\0\0\0", 8) == 0 &&
	    trailer(out + 8) == ((~2u << 16) | 2u));

	CHECK(cywfmNvramPackedMax(0) == 8);
	CHECK(cywfmNvramPackedMax(3) == 12);
}

static void
testMalformed(void)
{
	uint8_t out[64], big[CYWFM_NVRAM_MAX_LINE + 2];
	size_t len;

	CHECK(cywfmNvramPack(NULL, 0, out, sizeof(out), &len) ==
	    CYWFM_NVRAM_EMPTY);
	CHECK(pack("# only\n\n   \n", out, sizeof(out), &len) ==
	    CYWFM_NVRAM_EMPTY);

	/* Binary garbage, a NUL, a CR inside a line. */
	CHECK(cywfmNvramPack((const uint8_t *)"a=\x01\n", 4, out, sizeof(out),
	    &len) == CYWFM_NVRAM_BAD_CHAR);
	CHECK(cywfmNvramPack((const uint8_t *)"a=1\0b=2", 7, out, sizeof(out),
	    &len) == CYWFM_NVRAM_BAD_CHAR);
	CHECK(pack("a=\x80\n", out, sizeof(out), &len) ==
	    CYWFM_NVRAM_BAD_CHAR);
	CHECK(pack("a=1\rb=2\n", out, sizeof(out), &len) ==
	    CYWFM_NVRAM_BAD_CHAR);

	/* Not key=value. */
	CHECK(pack("novalue\n", out, sizeof(out), &len) ==
	    CYWFM_NVRAM_BAD_ENTRY);
	CHECK(pack("=1\n", out, sizeof(out), &len) == CYWFM_NVRAM_BAD_ENTRY);
	CHECK(pack("a b=1\n", out, sizeof(out), &len) ==
	    CYWFM_NVRAM_BAD_ENTRY);

	/* Over-long line: one byte over fails, the limit itself passes. */
	memset(big, 'v', sizeof(big));
	big[0] = 'k';
	big[1] = '=';
	CHECK(cywfmNvramPack(big, CYWFM_NVRAM_MAX_LINE + 1, out, sizeof(out),
	    &len) == CYWFM_NVRAM_LONG_LINE);
	{
		uint8_t wide[CYWFM_NVRAM_MAX_LINE + 8];

		CHECK(cywfmNvramPack(big, CYWFM_NVRAM_MAX_LINE, wide,
		    sizeof(wide), &len) == 1 &&
		    len == CYWFM_NVRAM_MAX_LINE + 8);
	}

	/* Output too small: for an entry, for the padding, for the trailer. */
	CHECK(pack("abc=1\n", out, 5, &len) == CYWFM_NVRAM_TOO_BIG);
	CHECK(pack("abc=1\n", out, 6, &len) == CYWFM_NVRAM_TOO_BIG);
	CHECK(pack("abc=1\n", out, 11, &len) == CYWFM_NVRAM_TOO_BIG);
	CHECK(pack("abc=1\n", out, 12, &len) == 1 && len == 12);
}

/*
 * The fetched NVRAM file, when present.  Its size is passed as the
 * output bound from cywfmNvramPackedMax(), as the module does.
 */
static void
testRealFile(void)
{
	uint8_t *src, *dst;
	size_t srcLen, size, len, words;
	FILE *f;
	long n;
	int entries;

	f = fopen(REAL_NVRAM, "rb");
	if (f == NULL) {
		printf("test_fw: %s not fetched, skipped\n", REAL_NVRAM);
		return;
	}
	CHECK(fseek(f, 0, SEEK_END) == 0);
	n = ftell(f);
	rewind(f);
	srcLen = (size_t)n;
	src = malloc(srcLen);
	CHECK(src != NULL && fread(src, 1, srcLen, f) == srcLen);
	fclose(f);
	size = cywfmNvramPackedMax(srcLen);
	dst = malloc(size);
	entries = cywfmNvramPack(src, srcLen, dst, size, &len);
	printf("test_fw: real NVRAM %zu bytes, %d entries, packed %zu\n",
	    srcLen, entries, len);
	CHECK(entries > 50);
	CHECK(len % 4 == 0 && len <= size);
	words = (len - 4) / 4;
	CHECK(trailer(dst + len - 4) ==
	    ((~(uint32_t)words << 16) | (uint32_t)words));
	CHECK(contains(dst, len, "boardtype=0x6e4\0", 16));
	CHECK(!contains(dst, len, "macaddr=00:90", 13));
	free(src);
	free(dst);
}

static void
testLayout(void)
{
	static const uint8_t code[8] = { 0xf0, 0x3a, 0x00, 0xb8, 1, 2, 3, 4 };
	struct cywfmFwLayout lay, untouched;

	/* The real case: 616233 bytes of code, 1748 of NVRAM, 800 KB. */
	CHECK(cywfmFwLayout(code, 616233, 1748, 0x198000u, 800 * 1024,
	    &lay) == 0);
	CHECK(lay.codeAddr == 0x198000u && lay.codeLen == 616233 &&
	    lay.codeXfer == 616236);
	CHECK(lay.nvramAddr == 0x260000u - 1748 && lay.nvramLen == 1748);
	CHECK(lay.resetVector == 0xb8003af0u);

	/* Exactly full: padded code ends where the NVRAM starts. */
	CHECK(cywfmFwLayout(code, 4093, 4, 0x1000u, 4100, &lay) == 0);
	CHECK(lay.codeXfer == 4096 && lay.nvramAddr == 0x2000u);
	/* RAM ending at the top of the address space. */
	CHECK(cywfmFwLayout(code, 4, 4, 0xfffffff0u, 16, &lay) == 0);
	CHECK(lay.nvramAddr == 0xfffffffcu);

	memset(&untouched, 0xa5, sizeof(untouched));
	lay = untouched;
	CHECK(cywfmFwLayout(code, 3, 4, 0x1000u, 4096, &lay) ==
	    CYWFM_LAYOUT_SHORT_CODE);
	CHECK(cywfmFwLayout(code, 8, 0, 0x1000u, 4096, &lay) ==
	    CYWFM_LAYOUT_BAD_NVRAM);
	CHECK(cywfmFwLayout(code, 8, 6, 0x1000u, 4096, &lay) ==
	    CYWFM_LAYOUT_BAD_NVRAM);
	CHECK(cywfmFwLayout(code, 8, 4, 0x1002u, 4096, &lay) ==
	    CYWFM_LAYOUT_BAD_RAM);
	CHECK(cywfmFwLayout(code, 8, 4, 0x1000u, 4098, &lay) ==
	    CYWFM_LAYOUT_BAD_RAM);
	CHECK(cywfmFwLayout(code, 8, 4, 0xfffffff0u, 32, &lay) ==
	    CYWFM_LAYOUT_BAD_RAM);
	/* Padded code runs into the NVRAM by one word. */
	CHECK(cywfmFwLayout(code, 4093, 8, 0x1000u, 4100, &lay) ==
	    CYWFM_LAYOUT_NO_FIT);
	/* NVRAM larger than RAM. */
	CHECK(cywfmFwLayout(code, 4, 8, 0x1000u, 4, &lay) ==
	    CYWFM_LAYOUT_NO_FIT);
	CHECK(memcmp(&lay, &untouched, sizeof(lay)) == 0);
}

int
main(void)
{

	testNames();
	testPack();
	testMalformed();
	testRealFile();
	testLayout();
	if (failures != 0) {
		printf("test_fw: %d failures\n", failures);
		return (1);
	}
	printf("test_fw: ok\n");
	return (0);
}
