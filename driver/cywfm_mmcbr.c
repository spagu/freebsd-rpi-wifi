/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": the classic MMC stack (device mmc, as in GENERIC).
 * That stack has no SDIO layer, so the module carries its own: it finds
 * the idle mmc bus on the Wi-Fi controller, sends commands through the
 * controller's bridge interface (cywfm_host.c, cywfm_io.c), routes the
 * pins and powers the chip (cywfm_pins.c, cywfm_wlon.c) and identifies
 * the card (cywfm_card.c).  Where the controller shares its interrupt
 * with the SD card's, cywfm_irqfix.c and cywfm_guard.c keep the two
 * apart.
 *
 * This file holds the module events of this route and its bus
 * operations: the stages host to bus and their undoing.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "mmcbr_if.h"

#include "cywfm_recover.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

int		cywfmMmcUnit = -1;
static int	cywfmManagePins = 1;
static int	cywfmKeepPower = 0;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, mmc_unit, CTLFLAG_RDTUN, &cywfmMmcUnit, 0,
    "Unit of the mmc bus on the Wi-Fi controller, -1: found by its "
    "device tree node");
SYSCTL_INT(_hw_cywfm, OID_AUTO, manage_pins, CTLFLAG_RWTUN, &cywfmManagePins,
    0, "Route the controller pins and cycle WL_ON at load");
SYSCTL_INT(_hw_cywfm, OID_AUTO, keep_power, CTLFLAG_RWTUN, &cywfmKeepPower, 0,
    "Diagnostic: leave the slot powered at unload");

static void
cywfmMmcbrLoad(struct cywfmSoftc *sc __unused)
{

	cywfmIrqFixInstall();
}

static void
cywfmMmcbrUnload(struct cywfmSoftc *sc __unused)
{

	cywfmIrqFixRemove();
}

static void
cywfmMmcbrHold(struct cywfmSoftc *sc, bool on)
{

	if (on)
		cywfmGuardHold(sc);
	else
		cywfmGuardRelease(sc);
}

/* Polling only with the status filter where the interrupt is shared. */
static bool
cywfmMmcbrPollAllowed(struct cywfmSoftc *sc)
{

	if (!sc->boardInfo->sharedIrq || cywfmIrqFixIsActive())
		return (true);
	printf("cywfm: polling needs the interrupt status filter "
	    "(hw.cywfm.irq_fix=1)\n");
	return (false);
}

/* Stages host to bus; true when all of them completed. */
static bool
cywfmMmcbrUp(struct cywfmSoftc *sc)
{
	uint8_t reset;
	bool managePins = cywfmManagePins && !sc->boardInfo->fwPins;
	bool cycled = false, gioStage = false;

	if (sc->boardInfo->sdiobOnly) {
		printf("cywfm: %s: this build is for the classic MMC stack; "
		    "the board needs a kernel with options MMCCAM and a "
		    "module built with CYWFM_BUS=sdiob (docs/pi5.md)\n",
		    sc->boardInfo->name);
		return (false);
	}
	if (cywfmFindHost(sc) != 0)
		return (false);
	if (MMCBR_ACQUIRE_HOST(sc->bridgeDev, sc->mmcDev) != 0) {
		printf("cywfm: cannot acquire the host\n");
		return (false);
	}
	sc->hostHeld = true;
	if (!cywfmStageDone("host"))
		return (false);

	if (managePins) {
		if (cywfmPinsSetUp(sc) != 0 || !cywfmStageDone("pins"))
			return (false);
	} else {
		/*
		 * Pi 5 with hw.cywfm.pi5_wl_on (cywfm_gio.c); at 0, the
		 * default, it returns at once and nothing changes.
		 */
		if (cywfmGioUp(sc, cywfmManagePins != 0, &gioStage,
		    &cycled) != 0)
			return (false);
		if (gioStage && !cywfmStageDone("pins"))
			return (false);
	}

	sc->warmChip = !managePins && !cycled;
	cywfmPowerUp(sc);
	sc->busWidth = 1;
	sc->busClock = mmcbr_get_clock(sc->mmcDev);
	if (!cywfmStageDone("powered"))
		return (false);

	/*
	 * Without the WL_ON cycle (hw.cywfm.manage_pins=0, or a board
	 * whose pins and power line stay with the boot firmware) the chip
	 * may still be selected from an earlier load.  Reset its I/O part;
	 * a card in the idle state does not answer, which is fine.
	 */
	if (sc->warmChip) {
		reset = CYWFM_CCCR_IO_ABORT_RES;
		(void)cywfmRwDirect(sc, true, 0, CYWFM_CCCR_IO_ABORT, &reset);
		cywfmDelayMs(10);
	}

	if (cywfmOpCond(sc) != 0 || !cywfmStageDone("cmd5"))
		return (false);
	if (cywfmSelect(sc) != 0 || !cywfmStageDone("selected"))
		return (false);
	if (cywfmIdentify(sc) != 0 || !cywfmStageDone("identified"))
		return (false);
	return (cywfmBusSetUp(sc, cywfmBusWidth, cywfmBusClock) == 0 &&
	    cywfmStageDone("bus"));
}

/*
 * Undo the bring-up in reverse order.  The chip-side steps send
 * commands; if one of them is left in the controller, stop before
 * powering down and report EBUSY so that the module stays loaded.
 */
static int
cywfmMmcbrDown(struct cywfmSoftc *sc)
{

	if (sc->hostHeld) {
		/*
		 * A chip that keeps its power would go on running the
		 * firmware without a host; the next load then gets no
		 * answer to CMD5, and only a restart of the board helps
		 * (Pi 5, 0.17.1-t30).  Halt its CPU, log the chip state
		 * and reset what hw.cywfm.unload_reset says (T45).
		 */
		if ((cywfmKeepPower || !cywfmManagePins ||
		    sc->boardInfo->fwPins) && sc->cpuOps != NULL &&
		    sc->func1Enabled && !sc->cpuHalted &&
		    cywfmCpuHalt(sc) == 0)
			(void)cywfmChipUnloadReset(sc);
		cywfmBackplaneDown(sc);
		cywfmBusRestore(sc);
		if (cywfmHostRequestStuck(sc))
			return (EBUSY);
	}
	if (sc->powered && !cywfmKeepPower)
		cywfmPowerDown(sc);
	cywfmPinsRestore(sc);
	if (sc->hostHeld) {
		MMCBR_RELEASE_HOST(sc->bridgeDev, sc->mmcDev);
		sc->hostHeld = false;
	}
	return (0);
}

const struct cywfmBusOps cywfmMmcbrOps = {
	.name = "mmcbr",
	.warm = false,
	.boardTune = true,
	.load = cywfmMmcbrLoad,
	.unload = cywfmMmcbrUnload,
	.up = cywfmMmcbrUp,
	.down = cywfmMmcbrDown,
	.hold = cywfmMmcbrHold,
	.stuck = cywfmHostRequestStuck,
	.pollAllowed = cywfmMmcbrPollAllowed,
	.cardIntr = cywfmCardHostIntr,
	.setBlockSize = NULL,
	.rwDirect = cywfmMmcbrRwDirect,
	.rwExtended = cywfmMmcbrRwExtended,
	.rwBlocks = cywfmMmcbrRwBlocks,
};

static int
cywfmModEvent(module_t mod __unused, int type, void *data __unused)
{
	struct cywfmSoftc *sc = &cywfmSc;
	int error;

	switch (type) {
	case MOD_LOAD:
		sc->bus = &cywfmMmcbrOps;
		cywfmRecoverReset();
		cywfmInit(sc);
		(void)cywfmStart(sc);
		return (0);
	case MOD_UNLOAD:
		/*
		 * The recovery thread runs cywfmStop() and cywfmStart()
		 * itself: wait for it first (EBUSY keeps the module
		 * loaded, the next unload finds the thread gone).
		 */
		error = cywfmRecoverCancel();
		if (error != 0)
			return (error);
		return (cywfmStop(sc));
	default:
		return (EOPNOTSUPP);
	}
}

static moduledata_t cywfmMod = {
	"cywfm",
	cywfmModEvent,
	NULL
};

DECLARE_MODULE(cywfm, cywfmMod, SI_SUB_DRIVERS, SI_ORDER_ANY);
