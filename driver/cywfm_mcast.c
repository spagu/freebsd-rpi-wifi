/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: multicast filter of the firmware (iteration 10b, T19b).
 *
 * net80211 calls ic_update_mcast from its task (it may sleep) whenever
 * an interface of the com joins or leaves a group.  cywfmMcastUpdate()
 * collects the link-level group addresses of every vap under the com
 * lock, then, without it, sends them as "mcast_list" (cywfm_wlkey.c)
 * and sets "allmulti" when an interface asks for all groups or there
 * are more than CYWFM_WL_MCAST_MAX addresses.  Without the callback
 * net80211 logs "need multicast update callback" and the firmware keeps
 * its empty list.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_wlkey.h"

struct cywfmMcast {
	uint8_t		addrs[CYWFM_WL_MCAST_MAX * CYWFM_WL_ADDR_LEN];
	u_int		count;		/* all addresses, also the ones not kept */
	bool		all;		/* an interface wants every group */
};

static u_int
cywfmMcastAddr(void *arg, struct sockaddr_dl *sdl, u_int cnt __unused)
{
	struct cywfmMcast *m = arg;

	if (m->count < CYWFM_WL_MCAST_MAX)
		memcpy(m->addrs + m->count * CYWFM_WL_ADDR_LEN, LLADDR(sdl),
		    CYWFM_WL_ADDR_LEN);
	m->count++;
	return (1);
}

/* ic_update_mcast, from the net80211 task. */
void
cywfmMcastUpdate(struct ieee80211com *ic)
{
	struct cywfmSoftc *sc = ic->ic_softc;
	uint8_t buf[CYWFM_WL_MCAST_LEN(CYWFM_WL_MCAST_MAX)];
	struct ieee80211vap *vap;
	struct cywfmMcast m;
	size_t len;
	bool all;
	int error;

	memset(&m, 0, sizeof(m));
	IEEE80211_LOCK(ic);
	TAILQ_FOREACH(vap, &ic->ic_vaps, iv_next) {
		if ((if_getflags(vap->iv_ifp) & IFF_ALLMULTI) != 0)
			m.all = true;
		(void)if_foreach_llmaddr(vap->iv_ifp, cywfmMcastAddr, &m);
	}
	IEEE80211_UNLOCK(ic);

	all = m.all || m.count > CYWFM_WL_MCAST_MAX;
	(void)cywfmWlMcastList(buf, sizeof(buf), m.addrs,
	    MIN(m.count, CYWFM_WL_MCAST_MAX), &len);
	error = cywfmVarSet(sc, "mcast_list", buf, len);
	if (error == 0)
		error = cywfmVarSetInt(sc, "allmulti", all);
	/* Rare; timed, to set it against flow control changes. */
	printf("cywfm: multicast filter: %u groups, allmulti %d at %ju ms: "
	    "errno %d\n", m.count, all, (uintmax_t)sbttoms(sbinuptime()),
	    error);
}
