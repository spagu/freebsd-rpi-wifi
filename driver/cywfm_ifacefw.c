/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the firmware side of a second interface (multi-vap step 3,
 * docs/multi-vap.md sections 1.1 and 1.2): the interface_create
 * requests, the wait for the IF event and the address read back.  The
 * life cycle and its rules are in cywfm_iface.c.
 *
 * Versions (unverified on these firmwares, probe B1): as Linux
 * brcmf_cfg80211_request_ap_if(), version 1, then 2, each blindly; if
 * both fail, the version the firmware reports (a get of
 * interface_create with a 32-bit 0 as input), and version 3 only if it
 * says 3.  A version forced by hw.cywfm.iface_create_ver is the only
 * one sent.  Each try, its answer and the firmware's error are logged.
 *
 * Wait: the caller announces the IF action it waits for
 * (cywfmIfaceExpect()) before it sends the request, since the event may
 * come before the answer; the event task hands a matching event over
 * (cywfmIfaceEvent()) under cywfmIfaceMtx, a leaf lock.  The caller
 * holds no other lock while it waits.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/time.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wlif.h"

#define	CYWFM_IFACE_WAIT_MS	1500	/* Linux BRCMF_VIF_EVENT_TIMEOUT */

static struct mtx cywfmIfaceMtx;
static uint8_t	cywfmIfaceWant;		/* IF action awaited, 0: none */
static bool	cywfmIfaceDone;		/* it came, in cywfmIfaceGot */
static struct cywfmWlIfEvent cywfmIfaceGot;
static uint8_t	cywfmIfaceAddr[CYWFM_WLIF_ADDR_LEN];
static bool	cywfmIfaceLost;		/* an ADD was given up (A5) */

/* From now on an IF event of action want (0: none) goes to the caller. */
void
cywfmIfaceExpect(uint8_t want)
{

	mtx_lock(&cywfmIfaceMtx);
	cywfmIfaceWant = want;
	cywfmIfaceDone = false;
	if (want == CYWFM_WLIF_ADD)
		cywfmIfaceLost = false;
	mtx_unlock(&cywfmIfaceMtx);
}

/*
 * A creation was given up although the firmware may hold the interface;
 * lateAdd: its IF event did not come, so a late one is removed.
 */
void
cywfmIfaceAbandoned(bool lateAdd)
{

	mtx_lock(&cywfmIfaceMtx);
	cywfmIfaceLost = lateAdd;
	mtx_unlock(&cywfmIfaceMtx);
	printf("cywfm: second interface: the firmware may still hold the "
	    "interface; reload the module before the next attempt\n");
}

/* Event task, no lock held: remove the interface of a late ADD event. */
static void
cywfmIfaceDropLate(struct cywfmSoftc *sc, const struct cywfmWlIfEvent *ifev)
{
	int error = EINVAL;

	/* Never the primary's indexes (0), never an unaddressable one. */
	if (cywfmWlIfRemovable(ifev->ifIdx, ifev->bssIdx))
		error = cywfmVarSetIf(sc, ifev->ifIdx, ifev->bssIdx,
		    "interface_remove", NULL, 0);
	printf("cywfm: late interface event add, ifidx %u, bsscfg %u, of an "
	    "abandoned creation: interface_remove errno %d\n", ifev->ifIdx,
	    ifev->bssIdx, error);
}

/*
 * From the event task: an IF event of the firmware; given to a waiting
 * caller if it is the action awaited.  As Linux, an event without a
 * host interface (flag NOIF) is not one of ours.
 */
void
cywfmIfaceEvent(struct cywfmSoftc *sc, const struct cywfmWlIfEvent *ifev,
    const uint8_t *addr)
{
	bool taken = false, late = false;

	mtx_lock(&cywfmIfaceMtx);
	if (cywfmIfaceWant != 0 && ifev->action == cywfmIfaceWant &&
	    (ifev->flags & CYWFM_WLIF_EV_NOIF) == 0) {
		cywfmIfaceGot = *ifev;
		memcpy(cywfmIfaceAddr, addr, CYWFM_WLIF_ADDR_LEN);
		cywfmIfaceWant = 0;
		cywfmIfaceDone = true;
		taken = true;
		wakeup(&cywfmIfaceDone);
	} else if (cywfmIfaceLost && ifev->action == CYWFM_WLIF_ADD &&
	    (ifev->flags & CYWFM_WLIF_EV_NOIF) == 0) {
		cywfmIfaceLost = false;
		late = true;
	}
	mtx_unlock(&cywfmIfaceMtx);
	if (late)
		cywfmIfaceDropLate(sc, ifev);
	else if (!taken)
		printf("cywfm: interface event %s not waited for: ignored\n",
		    cywfmWlIfActionName(ifev->action));
}

/*
 * Wait up to CYWFM_IFACE_WAIT_MS for the IF event announced with
 * cywfmIfaceExpect(want).  0: it came, in *ev and addr (the event
 * message's address), after *took; ETIMEDOUT otherwise.
 */
int
cywfmIfaceWait(uint8_t want, struct cywfmWlIfEvent *ev, uint8_t *addr,
    sbintime_t *took)
{
	sbintime_t start, deadline, now;
	int error = 0;

	start = sbinuptime();
	deadline = start + SBT_1MS * CYWFM_IFACE_WAIT_MS;
	mtx_lock(&cywfmIfaceMtx);
	while (!cywfmIfaceDone) {
		now = sbinuptime();
		if (now >= deadline) {
			error = ETIMEDOUT;
			break;
		}
		(void)msleep_sbt(&cywfmIfaceDone, &cywfmIfaceMtx, 0,
		    "cywfmif", deadline - now, 0, 0);
	}
	cywfmIfaceWant = 0;
	if (error == 0) {
		*ev = cywfmIfaceGot;
		memcpy(addr, cywfmIfaceAddr, CYWFM_WLIF_ADDR_LEN);
	}
	mtx_unlock(&cywfmIfaceMtx);
	*took = sbinuptime() - start;
	if (error != 0)
		printf("cywfm: no interface event %s in %d ms\n",
		    cywfmWlIfActionName(want), CYWFM_IFACE_WAIT_MS);
	return (error);
}

/* One interface_create request of version ver; 0: the firmware took it. */
static int
cywfmIfaceTry(struct cywfmSoftc *sc, u_int ver, const uint8_t *addr)
{
	uint8_t req[CYWFM_WLIF_CREATE_LEN], ans[CYWFM_WLIF_CREATE_LEN];
	struct cywfmWlIfCreated c;
	size_t reqLen, ansLen;
	int error;

	/* Cannot fail: versions 1-3 fit the longest structure. */
	(void)cywfmWlIfCreate(req, sizeof(req), ver, true, addr, &reqLen);
	error = cywfmVarGetIn(sc, CYWFM_WLIF_CREATE_NAME, req, reqLen, ans,
	    reqLen, &ansLen);
	if (error != 0)
		printf("cywfm: interface_create version %u for %6D: errno "
		    "%d\n", ver, addr, ":", error);
	else if (cywfmWlIfCreateAnswer(ans, ansLen, ver, &c) == CYWFM_WLIF_OK)
		printf("cywfm: interface_create version %u for %6D taken: "
		    "answer address %6D, if_index %d\n", ver, addr, ":",
		    c.addr, ":", c.ifIdx);
	else
		printf("cywfm: interface_create version %u taken: answer of "
		    "%zu bytes\n", ver, ansLen);
	return (error);
}

/* The interface_create version the firmware reports, 0: none. */
static u_int
cywfmIfaceVersion(struct cywfmSoftc *sc)
{
	uint8_t in[4] = { 0 }, ans[4];
	size_t len;
	u_int ver;
	int error;

	error = cywfmVarGetIn(sc, CYWFM_WLIF_CREATE_NAME, in, sizeof(in), ans,
	    sizeof(ans), &len);
	if (error == 0 && cywfmWlIfCreateVer(ans, len, &ver) == CYWFM_WLIF_OK) {
		printf("cywfm: interface_create: firmware reports version "
		    "%u\n", ver);
		return (ver);
	}
	printf("cywfm: interface_create: no version (errno %d)\n", error);
	return (0);
}

/*
 * Ask for an access point interface with address addr: version forced
 * (1-3), or 0 for Linux's order.  *ver is the version taken.
 */
int
cywfmIfaceRequest(struct cywfmSoftc *sc, u_int forced, const uint8_t *addr,
    u_int *ver)
{
	u_int v;

	if (forced > CYWFM_WLIF_CREATE_VMAX) {
		printf("cywfm: hw.cywfm.iface_create_ver %u: 0-3\n", forced);
		return (EINVAL);
	}
	if (forced != 0) {
		*ver = forced;
		return (cywfmIfaceTry(sc, forced, addr));
	}
	for (v = 1; v <= 2; v++) {
		if (cywfmIfaceTry(sc, v, addr) == 0) {
			*ver = v;
			return (0);
		}
	}
	if (cywfmIfaceVersion(sc) != 3)
		return (EOPNOTSUPP);
	*ver = 3;
	return (cywfmIfaceTry(sc, 3, addr));
}

/*
 * Read the address of bsscfg bssIdx back (probe B2) and log it against
 * addr, the one the IF event confirmed; nothing depends on it.
 */
void
cywfmIfaceReadBack(struct cywfmSoftc *sc, uint8_t ifIdx, uint8_t bssIdx,
    const uint8_t *addr)
{
	uint8_t got[CYWFM_WLIF_ADDR_LEN];
	size_t len = 0;
	int error;

	error = cywfmVarGetIf(sc, ifIdx, bssIdx, "cur_etheraddr", NULL, 0,
	    got, sizeof(got), &len);
	if (error != 0 || len < sizeof(got)) {
		printf("cywfm: cur_etheraddr of bsscfg %u: errno %d, %zu "
		    "bytes\n", bssIdx, error, len);
		return;
	}
	printf("cywfm: cur_etheraddr of bsscfg %u: %6D, %s\n", bssIdx, got,
	    ":", memcmp(got, addr, sizeof(got)) == 0 ? "as confirmed" :
	    "not the address of the IF event");
}

/* At net80211 attach, before any vap. */
void
cywfmIfaceFwAttach(void)
{

	mtx_init(&cywfmIfaceMtx, "cywfm iface", NULL, MTX_DEF);
	cywfmIfaceWant = 0;
	cywfmIfaceDone = false;
	cywfmIfaceLost = false;
}

/* After ieee80211_ifdetach(): every vap and so every wait has gone. */
void
cywfmIfaceFwDetach(void)
{

	mtx_destroy(&cywfmIfaceMtx);
}
