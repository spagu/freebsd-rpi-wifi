/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * External SAE without kernel dependencies: layouts and state machine in
 * cywfm_wlsae.h, the design in docs/wpa3-sae.md.  Tested on the host
 * (tests/test_wlsae.c).  The caller serialises every function that takes
 * a struct cywfmWlSae (the glue holds cywfmSaeMtx).
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlsae.h"

static void
putLe16(uint8_t *p, uint16_t v)
{

	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void
putLe32(uint8_t *p, uint32_t v)
{

	putLe16(p, (uint16_t)v);
	putLe16(p + 2, (uint16_t)(v >> 16));
}

static uint16_t
getLe16(const uint8_t *p)
{

	return ((uint16_t)(p[0] | p[1] << 8));
}

static uint32_t
getLe32(const uint8_t *p)
{

	return ((uint32_t)getLe16(p) | (uint32_t)getLe16(p + 2) << 16);
}

/*
 * True when word is one of the space-delimited words of the text in cap:
 * the text ends at len or at the first NUL (a read is zero-padded).
 * "extsae" is neither "sae" nor "sae_ext".
 */
bool
cywfmWlSaeCapHas(const uint8_t *cap, size_t len, const char *word)
{
	size_t i, n, start, wordLen;

	wordLen = strlen(word);
	if (wordLen == 0)
		return (false);
	for (n = 0; n < len && cap[n] != 0; n++)
		;
	for (i = 0; i < n;) {
		while (i < n && cap[i] == ' ')
			i++;
		for (start = i; i < n && cap[i] != ' '; i++)
			;
		if (i - start == wordLen &&
		    memcmp(cap + start, word, wordLen) == 0)
			return (true);
	}
	return (false);
}

/* Whether the capability may turn on, and the reason when it may not. */
enum cywfmWlSaeGate
cywfmWlSaeGate(bool sw, bool mfp, bool cap)
{

	if (!sw)
		return (CYWFM_WL_SAE_GATE_OFF);
	if (!mfp)
		return (CYWFM_WL_SAE_GATE_NEEDS_MFP);
	if (!cap)
		return (CYWFM_WL_SAE_GATE_NO_ROUTE);
	return (CYWFM_WL_SAE_GATE_ON);
}

/* The text after "WPA3-SAE is not supported" in a refusal, or a name. */
const char *
cywfmWlSaeGateName(enum cywfmWlSaeGate gate)
{

	switch (gate) {
	case CYWFM_WL_SAE_GATE_ON:
		return ("on");
	case CYWFM_WL_SAE_GATE_OFF:
		return ("off (hw.cywfm.sae=0)");
	case CYWFM_WL_SAE_GATE_NEEDS_MFP:
		return ("needs hw.cywfm.mfp=1");
	case CYWFM_WL_SAE_GATE_NO_ROUTE:
		return ("no firmware route");
	default:
		return ("unknown");
	}
}

/* The name of a state, for the debug line of a dropped event. */
const char *
cywfmWlSaeStateName(enum cywfmWlSaeState state)
{

	switch (state) {
	case CYWFM_WL_SAE_IDLE:
		return ("IDLE");
	case CYWFM_WL_SAE_ARMED:
		return ("ARMED");
	case CYWFM_WL_SAE_ACTIVE:
		return ("ACTIVE");
	case CYWFM_WL_SAE_LEAVING:
		return ("LEAVING");
	case CYWFM_WL_SAE_DONE:
		return ("DONE");
	default:
		return ("unknown");
	}
}

/* The input of the "event_msgs_ext" read: the four header bytes. */
enum cywfmWlSaeRes
cywfmWlSaeEmxGet(uint8_t *buf, size_t size, size_t *outLen)
{

	if (size < CYWFM_WL_SAE_EMX_HDR)
		return (CYWFM_WL_SAE_NO_ROOM);
	buf[0] = CYWFM_WL_SAE_EMX_VERSION;
	buf[1] = CYWFM_WL_SAE_EMX_GET;
	buf[2] = CYWFM_WL_SAE_EMX_MASK;
	buf[3] = CYWFM_WL_SAE_EMX_MASK;
	*outLen = CYWFM_WL_SAE_EMX_HDR;
	return (CYWFM_WL_SAE_OK);
}

static void
saeMaskSet(uint8_t *mask, uint32_t type)
{

	mask[type / 8] |= (uint8_t)(1u << (type % 8));
}

/*
 * The "event_msgs_ext" write: "set mask" with the mask the answer holds
 * and events 187 to 189 added.  The answer is the header and the mask.
 */
enum cywfmWlSaeRes
cywfmWlSaeEmxSet(const uint8_t *answer, size_t answerLen, uint8_t *buf,
    size_t size, size_t *outLen)
{

	if (size < CYWFM_WL_SAE_EMX_LEN)
		return (CYWFM_WL_SAE_NO_ROOM);
	if (answerLen < CYWFM_WL_SAE_EMX_LEN)
		return (CYWFM_WL_SAE_BAD_ANSWER);
	buf[0] = CYWFM_WL_SAE_EMX_VERSION;
	buf[1] = CYWFM_WL_SAE_EMX_SETMASK;
	buf[2] = CYWFM_WL_SAE_EMX_MASK;
	buf[3] = 0;
	memcpy(buf + CYWFM_WL_SAE_EMX_HDR, answer + CYWFM_WL_SAE_EMX_HDR,
	    CYWFM_WL_SAE_EMX_MASK);
	saeMaskSet(buf + CYWFM_WL_SAE_EMX_HDR, CYWFM_E_EXT_AUTH_REQ);
	saeMaskSet(buf + CYWFM_WL_SAE_EMX_HDR, CYWFM_E_EXT_AUTH_FRAME);
	saeMaskSet(buf + CYWFM_WL_SAE_EMX_HDR, CYWFM_E_EXT_AUTH_TXSTAT);
	*outLen = CYWFM_WL_SAE_EMX_LEN;
	return (CYWFM_WL_SAE_OK);
}

/*
 * Event 187: data of the "auth_status" size or more are read with its
 * layout; anything shorter is a start.  An SSID length over 32 or 0 is
 * no SSID.
 */
void
cywfmWlSaeReqDecode(const uint8_t *data, size_t len,
    struct cywfmWlSaeReq *req)
{
	uint32_t n;

	memset(req, 0, sizeof(*req));
	req->action = CYWFM_XA_ACT_START;
	if (len < CYWFM_WL_SAE_ASTAT_LEN)
		return;
	if (getLe16(data) == CYWFM_WL_SAE_AS_ABORT)
		req->action = CYWFM_XA_ACT_ABORT;
	n = getLe32(data + 8);
	if (n == 0 || n > CYWFM_XA_SSID_MAX)
		return;
	req->ssidLen = n;
	memcpy(req->ssid, data + 12, n);
}

/*
 * The frame at off in the data of event 188, when it is an
 * Authentication frame of the BSSID with algorithm 3 and at least its
 * algorithm, sequence and status.  Its length is what the data hold
 * after off.
 */
static enum cywfmWlSaeFind
saeFindAt(const uint8_t *data, size_t len, const uint8_t *bssid, size_t off,
    size_t *foundOff)
{
	const uint8_t *p;

	if (off > len || len - off < CYWFM_XA_HDR_LEN + CYWFM_WL_SAE_FIXED)
		return (CYWFM_WL_SAE_NOT_FOUND);
	p = data + off;
	if (getLe16(p) != CYWFM_WL_SAE_FC_AUTH ||
	    memcmp(p + 10, bssid, CYWFM_XA_ADDR_LEN) != 0 ||
	    memcmp(p + 16, bssid, CYWFM_XA_ADDR_LEN) != 0 ||
	    getLe16(p + CYWFM_XA_HDR_LEN) != CYWFM_WL_SAE_ALG)
		return (CYWFM_WL_SAE_NOT_FOUND);
	if (len - off - CYWFM_XA_HDR_LEN > CYWFM_XA_BODY_MAX)
		return (CYWFM_WL_SAE_TOO_BIG);
	*foundOff = off;
	return (CYWFM_WL_SAE_FOUND);
}

/*
 * Locate the frame in the data of event 188: at the offset already
 * known, or else at every even offset from 0 to CYWFM_WL_SAE_SCAN_MAX.
 */
enum cywfmWlSaeFind
cywfmWlSaeFrameFind(const uint8_t *data, size_t len, const uint8_t *bssid,
    bool known, size_t knownOff, size_t *off)
{
	enum cywfmWlSaeFind res;
	size_t o;

	if (known)
		return (saeFindAt(data, len, bssid, knownOff, off));
	for (o = 0; o <= CYWFM_WL_SAE_SCAN_MAX; o += 2) {
		res = saeFindAt(data, len, bssid, o, off);
		if (res != CYWFM_WL_SAE_NOT_FOUND)
			return (res);
	}
	return (CYWFM_WL_SAE_NOT_FOUND);
}

/*
 * The checks of a TX request that look at the frame, in the order of
 * the design: size, body limit, frame control (management, Authentication,
 * no flags), destination (the BSSID), algorithm.
 */
enum cywfmWlSaeTxChk
cywfmWlSaeTxCheck(const uint8_t *frame, size_t len, const uint8_t *bssid)
{

	if (len < CYWFM_XA_HDR_LEN + CYWFM_WL_SAE_FIXED)
		return (CYWFM_WL_SAE_TXCHK_SHORT);
	if (len - CYWFM_XA_HDR_LEN > CYWFM_XA_BODY_MAX)
		return (CYWFM_WL_SAE_TXCHK_BIG);
	if (getLe16(frame) != CYWFM_WL_SAE_FC_AUTH)
		return (CYWFM_WL_SAE_TXCHK_NOT_AUTH);
	if (memcmp(frame + 4, bssid, CYWFM_XA_ADDR_LEN) != 0)
		return (CYWFM_WL_SAE_TXCHK_DEST);
	if (getLe16(frame + CYWFM_XA_HDR_LEN) != CYWFM_WL_SAE_ALG)
		return (CYWFM_WL_SAE_TXCHK_ALG);
	return (CYWFM_WL_SAE_TXCHK_OK);
}

/*
 * The "mgmt_frame" value of a frame: the 32-byte header and the body
 * without the 802.11 header.  The destination and the frame control come
 * from the frame, the BSSID from the caller.
 */
enum cywfmWlSaeRes
cywfmWlSaeMgmtFrame(uint8_t *buf, size_t size, const uint8_t *frame,
    size_t len, const uint8_t *bssid, unsigned chan, uint16_t packetId,
    size_t *outLen)
{
	size_t bodyLen;

	if (len < CYWFM_XA_HDR_LEN ||
	    len - CYWFM_XA_HDR_LEN > CYWFM_XA_BODY_MAX)
		return (CYWFM_WL_SAE_BAD_FRAME);
	bodyLen = len - CYWFM_XA_HDR_LEN;
	if (size < CYWFM_WL_SAE_MGMT_HDR + bodyLen)
		return (CYWFM_WL_SAE_NO_ROOM);
	memset(buf, 0, CYWFM_WL_SAE_MGMT_HDR);
	putLe32(buf + 4, CYWFM_WL_SAE_DWELL_MS);
	putLe32(buf + 8, (uint32_t)bodyLen);
	putLe16(buf + 12, getLe16(frame));
	putLe16(buf + 14, (uint16_t)chan);
	memcpy(buf + 16, frame + 4, CYWFM_XA_ADDR_LEN);
	memcpy(buf + 22, bssid, CYWFM_XA_ADDR_LEN);
	putLe16(buf + 30, packetId);
	memcpy(buf + CYWFM_WL_SAE_MGMT_HDR, frame + CYWFM_XA_HDR_LEN, bodyLen);
	*outLen = CYWFM_WL_SAE_MGMT_HDR + bodyLen;
	return (CYWFM_WL_SAE_OK);
}

/*
 * The "auth_status" value, 60 bytes: success or failure, the BSSID, the
 * SSID (clamped to 32 bytes) and the PMKID, zeros when pmkid is NULL.
 */
enum cywfmWlSaeRes
cywfmWlSaeAuthStatus(uint8_t *buf, size_t size, bool success,
    const uint8_t *bssid, const uint8_t *ssid, size_t ssidLen,
    const uint8_t *pmkid, size_t *outLen)
{

	if (size < CYWFM_WL_SAE_ASTAT_LEN)
		return (CYWFM_WL_SAE_NO_ROOM);
	if (ssidLen > CYWFM_XA_SSID_MAX)
		ssidLen = CYWFM_XA_SSID_MAX;
	memset(buf, 0, CYWFM_WL_SAE_ASTAT_LEN);
	putLe16(buf, success ? CYWFM_WL_SAE_AS_SUCCESS :
	    CYWFM_WL_SAE_AS_FAIL);
	memcpy(buf + 2, bssid, CYWFM_XA_ADDR_LEN);
	putLe32(buf + 8, (uint32_t)ssidLen);
	if (ssidLen > 0)
		memcpy(buf + 12, ssid, ssidLen);
	if (pmkid != NULL)
		memcpy(buf + 44, pmkid, CYWFM_XA_PMKID_LEN);
	*outLen = CYWFM_WL_SAE_ASTAT_LEN;
	return (CYWFM_WL_SAE_OK);
}

/* MHz of a channel number: 1-13, 14, and 32-177 (5 GHz); else 0. */
uint16_t
cywfmWlSaeFreq(unsigned chan)
{

	if (chan >= 1 && chan <= 13)
		return ((uint16_t)(2407 + 5 * chan));
	if (chan == 14)
		return (2484);
	if (chan >= 32 && chan <= 177)
		return ((uint16_t)(5000 + 5 * chan));
	return (0);
}

void
cywfmWlSaeNotice(uint8_t kind, uint32_t seq, struct cywfmXaNotify *n)
{

	memset(n, 0, sizeof(*n));
	n->version = CYWFM_XA_VERSION;
	n->kind = kind;
	n->seq = seq;
}

void
cywfmWlSaeReset(struct cywfmWlSae *s)
{

	memset(s, 0, sizeof(*s));
}

/* A join with AKM 8 was sent: the state of its external authentication. */
void
cywfmWlSaeArm(struct cywfmWlSae *s, const uint8_t *ssid, size_t ssidLen,
    const uint8_t *bssid, unsigned chan)
{

	s->state = CYWFM_WL_SAE_ARMED;
	s->ssidLen = ssidLen > CYWFM_XA_SSID_MAX ? CYWFM_XA_SSID_MAX : ssidLen;
	memset(s->ssid, 0, sizeof(s->ssid));
	memcpy(s->ssid, ssid, s->ssidLen);
	memcpy(s->bssid, bssid, CYWFM_XA_ADDR_LEN);
	s->chan = chan;
	s->head = 0;
	s->count = 0;
}

/*
 * Put a record at the end of the ring, with the frame behind it for
 * kind 2, and make its notice.  A full ring drops it and counts.
 */
static bool
saePush(struct cywfmWlSae *s, uint8_t kind, uint8_t action,
    const uint8_t *ssid, size_t ssidLen, const uint8_t *frame,
    size_t frameLen, struct cywfmXaNotify *note)
{
	struct cywfmWlSaeEntry *e;

	if (s->count == CYWFM_WL_SAE_RING) {
		s->cnt.rxDropped++;
		return (false);
	}
	e = &s->ring[(s->head + s->count) % CYWFM_WL_SAE_RING];
	memset(&e->rec, 0, sizeof(e->rec));
	s->seq++;
	e->rec.version = CYWFM_XA_VERSION;
	e->rec.kind = kind;
	e->rec.action = action;
	e->rec.ssidLen = (uint8_t)ssidLen;
	e->rec.seq = s->seq;
	e->rec.len = (uint16_t)frameLen;
	e->rec.freq = cywfmWlSaeFreq(s->chan);
	e->rec.akm = CYWFM_XA_AKM_SAE;
	memcpy(e->rec.bssid, s->bssid, CYWFM_XA_ADDR_LEN);
	memcpy(e->rec.ssid, ssid, ssidLen);
	if (frameLen > 0)
		memcpy(e->frame, frame, frameLen);
	s->count++;
	cywfmWlSaeNotice(kind, s->seq, note);
	return (true);
}

static bool
saeAddrIsZero(const uint8_t *addr)
{
	size_t i;

	for (i = 0; i < CYWFM_XA_ADDR_LEN; i++)
		if (addr[i] != 0)
			return (false);
	return (true);
}

/*
 * An event dropped without a record: counted in rxDropped and, by its
 * type, in reqDropped (187) or frameDropped (188).  A full ring counts
 * rxDropped in saePush() and the split counter at its caller.
 */
void
cywfmWlSaeDrop(struct cywfmWlSae *s, bool frame)
{

	s->cnt.rxDropped++;
	if (frame)
		s->cnt.frameDropped++;
	else
		s->cnt.reqDropped++;
}

/*
 * Event 187 in ARMED or ACTIVE: a start makes the state ACTIVE with a
 * new generation, an abort makes it ARMED; either queues a kind-1 record.
 * The event's address is the BSSID; all zero keeps the armed one.
 */
enum cywfmWlSaeRx
cywfmWlSaeOnRequest(struct cywfmWlSae *s, const uint8_t *addr,
    const uint8_t *data, size_t len, struct cywfmXaNotify *note)
{
	struct cywfmWlSaeReq req;

	if (s->state != CYWFM_WL_SAE_ARMED && s->state != CYWFM_WL_SAE_ACTIVE) {
		cywfmWlSaeDrop(s, false);
		return (CYWFM_WL_SAE_RX_NOT_ACTIVE);
	}
	cywfmWlSaeReqDecode(data, len, &req);
	if (!saeAddrIsZero(addr))
		memcpy(s->bssid, addr, CYWFM_XA_ADDR_LEN);
	if (req.action == CYWFM_XA_ACT_ABORT) {
		s->state = CYWFM_WL_SAE_ARMED;
		s->cnt.aborts++;
	} else {
		s->state = CYWFM_WL_SAE_ACTIVE;
		s->gen++;
		s->cnt.requests++;
	}
	if (req.ssidLen == 0) {
		memcpy(req.ssid, s->ssid, s->ssidLen);
		req.ssidLen = s->ssidLen;
	}
	if (!saePush(s, CYWFM_XA_KIND_REQUEST, req.action, req.ssid,
	    req.ssidLen, NULL, 0, note)) {
		s->cnt.reqDropped++;
		return (CYWFM_WL_SAE_RX_FULL);
	}
	return (CYWFM_WL_SAE_RX_QUEUED);
}

/*
 * Event 188 in ACTIVE: the frame of the data goes into the ring as a
 * kind-2 record; the offset where it was found is the only one tried
 * from then on.
 */
enum cywfmWlSaeRx
cywfmWlSaeOnFrame(struct cywfmWlSae *s, const uint8_t *data, size_t len,
    struct cywfmXaNotify *note)
{
	size_t off;

	if (s->state != CYWFM_WL_SAE_ACTIVE) {
		cywfmWlSaeDrop(s, true);
		return (CYWFM_WL_SAE_RX_NOT_ACTIVE);
	}
	switch (cywfmWlSaeFrameFind(data, len, s->bssid, s->offKnown, s->off,
	    &off)) {
	case CYWFM_WL_SAE_NOT_FOUND:
		cywfmWlSaeDrop(s, true);
		return (CYWFM_WL_SAE_RX_NO_MATCH);
	case CYWFM_WL_SAE_TOO_BIG:
		cywfmWlSaeDrop(s, true);
		return (CYWFM_WL_SAE_RX_TOO_BIG);
	default:
		break;
	}
	s->offKnown = true;
	s->off = off;
	if (!saePush(s, CYWFM_XA_KIND_FRAME, 0, s->ssid, s->ssidLen,
	    data + off, len - off, note)) {
		s->cnt.frameDropped++;
		return (CYWFM_WL_SAE_RX_FULL);
	}
	s->cnt.rx++;
	return (CYWFM_WL_SAE_RX_QUEUED);
}

/*
 * The oldest record, with its frame, into out; *size is the bytes
 * written, or the size needed when out is too short (the record stays).
 */
enum cywfmWlSaeRecv
cywfmWlSaeRecv(struct cywfmWlSae *s, uint8_t *out, size_t outSize,
    size_t *size)
{
	struct cywfmWlSaeEntry *e;
	size_t need;

	if (s->count == 0)
		return (CYWFM_WL_SAE_RECV_NONE);
	e = &s->ring[s->head];
	need = sizeof(e->rec) + e->rec.len;
	*size = need;
	if (outSize < need)
		return (CYWFM_WL_SAE_RECV_SMALL);
	memcpy(out, &e->rec, sizeof(e->rec));
	memcpy(out + sizeof(e->rec), e->frame, e->rec.len);
	s->head = (s->head + 1) % CYWFM_WL_SAE_RING;
	s->count--;
	return (CYWFM_WL_SAE_RECV_OK);
}

/*
 * The checks of a TX request, in the order of the design: state, a
 * country write since the load, the frame, no command in flight.  Every
 * refusal is counted.  On success the command is in flight, and the
 * join's channel and the BSSID are given for the transmit.
 */
enum cywfmWlSaeTx
cywfmWlSaeTxBegin(struct cywfmWlSae *s, bool countryOk, const uint8_t *frame,
    size_t len, unsigned *chan, uint8_t *bssid)
{
	enum cywfmWlSaeTx res;

	if (s->state != CYWFM_WL_SAE_ACTIVE)
		res = CYWFM_WL_SAE_TX_NOT_ACTIVE;
	else if (!countryOk)
		res = CYWFM_WL_SAE_TX_NO_COUNTRY;
	else if (cywfmWlSaeTxCheck(frame, len, s->bssid) !=
	    CYWFM_WL_SAE_TXCHK_OK)
		res = CYWFM_WL_SAE_TX_BAD_FRAME;
	else if (s->inFlight)
		res = CYWFM_WL_SAE_TX_BUSY;
	else
		res = CYWFM_WL_SAE_TX_OK;
	if (res != CYWFM_WL_SAE_TX_OK) {
		s->cnt.txRefused++;
		return (res);
	}
	s->inFlight = true;
	s->cnt.tx++;
	*chan = s->chan;
	memcpy(bssid, s->bssid, CYWFM_XA_ADDR_LEN);
	return (res);
}

void
cywfmWlSaeTxEnd(struct cywfmWlSae *s)
{

	s->inFlight = false;
}

/*
 * A STATUS request: ACTIVE, the BSSID the active one, no command in
 * flight; the 60-byte "auth_status" value goes into buf.  On success the
 * command is in flight.
 */
enum cywfmWlSaeSt
cywfmWlSaeStatusBegin(struct cywfmWlSae *s, const struct cywfmXaStatus *st,
    uint8_t *buf, size_t size, size_t *outLen)
{

	if (s->state != CYWFM_WL_SAE_ACTIVE)
		return (CYWFM_WL_SAE_ST_NOT_ACTIVE);
	if (memcmp(st->bssid, s->bssid, CYWFM_XA_ADDR_LEN) != 0)
		return (CYWFM_WL_SAE_ST_BAD_BSSID);
	if (s->inFlight)
		return (CYWFM_WL_SAE_ST_BUSY);
	if (cywfmWlSaeAuthStatus(buf, size, st->status == 0, s->bssid,
	    st->ssid, st->ssidLen, st->pmkidValid != 0 ? st->pmkid : NULL,
	    outLen) != CYWFM_WL_SAE_OK)
		return (CYWFM_WL_SAE_ST_NO_ROOM);
	s->inFlight = true;
	s->cnt.status++;
	return (CYWFM_WL_SAE_ST_OK);
}

/*
 * The "auth_status" write is over: success makes the state DONE, a
 * failure IDLE.  A write that failed, and a state that left ACTIVE in
 * the meantime (LEAVING), stay as they are.
 */
void
cywfmWlSaeStatusEnd(struct cywfmWlSae *s, bool success, int error)
{

	s->inFlight = false;
	if (error == 0 && s->state == CYWFM_WL_SAE_ACTIVE)
		s->state = success ? CYWFM_WL_SAE_DONE : CYWFM_WL_SAE_IDLE;
}

/*
 * The vap leaves AUTH.  True when an "auth_status" fail is due: the
 * state was ACTIVE and is LEAVING now.  Any other state but LEAVING
 * goes to IDLE.
 */
bool
cywfmWlSaeLeaveBegin(struct cywfmWlSae *s)
{

	switch (s->state) {
	case CYWFM_WL_SAE_ACTIVE:
		s->state = CYWFM_WL_SAE_LEAVING;
		return (true);
	case CYWFM_WL_SAE_LEAVING:
		return (false);
	default:
		s->state = CYWFM_WL_SAE_IDLE;
		return (false);
	}
}

/* After the leave's write: IDLE, and an abort record for userland. */
bool
cywfmWlSaeLeaveEnd(struct cywfmWlSae *s, struct cywfmXaNotify *note)
{

	s->state = CYWFM_WL_SAE_IDLE;
	return (saePush(s, CYWFM_XA_KIND_REQUEST, CYWFM_XA_ACT_ABORT, s->ssid,
	    s->ssidLen, NULL, 0, note));
}
