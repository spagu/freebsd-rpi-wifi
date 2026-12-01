/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, the start attempt in hand (T46;
 * docs/hostap-net80211.md, section 1.4).
 *
 * Every move of a hostap vap into RUN is one start attempt with its own
 * number (cywfmApTryNext()).  The number, not the BSS generation, ties
 * two late actions to the start they belong to:
 *
 * - the give-up task (cywfmApGiveUpQueue()) moves the vap to INIT only
 *   while the refused or failed attempt is still the last one, no start
 *   or stop bumped the generation since, and the vap is in RUN with no
 *   transition queued (iv_nstate_n), all checked under the com lock; a
 *   task queued for a refused start can no longer disturb a later valid
 *   one.  It is queued with the com lock held, after the start's own
 *   transition, so it sees that transition done.  The generation keeps
 *   its meaning (one up per start and per stop) for the station command
 *   queue and hw.cywfm.ap_gen;
 * - a failed SET_SSID event (cywfmApSsidFailNote(), event task) that
 *   arrives while the start still sends its steps, after its own
 *   SET_SSID went out (cywfmApSsidSent()): the start claims it once the
 *   steps are done (cywfmApSsidFailClaim()) and gives up instead of
 *   logging "BSS started".  Note and claim each store, then fence, then
 *   load, so either the start or the event task sees the other's side;
 *   atomic_cmpset_int() gives the record to exactly one of them.
 *
 * - the retry check (T79; design 1.6), with the loader tunable
 *   hw.cywfm.ap_up_retry 1, the default since 21 loads on the Pi 4 and
 *   the Zero 2 W started every hostapd (0: nothing is queued, the
 *   driver behaves as 0.22.2).  SIOCSIFFLAGS starts a vap only from INIT
 *   (ieee80211_ioctl.c 3624-3635 of 15.1): an up that lands while a
 *   down's INIT is queued or was discarded is dropped, and the vap then
 *   sits in INIT with IFF_UP set and IFF_DRV_RUNNING clear.  But
 *   SIOCSIFFLAGS sets IFF_UP before it calls the vap's ioctl, with no
 *   lock between (net/if.c 2614-2617): an up on its way looks the same
 *   for a moment.  So two checks (cywfmWlApGateRetry(), host-tested):
 *   the first (cywfmApRetryRun()) is queued on net80211's own task
 *   queue by every move of the hostap vap out of RUN or into INIT
 *   (cywfmApEnd()), so it runs after that transition; when it sees that
 *   state it only arms the second (cywfmApRetryLateRun(), a timeout task
 *   on taskqueue_thread, CYWFM_WL_AP_RETRY_MS later).  The second starts
 *   the vap only if it still sees that state, as the ioctl would have:
 *   ieee80211_start_locked() under the com lock, as
 *   ieee80211_resume_all() does (ieee80211_proto.c 2176-2190).  One
 *   line, ap_up_retries + 1.  An up the ioctl handled in between set
 *   IFF_DRV_RUNNING, a down cleared IFF_UP: the second check does
 *   nothing.  The start sets IFF_DRV_RUNNING, so only a new down can
 *   bring the checks back: no loop.  Left open: an up whose thread
 *   stays preempted between IFF_UP and its ioctl for longer than the
 *   delay is started twice (an extra SCAN, counted as a retry).
 *   T79b: the give-up task that leaves the vap alone (a later attempt, a
 *   start or stop since, a transition queued) queues the first check
 *   too, and the checks also take a vap in RUN with no BSS and
 *   IFF_DRV_RUNNING clear: started with IFF_UP, else moved to INIT.  Both
 *   checks look only at a settled vap (iv_nstate_n 0, iv_nstate equal to
 *   iv_state: no transition queued, none half done with the com lock
 *   dropped).
 *
 * Unverified [U]: whether the firmware reports a failed SET_SSID for the
 * stop's empty SSID.  One handled before the next start sent its own
 * SET_SSID is ignored with one line; one handled only after that would
 * still fail the start (logged, the vap goes to INIT).
 *
 * Context: cywfmApTryNext(), cywfmApGiveUpQueue(), cywfmApSsidSent() and
 * the claim run in net80211's task (cywfm_ap.c, cywfm_apcfg.c); the note
 * runs in the event task; the give-up task on taskqueue_thread; the
 * first retry check on net80211's task queue (ic_tq), the second on
 * taskqueue_thread, each holding cywfmWlSx shared and then the com lock,
 * the order of the give-up task and of cywfm_aplive.c.  The vap delete
 * cancels and drains the second check after it cleared the slot
 * (cywfmApRetryCancel()); the detach drains it.  Every shared value is
 * an atomic.
 * The retry checks of T79 ran on the Pi 4; the T79b changes are not
 * compiled.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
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

#include <net80211/ieee80211_var.h>

#include "cywfm_var.h"
#include "cywfm_ap.h"

SYSCTL_DECL(_hw_cywfm);
static int	cywfmApUpRetryOn = 1;	/* hw.cywfm.ap_up_retry, 0: off */
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_up_retry, CTLFLAG_RDTUN,
    &cywfmApUpRetryOn, 0, "Access point: 1 (default) starts again an "
    "interface-up net80211 dropped (loader tunable, 0 off)");
static u_int	cywfmApUpRetries;	/* dropped ups started again */
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_up_retries, CTLFLAG_RD, &cywfmApUpRetries,
    0, "Access point: interface-ups net80211 dropped that the driver "
    "started again");

static u_int	cywfmApTryNo;		/* last start attempt, never 0 */
static u_int	cywfmApGiveUpTry;	/* attempt of the queued give-up */
static u_int	cywfmApGiveUpGen;	/* generation at the give-up */
static u_int	cywfmApSsidFailTry;	/* attempt whose SET_SSID failed, 0 */
static u_int	cywfmApSsidSentTry;	/* attempt that sent its SET_SSID */
static struct task cywfmApGiveUpTask;
static struct task cywfmApRetryTask;	/* first check, ic_tq */
static struct timeout_task cywfmApRetryLate;	/* second, taskqueue_thread */

/* A new start attempt; net80211's task only. */
void
cywfmApTryNext(void)
{
	u_int n;

	n = atomic_load_acq_int(&cywfmApTryNo) + 1;
	atomic_store_rel_int(&cywfmApTryNo, n != 0 ? n : 1);
}

/* Queue the give-up task for the attempt in hand (design 1.4). */
void
cywfmApGiveUpQueue(void)
{
	bool up;

	atomic_store_rel_int(&cywfmApGiveUpTry,
	    atomic_load_acq_int(&cywfmApTryNo));
	atomic_store_rel_int(&cywfmApGiveUpGen, cywfmApGen(&up));
	taskqueue_enqueue(taskqueue_thread, &cywfmApGiveUpTask);
}

/*
 * The give-up task: only while no later attempt, start or stop, and the
 * vap sits in RUN with no transition queued behind it; check and INIT
 * under the com lock, so no transition slips in between (T46b).
 * Otherwise it queues the retry check (T79b): a RUN queued behind the
 * refused start is RUN to RUN, which sends nothing, and leaves the vap
 * in RUN with no BSS (Zero 2 W, 0.22.3-t79); a vap so left is named in
 * one line.
 */
static void
cywfmApGiveUpRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct ieee80211vap *vap;
	const char *why;
	u_int gen;
	bool up;

	vap = cywfmWlVapHoldAp(sc);	/* T54: slot 0 or 1 */
	if (vap == NULL || vap->iv_opmode != IEEE80211_M_HOSTAP)
		goto out;
	IEEE80211_LOCK(vap->iv_ic);
	gen = cywfmApGen(&up);
	why = NULL;
	if (atomic_load_acq_int(&cywfmApTryNo) !=
	    atomic_load_acq_int(&cywfmApGiveUpTry))
		why = "a later start attempt";
	else if (gen != atomic_load_acq_int(&cywfmApGiveUpGen))
		why = "a start or stop since";
	else if (vap->iv_nstate_n != 0)
		why = "a transition queued";
	if (why == NULL && !up && vap->iv_state == IEEE80211_S_RUN) {
		printf("cywfm: ap: BSS not started: %s to INIT\n",
		    if_name(vap->iv_ifp));
		ieee80211_new_state_locked(vap, IEEE80211_S_INIT, -1);
	} else {
		/* T79b: a vap left in RUN with no BSS is the check's. */
		if (why != NULL && vap->iv_state == IEEE80211_S_RUN && !up)
			printf("cywfm: ap: give-up of %s skipped: %s; the vap "
			    "stays in RUN\n", if_name(vap->iv_ifp), why);
		cywfmApRetryQueue(vap->iv_ic);
	}
	IEEE80211_UNLOCK(vap->iv_ic);
out:
	cywfmWlVapRelease(sc);
}

/*
 * A retry check (design 1.6); second: the late one.  A hostap vap in
 * INIT with nothing queued, IFF_UP set and IFF_DRV_RUNNING clear: the
 * first check arms the second, the second starts the vap as SIOCSIFFLAGS
 * would have.  T79b: a vap in RUN with nothing queued, no BSS and
 * IFF_DRV_RUNNING clear: the second starts it with IFF_UP, else asks for
 * INIT, as the lost down would have.  A vap that is gone (destroy,
 * unload) or suspended by net80211 is left alone.
 */
static void
cywfmApRetryCheck(struct cywfmSoftc *sc, bool second)
{
	struct cywfmWlApRetry r;
	struct ieee80211vap *vap;
	struct ieee80211com *ic;
	bool settled;

	memset(&r, 0, sizeof(r));
	r.second = second;
	vap = cywfmWlVapHoldAp(sc);
	r.vap = vap != NULL && vap->iv_opmode == IEEE80211_M_HOSTAP;
	if (!r.vap)
		goto out;
	ic = vap->iv_ic;
	IEEE80211_LOCK(ic);
	/* Nothing queued, none in hand (newstate_cb() set iv_nstate). */
	settled = vap->iv_nstate_n == 0 && vap->iv_nstate == vap->iv_state;
	r.init = settled && vap->iv_state == IEEE80211_S_INIT;
	r.run = settled && vap->iv_state == IEEE80211_S_RUN;
	(void)cywfmApGen(&r.bssUp);
	r.adminUp = (if_getflags(vap->iv_ifp) & IFF_UP) != 0;
	r.running = (if_getdrvflags(vap->iv_ifp) & IFF_DRV_RUNNING) != 0;
	r.resume = (vap->iv_flags_ext & IEEE80211_FEXT_RESUME) != 0;
	switch (cywfmWlApGateRetry(&r)) {
	case CYWFM_WL_APRETRY_AGAIN:
		taskqueue_enqueue_timeout(taskqueue_thread, &cywfmApRetryLate,
		    MAX(1, CYWFM_WL_AP_RETRY_MS * hz / 1000));
		break;
	case CYWFM_WL_APRETRY_START:
		atomic_add_int(&cywfmApUpRetries, 1);
		printf("cywfm: ap: %s is up but net80211 dropped its start "
		    "(the vap was not in INIT): started again from %s\n",
		    if_name(vap->iv_ifp), r.run ? "RUN" : "INIT");
		ieee80211_start_locked(vap);
		break;
	case CYWFM_WL_APRETRY_INIT:
		printf("cywfm: ap: %s is down, in RUN with no BSS: to INIT\n",
		    if_name(vap->iv_ifp));
		ieee80211_new_state_locked(vap, IEEE80211_S_INIT, -1);
		break;
	case CYWFM_WL_APRETRY_NONE:
		break;
	}
	IEEE80211_UNLOCK(ic);
out:
	cywfmWlVapRelease(sc);
}

/* The first check, net80211's task queue. */
static void
cywfmApRetryRun(void *arg, int pending __unused)
{

	cywfmApRetryCheck(arg, false);
}

/* The second check, taskqueue_thread. */
static void
cywfmApRetryLateRun(void *arg, int pending __unused)
{

	cywfmApRetryCheck(arg, true);
}

/*
 * From every move of the hostap vap out of RUN or into INIT, net80211's
 * task, com lock held: the first check runs behind this transition on
 * the same queue.  A check already queued covers this one too.  With
 * hw.cywfm.ap_up_retry 0 nothing is queued.
 */
void
cywfmApRetryQueue(struct ieee80211com *ic)
{

	IEEE80211_LOCK_ASSERT(ic);
	if (cywfmApUpRetryOn != 0)
		ieee80211_runtask(ic, &cywfmApRetryTask);
}

/*
 * Vap delete, after the slot was cleared, cywfmWlSx not held (the check
 * takes it): a second check of a hostap vap armed before is cancelled,
 * one running is waited for; it found no vap.  Other modes: nothing.
 */
void
cywfmApRetryCancel(struct ieee80211vap *vap)
{

	if (vap->iv_opmode != IEEE80211_M_HOSTAP)
		return;
	(void)taskqueue_cancel_timeout(taskqueue_thread, &cywfmApRetryLate,
	    NULL);
	taskqueue_drain(taskqueue_thread, &cywfmApRetryLate.t);
}

/* Take the SET_SSID failure of attempt try; true for the taker only. */
static bool
cywfmApSsidFailTake(u_int try)
{

	return (atomic_cmpset_int(&cywfmApSsidFailTry, try, 0) != 0);
}

/*
 * net80211's task, just before a start sends its own SET_SSID step
 * (cywfmApRun()): from now on a failed SET_SSID is this attempt's.
 */
void
cywfmApSsidSent(void)
{

	atomic_store_rel_int(&cywfmApSsidSentTry,
	    atomic_load_acq_int(&cywfmApTryNo));
}

/*
 * Event task, a failed SET_SSID (or, T53 review, DFS_AP_STOP or
 * CSA_COMPLETE_IND, event what) while no BSS runs: remember it for the
 * attempt in hand, once that attempt sent its own SET_SSID; one before
 * is the previous stop's, ignored.  True when the BSS came up meanwhile
 * and the caller must move the vap to INIT itself (the start did not
 * see the note).
 */
bool
cywfmApSsidFailNote(const char *what)
{
	u_int try;
	bool up;

	try = atomic_load_acq_int(&cywfmApTryNo);
	if (atomic_load_acq_int(&cywfmApSsidSentTry) != try) {
		printf("cywfm: ap: %s before start attempt %u sent its "
		    "SET_SSID: ignored (the previous stop's)\n", what, try);
		return (false);
	}
	printf("cywfm: ap: %s during start attempt %u: the start fails\n",
	    what, try);
	atomic_store_rel_int(&cywfmApSsidFailTry, try);
	atomic_thread_fence_seq_cst();
	(void)cywfmApGen(&up);
	return (up && cywfmApSsidFailTake(try));
}

/*
 * net80211's task, after the steps of a start and with cywfmApUp set:
 * true when the firmware reported this attempt's SET_SSID failed.
 */
bool
cywfmApSsidFailClaim(void)
{

	atomic_thread_fence_seq_cst();
	return (cywfmApSsidFailTake(atomic_load_acq_int(&cywfmApTryNo)));
}

/* From cywfmApAttach(). */
void
cywfmApTryAttach(struct cywfmSoftc *sc)
{

	TASK_INIT(&cywfmApGiveUpTask, 0, cywfmApGiveUpRun, sc);
	TASK_INIT(&cywfmApRetryTask, 0, cywfmApRetryRun, sc);
	TIMEOUT_TASK_INIT(taskqueue_thread, &cywfmApRetryLate, 0,
	    cywfmApRetryLateRun, sc);
	atomic_store_rel_int(&cywfmApSsidFailTry, 0);
	atomic_store_rel_int(&cywfmApSsidSentTry, 0);
	atomic_store_int(&cywfmApUpRetries, 0);
}

/*
 * From cywfmApDetach(): every vap has gone.  The first retry check needs
 * no drain here: ieee80211_ifdetach() freed net80211's task queue, whose
 * thread runs what is queued before it exits (subr_taskqueue.c 827-839
 * of 15.1); a check that ran then found no vap and armed nothing.  The
 * second is drained: a pending one is stopped, a queued one runs and
 * finds no vap (subr_taskqueue.c 637-659).
 */
void
cywfmApTryDetach(void)
{

	taskqueue_drain(taskqueue_thread, &cywfmApGiveUpTask);
	taskqueue_drain_timeout(taskqueue_thread, &cywfmApRetryLate);
}
