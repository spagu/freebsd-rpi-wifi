/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the station offloads in the firmware (T61, docs/fw-offloads.md).
 * cywfmOflApply() compares what is wanted with what the firmware was
 * told and sends the plans of cywfm_wlofl.c that close the gap: on,
 * the address table again, or off.  A plan stops at the first refused
 * step; an offload whose start the firmware refused is not tried again
 * until the station enters RUN anew.  The firmware's "unsupported" answer
 * to a step of the ND offload is no fault: it marks ND offload absent,
 * once per load, and no ND step is sent after it (cywfmWlOflNdAbsent()).
 * Only the offload task calls in here, so the state
 * below needs no lock.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_offload.h"
#include "cywfm_var.h"

struct cywfmOflStats cywfmOflStats;

static struct {
	bool			arp, nd, filter;	/* told to run */
	bool			arpFail, ndFail, filterFail;
	uint32_t		keepMs;
	uint32_t		filterMode;	/* read before the filter */
	struct cywfmWlOflAddrs	v4, v6;		/* tables sent */
} cywfmOfl;

static struct cywfmWlOflPlan cywfmOflPlan;	/* task only */

/*
 * cywfmInit(): the chip is new, so no table, filter or keep-alive is on
 * in it, no ND answer was seen and the counters start again.
 */
void
cywfmOflReset(void)
{

	memset(&cywfmOfl, 0, sizeof(cywfmOfl));
	memset(&cywfmOflPlan, 0, sizeof(cywfmOflPlan));
	memset(&cywfmOflStats, 0, sizeof(cywfmOflStats));
}

/* Send the plan's steps in order; 0 or the first error, *done sent. */
static int
cywfmOflRun(struct cywfmSoftc *sc, const char *what, size_t *done, bool nd)
{
	const struct cywfmWlOflPlan *p = &cywfmOflPlan;
	size_t i;
	int error = 0;

	for (i = 0; i < p->n && error == 0; i++)
		error = cywfmVarSet(sc, p->step[i].name, p->step[i].val,
		    p->step[i].len);
	cywfmOflStats.plans++;
	*done = error != 0 ? i - 1 : i;
	if (error != 0 && nd && cywfmWlOflNdAbsent(error)) {
		cywfmOflStats.ndAbsent = 1;
		printf("cywfm: offload: nd: step %zu (%s) answered unsupported, "
		    "this firmware has no ND offload, none is sent again\n", i,
		    p->step[i - 1].name);
	} else if (error != 0) {
		cywfmOflStats.errors++;
		printf("cywfm: offload: %s: step %zu (%s) refused, errno %d\n",
		    what, i, p->step[i - 1].name, error);
	} else if (cywfmDebug)
		printf("cywfm: offload: %s: %zu steps\n", what, p->n);
	return (error);
}

/* One address offload: on, table again, or off; state in *on, *fail. */
static void
cywfmOflTable(struct cywfmSoftc *sc, bool want, bool *on, bool *fail,
    struct cywfmWlOflAddrs *sent, const struct cywfmWlOflAddrs *now,
    bool v6, u_int *count)
{
	enum cywfmWlOflOp op;
	const char *what;
	size_t done;

	if (v6 && cywfmOflStats.ndAbsent != 0)
		return;
	if (want && *fail)
		return;
	if (want && *on && cywfmWlOflAddrsSame(sent, now))
		return;
	if (!want && !*on)
		return;
	op = !want ? CYWFM_WL_OFL_OFF : *on ? CYWFM_WL_OFL_ADDRS :
	    CYWFM_WL_OFL_ON;
	if (v6) {
		(void)cywfmWlOflNdPlan(&cywfmOflPlan, op, now);
		what = op == CYWFM_WL_OFL_OFF ? "nd off" : "nd table";
	} else {
		(void)cywfmWlOflArpPlan(&cywfmOflPlan, op, CYWFM_WL_ARP_OL_STA,
		    now);
		what = op == CYWFM_WL_OFL_OFF ? "arp off" : "arp table";
	}
	if (now->over)
		cywfmOflStats.over++;
	if (cywfmOflRun(sc, what, &done, v6) != 0) {
		/*
		 * Not tried again before the next RUN.  A start refused at
		 * its first step left nothing to switch off; any other
		 * failure is switched off at the leave.
		 */
		*fail = want;
		*on = want && (op != CYWFM_WL_OFL_ON || done > 0) &&
		    !(v6 && cywfmOflStats.ndAbsent != 0);
		*count = 0;
		cywfmWlOflAddrsInit(sent);
		return;
	}
	*on = want;
	*sent = *now;
	if (!want)
		cywfmWlOflAddrsInit(sent);
	*count = (u_int)sent->n;
	printf("cywfm: offload: %s, %zu addresses\n", what, sent->n);
}

static void
cywfmOflFilter(struct cywfmSoftc *sc, bool want)
{
	uint32_t mode;
	size_t done;

	if (want == cywfmOfl.filter || (want && cywfmOfl.filterFail))
		return;
	if (want) {
		if (cywfmVarGetInt(sc, "pkt_filter_mode", &mode) != 0) {
			cywfmOfl.filterFail = true;
			return;
		}
		cywfmOfl.filterMode = mode;
		(void)cywfmWlOflFilterPlan(&cywfmOflPlan, true,
		    CYWFM_WL_PKTF_FORWARD);
	} else
		(void)cywfmWlOflFilterPlan(&cywfmOflPlan, false,
		    cywfmOfl.filterMode);
	if (cywfmOflRun(sc, want ? "filter on" : "filter off", &done,
	    false) != 0 && want) {
		cywfmOfl.filterFail = true;
		cywfmOfl.filter = done > 0;	/* rules left: off at the leave */
	} else
		cywfmOfl.filter = want;
	printf("cywfm: offload: packet filter %s (mode before: %u)\n",
	    cywfmOfl.filter ? "on" : "off", cywfmOfl.filterMode);
}

static void
cywfmOflKeep(struct cywfmSoftc *sc, uint32_t ms)
{
	uint8_t buf[CYWFM_WL_KEEP_FIXED];
	size_t len;
	int error;

	if (ms == cywfmOfl.keepMs)
		return;
	(void)cywfmWlKeepAlive(buf, sizeof(buf), 0, ms, NULL, 0, &len);
	error = cywfmVarSet(sc, "mkeep_alive", buf, len);
	cywfmOflStats.plans++;
	if (error != 0)
		cywfmOflStats.errors++;
	else
		cywfmOfl.keepMs = ms;
	printf("cywfm: offload: keep-alive every %u ms (0: off): errno %d\n",
	    ms, error);
}

/* From the offload task; entered: first call since the vap entered RUN. */
void
cywfmOflApply(struct cywfmSoftc *sc, const struct cywfmOflWant *w,
    bool entered)
{

	if (entered)
		cywfmOfl.arpFail = cywfmOfl.ndFail = cywfmOfl.filterFail =
		    false;
	cywfmOflTable(sc, w->arp, &cywfmOfl.arp, &cywfmOfl.arpFail,
	    &cywfmOfl.v4, &w->v4, false, &cywfmOflStats.v4);
	cywfmOflTable(sc, w->nd, &cywfmOfl.nd, &cywfmOfl.ndFail,
	    &cywfmOfl.v6, &w->v6, true, &cywfmOflStats.v6);
	cywfmOflFilter(sc, w->filter);
	cywfmOflKeep(sc, w->keepMs);
}

/* Something to switch off at a leave or an unload. */
bool
cywfmOflAnyOn(void)
{

	return (cywfmOfl.arp || cywfmOfl.nd || cywfmOfl.filter ||
	    cywfmOfl.keepMs != 0);
}
