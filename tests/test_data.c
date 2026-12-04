/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_data.c. */

#include <stdio.h>
#include <string.h>

#include "cywfm_data.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* A data channel payload: BCDC header, words of signals, a packet. */
static size_t
payload(uint8_t *buf, uint8_t flags, uint8_t words, size_t pktLen,
    uint16_t type)
{
	uint8_t *pkt;

	memset(buf, 0xee, 4 + words * 4 + pktLen);
	buf[0] = flags;
	buf[1] = 0xf5;		/* priority 5, upper bits set */
	buf[2] = 0x23;		/* interface 3, upper bits set */
	buf[3] = words;
	pkt = buf + 4 + words * 4;
	if (pktLen >= 14) {
		pkt[12] = (uint8_t)(type >> 8);
		pkt[13] = (uint8_t)type;
	}
	return (4 + words * 4 + pktLen);
}

static void
testBdcParse(void)
{
	struct cywfmBdcHdr hdr;
	uint8_t buf[32];

	buf[0] = 0x20;
	buf[1] = 0xf5;
	buf[2] = 0x23;
	buf[3] = 2;
	CHECK(cywfmBdcParse(buf, 12, &hdr) == CYWFM_DATA_OK);
	CHECK(hdr.version == 2 && hdr.prio == 5 && hdr.ifIdx == 3 &&
	    hdr.pktOff == 12);
	CHECK(cywfmBdcParse(buf, 11, &hdr) == CYWFM_DATA_BAD_OFFSET);
	CHECK(cywfmBdcParse(buf, 3, &hdr) == CYWFM_DATA_SHORT);
	/* Version 0, as data frames of the firmware carry it. */
	buf[0] = 0x00;
	CHECK(cywfmBdcParse(buf, 12, &hdr) == CYWFM_DATA_OK);
	CHECK(hdr.version == 0);
}

static void
testTxFrame(void)
{
	uint8_t buf[CYWFM_SDPCM_MAX_FRAME];
	struct cywfmSdpcmHdr hdr;
	size_t frameLen, off, len, i;

	for (i = 0; i < 60; i++)
		buf[CYWFM_DATA_TX_OFF + i] = (uint8_t)i;
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 9, 0, 0x0d, 60, &frameLen) ==
	    CYWFM_DATA_OK);
	CHECK(frameLen == CYWFM_DATA_TX_OFF + 60);
	CHECK(cywfmSdpcmParse(buf, frameLen, sizeof(buf), &hdr) ==
	    CYWFM_SDPCM_OK);
	CHECK(hdr.seq == 9 && hdr.chan == CYWFM_SDPCM_CHAN_DATA);
	CHECK(cywfmSdpcmPayload(&hdr, frameLen, &off, &len) ==
	    CYWFM_SDPCM_OK);
	CHECK(off == CYWFM_SDPCM_HDR_LEN && len == CYWFM_BDC_LEN + 60);
	CHECK(buf[off] == 0x20 && buf[off + 1] == 5 && buf[off + 2] == 0 &&
	    buf[off + 3] == 0);
	/* The packet stayed in place. */
	for (i = 0; i < 60; i++)
		CHECK(buf[CYWFM_DATA_TX_OFF + i] == (uint8_t)i);

	/* Largest packet, and the limits. */
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 0, 0, 0, CYWFM_ETHER_MAX,
	    &frameLen) == CYWFM_DATA_OK);
	CHECK(frameLen == CYWFM_DATA_TX_OFF + CYWFM_ETHER_MAX);
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 0, 0, 0, CYWFM_ETHER_MAX + 1,
	    &frameLen) == CYWFM_DATA_LONG);
	CHECK(cywfmDataTxFrame(buf, CYWFM_DATA_TX_OFF + 59, 0, 0, 0, 60,
	    &frameLen) == CYWFM_DATA_NO_ROOM);
}

/*
 * Interface 0 gives the headers of the code before the interface index
 * byte for byte (captured from it: sequence 9, priority 5, 60 bytes); interface
 * 1 differs in byte 2 of the BCDC header only; 16 is refused.
 */
static void
testTxFrameIf(void)
{
	static const uint8_t before[CYWFM_DATA_TX_OFF] = {
		0x4c, 0x00, 0xb3, 0xff, 0x09, 0x02, 0x00, 0x0c,
		0x00, 0x00, 0x00, 0x00, 0x20, 0x05, 0x00, 0x00
	};
	uint8_t buf[CYWFM_SDPCM_MAX_FRAME];
	size_t frameLen;

	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 9, 0, 0x0d, 60, &frameLen) ==
	    CYWFM_DATA_OK);
	CHECK(frameLen == 76 && memcmp(buf, before, sizeof(before)) == 0);
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 9, 1, 0x0d, 60, &frameLen) ==
	    CYWFM_DATA_OK);
	CHECK(frameLen == 76 && memcmp(buf, before, 14) == 0 &&
	    buf[14] == 1 && buf[15] == 0);
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 9, 15, 0, 60, &frameLen) ==
	    CYWFM_DATA_OK && buf[14] == 15);
	CHECK(cywfmDataTxFrame(buf, sizeof(buf), 9, 16, 0, 60, &frameLen) ==
	    CYWFM_DATA_BAD_IF);
}

static void
testRxPacket(void)
{
	uint8_t buf[CYWFM_SDPCM_MAX_FRAME], ifIdx;
	size_t len, off, pktLen;

	/* ARP after two words of signals. */
	len = payload(buf, 0x20, 2, 42, 0x0806);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_OK);
	CHECK(off == 12 && pktLen == 42 && ifIdx == 3);
	/* the interface index, bits 0-3 of byte 2. */
	buf[2] = 0xf1;
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_OK && ifIdx == 1);

	/* Exactly an Ethernet header, and the largest packet. */
	len = payload(buf, 0x20, 0, CYWFM_ETHER_HDR, 0x0800);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_OK);
	CHECK(off == 4 && pktLen == CYWFM_ETHER_HDR);
	len = payload(buf, 0x20, 0, CYWFM_ETHER_MAX, 0x0800);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_OK);
	CHECK(pktLen == CYWFM_ETHER_MAX);

	/* Refused: too long, too short, event type, bad headers. */
	len = payload(buf, 0x20, 0, CYWFM_ETHER_MAX + 1, 0x0800);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_LONG);
	len = payload(buf, 0x20, 1, CYWFM_ETHER_HDR - 1, 0);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_SHORT);
	len = payload(buf, 0x20, 0, 60, CYWFM_ETHERTYPE_BRCM);
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_FW_EVENT);
	/* The EAPOL frame of the machine: header 00 05 00 00. */
	len = payload(buf, 0x00, 0, 113, CYWFM_ETHERTYPE_EAPOL);
	buf[1] = 0x05;
	CHECK(cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_OK);
	CHECK(off == 4 && pktLen == 113);
	CHECK(cywfmDataIsEapol(buf + off, pktLen));
	len = payload(buf, 0x20, 4, 0, 0);
	CHECK(cywfmDataRxPacket(buf, len - 1, &off, &pktLen, &ifIdx) ==
	    CYWFM_DATA_BAD_OFFSET);
}

static void
testGate(void)
{
	struct cywfmDataStats st;
	uint8_t mask;

	CHECK(cywfmDataPrec(0) == 2 && cywfmDataPrec(2) == 0);
	CHECK(cywfmDataPrec(1) == 1 && cywfmDataPrec(7) == 7);
	CHECK(cywfmDataPrec(0x08) == 2);

	/* Credit and fifo both have to allow it. */
	CHECK(cywfmDataGate(3, 5, 0, 0));
	CHECK(!cywfmDataGate(5, 5, 0, 0));
	CHECK(!cywfmDataGate(3, 5, 0x04, 0));
	CHECK(cywfmDataGate(3, 5, 0x01, 0));
	CHECK(!cywfmDataGate(3, 5, 0x01, 2));
	CHECK(cywfmDataGate(255, 1, 0xfb, 0));

	/* No sleep with work at hand; a short one while a credit is due. */
	CHECK(cywfmDataPollWait(true, false, false, false, 10, 1) == 0);
	CHECK(cywfmDataPollWait(true, true, false, true, 10, 1) == 0);
	CHECK(cywfmDataPollWait(false, true, true, false, 10, 1) == 0);
	CHECK(cywfmDataPollWait(false, true, false, false, 10, 1) == 1);
	CHECK(cywfmDataPollWait(false, true, false, false, 10, 0) == 10);
	CHECK(cywfmDataPollWait(false, true, false, false, 10, 20) == 10);
	CHECK(cywfmDataPollWait(false, false, true, false, 10, 1) == 10);
	CHECK(cywfmDataPollWait(false, false, false, false, 10, 1) == 10);
	/* Held by flow control (the Pi 4 stall): the whole interval. */
	CHECK(cywfmDataPollWait(false, true, false, true, 10, 1) == 10);
	CHECK(cywfmDataPollWait(false, false, false, true, 10, 1) == 10);

	memset(&st, 0, sizeof(st));
	CHECK(cywfmDataFlow(&st, 0, 0x04, 0) == -1 && st.flowStops == 1);
	CHECK(cywfmDataFlow(&st, 0x04, 0x05, 0) == 0);
	CHECK(cywfmDataFlow(&st, 0x05, 0x01, 0) == 1 && st.flowStarts == 1);
	CHECK(cywfmDataFlow(&st, 0x01, 0x00, 0) == 0);

	mask = 0x77;
	CHECK(!cywfmDataMboxFc(0x04000000, &mask) && mask == 0x77);
	CHECK(cywfmDataMboxFc(0x04000004, &mask) && mask == 0x04);
	CHECK(cywfmDataMboxFc(0x00000014, &mask) && mask == 0);
}

static void
testFullWhy(void)
{
	/* Flow control wins over a shut window. */
	CHECK(cywfmDataFullWhy(5, 5, 0x04, 0) == CYWFM_TXFULL_FLOW);
	CHECK(cywfmDataFullWhy(3, 5, 0x04, 0) == CYWFM_TXFULL_FLOW);
	/* Only the priority's own bit counts: precedence 2 for priority 0. */
	CHECK(cywfmDataFullWhy(3, 5, 0x01, 0) == CYWFM_TXFULL_ROUND);
	CHECK(cywfmDataFullWhy(5, 5, 0x01, 0) == CYWFM_TXFULL_CREDIT);
	CHECK(cywfmDataFullWhy(3, 5, 0x01, 2) == CYWFM_TXFULL_FLOW);
	/* The window is shut: no credit. */
	CHECK(cywfmDataFullWhy(5, 5, 0, 0) == CYWFM_TXFULL_CREDIT);
	CHECK(cywfmDataFullWhy(6, 5, 0, 0) == CYWFM_TXFULL_CREDIT);
	/* Open: the poll thread has not come round. */
	CHECK(cywfmDataFullWhy(3, 5, 0, 0) == CYWFM_TXFULL_ROUND);
	/* The wrap of the 8-bit sequence. */
	CHECK(cywfmDataFullWhy(255, 1, 0, 0) == CYWFM_TXFULL_ROUND);
	CHECK(cywfmDataFullWhy(255, 255, 0, 0) == CYWFM_TXFULL_CREDIT);
	CHECK(cywfmDataFullWhy(0, 255, 0, 0) == CYWFM_TXFULL_CREDIT);
	/* Agrees with the gate itself. */
	CHECK((cywfmDataFullWhy(3, 5, 0, CYWFM_DATA_PRIO) ==
	    CYWFM_TXFULL_ROUND) == cywfmDataGate(3, 5, 0, CYWFM_DATA_PRIO));
}

static void
testAccounting(void)
{
	struct cywfmDataStats st;
	int i;

	memset(&st, 0, sizeof(st));
	CHECK(cywfmDataTxAdmit(&st, 60, false, 4) == CYWFM_TXD_DOWN);
	CHECK(cywfmDataTxAdmit(&st, 13, true, 4) == CYWFM_TXD_SHORT);
	CHECK(cywfmDataTxAdmit(&st, CYWFM_ETHER_MAX + 1, true, 4) ==
	    CYWFM_TXD_LONG);
	for (i = 0; i < 4; i++)
		CHECK(cywfmDataTxAdmit(&st, 60, true, 4) == CYWFM_TXD_NONE);
	CHECK(cywfmDataTxAdmit(&st, 60, true, 4) == CYWFM_TXD_QFULL);
	CHECK(st.txQueued == 4 && st.txQueuePeak == 4);
	CHECK(st.txDrop[CYWFM_TXD_DOWN] == 1 && st.txDrop[CYWFM_TXD_SHORT] ==
	    1 && st.txDrop[CYWFM_TXD_LONG] == 1 &&
	    st.txDrop[CYWFM_TXD_QFULL] == 1);

	cywfmDataTxDone(&st, 60, CYWFM_TXD_NONE);
	cywfmDataTxDone(&st, 100, CYWFM_TXD_NONE);
	cywfmDataTxDone(&st, 60, CYWFM_TXD_BUS);
	cywfmDataTxDone(&st, 60, CYWFM_TXD_FLUSH);
	CHECK(st.txQueued == 0 && st.txQueuePeak == 4);
	CHECK(st.txPackets == 2 && st.txBytes == 160);
	CHECK(st.txDrop[CYWFM_TXD_BUS] == 1 &&
	    st.txDrop[CYWFM_TXD_FLUSH] == 1);
	/* An extra completion does not wrap the queue count. */
	cywfmDataTxDone(&st, 60, CYWFM_TXD_NONE);
	CHECK(st.txQueued == 0 && st.txPackets == 3);
	/* Below the peak the peak stays. */
	CHECK(cywfmDataTxAdmit(&st, 60, true, 4) == CYWFM_TXD_NONE);
	CHECK(st.txQueued == 1 && st.txQueuePeak == 4);

	cywfmDataRxDone(&st, 98, CYWFM_RXD_NONE);
	cywfmDataRxDone(&st, 98, CYWFM_RXD_NOMBUF);
	CHECK(st.rxPackets == 1 && st.rxBytes == 98);
	CHECK(st.rxDrop[CYWFM_RXD_NOMBUF] == 1);
	/* 802.3 for a monitor vap, the last reason, has its own slot. */
	cywfmDataRxDone(&st, 98, CYWFM_RXD_MONITOR);
	CHECK(st.rxDrop[CYWFM_RXD_MONITOR] == 1 && st.rxPackets == 1);
	CHECK(CYWFM_RXD_MONITOR + 1 == CYWFM_RXD_NUM);

	CHECK(cywfmDataRxDrop(CYWFM_DATA_OK) == CYWFM_RXD_NONE);
	CHECK(cywfmDataRxDrop(CYWFM_DATA_SHORT) == CYWFM_RXD_SHORT);
	CHECK(cywfmDataRxDrop(CYWFM_DATA_LONG) == CYWFM_RXD_LONG);
	CHECK(cywfmDataRxDrop(CYWFM_DATA_FW_EVENT) == CYWFM_RXD_EVENT);
	CHECK(cywfmDataRxDrop(CYWFM_DATA_BAD_OFFSET) == CYWFM_RXD_HDR);
}

static void
testEapol(void)
{
	uint8_t pkt[CYWFM_ETHER_HDR];

	memset(pkt, 0, sizeof(pkt));
	pkt[12] = 0x88;
	pkt[13] = 0x8e;
	CHECK(cywfmDataIsEapol(pkt, sizeof(pkt)));
	CHECK(!cywfmDataIsEapol(pkt, sizeof(pkt) - 1));
	pkt[13] = 0x00;
	CHECK(!cywfmDataIsEapol(pkt, sizeof(pkt)));
	pkt[12] = 0x08;
	pkt[13] = 0x8e;
	CHECK(!cywfmDataIsEapol(pkt, sizeof(pkt)));
}

/* An EAPOL-Key frame with the given descriptor type and key information. */
static size_t
keyFrame(uint8_t *pkt, uint8_t type, uint16_t info)
{

	memset(pkt, 0, CYWFM_EAPOL_KEY_MIN);
	pkt[12] = 0x88;
	pkt[13] = 0x8e;
	pkt[CYWFM_ETHER_HDR + 1] = CYWFM_EAPOL_TYPE_KEY;
	pkt[CYWFM_ETHER_HDR + 4] = type;
	pkt[CYWFM_ETHER_HDR + 5] = (uint8_t)(info >> 8);
	pkt[CYWFM_ETHER_HDR + 6] = (uint8_t)info;
	return (CYWFM_EAPOL_KEY_MIN);
}

static void
testEapolKeyName(void)
{
	uint8_t pkt[CYWFM_EAPOL_KEY_MIN];
	const uint16_t pw = CYWFM_EAPOL_KI_PAIRWISE;
	const uint16_t ack = CYWFM_EAPOL_KI_ACK, mic = CYWFM_EAPOL_KI_MIC;
	const uint16_t sec = CYWFM_EAPOL_KI_SECURE;
	const uint16_t inst = CYWFM_EAPOL_KI_INSTALL;
	size_t len;

	/* The four messages of the 4-way handshake. */
	len = keyFrame(pkt, 2, pw | ack);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "4-way message 1") == 0);
	len = keyFrame(pkt, 2, pw | mic);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "4-way message 2") == 0);
	len = keyFrame(pkt, 254, pw | ack | mic | inst);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "4-way message 3") == 0);
	len = keyFrame(pkt, 2, pw | mic | sec);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "4-way message 4") == 0);
	/* The group key handshake. */
	len = keyFrame(pkt, 2, ack | mic | sec);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "group message 1") == 0);
	len = keyFrame(pkt, 2, mic | sec);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "group message 2") == 0);
	/* A key frame that is none of them. */
	len = keyFrame(pkt, 2, pw);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "key frame") == 0);
	len = keyFrame(pkt, 2, 0);
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "key frame") == 0);
	len = keyFrame(pkt, 2, pw | ack | mic);		/* no install bit */
	CHECK(strcmp(cywfmDataEapolKeyName(pkt, len), "key frame") == 0);
	/* Not a key descriptor, not EAPOL-Key, not EAPOL, too short. */
	len = keyFrame(pkt, 1, pw | ack);
	CHECK(cywfmDataEapolKeyName(pkt, len) == NULL);
	len = keyFrame(pkt, 2, pw | ack);
	pkt[CYWFM_ETHER_HDR + 1] = 0;		/* EAPOL-Packet */
	CHECK(cywfmDataEapolKeyName(pkt, len) == NULL);
	pkt[CYWFM_ETHER_HDR + 1] = CYWFM_EAPOL_TYPE_KEY;
	pkt[13] = 0x00;
	CHECK(cywfmDataEapolKeyName(pkt, len) == NULL);
	pkt[13] = 0x8e;
	CHECK(cywfmDataEapolKeyName(pkt, len - 1) == NULL);
}

static void
testNames(void)
{
	int r;

	for (r = CYWFM_DATA_OK; r <= CYWFM_DATA_BAD_IF; r++)
		CHECK(strcmp(cywfmDataResultName((enum cywfmDataResult)r),
		    "unknown result") != 0);
	CHECK(strcmp(cywfmDataResultName((enum cywfmDataResult)99),
	    "unknown result") == 0);
}

int
main(void)
{

	testBdcParse();
	testTxFrame();
	testTxFrameIf();
	testRxPacket();
	testGate();
	testFullWhy();
	testAccounting();
	testEapol();
	testEapolKeyName();
	testNames();
	if (failures != 0) {
		printf("test_data: %d failures\n", failures);
		return (1);
	}
	printf("test_data: ok\n");
	return (0);
}
