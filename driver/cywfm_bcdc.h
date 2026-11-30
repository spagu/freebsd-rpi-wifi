/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * BCDC firmware commands with no kernel dependencies, compiled into the
 * kernel module and into the host tests (tests/test_bcdc.c).
 *
 * A firmware command travels in the payload of an SDPCM frame on the
 * control channel (cywfm_sdpcm.h).  It starts with a 16-byte header,
 * all fields little endian:
 *
 *   0-3    command number
 *   4-7    buffer length: bytes that follow the header
 *   8-11   flags: bit 0 error, bit 1 set (write), bits 12-15 interface
 *          index, bits 16-31 request ID
 *   12-15  status: 0, or a negative firmware error code
 *
 * then the buffer.  The answer has the same request ID and the buffer
 * as the firmware left it; its command field is not reliable (0 in the
 * answer to a set).  Named variables ("iovars") go through two
 * commands: get (262) sends the name with a NUL and room for the value,
 * and the answer holds the value from the first byte; set (263) sends
 * the name, the NUL and the value.
 *
 * The regulatory blob goes to the variable "clmload" in chunks; each
 * chunk carries a 12-byte download header (flags, type, length, CRC)
 * before its data.
 *
 * The layout is the one OpenBSD bwfm(4) and Linux brcmfmac use; this
 * code is written from that description.  Answers come from a device:
 * every length is checked before use.
 */

#ifndef _CYWFM_BCDC_H_
#define	_CYWFM_BCDC_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_BCDC_HDR_LEN	16
/*
 * Longest buffer a command announces, and so the longest answer: 8192
 * bytes, as Linux brcmfmac (BRCMF_DCMD_MAXLEN).  A command goes out cut
 * to CYWFM_BCDC_TX_MAX bytes, header included, as brcmfmac sends it
 * (BRCMF_TX_IOCTL_MAX_MSG_SIZE, 1518): the length field still announces
 * the whole buffer, and the firmware answers with all of it (T43d).
 */
#define	CYWFM_BCDC_MSG_MAX	8192
#define	CYWFM_BCDC_TX_MAX	1518
#define	CYWFM_BCDC_FLAG_ERROR	0x00000001
#define	CYWFM_BCDC_FLAG_SET	0x00000002
#define	CYWFM_BCDC_IF_SHIFT	12
#define	CYWFM_BCDC_IF_MASK	0x0000f000
#define	CYWFM_BCDC_IF_MAX	15	/* highest interface index */
#define	CYWFM_BCDC_ID_SHIFT	16

/* Command numbers. */
#define	CYWFM_BCDC_CMD_GET_VERSION	1	/* command interface version */
#define	CYWFM_BCDC_CMD_UP		2	/* radio interface up */
#define	CYWFM_BCDC_CMD_DOWN		3	/* radio interface down */
#define	CYWFM_BCDC_CMD_GET_RATE		12	/* current rate, 500 kbit/s */
#define	CYWFM_BCDC_CMD_SET_INFRA	20	/* 1: infrastructure network */
#define	CYWFM_BCDC_CMD_SET_AUTH		22	/* 0: open system */
#define	CYWFM_BCDC_CMD_SET_SSID		26	/* join, when "join" is refused */
#define	CYWFM_BCDC_CMD_GET_REGULATORY	46	/* country element in beacon */
#define	CYWFM_BCDC_CMD_SET_REGULATORY	47
#define	CYWFM_BCDC_CMD_SCAN		50	/* here: abort a scan */
#define	CYWFM_BCDC_CMD_DISASSOC		52	/* leave the network */
#define	CYWFM_BCDC_CMD_SET_BCNPRD	76	/* beacon interval, TU */
#define	CYWFM_BCDC_CMD_SET_DTIMPRD	78	/* DTIM period, beacons */
#define	CYWFM_BCDC_CMD_SET_PM		86	/* power save, 0: off */
#define	CYWFM_BCDC_CMD_GET_MONITOR	107	/* monitor state, 0: off */
#define	CYWFM_BCDC_CMD_SET_MONITOR	108	/* only cywfm_mon.c (T64c) */
#define	CYWFM_BCDC_CMD_SET_AP		118	/* 1: access point */
#define	CYWFM_BCDC_CMD_SET_SCB_AUTHORIZE 121	/* 6-byte address */
#define	CYWFM_BCDC_CMD_SET_SCB_DEAUTHORIZE 122	/* 6-byte address */
#define	CYWFM_BCDC_CMD_GET_RSSI		127	/* signal of the AP, dBm */
#define	CYWFM_BCDC_CMD_SET_WSEC		134	/* ciphers allowed, 0: none */
#define	CYWFM_BCDC_CMD_GET_PHY_NOISE	135	/* noise floor, dBm */
#define	CYWFM_BCDC_CMD_GET_ASSOCLIST	159	/* count, then addresses */
#define	CYWFM_BCDC_CMD_SET_WPA_AUTH	165	/* key management, 0: no WPA */
#define	CYWFM_BCDC_CMD_SCB_DEAUTH_REASON 201	/* cywfmWlScbVal() layout */
#define	CYWFM_BCDC_CMD_GET_VALID_CHANNELS 217	/* 20 MHz channel list */
#define	CYWFM_BCDC_CMD_SET_KEY_PRIMARY	236	/* WEP transmit key index */
#define	CYWFM_BCDC_CMD_GET_VAR		262
#define	CYWFM_BCDC_CMD_SET_VAR		263

#define	CYWFM_BCDC_NAME_MAX	32	/* variable name, NUL included */

/* Regulatory blob download ("clmload"). */
#define	CYWFM_CLM_HDR_LEN	12
#define	CYWFM_CLM_FLAG_BEGIN	0x0002
#define	CYWFM_CLM_FLAG_END	0x0004
#define	CYWFM_CLM_HANDLER_VER	0x1000	/* version 1 in bits 12-15 */
#define	CYWFM_CLM_TYPE		2

enum cywfmBcdcResult {
	CYWFM_BCDC_OK = 0,
	CYWFM_BCDC_SHORT,	/* fewer bytes than the header */
	CYWFM_BCDC_NO_ROOM,	/* does not fit the output buffer */
	CYWFM_BCDC_BAD_LEN,	/* data longer than the announced buffer */
	CYWFM_BCDC_BAD_NAME,	/* variable name empty, long or not ASCII */
	CYWFM_BCDC_WRONG_ID,	/* answer to another request */
	CYWFM_BCDC_BAD_IF	/* interface index above 15 */
};

/* Decoded header of a command or an answer. */
struct cywfmBcdcHdr {
	uint32_t	cmd;
	uint32_t	len;		/* buffer length the header announces */
	uint32_t	flags;
	uint16_t	id;		/* request ID, from the flags */
	uint8_t		ifIdx;		/* interface index, from the flags */
	int32_t		status;
};

uint32_t cywfmBcdcGetLe32(const uint8_t *p);
void	cywfmBcdcPutLe32(uint8_t *p, uint32_t v);
enum cywfmBcdcResult cywfmBcdcBuild(uint8_t *buf, size_t bufSize,
	    uint32_t cmd, bool set, uint8_t ifIdx, uint16_t id,
	    const uint8_t *data,
	    size_t dataLen, size_t msgLen, size_t *outLen);
size_t	cywfmBcdcGrowLen(size_t msgLen);
enum cywfmBcdcResult cywfmBcdcParse(const uint8_t *buf, size_t len,
	    struct cywfmBcdcHdr *hdr, size_t *dataLen);
enum cywfmBcdcResult cywfmBcdcMatch(const struct cywfmBcdcHdr *hdr,
	    uint16_t id);
int	cywfmBcdcErrno(const struct cywfmBcdcHdr *hdr);
const char *cywfmBcdcStatusName(int32_t status);
const char *cywfmBcdcResultName(enum cywfmBcdcResult result);
enum cywfmBcdcResult cywfmBcdcVar(uint8_t *buf, size_t bufSize,
	    const char *name, const uint8_t *value, size_t valueLen,
	    size_t *outLen);
enum cywfmBcdcResult cywfmBcdcClmChunk(uint8_t *buf, size_t bufSize,
	    const uint8_t *data, size_t len, bool first, bool last,
	    size_t *outLen);
size_t	cywfmBcdcString(char *dst, size_t dstSize, const uint8_t *src,
	    size_t srcLen);

#endif /* _CYWFM_BCDC_H_ */
