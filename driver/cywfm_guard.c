/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: keep the SD card controller idle while the Wi-Fi controller
 * raises interrupts.
 *
 * Both SDHCI controllers of the BCM2711 (the Arasan used for Wi-Fi and
 * EMMC2 with the SD card) share one interrupt line, so every interrupt
 * of the Arasan also runs the handler of EMMC2.  sdhci_generic_intr()
 * reads the whole status register, including the data bits that
 * bcm2835_sdhci masks from the signal while its DMA engine moves a
 * block, and acts on them.  A data-ready bit consumed that way during a
 * DMA transfer leaves the card request waiting for an interrupt that has
 * already been taken; the request times out after 10 s and the root file
 * system goes with it (docs/hardware.md, Finding 4, run 3 of
 * 2026-11-26).
 *
 * The fix belongs in the kernel.  Until then the module holds the host
 * of every other sdhci_bcm controller while it sends commands: the SD
 * card driver then has no transfer in flight, and an extra run of its
 * interrupt handler finds nothing to do.  Card I/O waits for that time.
 *
 * Off by default since 0.2.3-iter2: the status filter of cywfm_irqfix.c
 * fixes the cause and passed 30 full bring-ups to `identified' without
 * the guard (docs/hardware.md, Finding 4, run I3).  hw.cywfm.card_guard=1
 * brings it back; it also runs whenever the filter is not installed
 * (hw.cywfm.irq_fix=0 or a failed install).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/sysctl.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>

#include "mmcbr_if.h"

#include "cywfm_var.h"

/* Time left for a late interrupt of the Wi-Fi controller. */
#define	CYWFM_GUARD_SETTLE_MS	20

static int	cywfmCardGuard = 0;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, card_guard, CTLFLAG_RWTUN, &cywfmCardGuard,
    0, "Hold the SD card controller while the Wi-Fi controller is used");

/* True for an attached mmc bus on an sdhci_bcm other than the Wi-Fi one. */
static bool
cywfmGuardCandidate(device_t mmcDev)
{
	device_t bridgeDev;
	driver_t *driver;
	const char *nodeName;

	if (mmcDev == NULL || !device_is_attached(mmcDev))
		return (false);
	bridgeDev = device_get_parent(mmcDev);
	driver = device_get_driver(bridgeDev);
	nodeName = ofw_bus_get_name(bridgeDev);
	return (driver != NULL &&
	    strcmp(driver->name, CYWFM_BRIDGE_DRIVER) == 0 &&
	    (nodeName == NULL || strstr(nodeName, CYWFM_FDT_UNIT) == NULL));
}

/*
 * Acquire the host of each such controller.  Waits for the request the
 * SD card driver has in flight to finish.
 */
void
cywfmGuardHold(struct cywfmSoftc *sc)
{
	devclass_t dc;
	device_t mmcDev;
	int unit;

	sc->numGuards = 0;
	/* Without the status filter the guard is the only protection. */
	if (!cywfmCardGuard && cywfmIrqFixIsActive())
		return;
	bus_topo_lock();
	dc = devclass_find("mmc");
	for (unit = 0; dc != NULL && unit < devclass_get_maxunit(dc) &&
	    sc->numGuards < CYWFM_MAX_GUARDS; unit++) {
		mmcDev = devclass_get_device(dc, unit);
		if (cywfmGuardCandidate(mmcDev))
			sc->guardDev[sc->numGuards++] = mmcDev;
	}
	bus_topo_unlock();
	for (unit = 0; unit < sc->numGuards; unit++)
		(void)MMCBR_ACQUIRE_HOST(device_get_parent(sc->guardDev[unit]),
		    sc->guardDev[unit]);
}

/* Give the hosts back once the Wi-Fi controller has gone quiet. */
void
cywfmGuardRelease(struct cywfmSoftc *sc)
{
	int i;

	if (sc->numGuards == 0)
		return;
	cywfmDelayMs(CYWFM_GUARD_SETTLE_MS);
	for (i = sc->numGuards - 1; i >= 0; i--)
		(void)MMCBR_RELEASE_HOST(device_get_parent(sc->guardDev[i]),
		    sc->guardDev[i]);
	sc->numGuards = 0;
}
