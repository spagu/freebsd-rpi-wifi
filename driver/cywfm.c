/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: driver for the SDIO Wi-Fi chips of Raspberry Pi boards: the
 * CYW43455 of the Raspberry Pi 4 and 5 and the 43430 family chip of the
 * Raspberry Pi Zero 2 W.
 *
 * Built as a loadable module.  On the classic MMC stack (GENERIC) it
 * needs no kernel or boot configuration change; on a kernel with
 * options MMCCAM it is a driver on the kernel's SDIO bus (cywfm_bus.c).
 * This file holds the sysctl nodes, the bring-up sequence and the two
 * entry points the bus layers call, cywfmStart() and cywfmStop():
 *
 *   iteration 1  the bus layer's part, sc->bus->up().  On "mmcbr":
 *                route the pins and power the chip as the board needs
 *                it (cywfm_pins.c, cywfm_wlon.c, cywfm_board.c), CMD5,
 *                CMD3, CMD7 and the CIS card ID (cywfm_card.c), then
 *                4-bit bus and faster clock (cywfm_io.c).  On "sdiob"
 *                the kernel has done all of it.
 *   iteration 2  function 1, ALP clock and the chip ID over the
 *                backplane (cywfm_backplane.c)
 *   iteration 3  core list from the EROM, CPU halted for firmware
 *                download, RAM size (cywfm_cores.c, per CPU core in
 *                cywfm_cr4.c and cywfm_cm3.c)
 *   iteration 4  firmware, regulatory data and NVRAM from /boot/firmware,
 *                NVRAM packed (cywfm_firmware.c); both written to the
 *                chip, CPU started, HT clock, function 2 ready
 *                (cywfm_download.c)
 *   iteration 5  poll thread: interrupt status of the SDIO core, mailbox,
 *                SDPCM frames on function 2, one control frame out
 *                (cywfm_poll.c, cywfm_frame.c, codec cywfm_sdpcm.c)
 *   iteration 6  firmware commands (cywfm_ctl.c, codec cywfm_bcdc.c):
 *                settings, version and MAC, regulatory blob
 *                (cywfm_fwinit.c)
 *   iteration 7  firmware events: mask, queue, dispatch task, handlers
 *                that log (cywfm_events.c, cywfm_evhandlers.c, codec
 *                cywfm_event.c); a scan by hand (cywfm_scan.c)
 *   iteration 8  data path: transmit queue (cywfm_ifnet.c), data
 *                frames and flow control in the poll thread
 *                (cywfm_datapath.c, codec cywfm_data.c)
 *   iteration 9b net80211: com cywfm0 and its station vap
 *                (cywfm_wlan.c), scans run by the firmware into the
 *                net80211 scan cache (cywfm_scan.c, codec cywfm_wlscan.c)
 *   iteration 10 association run by the firmware, events drive the vap
 *                state (cywfm_assoc.c), WPA keys into the chip
 *                (cywfm_keys.c), codec cywfm_wlkey.c; the handshake runs
 *                in wpa_supplicant
 *
 * The module stays loaded whatever stage fails; hw.cywfm.stage and the
 * console log say how far it got, and hw.cywfm.stop_after ends the
 * sequence after a named stage.  Bring-up and shut-down commands run
 * from the thread that calls cywfmStart() and cywfmStop(), everything
 * in between from the poll thread; one at a time.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <machine/atomic.h>

#include "cywfm_hs.h"
#include "cywfm_recover.h"
#include "cywfm_sdio.h"
#include "cywfm_start.h"
#include "cywfm_var.h"

#define	CYWFM_VERSION		"0.22.18-t95"
#define	CYWFM_STAGE_LEN		32

MALLOC_DEFINE(M_CYWFM, "cywfm", "cywfm driver buffers");

struct cywfmSoftc cywfmSc;

/*
 * The gate of the entry points from outside the bring-up: the
 * lifetime of the locks cywfmInit() creates, under a lock that lives as
 * long as the module image (set up before any SYSINIT of the module
 * that can attach, gone after its sysctls).  Handlers hold it shared
 * while they use the locks; cywfmInit() and cywfmStop() change the
 * state with it held exclusive, so cywfmStop() waits for the handlers
 * inside.  Lock order: cywfmLifeSx, then cywfmMonSx, then sc->pollMtx.
 */
static struct sx cywfmLifeSx;
SX_SYSINIT(cywfmLifeSx, &cywfmLifeSx, "cywfm life");
static enum cywfmLife cywfmLife;	/* under cywfmLifeSx */

/* State exported through sysctl. */
static char	cywfmStage[CYWFM_STAGE_LEN] = "loaded";
static char	cywfmStopAfter[CYWFM_STAGE_LEN] = "";
/* Why the last cywfmStart() ended early; set by cywfmStageDone(). */
static bool	cywfmStageStopAfter;
static bool	cywfmStageCancelled;
static volatile u_int cywfmStageCancelReq;	/* cywfmStageCancel() */
int		cywfmDebug = 0;
u_int		cywfmBusWidth = 4;
u_int		cywfmBusClock = CYWFM_SDIO_DS_CLOCK;

SYSCTL_NODE(_hw, OID_AUTO, cywfm, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
    "Broadcom/Cypress SDIO Wi-Fi driver");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, version, CTLFLAG_RD, CYWFM_VERSION, 0,
    "Driver version");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, stage, CTLFLAG_RD, cywfmStage, 0,
    "Last bring-up stage that completed");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, stop_after, CTLFLAG_RWTUN, cywfmStopAfter,
    sizeof(cywfmStopAfter), "Stop the bring-up after this stage");
SYSCTL_INT(_hw_cywfm, OID_AUTO, debug, CTLFLAG_RWTUN, &cywfmDebug, 0,
    "Log every command");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_width, CTLFLAG_RWTUN, &cywfmBusWidth, 0,
    "Data bus width to switch to: 1 or 4");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_clock, CTLFLAG_RWTUN, &cywfmBusClock, 0,
    "Bus clock in Hz to switch to, at most 25 MHz");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ocr, CTLFLAG_RD, &cywfmSc.ocr, 0,
    "Voltage window reported by the card");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, functions, CTLFLAG_RD, &cywfmSc.numFuncs, 0,
    "Number of SDIO functions");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, vendor, CTLFLAG_RD, &cywfmSc.vendor, 0,
    "SDIO manufacturer ID");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, device, CTLFLAG_RD, &cywfmSc.device, 0,
    "SDIO card ID");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_width_set, CTLFLAG_RD,
    &cywfmSc.busWidth, 0, "Data bus width in use");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_clock_set, CTLFLAG_RD,
    &cywfmSc.busClock, 0, "Bus clock in use, Hz");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, chipid_reg, CTLFLAG_RD, &cywfmSc.chipIdReg,
    0, "Chip ID register of the chip common core");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, chip_id, CTLFLAG_RD, &cywfmSc.chipId, 0,
    "Chip number");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, chip_rev, CTLFLAG_RD, &cywfmSc.chipRev, 0,
    "Chip revision");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, chip_name, CTLFLAG_RD, cywfmSc.chipName,
    sizeof(cywfmSc.chipName), "Chip name from the chip table");

/*
 * Record a completed stage.  Returns false when hw.cywfm.stop_after
 * names it, or when cywfmStageCancel() asked the bring-up to end; either
 * ends the bring-up there.
 */
bool
cywfmStageDone(const char *stage)
{

	strlcpy(cywfmStage, stage, sizeof(cywfmStage));
	if (atomic_load_int(&cywfmStageCancelReq) != 0) {
		printf("cywfm: bring-up cancelled after stage %s (detach)\n",
		    stage);
		cywfmStageCancelled = true;
		return (false);
	}
	if (strcmp(stage, cywfmStopAfter) != 0)
		return (true);
	printf("cywfm: stopping after stage %s (hw.cywfm.stop_after)\n",
	    stage);
	cywfmStageStopAfter = true;
	return (false);
}

/* The last completed stage, hw.cywfm.stage. */
const char *
cywfmStageName(void)
{

	return (cywfmStage);
}

/*
 * From any thread: on, the running bring-up ends at its next completed
 * stage; off before the next cywfmStart().  Bus "sdiob" detach.
 */
void
cywfmStageCancel(bool on)
{

	atomic_store_int(&cywfmStageCancelReq, on ? 1 : 0);
}

/* The gate: see cywfmLifeSx. */
int
cywfmLifeEnter(void)
{
	int error;

	sx_slock(&cywfmLifeSx);
	error = cywfmLifeErrno(cywfmLife);
	if (error != 0)
		sx_sunlock(&cywfmLifeSx);
	return (error);
}

void
cywfmLifeExit(void)
{

	sx_sunlock(&cywfmLifeSx);
}

/* cywfmInit() and cywfmStop(): the next state, after every handler left. */
static void
cywfmLifeChange(enum cywfmLifeEvent ev)
{

	sx_xlock(&cywfmLifeSx);
	if (!cywfmLifeNext(&cywfmLife, ev))
		printf("cywfm: lifetime event %d in state %d ignored\n",
		    (int)ev, (int)cywfmLife);
	sx_xunlock(&cywfmLifeSx);
}

void
cywfmDelayMs(int ms)
{

	pause("cywfm", MAX(1, (ms * hz + 999) / 1000));
}

/*
 * Chip bring-up; each completed step updates hw.cywfm.stage.  Returns
 * true when every chip stage completed and the sequence goes on.
 */
static bool
cywfmBringUp(struct cywfmSoftc *sc)
{

	cywfmBoardDetect(sc);
	if (!sc->bus->up(sc))
		return (false);

	/* Iteration 2. */
	if (cywfmFunc1Enable(sc) != 0 || !cywfmStageDone("func1"))
		return (false);
	/* A chip that kept its power may sleep after an earlier firmware. */
	if (sc->bus->warm && cywfmKeepSdioOn(sc) != 0)
		return (false);
	if (cywfmAlpClock(sc) != 0 || !cywfmStageDone("alp"))
		return (false);
	if (cywfmReadChipId(sc) != 0 || !cywfmStageDone("chipid"))
		return (false);
	/* High speed when hw.cywfm.bus_hs or the board profile asks. */
	if (!cywfmHsUp(sc))
		return (false);

	/* Iteration 3. */
	if (cywfmCoresScan(sc) != 0 || !cywfmStageDone("cores"))
		return (false);
	if (sc->bus->warm || sc->warmChip)
		cywfmChipStateLog(sc, "at load");
	if (cywfmCpuHalt(sc) != 0 || !cywfmStageDone("halted"))
		return (false);
	if (cywfmRamSize(sc) != 0)
		return (false);
	return (cywfmStageDone("ram"));
}

/*
 * Iteration 4b: download the firmware and start it.  Returns true when
 * function 2 is ready.
 */
static bool
cywfmFirmwareRun(struct cywfmSoftc *sc)
{

	if (cywfmFwDownload(sc) != 0 || !cywfmStageDone("download"))
		return (false);
	if (cywfmCpuStart(sc) != 0 || !cywfmStageDone("started"))
		return (false);
	if (cywfmHtClock(sc) != 0 || !cywfmStageDone("ht"))
		return (false);
	return (cywfmFunc2Enable(sc) == 0 && cywfmStageDone("func2"));
}

/*
 * Iterations 6 to 9b: the first firmware commands, through the poll
 * thread, then the net80211 com.  Each completed step updates
 * hw.cywfm.stage.
 */
static bool
cywfmFirmwareTalk(struct cywfmSoftc *sc)
{

	if (cywfmFwSettings(sc) != 0 || !cywfmStageDone("settings"))
		return (false);
	if (cywfmFwIdentify(sc) != 0 || !cywfmStageDone("version"))
		return (false);
	if (cywfmClmLoad(sc) != 0 || !cywfmStageDone("clm"))
		return (false);
	if (cywfmEventMask(sc, false) != 0 || !cywfmStageDone("events"))
		return (false);
	if (cywfmWlAttach(sc) != 0)
		return (false);
	/* Join diagnostic, off by default: start settings of others. */
	if (cywfmJoinDiagInit(sc))
		cywfmAssocInfraDone();
	(void)cywfmStageDone("net80211");
	return (true);
}

/*
 * The per-load state outside the softc: what the file statics hold
 * (log budgets, latches, values read from the chip, counters).
 */
static void
cywfmStaticsReset(void)
{

	cywfmCtlReset();
	cywfmEvReset();
	cywfmEvHandlersReset();
	cywfmDataReset();
	cywfmRxSeqReset();
	cywfmSrReset();
	cywfmWideReset();
	cywfmWideChanReset();
	cywfmHsReset();
	cywfmOflReset();
	cywfmApJoinReset();
	cywfmApStaReset();
	cywfmGlomRxReset();
	cywfmPollReset();
	cywfmFrameReset();
	cywfmSaeReset();
}

/*
 * Module load on "mmcbr", attach on "sdiob", with sc->bus set: the
 * locks and the state cywfmStop() undoes.  No chip traffic.
 *
 * The softc is cleared first, so that a start after a stop begins as
 * one after kldload.  Kept: what the bus layer sets before this call
 * (bus, dev, numFuncs), because nothing in the start sets them again.
 * The locks are not in the way: cywfmStop() destroyed them, and they
 * are created again below.  The sysctl nodes of the card values (ocr,
 * vendor, chip_id, ...) point into the softc and read 0 until the start
 * fills them, as after kldload.  hw.cywfm.* values that the user sets
 * live in file statics, not in the softc, and stay.
 */
void
cywfmInit(struct cywfmSoftc *sc)
{
	const struct cywfmBusOps *bus;
	device_t dev;
	u_int numFuncs;

	bus = sc->bus;
	dev = sc->dev;
	numFuncs = sc->numFuncs;
	memset(sc, 0, sizeof(*sc));
	sc->bus = bus;
	sc->dev = dev;
	sc->numFuncs = numFuncs;
	cywfmStaticsReset();
	mtx_init(&sc->reqMtx, "cywfm req", NULL, MTX_DEF);
	mtx_init(&sc->pollMtx, "cywfm poll", NULL, MTX_DEF);
	mtx_init(&sc->evMtx, "cywfm ev", NULL, MTX_DEF);
	mtx_init(&sc->txMtx, "cywfm tx", NULL, MTX_DEF);
	cywfmIfInit(sc);
	cywfmEapolInit(sc);
	cywfmMonInit();
	cywfmLifeChange(CYWFM_LIFE_INIT);	/* the handlers may come in */
	printf("cywfm: version %s, bus %s\n", CYWFM_VERSION, sc->bus->name);
}

/*
 * After cywfmInit(): the whole bring-up as far as it gets, from the
 * module load on "mmcbr", from the start thread on "sdiob".  The module
 * stays loaded whatever stage fails; the result says how it ended.
 */
enum cywfmStartState
cywfmStart(struct cywfmSoftc *sc)
{
	enum cywfmStartState outcome;
	bool complete, done;

	cywfmStageStopAfter = false;
	cywfmStageCancelled = false;
	cywfmRecoverStartBegin();
	complete = false;
	cywfmDiagResetStatus();
	if (cold) {
		printf("cywfm: loaded at boot, bring-up skipped; "
		    "load with kldload\n");
		return (CYWFM_START_FAILED);
	}
	if (sc->bus->load != NULL)
		sc->bus->load(sc);
	cywfmBusHold(sc, true);
	done = cywfmBringUp(sc);
	cywfmBusHold(sc, false);
	/*
	 * The files are read from the SD card, so only after the hold has
	 * let the card's controller go; the download is chip traffic again
	 * and runs under the hold.
	 */
	if (done && cywfmFirmwareLoad(sc) == 0 && cywfmStageDone("firmware")) {
		cywfmBusHold(sc, true);
		done = cywfmFirmwareRun(sc);
		cywfmBusHold(sc, false);
		if (done && cywfmEvStart(sc) == 0 && cywfmPollStart(sc) == 0 &&
		    cywfmStageDone("poll"))
			complete = cywfmFirmwareTalk(sc);
	}
	printf("cywfm: stage %s\n", cywfmStage);
	outcome = cywfmStartOutcome(complete, cywfmStageStopAfter,
	    cywfmStageCancelled);
	/*
	 * The recovery acts only on a load that reached net80211, with its
	 * poll thread alive: a fault noted on the way ended the thread, so
	 * the start counts as failed (and stop mirrors it as after any).
	 */
	if (outcome == CYWFM_START_DONE && !cywfmRecoverArm(true)) {
		printf("cywfm: a fault ended the poll thread during the "
		    "start; see hw.cywfm.fault\n");
		outcome = CYWFM_START_FAILED;
	}
	return (outcome);
}

/*
 * Module unload or detach: undo cywfmStart() and cywfmInit() in reverse
 * order; also right after cywfmInit() alone.  EBUSY
 * when a request is still in the controller: the caller must stay
 * loaded, the completion would run code that is gone.  From the start
 * the gate refuses the handlers (ENXIO), after waiting for those inside;
 * it stays shut after an EBUSY, for the retry.
 */
int
cywfmStop(struct cywfmSoftc *sc)
{
	int error;

	/* First, so that no fault starts a recovery inside the stop. */
	cywfmRecoverArm(false);
	cywfmLifeChange(CYWFM_LIFE_STOP);
	/*
	 * Events first, so that no handler reaches net80211 any more;
	 * net80211 next, while the poll thread still carries the commands
	 * its detach sends; the poll thread last.  Before all of them the
	 * monitor probe sends SET_MONITOR 0 if it is armed.
	 */
	cywfmMonStop(sc);
	cywfmEvStop(sc);
	cywfmWlDetach(sc);
	/* No event and no request reaches the state now; no command. */
	cywfmSaeStop();
	cywfmPollStop(sc);
	if (cywfmRequestStuck(sc)) {
		error = EBUSY;
	} else {
		cywfmBusHold(sc, true);
		error = sc->bus->down(sc);
		cywfmBusHold(sc, false);
	}
	if (error != 0) {
		printf("cywfm: a request is still in the controller, not "
		    "unloading\n");
		return (EBUSY);
	}
	cywfmFirmwareRelease(sc);
	if (sc->bus->unload != NULL)
		sc->bus->unload(sc);
	mtx_destroy(&sc->txMtx);
	mtx_destroy(&sc->evMtx);
	mtx_destroy(&sc->pollMtx);
	mtx_destroy(&sc->reqMtx);
	cywfmLifeChange(CYWFM_LIFE_GONE);
	strlcpy(cywfmStage, "loaded", sizeof(cywfmStage));
	return (0);
}

MODULE_VERSION(cywfm, 1);
MODULE_DEPEND(cywfm, wlan, 1, 1, 1);
/*
 * net80211 of 15.1 does not load cipher modules on demand:
 * ieee80211_load_module() only prints a line
 * (net80211/ieee80211_freebsd.c:1084-1088).
 */
MODULE_DEPEND(cywfm, wlan_ccmp, 1, 1, 1);
MODULE_DEPEND(cywfm, wlan_tkip, 1, 1, 1);
MODULE_DEPEND(cywfm, wlan_wep, 1, 1, 1);	/* static WEP keys */
