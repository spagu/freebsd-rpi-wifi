/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The RSN or WPA element of a station's association request, as the
 * firmware sent it, against the element the driver gave the firmware
 * ("wpaie", wpa_supplicant's).  No kernel dependencies: compiled into
 * the module and into the host test tests/test_wlreqie.c.
 *
 * Why: wpa_supplicant puts its own element into message 2 of 4; on
 * FreeBSD it never sees the request elements, because driver_bsd.c
 * reports an association without them (EVENT_ASSOC with no data), so
 * the path that would take the element from the request
 * (wpa_supplicant_event_associnfo(), events.c) does not run.  hostapd
 * compares the element of message 2 with the request's byte for byte
 * (wpa_compare_rsn_ie(), wpa_common.c) and deauthenticates on a
 * difference.  Run ap6 measured such a refusal at every first WPA2 join
 * between two boards; the difference reported was the RSN capabilities.
 *
 * Layout (fw_get=assoc_req_ies/x on the Pi 5 with 0.22.2; bcmdhd,
 * wl_get_assoc_ies() in wl_cfg80211.c): "assoc_info" answers three
 * little-endian words, request length, response length and flags,
 * before the fixed fields of both frames.  The request length counts
 * the request's fixed fields: 4 bytes (capability, listen interval), 10
 * when flag 0x1 marks a reassociation (and the current access point).
 * "assoc_req_ies" holds the elements alone, from its first byte, and
 * the firmware fills the rest of the buffer asked for with zeros:
 * request length 133, elements 129 bytes (the access point received
 * 129 too), the RSN element at offset 36.  Linux brcmfmac passes the
 * request length on as the element length (brcmf_get_assoc_ies(),
 * cfg80211.c), 4 bytes too many; bcmdhd subtracts the fixed fields.
 * Up to 0.22.3 the walk tried offset 4 first: inside the SSID, where
 * it parsed by chance to the end of the 4 zero bytes and found no
 * element.  Now the walk starts at 0 and the first element looked for
 * (below) counts; when there is none, the elements must fill the
 * length exactly, and a buffer the driver had to cut (cut set) is then
 * not readable.
 *
 * The element looked for is the one wpa_supplicant would take from
 * request elements (events.c, wpa_supplicant_event_associnfo()): the
 * first RSN element with at least 2 bytes, or vendor element with at
 * least 6 bytes starting 00:50:f2, type 1, version 1 (WPA).
 *
 * The rejoin (hw.cywfm.join_ie_rejoin, default 1): a WPA or WPA2
 * association whose request element differs from the one given (CAPS or
 * OTHER, the kinds counted in join_ie_differs) is not reported; the
 * station leaves and sends the same join once more, and the second
 * association is reported whatever its check says (measured on the Pi
 * 5: the first request after a load carries 0x000c, the next 0x0000).
 * Joins are numbered when their "join" command goes out (gen).  The
 * number of the join left (leftGen) marks the rejoin's own association
 * (leftGen + 1: never a second rejoin) and the events that still belong
 * to the association left (while gen is leftGen the rejoin's "join"
 * command has not gone out, so they cannot be its own): its link up and
 * join result are ignored, its link down is noted.  The rejoin's join
 * waits for that link down, at most CYWFM_WL_REJOIN_DOWN_MAX_MS after
 * the leave, then CYWFM_WL_REJOIN_SETTLE_MS more (cywfmWlRejoinWait()).
 * A rejoin stays spent until an association is reported: a join after a
 * failed rejoin is an ordinary one, reported whatever its check says,
 * so failures cannot turn into a loop of leaves.
 */

#ifndef _CYWFM_WLREQIE_H_
#define	_CYWFM_WLREQIE_H_

#include "cywfm_wlkey.h"

#define	CYWFM_WL_REQ_FIXED	4	/* capability, listen interval */
#define	CYWFM_WL_REQ_FIXED_RE	10	/* and the current access point */
#define	CYWFM_WL_REQIE_NOCAPS	(-1)	/* no capabilities field */
#define	CYWFM_WL_ASSOC_INFO_MIN	8	/* request and response length */
#define	CYWFM_WL_ASSOC_INFO_FLAGS 12	/* and the flags word */
#define	CYWFM_WL_ASSOC_REASSOC	0x1	/* flags: a reassociation request */

/* The request's element against the one given. */
enum cywfmWlReqIe {
	CYWFM_WL_REQIE_SAME = 0,	/* byte for byte */
	CYWFM_WL_REQIE_CAPS,		/* RSN: only the capabilities differ */
	CYWFM_WL_REQIE_OTHER,		/* other bytes, or the length, differ */
	CYWFM_WL_REQIE_NONE,		/* no RSN or WPA element sent */
	CYWFM_WL_REQIE_BAD,		/* the request elements do not parse */
	CYWFM_WL_REQIE_SKIP		/* not checked: none given (open, WEP),
					   or AKM 8 with only a PMKID added */
};

struct cywfmWlReqIeCmp {
	enum cywfmWlReqIe kind;
	int32_t		airCaps;	/* RSN capabilities sent, or NOCAPS */
	int32_t		givenCaps;	/* in the element given, or NOCAPS */
};

/* The lengths in the answer of "assoc_info". */
struct cywfmWlAssocInfo {
	uint32_t	reqLen;		/* request, with its fixed fields */
	uint32_t	respLen;	/* response, with its fixed fields */
	uint32_t	flags;		/* 0 when the answer holds none */
	size_t		reqIeLen;	/* the request's elements; 0: none */
};

/* The answer of "assoc_info" (len bytes); CYWFM_WL_SHORT under 8. */
enum cywfmWlResult cywfmWlAssocInfoGet(const uint8_t *buf, size_t len,
	    struct cywfmWlAssocInfo *ai);

/* Where the element is in the elements req: *off and *ieLen.
 * CYWFM_WL_NO_IE when they hold none, CYWFM_WL_BAD_IE when they do not
 * fill len exactly (with cut: when one runs past it). */
enum cywfmWlResult cywfmWlReqIeFind(const uint8_t *req, size_t len,
	    bool cut, size_t *off, size_t *ieLen);

/*
 * Compare the element given (givenLen bytes; 0: SKIP) with the one in
 * the request's elements (reqLen bytes of "assoc_req_ies", the element
 * length of cywfmWlAssocInfoGet(), or fewer with cut).
 */
void	cywfmWlReqIeCompare(const uint8_t *given, size_t givenLen,
	    const uint8_t *req, size_t reqLen, bool cut,
	    struct cywfmWlReqIeCmp *c);

const char *cywfmWlReqIeName(enum cywfmWlReqIe kind);

/* True for a kind counted in hw.cywfm.join_ie_differs. */
bool	cywfmWlReqIeDiffers(enum cywfmWlReqIe kind);

/* The default of hw.cywfm.join_ie_rejoin: on. */
#define	CYWFM_JOIN_IE_REJOIN_DEFAULT	1

/* The wait between the rejoin's leave and its join, ms. */
#define	CYWFM_WL_REJOIN_DOWN_MAX_MS	1000	/* for the link down, at most */
#define	CYWFM_WL_REJOIN_SETTLE_MS	500	/* after the link down */
#define	CYWFM_WL_REJOIN_STEP_MS		10	/* one look for the link down */
#define	CYWFM_WL_REJOIN_UP_WAIT_MS	1000	/* after the UP, least */

/* The rejoin of a station's join request; zeroed at attach. */
struct cywfmWlRejoin {
	uint32_t	leftGen;	/* the join whose association was left */
	bool		left;		/* leftGen holds one; none reported */
};

/* What an association with a checked request gets. */
enum cywfmWlRejoinAct {
	CYWFM_WL_REJOIN_NO = 0,		/* reported, as without the switch */
	CYWFM_WL_REJOIN_GO,		/* left, the same join sent again */
	CYWFM_WL_REJOIN_AGAIN,		/* the rejoin's differs too: reported */
	CYWFM_WL_REJOIN_SPENT		/* a later join's differs: reported */
};

/* An event of the station in AUTH, against the join numbers. */
enum cywfmWlRejoinEv {
	CYWFM_WL_REJOIN_EV_OURS = 0,	/* the newest join's: as before */
	CYWFM_WL_REJOIN_EV_LATE,	/* of the association left: ignored */
	CYWFM_WL_REJOIN_EV_DOWN		/* its link down: ignored, noted */
};

/*
 * The association of join gen (security sec, request check kind), the
 * switch on or off.  GO only for WPA and WPA2, a kind counted in
 * join_ie_differs and no rejoin since the last association reported.
 */
enum cywfmWlRejoinAct cywfmWlRejoinWant(const struct cywfmWlRejoin *r,
	    bool on, enum cywfmWlSec sec, enum cywfmWlReqIe kind,
	    uint32_t gen);

/* The association of join gen is left for a rejoin. */
void	cywfmWlRejoinLeft(struct cywfmWlRejoin *r, uint32_t gen);

/*
 * An event seen while gen is the newest join sent: true when it belongs
 * to the association left (the rejoin not sent yet).
 */
bool	cywfmWlRejoinLate(const struct cywfmWlRejoin *r, uint32_t gen);

/* An event in AUTH while gen is the newest join; linkDown: LINK down. */
enum cywfmWlRejoinEv cywfmWlRejoinEvent(const struct cywfmWlRejoin *r,
	    uint32_t gen, bool linkDown);

/*
 * How long the rejoin's join still waits, ms (0: send it): sinceLeave
 * since the leave began, sinceDown since the link down of the
 * association left when down is set.  Without the link down at most
 * CYWFM_WL_REJOIN_STEP_MS at a time up to the bound; with it, what is
 * left of the settle.
 */
uint32_t cywfmWlRejoinWait(bool down, uint32_t sinceLeave,
	    uint32_t sinceDown);

/*
 * The pause after the UP before a join, ms: tunableMs (a negative one
 * counts as 0) for an ordinary join; for the rejoin's join (rejoin) at
 * least CYWFM_WL_REJOIN_UP_WAIT_MS, the larger of the two.  The caller
 * bounds tunableMs.
 */
int	cywfmWlRejoinUpWaitMs(int rejoin, int tunableMs);

/* True when join gen is the rejoin's own (the one after the join left). */
bool	cywfmWlRejoinOwn(const struct cywfmWlRejoin *r, uint32_t gen);

/*
 * The association of join gen reported to net80211: a later request may
 * rejoin.  Not for the join left (its events never get this far).
 */
void	cywfmWlRejoinReported(struct cywfmWlRejoin *r, uint32_t gen);

#endif /* _CYWFM_WLREQIE_H_ */
