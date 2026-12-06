/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "sdiob": data width and clock of the controller.  dev/sdio
 * has no call for either, and the kernel leaves an SDIO-only card at
 * 1 bit and the identification clock (cam/mmc/mmc_xpt.c; only the
 * memory card driver raises them).  The controller is reached the way
 * that driver reaches it: transfer settings sent through CAM to the
 * card's path, bus:0:0 on the SIM that is the parent of the SDIO
 * bridge.  Nothing here touches the controller driver directly.
 *
 * The read (cywfmSdiobCamGet) ran on the Raspberry Pi 5: 1 bit,
 * 400000 Hz.  The switch (hw.cywfm.sdiob_bus=1) has not run.
 *
 * High speed (cywfm_hsbus.c): the host's capabilities and highest clock
 * come with the current settings (dev/sdhci/sdhci.c:2678-2682); timing
 * and clock go down as MMC_BT and MMC_CLK.  Under MMCCAM the host
 * control high-speed bit follows the timing, not the clock
 * (sdhci.c:2852-2856), and the clock is rounded to the divider
 * (sdhci.c:2778-2779); lines of 15.1.  Compiled on the Pi 5 for a 15.1
 * kernel with options MMCCAM, not run.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>

#include <cam/cam.h>
#include <cam/cam_ccb.h>
#include <cam/cam_xpt.h>

#include <dev/mmc/bridge.h>

#include "cywfm_hs.h"
#include "cywfm_var.h"

#define	CYWFM_CAM_MAX_BUSES	64

/* The card's path: target 0, lun 0 on the SIM of the bridge's parent. */
static int
cywfmSdiobCamPath(device_t sdiobDev, struct cam_path **path)
{
	device_t ctrl = device_get_parent(sdiobDev);
	path_id_t bus;

	for (bus = 0; bus < CYWFM_CAM_MAX_BUSES; bus++) {
		if (xpt_create_path(path, NULL, bus, 0, 0) != CAM_REQ_CMP)
			continue;
		if (xpt_path_sim_device(*path) == ctrl)
			return (0);
		xpt_free_path(*path);
	}
	*path = NULL;
	return (ENXIO);
}

/* One transfer settings request, get or set; errno. */
static int
cywfmSdiobCamSettings(device_t sdiobDev, struct ccb_trans_settings *cts,
    bool set)
{
	struct ccb_trans_settings_mmc mmc = cts->proto_specific.mmc;
	struct cam_path *path;
	int error;

	error = cywfmSdiobCamPath(sdiobDev, &path);
	if (error != 0)
		return (error);
	memset(cts, 0, sizeof(*cts));
	xpt_setup_ccb(&cts->ccb_h, path, CAM_PRIORITY_NORMAL);
	cts->ccb_h.func_code = set ? XPT_SET_TRAN_SETTINGS :
	    XPT_GET_TRAN_SETTINGS;
	cts->ccb_h.flags = CAM_DIR_NONE;
	cts->type = CTS_TYPE_CURRENT_SETTINGS;
	if (set)
		cts->proto_specific.mmc = mmc;
	xpt_action((union ccb *)cts);
	if ((cts->ccb_h.status & CAM_STATUS_MASK) != CAM_REQ_CMP)
		error = EIO;
	xpt_free_path(path);
	return (error);
}

/* Width in bits and clock in Hz as the controller has them now. */
int
cywfmSdiobCamGet(device_t sdiobDev, u_int *width, u_int *clock)
{
	struct ccb_trans_settings cts;
	int error;

	memset(&cts, 0, sizeof(cts));
	error = cywfmSdiobCamSettings(sdiobDev, &cts, false);
	if (error != 0)
		return (error);
	*width = cts.proto_specific.mmc.ios.bus_width == bus_width_4 ? 4 :
	    cts.proto_specific.mmc.ios.bus_width == bus_width_8 ? 8 : 1;
	*clock = cts.proto_specific.mmc.ios.clock;
	return (0);
}

/* Host side of a bus change; the card side is the caller's. */
int
cywfmSdiobCamSet(device_t sdiobDev, u_int width, u_int clock)
{
	struct ccb_trans_settings cts;

	memset(&cts, 0, sizeof(cts));
	cts.proto_specific.mmc.ios.bus_width = width == 4 ? bus_width_4 :
	    bus_width_1;
	cts.proto_specific.mmc.ios.clock = clock;
	cts.proto_specific.mmc.ios_valid = MMC_BW | MMC_CLK;
	return (cywfmSdiobCamSettings(sdiobDev, &cts, true));
}

/* High speed: host capabilities and highest clock (cywfm_hs.h). */
int
cywfmHsHostCaps(struct cywfmSoftc *sc, bool *hostHs, uint32_t *hostMax)
{
	struct ccb_trans_settings cts;
	int error;

	memset(&cts, 0, sizeof(cts));
	error = cywfmSdiobCamSettings(device_get_parent(sc->dev), &cts, false);
	if (error != 0)
		return (error);
	*hostHs = (cts.proto_specific.mmc.host_caps & MMC_CAP_HSPEED) != 0;
	*hostMax = cts.proto_specific.mmc.host_f_max;
	return (0);
}

/* High speed: timing and clock together; *reached: the clock set. */
int
cywfmHsHostSet(struct cywfmSoftc *sc, bool hs, u_int clock, u_int *reached)
{
	struct ccb_trans_settings cts;
	device_t sdiobDev = device_get_parent(sc->dev);
	u_int width;
	int error;

	memset(&cts, 0, sizeof(cts));
	cts.proto_specific.mmc.ios.timing = hs ? bus_timing_hs :
	    bus_timing_normal;
	cts.proto_specific.mmc.ios.clock = clock;
	cts.proto_specific.mmc.ios_valid = MMC_BT | MMC_CLK;
	error = cywfmSdiobCamSettings(sdiobDev, &cts, true);
	if (error == 0)
		error = cywfmSdiobCamGet(sdiobDev, &width, reached);
	return (error);
}
