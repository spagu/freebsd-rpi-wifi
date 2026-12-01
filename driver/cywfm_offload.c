/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: when the station offloads run (T61, docs/fw-offloads.md).
 *
 * Four loader tunables, all 0 by default, and then the module sends
 * nothing new: arp_offload, nd_offload, pkt_filter (0 or 1) and
 * keepalive_ms (0 or a period).  They are read each time the offload
 * task runs, so a change takes effect at the next association or
 * address change.  The task runs
 *   - when the station vap enters or leaves RUN (cywfmOffloadNewState()
 *     from iv_newstate, com lock held: it only queues the task),
 *   - on every IPv4 or IPv6 address added or removed in the system
 *     (the ifaddr_event_ext handler of netinet/in.c and in6.c: it only
 *     queues the task, which reads the vap's own list), and
 *   - again after a second while an IPv6 address of the vap is still
 *     tentative (duplicate address detection), up to ten times,
 *   - at an access point's BSS start and at the end of its stop
 *     (cywfmOffloadAp(), T61b), and
 *   - when net80211 switches the promiscuous mode (ic_update_promisc,
 *     cywfmOffloadPromisc(), T61b).
 * The gate cywfmWlOflGateOf() (cywfm_wlofl.c) says whether the offloads
 * may run: a station in RUN, no access point start in hand, the
 * interface not promiscuous.  Then the task collects the vap's
 * addresses with if_foreach_addr_type() and hands what is wanted to
 * cywfmOflApply() (cywfm_offloadfw.c); otherwise it hands "nothing",
 * which switches off whatever was on.
 *
 * One owner of arp_ol, arpoe and ndoe at a time (T61b): between an
 * access point's start and the end of its stop they belong to the
 * access point plans (cywfm_wlapcfg.c: set to 0 at the start, the values
 * read before the first start written back at the stop); otherwise to
 * this file.  The hand-over at the start is synchronous: cywfmOffloadAp()
 * runs the task and waits for it, so the module has switched its
 * offloads off before cywfmApSaveRead() reads the values the stop will
 * write back, and those are never the module's own.  At the stop the
 * task is only queued: it switches the offloads on again if the gate
 * opens.  With every tunable 0 the task sends nothing, so none of this
 * changes what a load with defaults sends.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/eventhandler.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>
#include <netinet/in.h>
#include <netinet6/in6_var.h>
#include <netinet6/scope6_var.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_offload.h"
#include "cywfm_var.h"

#define	CYWFM_OFL_RETRY_MS	1000	/* while an address is tentative */
#define	CYWFM_OFL_RETRIES	10

SYSCTL_DECL(_hw_cywfm);
static int cywfmOflArp, cywfmOflNd, cywfmOflFilterTun, cywfmOflKeepMs;
SYSCTL_INT(_hw_cywfm, OID_AUTO, arp_offload, CTLFLAG_RWTUN, &cywfmOflArp, 0,
    "Station: 1 lets the firmware answer ARP for the interface's IPv4 "
    "addresses");
SYSCTL_INT(_hw_cywfm, OID_AUTO, nd_offload, CTLFLAG_RWTUN, &cywfmOflNd, 0,
    "Station: 1 lets the firmware answer neighbour solicitations for the "
    "interface's IPv6 addresses");
SYSCTL_INT(_hw_cywfm, OID_AUTO, pkt_filter, CTLFLAG_RWTUN,
    &cywfmOflFilterTun, 0,
    "Station: 1 drops group frames of other EtherTypes than IPv4, ARP, "
    "IPv6 and EAPOL in the firmware");
SYSCTL_INT(_hw_cywfm, OID_AUTO, keepalive_ms, CTLFLAG_RWTUN, &cywfmOflKeepMs,
    0, "Station: period of the firmware's keep-alive null frame, ms "
    "(0: off, 1000 to 3600000)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_v4, CTLFLAG_RD, &cywfmOflStats.v4,
    0, "IPv4 addresses in the firmware's ARP table");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_v6, CTLFLAG_RD, &cywfmOflStats.v6,
    0, "IPv6 addresses in the firmware's neighbour table");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_plans, CTLFLAG_RD,
    &cywfmOflStats.plans, 0, "Offload plans sent to the firmware");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_errors, CTLFLAG_RD,
    &cywfmOflStats.errors, 0, "Offload plans the firmware refused");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_nd_absent, CTLFLAG_RD,
    &cywfmOflStats.ndAbsent, 0,
    "1: the firmware answered a neighbour discovery offload step with "
    "unsupported; none is sent again until the module is reloaded");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, offload_over, CTLFLAG_RD,
    &cywfmOflStats.over, 0, "Address tables cut at 8 entries");

static struct timeout_task cywfmOflTask;
static eventhandler_tag cywfmOflTag;
static bool cywfmOflUp;
static u_int cywfmOflApOn;		/* atomics: an access point start owns */
static bool cywfmOflWasRun;		/* task only */
static u_int cywfmOflRetries;		/* task only */

struct cywfmOflV6 {
	struct cywfmWlOflAddrs	*t;
	bool			waiting;	/* a tentative address seen */
};

static bool
cywfmOflTunOn(void)
{

	return (cywfmOflArp != 0 || cywfmOflNd != 0 || cywfmOflFilterTun != 0 ||
	    cywfmOflKeepMs > 0);
}

static void
cywfmOflQueue(int ms)
{

	taskqueue_enqueue_timeout(taskqueue_thread, &cywfmOflTask,
	    ms * hz / 1000);
}

static u_int
cywfmOflAddV4(void *arg, struct ifaddr *ifa, u_int cnt __unused)
{
	struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;

	cywfmWlOflAddrAdd(arg, (const uint8_t *)&sin->sin_addr,
	    CYWFM_WL_OFL_V4_LEN);
	return (1);
}

/* Unicast addresses that passed DAD; the kernel's scope id cleared. */
static u_int
cywfmOflAddV6(void *arg, struct ifaddr *ifa, u_int cnt __unused)
{
	struct in6_ifaddr *ia = (struct in6_ifaddr *)ifa;
	struct cywfmOflV6 *v = arg;
	struct in6_addr a;

	if ((ia->ia6_flags & IN6_IFF_ANYCAST) != 0)
		return (0);
	if ((ia->ia6_flags & IN6_IFF_NOTREADY) != 0) {
		v->waiting = (ia->ia6_flags & IN6_IFF_TENTATIVE) != 0 ||
		    v->waiting;
		return (0);
	}
	a = ia->ia_addr.sin6_addr;
	(void)in6_clearscope(&a);
	cywfmWlOflAddrAdd(v->t, (const uint8_t *)&a, CYWFM_WL_OFL_V6_LEN);
	return (1);
}

/* The task: what is wanted now, then the firmware brought there. */
static void
cywfmOflTick(void *arg, int pending __unused)
{
	struct ieee80211vap *vaps[CYWFM_IF_MAX], *vap;
	struct cywfmSoftc *sc = arg;
	struct cywfmOflWant w;
	struct cywfmOflV6 v6;
	bool run, entered;

	memset(&w, 0, sizeof(w));
	cywfmWlOflAddrsInit(&w.v4);
	cywfmWlOflAddrsInit(&w.v6);
	v6.t = &w.v6;
	v6.waiting = false;
	cywfmWlVapsHold(sc, vaps);
	vap = vaps[CYWFM_IF_PRIMARY];
	run = vap != NULL && vap->iv_opmode == IEEE80211_M_STA &&
	    vap->iv_state == IEEE80211_S_RUN;
	run = cywfmWlOflGateOf(run, atomic_load_acq_int(&cywfmOflApOn) != 0,
	    run && (if_getflags(vap->iv_ifp) & IFF_PROMISC) != 0) ==
	    CYWFM_WL_OFL_G_GO;
	if (run) {
		w.arp = cywfmOflArp != 0;
		w.nd = cywfmOflNd != 0;
		w.filter = cywfmOflFilterTun != 0;
		w.keepMs = cywfmWlKeepAliveMs(cywfmOflKeepMs);
		if (w.arp)
			(void)if_foreach_addr_type(vap->iv_ifp, AF_INET,
			    cywfmOflAddV4, &w.v4);
		if (w.nd)
			(void)if_foreach_addr_type(vap->iv_ifp, AF_INET6,
			    cywfmOflAddV6, &v6);
	}
	entered = run && !cywfmOflWasRun;
	cywfmOflWasRun = run;
	if (entered)
		cywfmOflRetries = 0;
	if (run || cywfmOflAnyOn())
		cywfmOflApply(sc, &w, entered);
	cywfmWlVapRelease(sc);
	if (run && v6.waiting && cywfmOflRetries < CYWFM_OFL_RETRIES) {
		cywfmOflRetries++;
		cywfmOflQueue(CYWFM_OFL_RETRY_MS);
	}
}

static void
cywfmOflAddrEvent(void *arg __unused, if_t ifp __unused, struct ifaddr *ifa,
    int event __unused)
{
	int af = ifa->ifa_addr->sa_family;

	if ((af == AF_INET || af == AF_INET6) && cywfmOflTunOn())
		cywfmOflQueue(0);
}

/* From iv_newstate, com lock held: entering or leaving RUN. */
void
cywfmOffloadNewState(struct ieee80211vap *vap, int nstate)
{

	if (!cywfmOflUp || (vap->iv_state == IEEE80211_S_RUN) ==
	    (nstate == IEEE80211_S_RUN))
		return;
	if (cywfmOflTunOn() || nstate != IEEE80211_S_RUN)
		cywfmOflQueue(0);
}

/*
 * An access point's BSS start (up, before its first command and before
 * cywfmApSaveRead()) or the end of its stop; net80211's task, com lock
 * not held, may sleep.  At the start the task runs and is waited for:
 * the offloads are off before the access point plans touch arp_ol,
 * arpoe and ndoe.  The task takes cywfmWlSx shared and sends variables,
 * neither of which net80211's task holds here.
 */
void
cywfmOffloadAp(bool up)
{

	atomic_store_rel_int(&cywfmOflApOn, up ? 1 : 0);
	if (!cywfmOflUp)
		return;
	cywfmOflQueue(0);
	if (up)
		taskqueue_drain_timeout(taskqueue_thread, &cywfmOflTask);
}

/* ic_update_promisc, from net80211's task: the task reads IFF_PROMISC. */
void
cywfmOffloadPromisc(struct ieee80211com *ic __unused)
{

	if (cywfmOflUp)
		cywfmOflQueue(0);
}

void
cywfmOffloadAttach(struct cywfmSoftc *sc)
{

	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmOflTask, 0, cywfmOflTick,
	    sc);
	cywfmOflTag = EVENTHANDLER_REGISTER(ifaddr_event_ext,
	    cywfmOflAddrEvent, NULL, EVENTHANDLER_PRI_ANY);
	atomic_store_rel_int(&cywfmOflApOn, 0);
	cywfmOflWasRun = false;
	cywfmOflRetries = 0;
	cywfmOflUp = true;
}

/* After ieee80211_ifdetach(): the vap is gone, the task has nothing. */
void
cywfmOffloadDetach(struct cywfmSoftc *sc __unused)
{

	if (!cywfmOflUp)
		return;
	cywfmOflUp = false;
	EVENTHANDLER_DEREGISTER(ifaddr_event_ext, cywfmOflTag);
	taskqueue_drain_timeout(taskqueue_thread, &cywfmOflTask);
}
