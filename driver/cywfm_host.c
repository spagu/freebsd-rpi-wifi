/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access to the SDHCI controller of the Wi-Fi chip.
 *
 * The stock classic MMC stack has no SDIO support, so the module drives
 * the controller itself through the bridge interface (mmcbr_if), issuing
 * requests on behalf of the idle "mmc" bus device that sits on it.
 *
 * Locking: sc->reqMtx protects the MMC_REQ_DONE flag of the request in
 * flight and sc->reqPending.  Commands run one at a time, with the host
 * acquired.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/rman.h>

#include <machine/bus.h>
#include <machine/resource.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "mmcbr_if.h"

#include "cywfm_var.h"

#define	CYWFM_REQ_TIMEOUT_S	5

/* Completion callback; may run in the controller's interrupt thread. */
static void
cywfmReqDone(struct mmc_request *req)
{
	struct cywfmSoftc *sc = req->done_data;

	mtx_lock(&sc->reqMtx);
	req->flags |= MMC_REQ_DONE;
	sc->reqPending = false;
	mtx_unlock(&sc->reqMtx);
	wakeup(req);
}

/*
 * True while a request was handed to the controller and never came back.
 * The module must not be unloaded then: the completion would run code
 * that is gone.
 */
bool
cywfmHostRequestStuck(struct cywfmSoftc *sc)
{
	bool stuck;

	mtx_lock(&sc->reqMtx);
	stuck = sc->reqPending;
	mtx_unlock(&sc->reqMtx);
	return (stuck);
}

/*
 * Send one command and wait for it.  data is NULL for a command without
 * a data phase; otherwise it is sc->reqData, prepared by the caller.
 * The controller driver runs its own timeout and normally completes
 * every request; the wait is still bounded so that a lost completion
 * cannot hang the caller.
 */
int
cywfmCommand(struct cywfmSoftc *sc, uint32_t opcode, uint32_t arg,
    uint32_t flags, struct mmc_data *data, uint32_t *resp)
{
	struct mmc_command *cmd = &sc->reqCmd;
	struct mmc_request *req = &sc->req;
	int error;

	if (cywfmHostRequestStuck(sc))
		return (EBUSY);
	memset(cmd, 0, sizeof(*cmd));
	memset(req, 0, sizeof(*req));
	cmd->opcode = opcode;
	cmd->arg = arg;
	cmd->flags = flags;
	cmd->mrq = req;
	cmd->data = data;
	if (data != NULL)
		data->mrq = req;
	req->cmd = cmd;
	req->done = cywfmReqDone;
	req->done_data = sc;

	mtx_lock(&sc->reqMtx);
	sc->reqPending = true;
	mtx_unlock(&sc->reqMtx);
	error = MMCBR_REQUEST(sc->bridgeDev, sc->mmcDev, req);
	mtx_lock(&sc->reqMtx);
	if (error != 0) {
		sc->reqPending = false;
		mtx_unlock(&sc->reqMtx);
		return (error);
	}
	error = 0;
	while ((req->flags & MMC_REQ_DONE) == 0 && error == 0)
		error = msleep(req, &sc->reqMtx, 0, "cywfmrq",
		    CYWFM_REQ_TIMEOUT_S * hz);
	if ((req->flags & MMC_REQ_DONE) == 0) {
		mtx_unlock(&sc->reqMtx);
		printf("cywfm: CMD%u arg %#x never completed\n", opcode, arg);
		return (EBUSY);
	}
	mtx_unlock(&sc->reqMtx);

	if (cywfmDebug && (!sc->ioQuiet || cmd->error != 0))
		printf("cywfm: CMD%u arg %#x len %zu -> error %u resp %#x\n",
		    opcode, arg, data != NULL ? data->len : 0, cmd->error,
		    cmd->resp[0]);
	if (cmd->error == MMC_ERR_TIMEOUT)
		return (ETIMEDOUT);
	if (cmd->error != MMC_ERR_NONE)
		return (EIO);
	if (resp != NULL)
		*resp = cmd->resp[0];
	return (0);
}

/*
 * True when dev is an mmc bus below the controller of the chip: by
 * default the Arasan controller at its device tree node, on a board
 * without a device tree the driver and register address of its profile.
 */
static bool
cywfmHostIsWifi(const struct cywfmBoard *board, device_t mmcDev)
{
	device_t bridgeDev = device_get_parent(mmcDev);
	driver_t *driver = device_get_driver(bridgeDev);
	const char *nodeName;

	if (driver == NULL)
		return (false);
	if (board->hostDriver != NULL)
		return (strcmp(driver->name, board->hostDriver) == 0 &&
		    bus_get_resource_start(bridgeDev, SYS_RES_MEMORY, 0) ==
		    board->hostMemStart);
	if (strcmp(driver->name, CYWFM_BRIDGE_DRIVER) != 0)
		return (false);
	nodeName = ofw_bus_get_name(bridgeDev);
	return (nodeName != NULL && strstr(nodeName, CYWFM_FDT_UNIT) != NULL);
}

/*
 * The mmc bus the module should use: unit hw.cywfm.mmc_unit when that is
 * set, otherwise the one below the controller's device tree node.
 */
static device_t
cywfmHostPick(const struct cywfmBoard *board, devclass_t dc)
{
	device_t dev;
	int unit;

	if (dc == NULL)
		return (NULL);
	if (cywfmMmcUnit >= 0)
		return (devclass_get_device(dc, cywfmMmcUnit));
	for (unit = 0; unit < devclass_get_maxunit(dc); unit++) {
		dev = devclass_get_device(dc, unit);
		if (dev != NULL && device_is_attached(dev) &&
		    cywfmHostIsWifi(board, dev))
			return (dev);
	}
	return (NULL);
}

/*
 * Find the mmc bus of the Wi-Fi controller.  Refuses anything that is
 * not an idle bus below the Arasan controller at 0x7e300000 (node "mmc"
 * or "mmcnr", depending on the boot configuration), so the SD card slot
 * holding the root file system can never be picked.
 *
 * On boards whose boot configuration puts the SD card on that
 * controller (Raspberry Pi Zero 2 W with dtoverlay=mmc) the bus has a
 * card and nothing reaches the chip: the module says so and stops.
 */
int
cywfmFindHost(struct cywfmSoftc *sc)
{
	const struct cywfmBoard *board = sc->boardInfo;
	device_t mmcDev, *children;
	int error, numChildren;

	error = 0;
	bus_topo_lock();
	mmcDev = cywfmHostPick(board, devclass_find("mmc"));
	if (mmcDev == NULL || !device_is_attached(mmcDev)) {
		if (cywfmMmcUnit >= 0)
			printf("cywfm: mmc%d not found\n", cywfmMmcUnit);
		else
			printf("cywfm: no mmc bus on the Wi-Fi controller "
			    "(%s at %s)\n", board->hostDriver != NULL ?
			    board->hostDriver : CYWFM_BRIDGE_DRIVER,
			    board->hostDriver != NULL ? "the board's address" :
			    "node " CYWFM_FDT_UNIT);
		error = ENXIO;
		goto out;
	}
	if (!cywfmHostIsWifi(board, mmcDev)) {
		printf("cywfm: %s is on %s, not the Wi-Fi controller\n",
		    device_get_nameunit(mmcDev),
		    device_get_nameunit(device_get_parent(mmcDev)));
		error = ENXIO;
		goto out;
	}
	numChildren = 0;
	if (device_get_children(mmcDev, &children, &numChildren) == 0)
		free(children, M_TEMP);
	if (numChildren != 0) {
		printf("cywfm: %s has a card attached, refusing\n",
		    device_get_nameunit(mmcDev));
		if (board->hostDriver == NULL)
			printf("cywfm: the Wi-Fi controller runs the SD "
			    "card; if config.txt has dtoverlay=mmc, remove "
			    "it and reboot (docs/boards.md)\n");
		error = EBUSY;
		goto out;
	}
	sc->mmcDev = mmcDev;
	sc->bridgeDev = device_get_parent(mmcDev);
	printf("cywfm: Wi-Fi controller %s, bus %s\n",
	    device_get_nameunit(sc->bridgeDev), device_get_nameunit(mmcDev));
out:
	bus_topo_unlock();
	return (error);
}

/* Power the slot and start the clock at the identification frequency. */
void
cywfmPowerUp(struct cywfmSoftc *sc)
{
	device_t dev = sc->mmcDev;
	uint32_t hostOcr;
	int vdd;

	hostOcr = mmcbr_get_host_ocr(dev);
	for (vdd = MMC_OCR_MAX_VOLTAGE_SHIFT; vdd > MMC_OCR_MIN_VOLTAGE_SHIFT;
	    vdd--)
		if (hostOcr & (1u << vdd))
			break;
	mmcbr_set_vdd(dev, vdd);
	mmcbr_set_bus_mode(dev, pushpull);
	mmcbr_set_chip_select(dev, cs_dontcare);
	mmcbr_set_bus_width(dev, bus_width_1);
	mmcbr_set_power_mode(dev, power_up);
	mmcbr_set_clock(dev, 0);
	mmcbr_update_ios(dev);
	cywfmDelayMs(10);

	mmcbr_set_clock(dev, SD_MMC_CARD_ID_FREQUENCY);
	mmcbr_set_timing(dev, bus_timing_normal);
	mmcbr_set_power_mode(dev, power_on);
	mmcbr_update_ios(dev);
	cywfmDelayMs(10);
	sc->powered = true;
}

void
cywfmPowerDown(struct cywfmSoftc *sc)
{
	device_t dev = sc->mmcDev;

	mmcbr_set_clock(dev, 0);
	mmcbr_set_power_mode(dev, power_off);
	mmcbr_update_ios(dev);
	sc->powered = false;
}

/*
 * Host side of a bus change: data width and clock.  The controller
 * rounds the clock down to what its divider can make; the result is
 * returned.  Timing stays "normal": the card is not switched to high
 * speed.
 */
u_int
cywfmHostSetBus(struct cywfmSoftc *sc, u_int width, u_int clock)
{
	device_t dev = sc->mmcDev;

	mmcbr_set_bus_width(dev, width == 4 ? bus_width_4 : bus_width_1);
	mmcbr_set_clock(dev, clock);
	mmcbr_update_ios(dev);
	return (mmcbr_get_clock(dev));
}
