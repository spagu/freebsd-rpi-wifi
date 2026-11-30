/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Monitor probe M3 (T64c): the rules of hw.cywfm.mon_set, the frame
 * classes and the log rate; see cywfm_monprobe.h.
 */

#ifdef _KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "cywfm_monprobe.h"

/*
 * Values the control sends: 0 off, 1 as the task names it, 3 as Linux
 * brcmf_net_mon_open() sends it (core.c).  What the bits mean is not
 * documented anywhere read.
 */
bool
cywfmMonValueOk(int val)
{

	return (val == 0 || val == 1 || val == 3);
}

/*
 * May val go to the firmware now?  The checks run in this order, so a
 * board without the tunable always answers "off".  0 is refused only
 * for the first three reasons: it is the way back.
 */
enum cywfmMonSetResult
cywfmMonSetCheck(bool probeOn, bool going, bool radioUp, bool apUp, int val)
{

	if (!probeOn)
		return (CYWFM_MON_SET_OFF);
	if (!cywfmMonValueOk(val))
		return (CYWFM_MON_SET_VALUE);
	if (going)
		return (CYWFM_MON_SET_GOING);
	if (!radioUp)
		return (CYWFM_MON_SET_DOWN);
	if (apUp && val != 0)
		return (CYWFM_MON_SET_AP);
	return (CYWFM_MON_SET_OK);
}

int
cywfmMonSetErrno(enum cywfmMonSetResult res)
{

	switch (res) {
	case CYWFM_MON_SET_OK:
		return (0);
	case CYWFM_MON_SET_OFF:
		return (EPERM);
	case CYWFM_MON_SET_VALUE:
		return (EINVAL);
	case CYWFM_MON_SET_GOING:
		return (ENXIO);
	case CYWFM_MON_SET_DOWN:
		return (ENETDOWN);
	default:
		return (EBUSY);
	}
}

const char *
cywfmMonSetName(enum cywfmMonSetResult res)
{

	switch (res) {
	case CYWFM_MON_SET_OK:
		return ("ok");
	case CYWFM_MON_SET_OFF:
		return ("hw.cywfm.mon_probe is not 1");
	case CYWFM_MON_SET_VALUE:
		return ("value not 0, 1 or 3");
	case CYWFM_MON_SET_GOING:
		return ("the module unloads");
	case CYWFM_MON_SET_DOWN:
		return ("the interface is down");
	case CYWFM_MON_SET_AP:
		return ("an access point BSS runs");
	default:
		return ("unknown result");
	}
}

/* Group bit, or the station's own address. */
static bool
cywfmMonForUs(const uint8_t *dst, const uint8_t mac[CYWFM_MON_MAC_LEN])
{

	return ((dst[0] & 1) != 0 || memcmp(dst, mac, CYWFM_MON_MAC_LEN) == 0);
}

/*
 * The class of a data channel payload of len bytes (BCDC header first);
 * mac is this station's address.  f gets the header bytes that exist.
 */
enum cywfmMonClass
cywfmMonClassify(const uint8_t *buf, size_t len,
    const uint8_t mac[CYWFM_MON_MAC_LEN], struct cywfmMonFrame *f)
{
	size_t off, pktLen;
	uint8_t ifIdx;

	memset(f, 0, sizeof(*f));
	f->len = len;
	if (len >= CYWFM_BDC_LEN) {
		f->flags = buf[0];
		f->prio = buf[1];
		f->flags2 = buf[2];
		f->dataOff = buf[3];
		if (buf[0] >> 4 != CYWFM_BDC_VER)
			return (CYWFM_MON_NOT_BCDC);
	}
	f->res = cywfmDataRxPacket(buf, len, &off, &pktLen, &ifIdx);
	if (f->res != CYWFM_DATA_OK)
		return (CYWFM_MON_REFUSED);
	return (cywfmMonForUs(buf + off, mac) ? CYWFM_MON_ETHER :
	    CYWFM_MON_NOT_OURS);
}

const char *
cywfmMonClassName(enum cywfmMonClass cls)
{

	switch (cls) {
	case CYWFM_MON_ETHER:
		return ("802.3");
	case CYWFM_MON_REFUSED:
		return ("refused by the header checks");
	case CYWFM_MON_NOT_BCDC:
		return ("BCDC version not 2");
	case CYWFM_MON_NOT_OURS:
		return ("destination not this station");
	default:
		return ("unknown class");
	}
}

/* The probe drops this class; the others go on to the normal path. */
bool
cywfmMonDrops(enum cywfmMonClass cls)
{

	return (cls == CYWFM_MON_NOT_BCDC || cls == CYWFM_MON_NOT_OURS);
}

/* Count a frame of class cls (not ETHER) and len bytes. */
void
cywfmMonCount(struct cywfmMonStats *st, enum cywfmMonClass cls, size_t len)
{

	if (cls <= CYWFM_MON_ETHER || cls >= CYWFM_MON_NUM)
		return;
	st->frames[cls]++;
	st->bytes += len;
}

/*
 * May a log line go out at nowMs?  At most CYWFM_MON_LOG_BURST lines
 * per window of CYWFM_MON_LOG_MS.  A line that may go gets in *skipped
 * the frames not logged since the line before.
 */
bool
cywfmMonRateTake(struct cywfmMonRate *r, uint64_t nowMs,
    unsigned int *skipped)
{

	if (nowMs < r->windowMs || nowMs - r->windowMs >= CYWFM_MON_LOG_MS) {
		r->windowMs = nowMs;
		r->inWindow = 0;
	}
	if (r->inWindow >= CYWFM_MON_LOG_BURST) {
		r->skipped++;
		return (false);
	}
	r->inWindow++;
	*skipped = r->skipped;
	r->skipped = 0;
	return (true);
}
