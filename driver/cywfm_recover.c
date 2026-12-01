/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the recovery thread (docs/error-recovery.md, sections 3 to 9).
 *
 * The poll thread feeds the decision of cywfm_fault.c after each round
 * and, at a fault, calls cywfmRecoverRequest() before it clears pollTd.
 * The request decides the action under cywfmRecMtx, writes the text of
 * hw.cywfm.fault, logs one line, sends the devctl notification and
 * starts the recovery thread, which runs cywfmStop() (net80211 detaches,
 * wlan0 goes away, the chip is stopped) and cywfmInit(), and with an
 * action of RESTART cywfmStart() again.  A stop that answers EBUSY (a
 * request still in the controller) ends the thread without cywfmInit():
 * that function assumes a completed stop.
 *
 * Lock.  cywfmRecMtx is a leaf with the lifetime of the module image
 * (MTX_SYSINIT, like cywfmLifeSx).  It is never held with another lock
 * and never across kthread_add(), cywfmStop(), cywfmStart(),
 * cywfmInit(), printf() or devctl_notify().  It protects the fields of
 * cywfmRec.  The only sleep under it is msleep() on the mutex itself in
 * cywfmRecoverCancel().
 *
 * Unload.  cywfmRecoverCancel() is called by the bus layer before
 * cywfmStop(): it sets cancel, so that no new request acts and the
 * thread ends its start at the next stage, and waits for the thread as
 * a detach waits for the start thread.  EBUSY after the limit keeps the
 * module loaded; cancel stays set, and the next unload finds the thread
 * gone.
 *
 * The sysctls need no lifetime gate: they use only the state of the
 * module image, under cywfmRecMtx or with atomics.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/kthread.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <machine/atomic.h>

#include "cywfm_recover.h"
#include "cywfm_start.h"
#include "cywfm_var.h"

#define	CYWFM_REC_TEXT_NONE	"none"
#define	CYWFM_REC_NOTIFY_LEN	32

static struct mtx cywfmRecMtx;
MTX_SYSINIT(cywfmRecMtx, &cywfmRecMtx, "cywfm rec", MTX_DEF);

/* Under cywfmRecMtx. */
static struct {
	bool		armed;		/* a complete start, no stop yet */
	bool		noted;		/* a fault only noted in this start */
	bool		running;	/* the recovery thread exists */
	bool		cancel;		/* unload or detach: act no more */
	bool		again;		/* a fault came while the thread ran */
	bool		againHasTr;
	struct cywfmTrapRec againTr;
	enum cywfmFaultClass againClass;
	int		againDetail;
	enum cywfmFaultAction action;	/* what the thread does first */
	enum cywfmFaultClass lastClass;
	u_int		started;	/* threads started in this load */
	u_int		max;		/* restarts allowed at the last plan */
	char		text[CYWFM_FAULT_TEXT_LEN];
} cywfmRec = { .text = CYWFM_REC_TEXT_NONE };

static int		cywfmRecoverMax = 0;	/* hw.cywfm.recover */
static u_int		cywfmRecRestarts;	/* hw.cywfm.restarts */
static volatile u_int	cywfmFaultInject;	/* hw.cywfm.fault_inject */

static const enum cywfmFaultClass cywfmInjectClass[] = {
	[0] = CYWFM_FAULT_NONE,
	[CYWFM_INJECT_BUS] = CYWFM_FAULT_BUS,
	[CYWFM_INJECT_FRAMES] = CYWFM_FAULT_FRAMES,
	[CYWFM_INJECT_TRAP] = CYWFM_FAULT_TRAP,
	[CYWFM_INJECT_SILENT] = CYWFM_FAULT_SILENT,
	[CYWFM_INJECT_STALL] = CYWFM_FAULT_STALL,
};

static int	cywfmSysctlFault(SYSCTL_HANDLER_ARGS);
static int	cywfmSysctlInject(SYSCTL_HANDLER_ARGS);
static int	cywfmSysctlRecover(SYSCTL_HANDLER_ARGS);

SYSCTL_DECL(_hw_cywfm);
SYSCTL_PROC(_hw_cywfm, OID_AUTO, fault,
    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, 0, cywfmSysctlFault,
    "A", "The last fault of this load and what followed");
SYSCTL_PROC(_hw_cywfm, OID_AUTO, recover,
    CTLTYPE_INT | CTLFLAG_RWTUN | CTLFLAG_MPSAFE, &cywfmRecoverMax, 0,
    cywfmSysctlRecover, "I",
    "Automatic restarts allowed per load, 0 to 10; 0: the interface goes "
    "down at the first fatal fault");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, restarts, CTLFLAG_RD, &cywfmRecRestarts, 0,
    "Automatic restarts done in this load");
SYSCTL_PROC(_hw_cywfm, OID_AUTO, fault_inject,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, 0, cywfmSysctlInject,
    "I", "Diagnostic: the next poll round reports a fault: 1 bus, 2 frames, "
    "3 trap, 4 silent, 5 stall; only while the recovery is armed");

static int
cywfmSysctlFault(SYSCTL_HANDLER_ARGS)
{
	char buf[CYWFM_FAULT_TEXT_LEN];

	mtx_lock(&cywfmRecMtx);
	strlcpy(buf, cywfmRec.text, sizeof(buf));
	mtx_unlock(&cywfmRecMtx);
	return (sysctl_handle_string(oidp, buf, sizeof(buf), req));
}

static int
cywfmSysctlInject(SYSCTL_HANDLER_ARGS)
{
	bool armed;
	int error, val;

	val = (int)atomic_load_int(&cywfmFaultInject);
	error = sysctl_handle_int(oidp, &val, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (val < 0 || val > CYWFM_INJECT_STALL)
		return (EINVAL);
	mtx_lock(&cywfmRecMtx);
	armed = cywfmRec.armed;
	mtx_unlock(&cywfmRecMtx);
	if (val != 0 && !armed)
		return (EBUSY);
	atomic_store_int(&cywfmFaultInject, (u_int)val);
	return (0);
}

/*
 * hw.cywfm.recover: 0 to CYWFM_FAULT_RECOVER_MAX.  A write outside gets
 * EINVAL.  The kernel loads the tunable through this handler too, so a
 * tunable outside is refused and the default 0 stays.
 */
static int
cywfmSysctlRecover(SYSCTL_HANDLER_ARGS)
{
	int error, val;

	val = cywfmRecoverMax;
	error = sysctl_handle_int(oidp, &val, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (val < 0 || val > CYWFM_FAULT_RECOVER_MAX)
		return (EINVAL);
	cywfmRecoverMax = val;
	return (0);
}

void
cywfmRecoverReset(void)
{

	mtx_lock(&cywfmRecMtx);
	cywfmRec.armed = false;
	cywfmRec.noted = false;
	cywfmRec.cancel = false;
	cywfmRec.again = false;
	cywfmRec.againHasTr = false;
	cywfmRec.action = CYWFM_FAULT_GO_ON;
	cywfmRec.started = 0;
	strlcpy(cywfmRec.text, CYWFM_REC_TEXT_NONE, sizeof(cywfmRec.text));
	cywfmRecRestarts = 0;
	mtx_unlock(&cywfmRecMtx);
	atomic_store_int(&cywfmFaultInject, 0);
}

/* The beginning of cywfmStart(): an earlier start's fault is not its. */
void
cywfmRecoverStartBegin(void)
{

	mtx_lock(&cywfmRecMtx);
	cywfmRec.noted = false;
	mtx_unlock(&cywfmRecMtx);
}

/*
 * On: false when a fault was only noted since the start began (the poll
 * thread has ended without a recovery), so the start is not complete.
 */
bool
cywfmRecoverArm(bool on)
{
	bool ok;

	mtx_lock(&cywfmRecMtx);
	ok = !on || !cywfmRec.noted;
	cywfmRec.armed = on && ok && !cywfmRec.cancel;
	mtx_unlock(&cywfmRecMtx);
	if (!on)
		atomic_store_int(&cywfmFaultInject, 0);
	return (ok);
}

enum cywfmFaultClass
cywfmRecoverInjected(void)
{
	bool armed;
	u_int val;

	if (atomic_load_int(&cywfmFaultInject) == 0)
		return (CYWFM_FAULT_NONE);
	val = atomic_readandclear_int(&cywfmFaultInject);
	mtx_lock(&cywfmRecMtx);
	armed = cywfmRec.armed;
	mtx_unlock(&cywfmRecMtx);
	if (!armed || val > CYWFM_INJECT_STALL)
		return (CYWFM_FAULT_NONE);
	return (cywfmInjectClass[val]);
}

/* The decision's inputs now; cywfmRecMtx held. */
static void
cywfmRecoverCtx(struct cywfmSoftc *sc, struct cywfmFaultCtx *ctx)
{
	int max;

	mtx_assert(&cywfmRecMtx, MA_OWNED);
	max = cywfmRecoverMax;
	if (max < 0 || max > CYWFM_FAULT_RECOVER_MAX)
		max = 0;		/* defence only: the handler refuses it */
	ctx->armed = cywfmRec.armed;
	ctx->coldStart = !sc->bus->warm && !sc->warmChip;
	ctx->warmReset = cywfmUnloadResetSet();
	ctx->recoverMax = (u_int)max;
	ctx->restarts = cywfmRecRestarts;
	cywfmRec.max = (u_int)max;
}

/*
 * Decide and write the text of hw.cywfm.fault; cywfmRecMtx held.  A
 * restart is counted here, so that a fault during its start sees the
 * raised count.
 */
static enum cywfmFaultAction
cywfmRecoverPlan(struct cywfmSoftc *sc, enum cywfmFaultClass c, int detail,
    const struct cywfmTrapRec *tr)
{
	struct cywfmFaultCtx ctx;
	enum cywfmFaultAction a;

	mtx_assert(&cywfmRecMtx, MA_OWNED);
	cywfmRecoverCtx(sc, &ctx);
	a = cywfmFaultDecide(c, &ctx);
	cywfmFaultText(cywfmRec.text, sizeof(cywfmRec.text), c, detail, tr, a,
	    &ctx);
	cywfmRec.lastClass = c;
	cywfmRec.action = a;
	if (a == CYWFM_FAULT_NOTE)
		cywfmRec.noted = true;
	if (a == CYWFM_FAULT_RESTART)
		cywfmRecRestarts++;
	return (a);
}

/* Does the action take the interface down and need the thread? */
static bool
cywfmRecoverActs(enum cywfmFaultAction a)
{

	return (a == CYWFM_FAULT_DOWN || a == CYWFM_FAULT_RESTART ||
	    a == CYWFM_FAULT_HOLD);
}

static void
cywfmRecoverNotify(enum cywfmFaultClass c, const char *type)
{
	char data[CYWFM_REC_NOTIFY_LEN];

	snprintf(data, sizeof(data), "class=%s", cywfmFaultName(c));
	devctl_notify("cywfm", "chip", type, data);
}

/* The one line and the notification; no lock held. */
static void
cywfmRecoverAnnounce(enum cywfmFaultClass c, enum cywfmFaultAction a,
    const char *text)
{

	if (a == CYWFM_FAULT_DOWN)
		printf("cywfm: %s: reload the module (kldunload cywfm; "
		    "kldload cywfm)\n", text);
	else
		printf("cywfm: %s\n", text);
	if (a == CYWFM_FAULT_DOWN)
		cywfmRecoverNotify(c, "DOWN");
	else if (a == CYWFM_FAULT_HOLD)
		cywfmRecoverNotify(c, "HOLD");
}

/*
 * After a restart's start: "restart 1 of 2" becomes "restarted 1 of 2"
 * or "restart 1 of 2 failed after ram" (the text of cywfmStartText()).
 * A text without the restart form stays as it is.
 */
static void
cywfmRecoverTextAfter(enum cywfmStartState state, const char *stage)
{
	char start[CYWFM_START_TEXT_LEN];
	char *p;

	mtx_assert(&cywfmRecMtx, MA_OWNED);
	p = strstr(cywfmRec.text, "; restart ");
	if (p == NULL)
		return;
	p += 2;
	if (state == CYWFM_START_DONE) {
		snprintf(p, cywfmRec.text + sizeof(cywfmRec.text) - p,
		    "restarted %u of %u", cywfmRecRestarts, cywfmRec.max);
		return;
	}
	cywfmStartText(start, sizeof(start), state, stage);
	snprintf(p, cywfmRec.text + sizeof(cywfmRec.text) - p,
	    "restart %u of %u %s", cywfmRecRestarts, cywfmRec.max, start);
}

/*
 * One run of the thread: stop, init, and for a restart the start.
 * Returns false when it must end at once (a stop that answered EBUSY,
 * or a cancel).  No lock held.
 */
static bool
cywfmRecoverCycle(struct cywfmSoftc *sc, enum cywfmFaultAction action)
{
	char text[CYWFM_FAULT_TEXT_LEN];
	enum cywfmFaultClass c;
	enum cywfmStartState state;
	bool cancel;

	mtx_lock(&cywfmRecMtx);
	cancel = cywfmRec.cancel;
	mtx_unlock(&cywfmRecMtx);
	if (cancel)
		return (false);
	if (cywfmStop(sc) != 0)
		return (false);	/* no cywfmInit() after an unfinished stop */
	cywfmInit(sc);
	if (action != CYWFM_FAULT_RESTART)
		return (true);
	mtx_lock(&cywfmRecMtx);
	cancel = cywfmRec.cancel;
	mtx_unlock(&cywfmRecMtx);
	if (cancel)
		return (false);
	state = cywfmStart(sc);
	mtx_lock(&cywfmRecMtx);
	cywfmRecoverTextAfter(state, cywfmStageName());
	if (state != CYWFM_START_DONE)
		cywfmRec.again = false;	/* the failed-start text stays */
	strlcpy(text, cywfmRec.text, sizeof(text));
	c = cywfmRec.lastClass;
	mtx_unlock(&cywfmRecMtx);
	if (state == CYWFM_START_DONE) {
		printf("cywfm: %s\n", text);
		cywfmRecoverNotify(c, "RESTARTED");
	} else {
		cywfmRecoverAnnounce(c, CYWFM_FAULT_DOWN, text);
	}
	return (true);
}

static void
cywfmRecoverThread(void *arg)
{
	struct cywfmSoftc *sc = arg;
	char text[CYWFM_FAULT_TEXT_LEN];
	struct cywfmTrapRec tr;
	enum cywfmFaultAction action;
	enum cywfmFaultClass c;
	int detail;
	bool hasTr;

	mtx_lock(&cywfmRecMtx);
	action = cywfmRec.action;
	for (;;) {
		mtx_unlock(&cywfmRecMtx);
		if (!cywfmRecoverCycle(sc, action)) {
			mtx_lock(&cywfmRecMtx);
			break;
		}
		mtx_lock(&cywfmRecMtx);
		if (!cywfmRec.again || cywfmRec.cancel)
			break;
		/* A fault came during the restart: decide once more. */
		cywfmRec.again = false;
		c = cywfmRec.againClass;
		detail = cywfmRec.againDetail;
		hasTr = cywfmRec.againHasTr;
		tr = cywfmRec.againTr;
		action = cywfmRecoverPlan(sc, c, detail, hasTr ? &tr : NULL);
		strlcpy(text, cywfmRec.text, sizeof(text));
		mtx_unlock(&cywfmRecMtx);
		cywfmRecoverAnnounce(c, action, text);
		mtx_lock(&cywfmRecMtx);
		if (!cywfmRecoverActs(action))
			break;
	}
	cywfmRec.again = false;
	cywfmRec.running = false;
	wakeup(&cywfmRec.running);
	mtx_unlock(&cywfmRecMtx);
	kthread_exit();
}

void
cywfmRecoverRequest(struct cywfmSoftc *sc, enum cywfmFaultClass c, int detail,
    const struct cywfmTrapRec *tr)
{
	char text[CYWFM_FAULT_TEXT_LEN];
	enum cywfmFaultAction action;
	bool stopping;
	int error;

	if (c == CYWFM_FAULT_NONE)
		return;
	/* pollMtx and cywfmRecMtx are never held together. */
	mtx_lock(&sc->pollMtx);
	stopping = sc->pollStop;
	mtx_unlock(&sc->pollMtx);
	mtx_lock(&cywfmRecMtx);
	if (cywfmRec.cancel || stopping) {
		mtx_unlock(&cywfmRecMtx);
		return;
	}
	if (cywfmRec.running) {
		cywfmRec.again = true;
		cywfmRec.againClass = c;
		cywfmRec.againDetail = detail;
		cywfmRec.againHasTr = tr != NULL;
		if (tr != NULL)
			cywfmRec.againTr = *tr;
		mtx_unlock(&cywfmRecMtx);
		return;
	}
	action = cywfmRecoverPlan(sc, c, detail, tr);
	strlcpy(text, cywfmRec.text, sizeof(text));
	if (cywfmRecoverActs(action)) {
		cywfmRec.running = true;
		cywfmRec.started++;
	}
	mtx_unlock(&cywfmRecMtx);
	cywfmRecoverAnnounce(c, action, text);
	if (!cywfmRecoverActs(action))
		return;
	error = kthread_add(cywfmRecoverThread, sc, NULL, NULL, 0, 0,
	    "cywfm rec");
	if (error == 0)
		return;
	printf("cywfm: no recovery thread (error %d)\n", error);
	mtx_lock(&cywfmRecMtx);
	cywfmRec.running = false;
	cywfmRec.started--;
	strlcat(cywfmRec.text, "; no recovery thread", sizeof(cywfmRec.text));
	wakeup(&cywfmRec.running);
	mtx_unlock(&cywfmRecMtx);
}

int
cywfmRecoverCancel(void)
{
	enum cywfmDetachStep step;
	u_int started, waited;

	mtx_lock(&cywfmRecMtx);
	cywfmRec.cancel = true;
	cywfmRec.armed = false;
	cywfmStageCancel(true);
	for (waited = 0; (step = cywfmDetachNext(cywfmRec.running,
	    cywfmFirmwareReading(), waited, CYWFM_RECOVER_WAIT_MS,
	    CYWFM_RECOVER_FILES_MS)) == CYWFM_DETACH_WAIT;
	    waited += CYWFM_RECOVER_TICK_MS)
		(void)msleep(&cywfmRec.running, &cywfmRecMtx, 0, "cywfmrc",
		    MAX(1, CYWFM_RECOVER_TICK_MS * hz / 1000));
	started = cywfmRec.started;
	mtx_unlock(&cywfmRecMtx);
	if (step == CYWFM_DETACH_BUSY_FILES) {
		printf("cywfm: the recovery thread is reading the firmware "
		    "files after %u s; not unloading; it ends after the "
		    "read, try again\n", CYWFM_RECOVER_FILES_MS / 1000);
		return (EBUSY);
	}
	if (step == CYWFM_DETACH_BUSY) {
		printf("cywfm: the recovery thread is still in the stage "
		    "after %s after %u s; not unloading, try again\n",
		    cywfmStageName(), CYWFM_RECOVER_WAIT_MS / 1000);
		return (EBUSY);
	}
	/* The thread's last instructions, as for the poll thread. */
	if (started != 0)
		pause("cywfmrx", 1);
	return (0);
}
