/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: monitor probe M3 (T64c, docs/monitor-mode.md section 6) and the
 * SET_MONITOR path of the monitor vap M4 (T64d, cywfm_monvap.c).  The
 * probe is a diagnostic; frames reach net80211 only through a monitor
 * vap (hw.cywfm.monitor 1 or 3), which uses the same command, arming and
 * way back as the probe: there is one path.
 *
 *   hw.cywfm.mon_probe  loader tunable, 0 by default.  Only 1 lets
 *                       mon_set send anything; with 0 no command, no log
 *                       line and no receive change come from this file
 *   hw.cywfm.mon_set    write 0, 1 or 3: command 108 (SET_MONITOR) with
 *                       that word, then command 107 (GET_MONITOR) read
 *                       back; both answers go to the log and to
 *                       hw.cywfm.mon_status.  Refused (no command): EPERM
 *                       without the tunable, EINVAL for another value,
 *                       ENETDOWN with the interface down, EBUSY for 1 or
 *                       3 while an access point BSS runs, ENXIO before
 *                       the attach and from the start of the unload
 *                       (T29i)
 *
 * From the first set that is not 0 until a 0 the firmware takes, the
 * probe is armed: cywfmMonRx() classifies every data channel payload
 * before cywfmDataInput() looks at it (cywfm_monprobe.c), counts the
 * ones the normal path does not expect, logs them at most 8 lines a
 * second with the BCDC header bytes and the first 48 bytes in hex, and
 * drops those the header checks would have passed (NOT_BCDC, NOT_OURS).
 * The ones the checks refuse go on and are dropped and counted in
 * rx_drop as before.
 *
 * The way back is always sent: an armed probe sends 0 when the radio
 * goes down (ic_parent, before DOWN), when a monitor vap is destroyed
 * and at unload (cywfmStop(), first, while the poll thread runs).  Set,
 * way back and unload hold cywfmMonSx, so they never overlap.  The log
 * lines of received frames come only with mon_probe=1; a monitor vap
 * alone logs nothing per frame.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <machine/atomic.h>

#include "cywfm_bcdc.h"
#include "cywfm_monframe.h"
#include "cywfm_start.h"
#include "cywfm_var.h"

#define	CYWFM_MON_TEXT		160

static struct sx cywfmMonSx;
SX_SYSINIT(cywfmMonSx, &cywfmMonSx, "cywfm mon");

static int	cywfmMonProbe;			/* hw.cywfm.mon_probe */
static int	cywfmMonValue;			/* last value sent */
static volatile u_int cywfmMonOn;		/* armed: 108 may be on */
static bool	cywfmMonRadioUp;		/* under cywfmMonSx */
static bool	cywfmMonGoing;			/* unload started */
static u_int	cywfmMonSets;			/* 108 sent */
static char	cywfmMonText[CYWFM_MON_TEXT] = "none sent";
static struct cywfmMonStats cywfmMonStats;	/* poll thread */
static struct cywfmMonRate cywfmMonRate;	/* poll thread */

static int	cywfmMonSysctlSet(SYSCTL_HANDLER_ARGS);

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, mon_probe, CTLFLAG_RDTUN, &cywfmMonProbe, 0,
    "Monitor probe M3 (T64c): 1 lets mon_set send command 108");
SYSCTL_PROC(_hw_cywfm, OID_AUTO, mon_set,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, 0, cywfmMonSysctlSet,
    "I", "Monitor probe: write 0, 1 or 3 to send SET_MONITOR (mon_probe=1)");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, mon_status, CTLFLAG_RD, cywfmMonText,
    sizeof(cywfmMonText), "Monitor probe: the last SET_MONITOR and its answer");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, mon_sets, CTLFLAG_RD, &cywfmMonSets, 0,
    "Monitor probe: SET_MONITOR commands sent");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, mon_on, CTLFLAG_RD,
    __DEVOLATILE(u_int *, &cywfmMonOn), 0,
    "Monitor probe: 1 while frames are classified");
static SYSCTL_NODE(_hw_cywfm, OID_AUTO, mon_rx, CTLFLAG_RD | CTLFLAG_MPSAFE,
    0, "Monitor probe: data channel frames the normal path does not expect");
SYSCTL_UINT(_hw_cywfm_mon_rx, OID_AUTO, refused, CTLFLAG_RD,
    &cywfmMonStats.frames[CYWFM_MON_REFUSED], 0,
    "Refused by the header checks, also in rx_drop");
SYSCTL_UINT(_hw_cywfm_mon_rx, OID_AUTO, not_bcdc, CTLFLAG_RD,
    &cywfmMonStats.frames[CYWFM_MON_NOT_BCDC], 0,
    "BCDC version not 2, dropped");
SYSCTL_UINT(_hw_cywfm_mon_rx, OID_AUTO, not_ours, CTLFLAG_RD,
    &cywfmMonStats.frames[CYWFM_MON_NOT_OURS], 0,
    "Destination neither this station nor a group, dropped");
SYSCTL_U64(_hw_cywfm_mon_rx, OID_AUTO, bytes, CTLFLAG_RD,
    &cywfmMonStats.bytes, 0, "Bytes of the frames counted");
SYSCTL_UINT(_hw_cywfm_mon_rx, OID_AUTO, unlogged, CTLFLAG_RD,
    &cywfmMonStats.unlogged, 0, "Counted beyond the log rate");

/*
 * Send SET_MONITOR val and read GET_MONITOR back; cywfmMonSx held.  The
 * probe is armed before a value other than 0 goes out, so the first
 * frame after it is seen, and disarmed only when the firmware took a 0.
 */
static void
cywfmMonSend(struct cywfmSoftc *sc, int val, const char *why)
{
	uint8_t buf[4], word[4];
	int32_t status;
	size_t len;
	int error, rbError;

	sx_assert(&cywfmMonSx, SA_XLOCKED);
	if (val != 0)
		atomic_store_rel_int(&cywfmMonOn, 1);
	cywfmBcdcPutLe32(buf, (uint32_t)val);
	status = 0;
	error = cywfmCtlCall(sc, CYWFM_BCDC_CMD_SET_MONITOR, true, buf,
	    sizeof(buf), sizeof(buf), NULL, 0, NULL, &status);
	cywfmMonSets++;
	cywfmMonValue = val;
	memset(word, 0, sizeof(word));
	len = 0;
	rbError = cywfmCmdGet(sc, CYWFM_BCDC_CMD_GET_MONITOR, word, 0, word,
	    sizeof(word), &len);
	if (val == 0 && error == 0)
		atomic_store_rel_int(&cywfmMonOn, 0);
	snprintf(cywfmMonText, sizeof(cywfmMonText), "%s: SET_MONITOR %d: "
	    "errno %d, firmware status %d; GET_MONITOR: errno %d, %zu bytes, "
	    "word %u", why, val, error, status, rbError, len,
	    len >= 4 ? cywfmBcdcGetLe32(word) : 0);
	printf("cywfm: mon_set %s\n", cywfmMonText);
	printf("cywfm: mon_rx so far: %u refused, %u not BCDC, %u not ours, "
	    "%ju bytes, %u not logged; probe %s\n",
	    cywfmMonStats.frames[CYWFM_MON_REFUSED],
	    cywfmMonStats.frames[CYWFM_MON_NOT_BCDC],
	    cywfmMonStats.frames[CYWFM_MON_NOT_OURS],
	    (uintmax_t)cywfmMonStats.bytes, cywfmMonStats.unlogged,
	    atomic_load_acq_int(&cywfmMonOn) != 0 ? "armed" : "off");
}

static int
cywfmMonSysctlSet(SYSCTL_HANDLER_ARGS)
{
	enum cywfmMonSetResult res;
	bool apUp;
	int error, val;

	val = cywfmMonValue;
	error = sysctl_handle_int(oidp, &val, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	/* No control channel lock before attach, after unload (T29i). */
	error = cywfmLifeEnter();
	if (error != 0)
		return (error);
	sx_xlock(&cywfmMonSx);
	(void)cywfmApGen(&apUp);
	res = cywfmMonSetCheck(cywfmMonProbe == 1, cywfmMonGoing,
	    cywfmMonRadioUp, apUp, val);
	if (res == CYWFM_MON_SET_OK)
		cywfmMonSend(&cywfmSc, val, "by hand");
	else if (res != CYWFM_MON_SET_OFF)
		printf("cywfm: mon_set %d refused: %s\n", val,
		    cywfmMonSetName(res));
	sx_xunlock(&cywfmMonSx);
	cywfmLifeExit();
	return (cywfmMonSetErrno(res));
}

/* Load or attach (cywfmStart()): a new chip, nothing sent to it yet. */
void
cywfmMonInit(void)
{

	sx_xlock(&cywfmMonSx);
	cywfmMonGoing = false;
	cywfmMonRadioUp = false;
	cywfmMonValue = 0;
	cywfmMonSets = 0;
	strlcpy(cywfmMonText, "none sent", sizeof(cywfmMonText));
	atomic_store_rel_int(&cywfmMonOn, 0);
	memset(&cywfmMonStats, 0, sizeof(cywfmMonStats));
	memset(&cywfmMonRate, 0, sizeof(cywfmMonRate));
	sx_xunlock(&cywfmMonSx);
}

/* mon_probe=1 or a monitor vap possible (hw.cywfm.monitor 1 or 3). */
static bool
cywfmMonUsed(void)
{

	return (cywfmMonProbe == 1 || cywfmMonVapMode() != 0);
}

/*
 * ic_parent, before UP or DOWN goes out: the way back before DOWN.
 * Without either tunable nothing happens, not even the lock.
 */
void
cywfmMonRadio(struct cywfmSoftc *sc, bool up)
{

	if (!cywfmMonUsed())
		return;
	sx_xlock(&cywfmMonSx);
	if (!up && atomic_load_acq_int(&cywfmMonOn) != 0)
		cywfmMonSend(sc, 0, "interface down");
	cywfmMonRadioUp = up;
	sx_xunlock(&cywfmMonSx);
}

/* Unload (cywfmStop(), first): the way back while commands still go. */
void
cywfmMonStop(struct cywfmSoftc *sc)
{

	if (!cywfmMonUsed())
		return;
	sx_xlock(&cywfmMonSx);
	cywfmMonGoing = true;
	if (atomic_load_acq_int(&cywfmMonOn) != 0)
		cywfmMonSend(sc, 0, "unload");
	sx_xunlock(&cywfmMonSx);
}

/*
 * Monitor vap (cywfm_monvap.c): send val unless the module unloads or
 * the radio is down; a 0 only while armed.  Sleeps: no mutex held.
 */
void
cywfmMonSetFor(struct cywfmSoftc *sc, int val, const char *why)
{

	sx_xlock(&cywfmMonSx);
	if (!cywfmMonGoing && cywfmMonRadioUp &&
	    (val != 0 || atomic_load_acq_int(&cywfmMonOn) != 0))
		cywfmMonSend(sc, val, why);
	sx_xunlock(&cywfmMonSx);
}

/*
 * A data channel payload, poll thread only, before the normal path.
 * True: the probe dropped it or the monitor vap took it.  Not armed
 * (always without both tunables): false at once, nothing counted.
 */
bool
cywfmMonRx(struct cywfmSoftc *sc, const uint8_t *buf, size_t len)
{
	struct cywfmMonFrame f;
	enum cywfmMonClass cls;
	u_int skipped;

	if (atomic_load_acq_int(&cywfmMonOn) == 0)
		return (false);
	cls = cywfmMonClassify(buf, len, sc->mac, &f);
	if (cls == CYWFM_MON_ETHER)
		return (false);
	cywfmMonCount(&cywfmMonStats, cls, len);
	/* Log lines and unlogged: mon_probe=1 only (M3). */
	if (cywfmMonProbe == 1) {
		if (cywfmMonRateTake(&cywfmMonRate,
		    (uint64_t)sbttoms(sbinuptime()), &skipped))
			printf("cywfm: mon rx %s%s%s: %zu bytes, bcdc flags "
			    "%#04x prio %#04x flags2 %#04x offset %u words, "
			    "%u not logged before; %*D\n",
			    cywfmMonClassName(cls),
			    cls == CYWFM_MON_REFUSED ? ": " : "",
			    cls == CYWFM_MON_REFUSED ?
			    cywfmDataResultName(f.res) : "", len, f.flags,
			    f.prio, f.flags2, f.dataOff, skipped,
			    (int)MIN(len, CYWFM_MON_DUMP), buf, " ");
		else
			cywfmMonStats.unlogged++;
	}
	if (cywfmMonVapRx(buf, len, cls, f.res))
		return (true);
	return (cywfmMonDrops(cls));
}
