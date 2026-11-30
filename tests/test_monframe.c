/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_monframe.c, driver/cywfm_monhdr.c and
 * driver/cywfm_monrtap.c (T64d, monitor vap M4): the parser of a
 * delivered 802.11 frame in both formats, its counters, the signal in
 * bytes 2-3 (BARE) or in the receive status header (RXSTS), the FCS left
 * out (BARE) or kept (RXSTS), the hand-off rule and the radiotap header.
 * The RXSTS fixtures are built by hand with the offsets of run mon3; no
 * address comes from a capture.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_monframe.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static uint8_t pl[CYWFM_MONF_MAX + 128];

/* BCDC 20 00 00 <offWords>, then frame control fc0 fc1 and n bytes. */
static size_t
mk(uint8_t offWords, uint8_t fc0, uint8_t fc1, size_t n)
{
	size_t off = CYWFM_BDC_LEN + (size_t)offWords * 4;

	memset(pl, 0, sizeof(pl));
	pl[0] = 0x20;
	pl[3] = offWords;
	pl[off] = fc0;
	pl[off + 1] = fc1;
	return (off + n);
}

/* The payload of mk() in format BARE. */
static enum cywfmMonFrameResult
bare(size_t len, struct cywfmMonFrameInfo *fi)
{

	return (cywfmMonFrameParse(pl, len, CYWFM_MON_FMT_BARE, fi));
}

static void
put16(uint8_t *p, unsigned v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void
put32(uint8_t *p, uint32_t v)
{

	put16(p, v & 0xffff);
	put16(p + 2, v >> 16);
}

/*
 * Format RXSTS as run mon3 delivered it: BCDC with a data offset of
 * offWords, the 64-byte receive status header, then frame control fc0
 * fc1 and n bytes in all.  The header's length is the frame plus pad,
 * its chanspec cs, rate (500 kbit/s) and signal as given, PHY type 4.
 */
static size_t
mkx(uint8_t offWords, uint8_t fc0, uint8_t fc1, size_t n, unsigned pad,
    unsigned cs, unsigned rate, int32_t signal)
{
	size_t off = CYWFM_BDC_LEN + (size_t)offWords * 4;
	uint8_t *h = pl + off;

	memset(pl, 0, sizeof(pl));
	pl[0] = 0x20;
	pl[3] = offWords;
	put32(h + 4, 4);
	put16(h + 8, cs);
	put16(h + 10, rate);
	put32(h + 18, (uint32_t)(n + pad));
	put32(h + 30, (uint32_t)signal);
	put16(h + 58, 20);
	h[CYWFM_MONH_LEN] = fc0;
	h[CYWFM_MONH_LEN + 1] = fc1;
	return (off + CYWFM_MONH_LEN + n);
}

static enum cywfmMonFrameResult
rxsts(size_t len, struct cywfmMonFrameInfo *fi)
{

	return (cywfmMonFrameParse(pl, len, CYWFM_MON_FMT_RXSTS, fi));
}

static void
testParseErrors(void)
{
	struct cywfmMonFrameInfo fi;
	size_t len;

	CHECK(bare(0, &fi) == CYWFM_MONF_SHORT);
	CHECK(bare(3, &fi) == CYWFM_MONF_SHORT);
	len = mk(0, 0x80, 0, 40);
	pl[0] = 0x10;
	CHECK(bare(len, &fi) == CYWFM_MONF_NOT_BCDC);
	len = mk(2, 0x80, 0, 0);
	CHECK(bare(8, &fi) == CYWFM_MONF_BAD_OFFSET);
	CHECK(bare(len, &fi) == CYWFM_MONF_EMPTY);
	len = mk(0, 0x80, 0, CYWFM_MONF_MAX + 1);
	CHECK(bare(len, &fi) == CYWFM_MONF_LONG);
	len = mk(0, 0x80, 0, CYWFM_MONF_MAX);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	/* An 802.3 frame to a group address: version bits not 0. */
	len = mk(0, 0x01, 0, 60);
	CHECK(bare(len, &fi) == CYWFM_MONF_BAD_VERSION);
	/* One byte: frame control cut. */
	len = mk(0, 0x80, 0, 1);
	CHECK(bare(len, &fi) == CYWFM_MONF_TRUNC);
	CHECK(fi.fcFlags == 0);
	len = mk(0, 0x80, 0, 23);
	CHECK(bare(len, &fi) == CYWFM_MONF_TRUNC);
	CHECK(fi.hdrLen == 24);
}

static void
testParseTypes(void)
{
	struct cywfmMonFrameInfo fi;
	size_t len;

	/* Beacon behind a data offset of one word; its FCS is not passed. */
	len = mk(1, 0x80, 0x00, 100);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.off == 8 && fi.len == 100 && fi.outLen == 96);
	CHECK(fi.type == CYWFM_MONF_MGMT && fi.subtype == 8);
	/*
	 * CTS c4 00 and ACK d4 00: 10 bytes, with an FCS 14.  A frame
	 * shorter than its header and an FCS has no FCS to strip.
	 */
	len = mk(0, 0xc4, 0x00, 10);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.type == CYWFM_MONF_CTRL && fi.hdrLen == 10);
	CHECK(fi.outLen == 10);
	len = mk(0, 0xc4, 0x00, 13);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.outLen == 13);
	len = mk(0, 0xd4, 0x00, 14);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.outLen == 10);
	len = mk(0, 0xd4, 0x00, 9);
	CHECK(bare(len, &fi) == CYWFM_MONF_TRUNC);
	/* RTS b4 00: 16 bytes; block ack 94 00. */
	len = mk(0, 0xb4, 0x00, 15);
	CHECK(bare(len, &fi) == CYWFM_MONF_TRUNC);
	CHECK(fi.hdrLen == 16);
	len = mk(0, 0x94, 0x00, 24);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	/* Data 08 01 (to DS): 24; QoS data 88 03 (4 addresses): 32. */
	len = mk(0, 0x08, 0x01, 24);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.type == CYWFM_MONF_DATA && fi.hdrLen == 24);
	len = mk(0, 0x88, 0x03, 31);
	CHECK(bare(len, &fi) == CYWFM_MONF_TRUNC);
	CHECK(fi.hdrLen == 32 && fi.fcFlags == 0x03);
	len = mk(0, 0x08, 0x02, 24);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	/* Extension type 3 (0c): frame control only. */
	len = mk(0, 0x0c, 0x00, 2);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.type == CYWFM_MONF_EXT && fi.hdrLen == 2);
}

/* Bytes 2-3 of the frame: lo, hi (int16, little endian). */
static enum cywfmMonFrameResult
sig(struct cywfmMonFrameInfo *fi, uint8_t lo, uint8_t hi, size_t n)
{
	size_t len;

	len = mk(0, 0x80, 0x00, n);
	pl[CYWFM_BDC_LEN + 2] = lo;
	pl[CYWFM_BDC_LEN + 3] = hi;
	return (bare(len, fi));
}

static void
testSignal(void)
{
	struct cywfmMonFrameInfo fi;
	uint8_t f[8] = { 0x80, 0, 0xab, 0xff, 0xff, 0xff, 0xff, 0xff };
	size_t len;

	/* -85 (0xffab), as the beacons of zm1; the range ends. */
	CHECK(sig(&fi, 0xab, 0xff, 40) == CYWFM_MONF_OK);
	CHECK(fi.hasSignal && fi.signal == -85);
	CHECK(sig(&fi, 0x80, 0xff, 40) == CYWFM_MONF_OK);
	CHECK(fi.hasSignal && fi.signal == -128);
	CHECK(sig(&fi, 0xff, 0xff, 40) == CYWFM_MONF_OK);
	CHECK(fi.hasSignal && fi.signal == -1);
	/* -129, 0, a real duration 314 (0x013a): not a signal. */
	CHECK(sig(&fi, 0x7f, 0xff, 40) == CYWFM_MONF_OK && !fi.hasSignal);
	CHECK(sig(&fi, 0x00, 0x00, 40) == CYWFM_MONF_OK && !fi.hasSignal);
	CHECK(sig(&fi, 0x3a, 0x01, 40) == CYWFM_MONF_OK && !fi.hasSignal);
	CHECK(sig(&fi, 0x00, 0x80, 40) == CYWFM_MONF_OK && !fi.hasSignal);
	/* A truncated frame gets none; an extension frame of 3 bytes neither. */
	CHECK(sig(&fi, 0xab, 0xff, 20) == CYWFM_MONF_TRUNC && !fi.hasSignal);
	len = mk(0, 0x0c, 0x00, 3);
	pl[CYWFM_BDC_LEN + 2] = 0xab;
	CHECK(bare(len, &fi) == CYWFM_MONF_OK);
	CHECK(!fi.hasSignal);
	/*
	 * Scrub: 0 over bytes 2-3 with or without a signal there (the
	 * firmware wrote them over the duration on every frame, zm1); a
	 * frame of 3 bytes has none to clear.
	 */
	memset(&fi, 0, sizeof(fi));
	fi.outLen = 3;
	cywfmMonFrameScrub(f, &fi);
	CHECK(f[2] == 0xab && f[3] == 0xff);
	fi.outLen = 4;
	cywfmMonFrameScrub(f, &fi);
	CHECK(f[2] == 0 && f[3] == 0 && f[4] == 0xff);
	f[2] = 0x3a;
	f[3] = 0x01;
	fi.hasSignal = true;
	fi.outLen = 8;
	cywfmMonFrameScrub(f, &fi);
	CHECK(f[2] == 0 && f[3] == 0 && f[7] == 0xff);
}

static void
testNames(void)
{
	int i;

	CHECK(strcmp(cywfmMonFrameResultName(CYWFM_MONF_OK), "ok") == 0);
	for (i = 0; i < CYWFM_MONF_NRESULTS; i++)
		CHECK(cywfmMonFrameResultName((enum cywfmMonFrameResult)i) !=
		    NULL);
	CHECK(strcmp(cywfmMonFrameResultName(CYWFM_MONF_NRESULTS),
	    "unknown result") == 0);
}

/* A beacon in f: address 1 broadcast or not, elements after byte 36. */
static size_t
beacon(uint8_t *f, bool bcast, const uint8_t *ies, size_t n)
{

	memset(f, 0, 36);
	f[0] = 0x80;
	memset(f + 4, bcast ? 0xff : 0x02, 6);
	memcpy(f + 36, ies, n);
	return (36 + n);
}

static void
testBeaconChan(void)
{
	static const uint8_t ds[] = { 0, 2, 'a', 'b', 3, 1, 6 };
	static const uint8_t noDs[] = { 0, 1, 'a', 1, 1, 0x82 };
	static const uint8_t cut[] = { 0, 9, 'a' };
	static const uint8_t wide[] = { 3, 2, 6, 0 };
	uint8_t f[64];

	CHECK(cywfmMonBeaconChan(f, beacon(f, true, ds, sizeof(ds))) == 6);
	CHECK(cywfmMonBeaconChan(f, beacon(f, true, noDs, sizeof(noDs))) == 0);
	CHECK(cywfmMonBeaconChan(f, beacon(f, true, cut, sizeof(cut))) == 0);
	CHECK(cywfmMonBeaconChan(f, beacon(f, true, wide, sizeof(wide))) == 0);
	CHECK(cywfmMonBeaconChan(f, 36) == 0);
}

static void
testCount(void)
{
	static const uint8_t ds6[] = { 3, 1, 6 };
	static const uint8_t ds1[] = { 3, 1, 1 };
	struct cywfmMonVapStats st;
	struct cywfmMonFrameInfo fi;
	uint8_t f[64] = { 0 };

	memset(&st, 0, sizeof(st));
	memset(&fi, 0, sizeof(fi));
	cywfmMonFrameCount(&st, CYWFM_MONF_TRUNC, &fi, f, 6);
	cywfmMonFrameCount(&st, CYWFM_MONF_NRESULTS, &fi, f, 6);
	CHECK(st.results[CYWFM_MONF_TRUNC] == 1 && st.bytes == 0);
	/* ACK of 10 and of 14 bytes, an RTS, data of 12 bytes. */
	fi.type = CYWFM_MONF_CTRL;
	fi.subtype = 13;
	fi.len = 10;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.subtype = 12;
	fi.len = 14;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.len = 12;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.subtype = 11;
	fi.len = 20;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	CHECK(st.ctl10 == 1 && st.ctl14 == 1);
	CHECK(st.types[CYWFM_MONF_CTRL] == 4 && st.lenMax == 20);
	fi.type = CYWFM_MONF_DATA;
	fi.subtype = 0;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.type = CYWFM_MONF_MGMT;
	fi.subtype = 5;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	/* Beacons: same channel, other channel, unknown channel, odd. */
	fi.subtype = 8;
	fi.len = beacon(f, true, ds6, sizeof(ds6));
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 0);
	fi.len = beacon(f, false, ds1, sizeof(ds1));
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.len = beacon(f, true, ds1, 0);
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	CHECK(st.beaconBcast == 3 && st.beaconOdd == 1);
	CHECK(st.chanSame == 1 && st.chanOther == 1);
	CHECK(st.results[CYWFM_MONF_OK] == 10);
	CHECK(st.signal == 0 && st.noSignal == 10);
	fi.hasSignal = true;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	cywfmMonFrameCount(&st, CYWFM_MONF_TRUNC, &fi, f, 6);
	CHECK(st.signal == 1 && st.noSignal == 10);
	CHECK(st.types[CYWFM_MONF_DATA] == 1 && st.types[CYWFM_MONF_MGMT] == 6);
}

static void
testToVapAndMode(void)
{

	CHECK(cywfmMonToVap(CYWFM_MON_NOT_OURS, CYWFM_DATA_OK));
	CHECK(cywfmMonToVap(CYWFM_MON_REFUSED, CYWFM_DATA_SHORT));
	CHECK(cywfmMonToVap(CYWFM_MON_REFUSED, CYWFM_DATA_LONG));
	CHECK(!cywfmMonToVap(CYWFM_MON_REFUSED, CYWFM_DATA_FW_EVENT));
	CHECK(!cywfmMonToVap(CYWFM_MON_REFUSED, CYWFM_DATA_BAD_OFFSET));
	CHECK(!cywfmMonToVap(CYWFM_MON_NOT_BCDC, CYWFM_DATA_OK));
	CHECK(!cywfmMonToVap(CYWFM_MON_ETHER, CYWFM_DATA_OK));
	CHECK(!cywfmMonModeOk(0));
	CHECK(cywfmMonModeOk(1));
	CHECK(!cywfmMonModeOk(2));
	CHECK(cywfmMonModeOk(3));
	CHECK(!cywfmMonModeOk(-1));
}

static void
testRtap(void)
{
	/*
	 * Receive: flags, rate (bit 2), channel 6, signal at 14; the attach
	 * announces every field.
	 */
	static const uint8_t want[CYWFM_MON_RTAP_LEN] = {
		0x00, 0x00, 0x10, 0x00, 0x2e, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x85, 0x09, 0xa0, 0x00, 0x00, 0x00
	};
	struct cywfmMonFrameInfo fi;
	uint8_t buf[CYWFM_MON_RTAP_LEN + 2];
	uint32_t ch6, ch11;

	CHECK(cywfmMonRtapBuild(buf, CYWFM_MON_RTAP_LEN - 1,
	    CYWFM_MON_RTAP_PRESENT, 0, 0) == 0);
	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmMonRtapBuild(buf, sizeof(buf), CYWFM_MON_RTAP_PRESENT,
	    2437, 0x00a0) == CYWFM_MON_RTAP_LEN);
	CHECK(memcmp(buf, want, sizeof(want)) == 0);
	CHECK(buf[CYWFM_MON_RTAP_LEN] == 0xee);
	/* The channel word of the channel set: frequency low, flags high. */
	ch6 = cywfmMonRtapChanWord(2437, 0x00a0);
	ch11 = cywfmMonRtapChanWord(2462, 0x00a0);
	CHECK(ch6 == 0x00a00985 && ch11 == 0x00a0099e);
	CHECK(cywfmMonRtapChanWord(0, 0) == 0);
	/*
	 * BARE: a signal of -85, no rate (bit 2 off), flags 0, the channel
	 * set (word ch6) written; then a frame without a signal: bit 5 off.
	 */
	CHECK(cywfmMonRtapBuild(buf, sizeof(buf), CYWFM_MON_RTAP_PRESENT,
	    0, 0) == CYWFM_MON_RTAP_LEN);
	memset(&fi, 0, sizeof(fi));
	fi.hasSignal = true;
	fi.signal = -85;
	cywfmMonRtapFrame(buf, &fi, ch6);
	CHECK(buf[14] == 0xab && buf[4] == 0x2a && buf[15] == 0);
	CHECK(buf[8] == 0 && buf[9] == 0);
	CHECK(memcmp(buf + 10, want + 10, 4) == 0);
	fi.hasSignal = false;
	cywfmMonRtapFrame(buf, &fi, ch6);
	CHECK(buf[14] == 0 && buf[4] == 0x0a && buf[2] == 0x10);
	CHECK(memcmp(buf + 8, want + 8, 6) == 0);
	/* A channel change between frames: the next frame has the new one. */
	cywfmMonRtapFrame(buf, &fi, ch11);
	CHECK(buf[10] == 0x9e && buf[11] == 0x09 && buf[12] == 0xa0 &&
	    buf[13] == 0x00);
	/* RXSTS: FCS flag, 6 Mbit/s, channel 36 of the frame, -60 dBm. */
	fi.fmt = CYWFM_MON_FMT_RXSTS;
	fi.rate = 12;
	fi.chan = 36;
	fi.freq = 5180;
	fi.chanFlags = CYWFM_MON_RTAP_CH_5GHZ | CYWFM_MON_RTAP_CH_OFDM;
	fi.hasSignal = true;
	fi.signal = -60;
	cywfmMonRtapFrame(buf, &fi, ch6);
	CHECK(buf[4] == 0x2e && buf[8] == CYWFM_MON_RTAP_F_FCS &&
	    buf[9] == 12);
	CHECK(buf[10] == 0x3c && buf[11] == 0x14 && buf[12] == 0x40 &&
	    buf[13] == 0x01 && buf[14] == 0xc4 && buf[2] == 0x10);
	/* An HT frame: no rate, bit 2 off, nothing else moves. */
	fi.rate = 0;
	cywfmMonRtapFrame(buf, &fi, ch6);
	CHECK(buf[4] == 0x2a && buf[9] == 0 && buf[10] == 0x3c &&
	    buf[14] == 0xc4);
	/* RXSTS whose chanspec did not decode: the channel set. */
	fi.chan = 0;
	cywfmMonRtapFrame(buf, &fi, ch11);
	CHECK(buf[10] == 0x9e && buf[11] == 0x09 && buf[12] == 0xa0 &&
	    buf[13] == 0x00 && buf[8] == CYWFM_MON_RTAP_F_FCS);
	/* Transmit: no rate, no signal, flags 0. */
	CHECK(cywfmMonRtapBuild(buf, CYWFM_MON_RTAP_LEN,
	    CYWFM_MON_RTAP_PRESENT_TX, 5180, 0x0140) ==
	    CYWFM_MON_RTAP_LEN);
	CHECK(buf[4] == 0x0a && buf[8] == 0 && buf[10] == 0x3c);
	CHECK(buf[11] == 0x14 && buf[12] == 0x40 && buf[13] == 0x01);
}

/* Format RXSTS: header checks, the frame behind it, its fields. */
static void
testRxsts(void)
{
	struct cywfmMonFrameInfo fi;
	size_t len;

	/* Short of the header by one byte, and an empty frame. */
	len = mkx(0, 0x80, 0, 0, 0, 0x100b, 2, -50);
	CHECK(rxsts(len - 1, &fi) == CYWFM_MONF_HDR_SHORT);
	CHECK(fi.fmt == CYWFM_MON_FMT_RXSTS);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_EMPTY);
	/* BCDC checks come first, as in BARE. */
	CHECK(rxsts(3, &fi) == CYWFM_MONF_SHORT);
	pl[0] = 0x10;
	CHECK(rxsts(len, &fi) == CYWFM_MONF_NOT_BCDC);
	/*
	 * Beacon of 100 bytes at channel 11, 1 Mbit/s: the length says the
	 * frame + 2 (header of 24, a multiple of 4), as on 996 of 1317
	 * frames of p2.ch11.  Frame at 4 + 64, FCS kept, duration kept.
	 */
	len = mkx(0, 0x80, 0, 100, 2, 0x100b, 2, -71);
	pl[4 + 64 + 2] = 0x3a;
	pl[4 + 64 + 3] = 0x01;
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.off == 68 && fi.len == 100 && fi.outLen == 100);
	CHECK(fi.type == CYWFM_MONF_MGMT && fi.subtype == 8);
	CHECK(fi.hasSignal && fi.signal == -71 && fi.rate == 2);
	CHECK(fi.chan == 11 && fi.freq == 2462 && !fi.hdrErr);
	CHECK(fi.chanFlags == (CYWFM_MON_RTAP_CH_2GHZ |
	    CYWFM_MON_RTAP_CH_CCK));
	/* The duration stays: no scrub for RXSTS. */
	cywfmMonFrameScrub(pl + fi.off, &fi);
	CHECK(pl[fi.off + 2] == 0x3a && pl[fi.off + 3] == 0x01);
	/* ACK of 14 with the length = frame (header of 10), behind a data
	 * offset of one word; 2.4 GHz OFDM rate 12. */
	len = mkx(1, 0xd4, 0, 14, 0, 0x1006, 12, -40);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.off == 72 && fi.len == 14 && fi.outLen == 14);
	CHECK(fi.chan == 6 && fi.freq == 2437 && fi.chanFlags ==
	    (CYWFM_MON_RTAP_CH_2GHZ | CYWFM_MON_RTAP_CH_OFDM));
	/* Length 1 beyond the frame is still in [frame, frame + 2]. */
	len = mkx(0, 0xd4, 0, 14, 1, 0x1006, 12, -40);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	/* Length 3 beyond, or 1 short: refused. */
	len = mkx(0, 0xd4, 0, 14, 3, 0x1006, 12, -40);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_HDR_LEN);
	len = mkx(0, 0xd4, 0, 14, 0, 0x1006, 12, -40);
	put32(pl + 4 + 18, 13);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_HDR_LEN);
	/* 5 GHz channel 36, HT (rate 0), error word set, signal 0. */
	len = mkx(0, 0x88, 0x02, 40, 0, 0xd024, 0, 0);
	pl[4] = 1;
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.type == CYWFM_MONF_DATA && fi.hdrLen == 26);
	CHECK(fi.chan == 36 && fi.freq == 5180 && fi.rate == 0);
	CHECK(fi.chanFlags == (CYWFM_MON_RTAP_CH_5GHZ |
	    CYWFM_MON_RTAP_CH_OFDM));
	CHECK(fi.hdrErr && !fi.hasSignal);
	/* Signal ends: -128 in, -129 and 1 out; a rate above 255 is none. */
	len = mkx(0, 0x80, 0, 40, 2, 0x100b, 0x100, -128);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.hasSignal && fi.signal == -128 && fi.rate == 0);
	len = mkx(0, 0x80, 0, 40, 2, 0x100b, 22, -129);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && !fi.hasSignal);
	CHECK(fi.chanFlags == (CYWFM_MON_RTAP_CH_2GHZ |
	    CYWFM_MON_RTAP_CH_CCK));
	len = mkx(0, 0x80, 0, 40, 2, 0x100b, 4, 1);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && !fi.hasSignal);
	len = mkx(0, 0x80, 0, 40, 2, 0x100e, 11, -1);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && fi.signal == -1);
	CHECK(fi.chan == 14 && fi.freq == 2484);
	/* A chanspec that does not decode (width code 0): no channel. */
	len = mkx(0, 0x80, 0, 40, 2, 0x000b, 2, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK);
	CHECK(fi.chan == 0 && fi.freq == 0 && fi.chanFlags == 0);
	/* 40 MHz chanspec, centre 38, control 36 below: control channel. */
	len = mkx(0, 0x80, 0, 40, 2, 0xd826, 12, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && fi.chan == 36);
	/*
	 * The chanspecs the monitor vap sends for 36:ht/40+ and 36:vht/80
	 * (cywfmWlChanspecBw(), cywfm_monvap.c): the header's control channel
	 * stays 36, 5180 MHz, so hdr_chan_other does not count them.
	 */
	len = mkx(0, 0x80, 0, 40, 2, 0xe02a, 12, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && fi.chan == 36 &&
	    fi.freq == 5180);
	len = mkx(0, 0x80, 0, 40, 2, 0xd926, 12, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && fi.chan == 40 &&
	    fi.freq == 5200);
	/* The frame checks behind the header: version, type, length. */
	len = mkx(0, 0x81, 0, 40, 2, 0x100b, 2, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_BAD_VERSION);
	len = mkx(0, 0x80, 0, 23, 2, 0x100b, 2, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_TRUNC);
	len = mkx(0, 0x80, 0, CYWFM_MONF_MAX + 1, 0, 0x100b, 2, -50);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_LONG);
	/*
	 * An all-zero header as the 43430 parser read it in mon3: frame
	 * control 00 00 (an association request); RXSTS skips it.
	 */
	len = mkx(0, 0xc4, 0, 10, 0, 0x100b, 2, -50);
	CHECK(bare(len, &fi) == CYWFM_MONF_OK && fi.type == CYWFM_MONF_MGMT &&
	    fi.subtype == 0);
	CHECK(rxsts(len, &fi) == CYWFM_MONF_OK && fi.type == CYWFM_MONF_CTRL);
	CHECK(strcmp(cywfmMonFmtName(CYWFM_MON_FMT_BARE),
	    "bare frame, signal in bytes 2-3") == 0);
	CHECK(strcmp(cywfmMonFmtName(CYWFM_MON_FMT_RXSTS),
	    "64-byte receive status header") == 0);
	CHECK(strcmp(cywfmMonFmtName(7), "unknown") == 0);
	CHECK(cywfmMonChanFreq(1, false) == 2412);
	CHECK(cywfmMonChanFreq(165, true) == 5825);
}

/* Counters of RXSTS frames: header channel and error word. */
static void
testCountRxsts(void)
{
	struct cywfmMonVapStats st;
	struct cywfmMonFrameInfo fi;
	uint8_t f[64] = { 0 };

	memset(&st, 0, sizeof(st));
	memset(&fi, 0, sizeof(fi));
	fi.type = CYWFM_MONF_DATA;
	fi.len = 30;
	fi.chan = 1;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.chan = 6;
	fi.hdrErr = true;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.chan = 0;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 6);
	fi.chan = 1;
	cywfmMonFrameCount(&st, CYWFM_MONF_OK, &fi, f, 0);
	CHECK(st.hdrChanOther == 1 && st.hdrErr == 3);
	cywfmMonFrameCount(&st, CYWFM_MONF_HDR_LEN, &fi, f, 6);
	cywfmMonFrameCount(&st, CYWFM_MONF_HDR_SHORT, &fi, f, 6);
	CHECK(st.results[CYWFM_MONF_HDR_LEN] == 1 &&
	    st.results[CYWFM_MONF_HDR_SHORT] == 1 && st.hdrErr == 3);
}

int
main(void)
{

	testParseErrors();
	testParseTypes();
	testNames();
	testBeaconChan();
	testSignal();
	testCount();
	testToVapAndMode();
	testRtap();
	testRxsts();
	testCountRxsts();
	if (failures != 0) {
		printf("test_monframe: %d failures\n", failures);
		return (1);
	}
	printf("test_monframe: ok\n");
	return (0);
}
