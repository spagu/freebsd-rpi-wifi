/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * External SAE, the part with no kernel dependencies (docs/wpa3-sae.md),
 * compiled into the kernel module and into the host tests
 * (tests/test_wlsae.c).  The glue is cywfm_sae.c.  Every firmware layout
 * below is [U] (the Infineon Wi-Fi Host Driver headers, no chip answer
 * yet) and sits in one function, so that what a board finds changes one
 * place.
 *
 * "cap": the word "sae_ext" in the space-delimited list of the firmware.
 *
 * "event_msgs_ext" (24 mask bytes; event n is bit n % 8 of byte n / 8):
 * four header bytes, then the mask.
 *   0 version (1), 1 command (0 get, 3 set mask), 2 length (24),
 *   3 largest answer (24 in a get, 0 in a set)
 * A get takes the four header bytes as input and answers header and
 * mask; the set writes the bits read with events 187 to 189 added.
 *
 * Event 187 (external authentication request), data of "auth_status"
 * size (60 bytes) or more: 0-1 flags (2: abort), 2-7 peer, 8-11 SSID
 * length, 12-43 SSID, 44-59 PMKID; shorter or no data: start.  The
 * event's address is the BSSID.
 *
 * Event 188 (received Authentication frame): an unknown header, then the
 * 802.11 frame; found by its contents at an even offset from 0 to 64:
 * frame control 0x00b0 (little endian bytes b0 00), address 2 and 3 the
 * BSSID, authentication algorithm 3 at byte 24.
 *
 * "mgmt_frame" value, 32 bytes then the frame body without its 802.11
 * header (little endian):
 *   0-3 version (0), 4-7 dwell time ms, 8-11 body length, 12-13 frame
 *   control, 14-15 channel, 16-21 destination, 22-27 BSSID, 28-29
 *   padding, 30-31 packet id
 *
 * "auth_status" value, 60 bytes, the layout of event 187's data:
 *   0-1 flags (3 fail, 4 success), 2-7 peer, 8-11 SSID length, 12-43
 *   SSID, 44-59 PMKID or zeros
 *
 * Events come from a device and requests from userland: every length is
 * checked before use.
 */

#ifndef _CYWFM_WLSAE_H_
#define	_CYWFM_WLSAE_H_

#include "cywfm_event.h"
#include "cywfm_extauth.h"

#define	CYWFM_WL_SAE_CAP_WORD	"sae_ext"

#define	CYWFM_WL_SAE_EMX_MASK	24	/* mask bytes */
#define	CYWFM_WL_SAE_EMX_HDR	4
#define	CYWFM_WL_SAE_EMX_LEN	(CYWFM_WL_SAE_EMX_HDR + CYWFM_WL_SAE_EMX_MASK)
#define	CYWFM_WL_SAE_EMX_VERSION 1
#define	CYWFM_WL_SAE_EMX_GET	0
#define	CYWFM_WL_SAE_EMX_SETMASK 3

#define	CYWFM_WL_SAE_ASTAT_LEN	60	/* "auth_status", event 187 data */
#define	CYWFM_WL_SAE_AS_ABORT	2	/* flags of event 187 */
#define	CYWFM_WL_SAE_AS_FAIL	3	/* flags written */
#define	CYWFM_WL_SAE_AS_SUCCESS	4

#define	CYWFM_WL_SAE_MGMT_HDR	32	/* "mgmt_frame" header */
#define	CYWFM_WL_SAE_DWELL_MS	0	/* dwell time of a transmit */
#define	CYWFM_WL_SAE_FC_AUTH	0x00b0	/* management, Authentication */
#define	CYWFM_WL_SAE_ALG	3	/* authentication algorithm: SAE */
#define	CYWFM_WL_SAE_FIXED	6	/* algorithm, sequence, status */
#define	CYWFM_WL_SAE_SCAN_MAX	64	/* last offset tried in event 188 */
#define	CYWFM_WL_SAE_RING	4	/* records waiting for RECV */
#define	CYWFM_WL_SAE_RECORD_MAX	(sizeof(struct cywfmXaRecord) +		\
				    CYWFM_XA_FRAME_MAX)

enum cywfmWlSaeRes {
	CYWFM_WL_SAE_OK = 0,
	CYWFM_WL_SAE_NO_ROOM,	/* output buffer too small */
	CYWFM_WL_SAE_BAD_ANSWER,	/* the firmware's answer is too short */
	CYWFM_WL_SAE_BAD_FRAME	/* under a header, or a body over the limit */
};

/* Why the capability is on or off (cywfmWlSaeGate()). */
enum cywfmWlSaeGate {
	CYWFM_WL_SAE_GATE_ON = 0,
	CYWFM_WL_SAE_GATE_OFF,		/* hw.cywfm.sae is 0 */
	CYWFM_WL_SAE_GATE_NEEDS_MFP,	/* hw.cywfm.mfp is 0 */
	CYWFM_WL_SAE_GATE_NO_ROUTE	/* the firmware has no sae_ext */
};

/* Event 187. */
struct cywfmWlSaeReq {
	uint8_t		action;		/* CYWFM_XA_ACT_* */
	size_t		ssidLen;	/* 0: the event gave none */
	uint8_t		ssid[CYWFM_XA_SSID_MAX];
};

enum cywfmWlSaeFind {
	CYWFM_WL_SAE_FOUND = 0,
	CYWFM_WL_SAE_NOT_FOUND,
	CYWFM_WL_SAE_TOO_BIG	/* a frame of ours, body over the limit */
};

enum cywfmWlSaeTxChk {
	CYWFM_WL_SAE_TXCHK_OK = 0,
	CYWFM_WL_SAE_TXCHK_SHORT,	/* under 24 + 6 bytes */
	CYWFM_WL_SAE_TXCHK_BIG,		/* body over the limit */
	CYWFM_WL_SAE_TXCHK_NOT_AUTH,	/* not management Authentication */
	CYWFM_WL_SAE_TXCHK_DEST,	/* destination is not the BSSID */
	CYWFM_WL_SAE_TXCHK_ALG		/* algorithm is not SAE */
};

enum cywfmWlSaeState {
	CYWFM_WL_SAE_IDLE = 0,
	CYWFM_WL_SAE_ARMED,	/* a join with AKM 8 was sent */
	CYWFM_WL_SAE_ACTIVE,	/* the firmware asked for authentication */
	CYWFM_WL_SAE_LEAVING,	/* the join ends: auth_status fail is due */
	CYWFM_WL_SAE_DONE	/* STATUS passed: the join goes on */
};

/* What an event did (cywfmWlSaeOnRequest(), cywfmWlSaeOnFrame()). */
enum cywfmWlSaeRx {
	CYWFM_WL_SAE_RX_QUEUED = 0,	/* a record waits, post the notice */
	CYWFM_WL_SAE_RX_NOT_ACTIVE,	/* state does not take it */
	CYWFM_WL_SAE_RX_NO_MATCH,	/* no frame of ours in the data */
	CYWFM_WL_SAE_RX_TOO_BIG,
	CYWFM_WL_SAE_RX_FULL		/* ring full */
};

enum cywfmWlSaeTx {
	CYWFM_WL_SAE_TX_OK = 0,
	CYWFM_WL_SAE_TX_NOT_ACTIVE,	/* ENOTCONN */
	CYWFM_WL_SAE_TX_NO_COUNTRY,	/* ENOTCONN */
	CYWFM_WL_SAE_TX_BAD_FRAME,	/* EINVAL */
	CYWFM_WL_SAE_TX_BUSY		/* EBUSY */
};

enum cywfmWlSaeSt {
	CYWFM_WL_SAE_ST_OK = 0,
	CYWFM_WL_SAE_ST_NOT_ACTIVE,	/* ENOTCONN */
	CYWFM_WL_SAE_ST_BAD_BSSID,	/* EINVAL */
	CYWFM_WL_SAE_ST_NO_ROOM,	/* EINVAL: no 60-byte buffer */
	CYWFM_WL_SAE_ST_BUSY		/* EBUSY */
};

enum cywfmWlSaeRecv {
	CYWFM_WL_SAE_RECV_OK = 0,
	CYWFM_WL_SAE_RECV_NONE,		/* ENOENT */
	CYWFM_WL_SAE_RECV_SMALL		/* EMSGSIZE, size needed given */
};

struct cywfmWlSaeCnt {
	uint32_t	requests;	/* events 187 taken as start */
	uint32_t	aborts;		/* ... as abort */
	uint32_t	rx;		/* frames passed up */
	uint32_t	rxDropped;	/* events and records dropped */
	uint32_t	reqDropped;	/* ... of them events 187 */
	uint32_t	frameDropped;	/* ... of them events 188 */
	uint32_t	tx;		/* "mgmt_frame" writes */
	uint32_t	txRefused;	/* TX refused before the firmware */
	uint32_t	status;		/* "auth_status" writes */
	uint32_t	txStatus;	/* events 189 */
	uint32_t	statusSkipped;	/* leave's auth_status skipped */
};

struct cywfmWlSaeEntry {
	struct cywfmXaRecord rec;
	uint8_t		frame[CYWFM_XA_FRAME_MAX];
};

/* The state machine and the ring; the glue holds cywfmSaeMtx around it. */
struct cywfmWlSae {
	enum cywfmWlSaeState state;
	uint32_t	gen;		/* external authentications begun */
	uint32_t	seq;		/* sequence number of the last record */
	uint8_t		bssid[CYWFM_XA_ADDR_LEN];
	uint8_t		ssid[CYWFM_XA_SSID_MAX];
	size_t		ssidLen;
	unsigned	chan;		/* of the join, 0: unknown */
	bool		inFlight;	/* a command of this feature runs */
	bool		offKnown;	/* event 188's frame offset is known */
	size_t		off;
	size_t		head;		/* oldest record */
	size_t		count;
	struct cywfmWlSaeEntry ring[CYWFM_WL_SAE_RING];
	struct cywfmWlSaeCnt cnt;
};

bool	cywfmWlSaeCapHas(const uint8_t *cap, size_t len, const char *word);
enum cywfmWlSaeGate cywfmWlSaeGate(bool sw, bool mfp, bool cap);
const char *cywfmWlSaeGateName(enum cywfmWlSaeGate gate);
const char *cywfmWlSaeStateName(enum cywfmWlSaeState state);
enum cywfmWlSaeRes cywfmWlSaeEmxGet(uint8_t *buf, size_t size,
	    size_t *outLen);
enum cywfmWlSaeRes cywfmWlSaeEmxSet(const uint8_t *answer, size_t answerLen,
	    uint8_t *buf, size_t size, size_t *outLen);
void	cywfmWlSaeReqDecode(const uint8_t *data, size_t len,
	    struct cywfmWlSaeReq *req);
enum cywfmWlSaeFind cywfmWlSaeFrameFind(const uint8_t *data, size_t len,
	    const uint8_t *bssid, bool known, size_t knownOff, size_t *off);
enum cywfmWlSaeTxChk cywfmWlSaeTxCheck(const uint8_t *frame, size_t len,
	    const uint8_t *bssid);
enum cywfmWlSaeRes cywfmWlSaeMgmtFrame(uint8_t *buf, size_t size,
	    const uint8_t *frame, size_t len, const uint8_t *bssid,
	    unsigned chan, uint16_t packetId, size_t *outLen);
enum cywfmWlSaeRes cywfmWlSaeAuthStatus(uint8_t *buf, size_t size,
	    bool success, const uint8_t *bssid, const uint8_t *ssid,
	    size_t ssidLen, const uint8_t *pmkid, size_t *outLen);
uint16_t cywfmWlSaeFreq(unsigned chan);
void	cywfmWlSaeNotice(uint8_t kind, uint32_t seq, struct cywfmXaNotify *n);

void	cywfmWlSaeReset(struct cywfmWlSae *s);
void	cywfmWlSaeArm(struct cywfmWlSae *s, const uint8_t *ssid,
	    size_t ssidLen, const uint8_t *bssid, unsigned chan);
enum cywfmWlSaeRx cywfmWlSaeOnRequest(struct cywfmWlSae *s,
	    const uint8_t *addr, const uint8_t *data, size_t len,
	    struct cywfmXaNotify *note);
enum cywfmWlSaeRx cywfmWlSaeOnFrame(struct cywfmWlSae *s,
	    const uint8_t *data, size_t len, struct cywfmXaNotify *note);
void	cywfmWlSaeDrop(struct cywfmWlSae *s, bool frame);
enum cywfmWlSaeRecv cywfmWlSaeRecv(struct cywfmWlSae *s, uint8_t *out,
	    size_t outSize, size_t *size);
enum cywfmWlSaeTx cywfmWlSaeTxBegin(struct cywfmWlSae *s, bool countryOk,
	    const uint8_t *frame, size_t len, unsigned *chan, uint8_t *bssid);
void	cywfmWlSaeTxEnd(struct cywfmWlSae *s);
enum cywfmWlSaeSt cywfmWlSaeStatusBegin(struct cywfmWlSae *s,
	    const struct cywfmXaStatus *st, uint8_t *buf, size_t size,
	    size_t *outLen);
void	cywfmWlSaeStatusEnd(struct cywfmWlSae *s, bool success, int error);
bool	cywfmWlSaeLeaveBegin(struct cywfmWlSae *s);
bool	cywfmWlSaeLeaveEnd(struct cywfmWlSae *s, struct cywfmXaNotify *note);

#endif /* _CYWFM_WLSAE_H_ */
