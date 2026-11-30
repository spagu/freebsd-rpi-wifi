/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": host side of the high-speed switch (cywfm_hsbus.c)
 * through the bridge ivars, on behalf of the idle mmc bus as in
 * cywfm_host.c.
 *
 * What sdhci(4) does with them in 15.1 GENERIC (no MMCCAM):
 *   - MMC_CAP_HSPEED comes from the controller's capability bit
 *     (dev/sdhci/sdhci.c:974-975); sdhci_bcm sets that bit unless
 *     hw.bcm2835.sdhci.hs=0 (arm/broadcom/bcm2835/bcm2835_sdhci.c:108,
 *     146, 313-314)
 *   - the clock ivar is rounded down to base / (2 * n) on an SDHCI 3.0
 *     controller (sdhci.c:2546-2567); the result is read back
 *   - the host control high-speed bit follows the clock, above 25 MHz,
 *     not the timing ivar, and is never set with
 *     SDHCI_QUIRK_DONT_SET_HISPD_BIT (sdhci.c:1391-1395), which the
 *     Arasan configuration of the Pi 4 and the Zero 2 W carries
 *     (bcm2835_sdhci.c:123-125)
 *   - the timing ivar reaches the controller only through the UHS mode
 *     of host control 2 (sdhci.c:1330-1361), which selects SDR25 for
 *     any clock above 25 MHz
 * The timing is still set, so that a bridge driver that reads it gets
 * the truth.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "mmcbr_if.h"

#include "cywfm_hs.h"
#include "cywfm_var.h"

int
cywfmHsHostCaps(struct cywfmSoftc *sc, bool *hostHs, uint32_t *hostMax)
{

	*hostHs = (mmcbr_get_caps(sc->mmcDev) & MMC_CAP_HSPEED) != 0;
	*hostMax = (uint32_t)mmcbr_get_f_max(sc->mmcDev);
	return (0);
}

/* Timing and clock together, width as it is; *reached: the clock set. */
int
cywfmHsHostSet(struct cywfmSoftc *sc, bool hs, u_int clock, u_int *reached)
{
	device_t dev = sc->mmcDev;
	int error;

	mmcbr_set_timing(dev, hs ? bus_timing_hs : bus_timing_normal);
	mmcbr_set_clock(dev, clock);
	error = mmcbr_update_ios(dev);
	*reached = mmcbr_get_clock(dev);
	return (error);
}
