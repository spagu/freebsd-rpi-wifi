/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "sdiob": kernels built with options MMCCAM, where the
 * kernel has an SDIO bus (dev/sdio).  The kernel powers the slot,
 * identifies the card and creates one device per SDIO function; the
 * module is a driver on function 1 and reaches every function of the
 * card through its parent (sdio_if).  This is the route for boards whose
 * controller the module does not drive itself: the Raspberry Pi 5.
 *
 * What this route cannot do, because sdio_if gives no way:
 *   - switch the chip's power line: the chip keeps its power, and its
 *     state, over an unload and a load (bus operation "warm");
 *   - see the flags of a command's answer: the kernel returns the data
 *     byte only, so a refused command shows as a wrong value later;
 *   - card interrupts: none in dev/sdio, the module polls as elsewhere.
 *
 * The kernel leaves an SDIO-only card at 1 bit and the identification
 * clock.  hw.cywfm.sdiob_bus=1 raises both through CAM
 * (cywfm_sdiob_cam.c); the default leaves the bus as found.
 *
 * Block sizes: the kernel keeps its own copy of each function's block
 * size and picks block or byte mode by it, so sizes are set through
 * sdio_set_block_size() only.  hw.cywfm.sdiob_block=0 keeps every
 * transfer in byte mode by splitting it below the block size.
 *
 * Every sdio_if call sleeps in CAM, and a command that never returns
 * would stall whoever sent it.  So the attach only sets up the softc and
 * returns; the bring-up (cywfmStart()) always runs in a start thread of
 * its own (cywfm_start.h), after a kldload as well as when the
 * kernel attaches the card it found at boot from taskqueue_thread, which
 * has no root file system for the firmware files yet: the thread waits
 * for the root mount first.  hw.cywfm.start shows the thread's state,
 * hw.cywfm.stage its progress.  A bring-up that fails leaves the device
 * attached and idle.  Detach asks the thread to end at its next stage
 * and waits for it at most CYWFM_SDIOB_DETACH_MS; a thread still inside
 * a command after that keeps the module loaded (EBUSY).  A thread
 * inside the firmware file read gets CYWFM_SDIOB_DETACH_FILES_MS from
 * the start of the detach: a kldunload runs the detach with the
 * kernel linker lock held (kern/kern_linker.c, 15.0: asserted at line
 * 695, held through module_unload() at 746), and firmware(9) needs that
 * lock to look for a file it has not registered yet
 * (kern/subr_firmware.c line 354), so that read cannot end before the
 * detach gives up.  Outside a kldunload (devctl detach) the read ends
 * and the wait goes on as before.
 *
 * Run on the Raspberry Pi 5 (docs/boards.md): attach from
 * kldload, stages identified and chipid, detach, with the bring-up still
 * inside the attach.  The stages after chipid are not confirmed on this
 * route.  The start thread on kldload is compiled, not run.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/kthread.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

#include <dev/sdio/sdiob.h>
#include <dev/sdio/sdio_subr.h>

#include "sdio_if.h"

#include "cywfm_chip.h"
#include "cywfm_hs.h"
#include "cywfm_recover.h"
#include "cywfm_sdio.h"
#include "cywfm_start.h"
#include "cywfm_var.h"

#define	CYWFM_SDIO_VENDOR_BROADCOM	0x02d0
#define	CYWFM_SDIOB_FUNCS		3	/* functions 0 to 2 */
#define	CYWFM_SDIOB_SHARED_DRIVER	"sdhci_bcm"
#define	CYWFM_SDIOB_BYTE_GAP		4	/* keeps a piece below a block */
#define	CYWFM_SDIOB_DETACH_MS		60000	/* wait for the start thread */
#define	CYWFM_SDIOB_DETACH_FILES_MS	5000	/* while it reads the files */
#define	CYWFM_SDIOB_DETACH_TICK_MS	100

static int	cywfmSdiobBus = 0;
static int	cywfmSdiobBlock = 1;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, sdiob_bus, CTLFLAG_RWTUN, &cywfmSdiobBus, 0,
    "Bus sdiob: 1 switches width and clock to hw.cywfm.bus_width and "
    "bus_clock through CAM, 0 leaves the bus as the kernel set it");
SYSCTL_INT(_hw_cywfm, OID_AUTO, sdiob_block, CTLFLAG_RWTUN, &cywfmSdiobBlock,
    0, "Bus sdiob: 0 keeps every transfer in byte mode");

/* State of this route; one chip, as in the rest of the module. */
static struct {
	device_t	sdiobDev;	/* parent: the kernel's SDIO bridge */
	struct sdio_func *func[CYWFM_SDIOB_FUNCS];	/* NULL: not known */
	bool		byteOnly[CYWFM_SDIOB_FUNCS];
	bool		busChanged;	/* width and clock are ours to undo */
	u_int		busWidthWas;
	u_int		busClockWas;
	struct mtx	startMtx;	/* starting, startCancel, startText */
	bool		starting;	/* the start thread still runs */
	bool		startCancel;	/* detach wants it to end */
	char		startText[CYWFM_START_TEXT_LEN];
} cywfmSdiob = { .startText = "none" };

SYSCTL_STRING(_hw_cywfm, OID_AUTO, start, CTLFLAG_RD, cywfmSdiob.startText,
    sizeof(cywfmSdiob.startText), "Bus sdiob: state of the bring-up "
    "thread, with the last stage when it ended early");

static int
cywfmSdiobRwDirect(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, uint8_t *data)
{
	int error;

	if (func >= CYWFM_SDIOB_FUNCS || addr > CYWFM_SDIO_MAX_ADDR)
		return (EINVAL);
	if (write)
		error = SDIO_WRITE_DIRECT(cywfmSdiob.sdiobDev, func, addr,
		    *data);
	else
		error = SDIO_READ_DIRECT(cywfmSdiob.sdiobDev, func, addr,
		    data);
	if (cywfmDebug && (!sc->ioQuiet || error != 0))
		printf("cywfm: CMD52 %s fn %u addr %#x data %#x -> error %d\n",
		    write ? "write" : "read", func, addr, *data, error);
	return (error);
}

/*
 * Largest piece of a transfer the kernel takes in one call the way this
 * route wants it.  The kernel uses block mode for whole blocks once a
 * call is at least one block long, and byte mode up to one block
 * otherwise; a function kept in byte mode gets pieces just below a
 * block.  0: the kernel has no block size for the function.
 */
static size_t
cywfmSdiobPiece(uint8_t func)
{
	size_t blockSize;

	if (cywfmSdiob.func[func] == NULL)
		return (0);
	blockSize = cywfmSdiob.func[func]->cur_blksize;
	if (!cywfmSdiobBlock || cywfmSdiob.byteOnly[func])
		return (blockSize > CYWFM_SDIOB_BYTE_GAP ?
		    blockSize - CYWFM_SDIOB_BYTE_GAP : 0);
	return (blockSize != 0 ? CYWFM_XFER_MAX : 0);
}

/*
 * CMD53 through the kernel.  The data passes through the softc buffer,
 * which is aligned and not on a stack.
 */
static int
cywfmSdiobRwExtended(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, bool incrAddr, void *buf, size_t len)
{
	uint8_t *bounce = (uint8_t *)sc->reqBuf;
	size_t done, piece, pieceMax;
	int error;

	if (func >= CYWFM_SDIOB_FUNCS || addr > CYWFM_SDIO_MAX_ADDR ||
	    len == 0 || len > CYWFM_XFER_MAX)
		return (EINVAL);
	pieceMax = cywfmSdiobPiece(func);
	if (pieceMax == 0) {
		printf("cywfm: the kernel has no block size for function "
		    "%u\n", func);
		return (ENXIO);
	}
	if (write)
		memcpy(bounce, buf, len);
	error = 0;
	for (done = 0; done < len && error == 0; done += piece) {
		piece = MIN(len - done, pieceMax);
		if (write)
			error = SDIO_WRITE_EXTENDED(cywfmSdiob.sdiobDev, func,
			    addr, (uint32_t)piece, bounce + done, incrAddr);
		else
			error = SDIO_READ_EXTENDED(cywfmSdiob.sdiobDev, func,
			    addr, (uint32_t)piece, bounce + done, incrAddr);
		if (incrAddr)
			addr += piece;
	}
	if ((cywfmDebug && !sc->ioQuiet) || error != 0)
		printf("cywfm: CMD53 %s fn %u addr %#x len %zu: error %d\n",
		    write ? "write" : "read", func, addr, len, error);
	if (error == 0 && !write)
		memcpy(buf, bounce, len);
	return (error);
}

/*
 * Block size through the kernel, so that its copy and the card agree.
 * Where the kernel refuses (size above the function's maximum, card
 * without block mode), the function stays in byte mode.
 */
static int
cywfmSdiobSetBlockSize(struct cywfmSoftc *sc __unused, uint8_t func,
    uint16_t size)
{
	struct sdio_func *f;
	int error;

	if (func >= CYWFM_SDIOB_FUNCS || cywfmSdiob.func[func] == NULL)
		return (ENXIO);
	f = cywfmSdiob.func[func];
	error = sdio_set_block_size(f, size);
	cywfmSdiob.byteOnly[func] = error != 0;
	if (error != 0)
		printf("cywfm: function %u block size %u refused by the "
		    "kernel (error %d, maximum %u), byte mode with %u\n",
		    func, size, error, f->max_blksize, f->cur_blksize);
	return (f->cur_blksize != 0 ? 0 : ENXIO);
}

/* Width and clock: as found, or raised when hw.cywfm.sdiob_bus says so. */
static int
cywfmSdiobBusSetUp(struct cywfmSoftc *sc)
{
	uint8_t busIf;
	u_int width;
	int error;

	error = cywfmSdiobCamGet(cywfmSdiob.sdiobDev, &sc->busWidth,
	    &sc->busClock);
	if (error != 0) {
		printf("cywfm: bus settings not readable (error %d)\n", error);
		sc->busWidth = sc->busClock = 0;
		return (cywfmSdiobBus ? error : 0);
	}
	printf("cywfm: bus as the kernel left it: %u bit, %u Hz\n",
	    sc->busWidth, sc->busClock);
	if (!cywfmSdiobBus)
		return (0);
	width = cywfmBusWidth == 4 ? 4 : 1;
	cywfmSdiob.busWidthWas = sc->busWidth;
	cywfmSdiob.busClockWas = sc->busClock;
	cywfmSdiob.busChanged = true;
	error = cywfmCardSetWidth(sc, width, &busIf);
	if (error == 0)
		error = cywfmSdiobCamSet(cywfmSdiob.sdiobDev, width,
		    cywfmClockSelect(cywfmBusClock, CYWFM_SDIO_DS_CLOCK,
		    false));
	if (error == 0)
		error = cywfmSdiobCamGet(cywfmSdiob.sdiobDev, &sc->busWidth,
		    &sc->busClock);
	/* One read at the new settings shows that the bus still works. */
	if (error == 0)
		error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_BUS_IF, &busIf);
	if (error != 0)
		printf("cywfm: bus change failed (error %d); "
		    "hw.cywfm.sdiob_bus=0 leaves the bus alone\n", error);
	else
		printf("cywfm: bus %u bit, %u Hz\n", sc->busWidth,
		    sc->busClock);
	sc->busFast = error == 0;	/* ours: high speed may follow */
	return (error);
}

/* The stages below func1: all the kernel's work here but the last. */
static bool
cywfmSdiobUp(struct cywfmSoftc *sc)
{
	struct sdio_func *f1 = cywfmSdiob.func[1];

	sc->vendor = f1->vendor;
	sc->device = f1->device;
	printf("cywfm: %s below %s, vendor %#06x device %#06x, function "
	    "block sizes %u and %u\n", device_get_nameunit(sc->dev),
	    device_get_nameunit(cywfmSdiob.sdiobDev), sc->vendor, sc->device,
	    f1->cur_blksize, cywfmSdiob.func[2]->cur_blksize);
	if (!cywfmStageDone("identified"))
		return (false);
	return (cywfmSdiobBusSetUp(sc) == 0 && cywfmStageDone("bus"));
}

/*
 * Leave the chip quiet: CPU halted (a running firmware would go on
 * without a host), functions and clock request off, bus as found.
 */
static int
cywfmSdiobDown(struct cywfmSoftc *sc)
{
	uint8_t busIf;

	if (sc->cpuOps != NULL && sc->func1Enabled && !sc->cpuHalted)
		(void)cywfmCpuHalt(sc);
	cywfmBackplaneDown(sc);
	cywfmHsDown(sc);
	sc->busFast = false;
	if (cywfmSdiob.busChanged) {
		(void)cywfmCardSetWidth(sc, cywfmSdiob.busWidthWas == 4 ? 4 :
		    1, &busIf);
		(void)cywfmSdiobCamSet(cywfmSdiob.sdiobDev,
		    cywfmSdiob.busWidthWas, cywfmSdiob.busClockWas);
		cywfmSdiob.busChanged = false;
	}
	return (0);
}

/*
 * The controllers of the BCM2711 share an interrupt line, and the
 * status filter that makes polling safe there belongs to the other
 * route (cywfm_irqfix.c).  Refuse on that pair rather than lose writes
 * to the SD card.
 */
static bool
cywfmSdiobPollAllowed(struct cywfmSoftc *sc)
{
	device_t ctrl = device_get_parent(cywfmSdiob.sdiobDev);
	driver_t *driver = ctrl != NULL ? device_get_driver(ctrl) : NULL;

	if (!sc->boardInfo->sharedIrq || driver == NULL ||
	    strcmp(driver->name, CYWFM_SDIOB_SHARED_DRIVER) != 0)
		return (true);
	printf("cywfm: %s shares its interrupt with the SD card's "
	    "controller; polling on this route is not supported there\n",
	    device_get_nameunit(ctrl));
	return (false);
}

/*
 * The NULL entries are features this route does not have; the common
 * code reports each of them instead of acting as if it ran:
 *   cardIntr  hw.cywfm.card_intr=1 logs "bus sdiob has none, polling
 *             only" (cywfm_cardintr.c)
 *   boardTune false: a tunable left at -1 is off here, whatever the
 *             board profile says (cywfmBoardTune()); an explicit 1 acts
 *             as before
 *   rwBlocks  cywfmRwBlocks() returns EOPNOTSUPP; block mode on this
 *             route is the kernel's choice (cywfmSdiobPiece())
 */
const struct cywfmBusOps cywfmSdiobOps = {
	.name = "sdiob",
	.warm = true,
	.boardTune = false,
	.load = NULL,
	.unload = NULL,
	.up = cywfmSdiobUp,
	.down = cywfmSdiobDown,
	.hold = NULL,
	.stuck = NULL,
	.pollAllowed = cywfmSdiobPollAllowed,
	.cardIntr = NULL,
	.setBlockSize = cywfmSdiobSetBlockSize,
	.rwDirect = cywfmSdiobRwDirect,
	.rwExtended = cywfmSdiobRwExtended,
	.rwBlocks = NULL,
};

/* Function 1 of a Broadcom card whose ID the chip table knows. */
static int
cywfmSdiobProbe(device_t dev)
{

	if (sdio_get_vendor(dev) != CYWFM_SDIO_VENDOR_BROADCOM ||
	    sdio_get_funcnum(dev) != 1 ||
	    cywfmChipBySdioDevice(sdio_get_device(dev)) == NULL)
		return (ENXIO);
	device_set_desc(dev, "Broadcom/Cypress SDIO Wi-Fi");
	return (BUS_PROBE_DEFAULT);
}

/* The functions of the card, from the devices next to ours. */
static int
cywfmSdiobFindFuncs(device_t dev)
{
	device_t *children;
	int i, numChildren;
	uint8_t fn;

	memset(cywfmSdiob.func, 0, sizeof(cywfmSdiob.func));
	memset(cywfmSdiob.byteOnly, 0, sizeof(cywfmSdiob.byteOnly));
	if (device_get_children(device_get_parent(dev), &children,
	    &numChildren) != 0)
		return (ENXIO);
	for (i = 0; i < numChildren; i++) {
		if (device_get_ivars(children[i]) == NULL)
			continue;
		fn = sdio_get_funcnum(children[i]);
		if (fn < CYWFM_SDIOB_FUNCS)
			cywfmSdiob.func[fn] = sdio_get_function(children[i]);
	}
	free(children, M_TEMP);
	cywfmSc.numFuncs = numChildren > 0 ? numChildren - 1 : 0;
	return (cywfmSdiob.func[1] != NULL && cywfmSdiob.func[2] != NULL ?
	    0 : ENXIO);
}

/* hw.cywfm.start; startMtx held. */
static void
cywfmSdiobStartState(enum cywfmStartState state)
{

	mtx_assert(&cywfmSdiob.startMtx, MA_OWNED);
	cywfmStartText(cywfmSdiob.startText, sizeof(cywfmSdiob.startText),
	    state, cywfmStageName());
}

/*
 * The bring-up, away from the thread that attached: wait for a root to
 * read the firmware files from, run cywfmStart(), report how it ended.
 * The device stays attached whatever the result.
 */
static void
cywfmSdiobStartThread(void *arg)
{
	struct cywfmSoftc *sc = arg;
	enum cywfmStartState state;
	enum cywfmStartStep step;

	mtx_lock(&cywfmSdiob.startMtx);
	while ((step = cywfmStartNext(cywfmSdiob.startCancel,
	    root_mounted())) == CYWFM_START_STEP_WAIT) {
		cywfmSdiobStartState(CYWFM_START_WAITING);
		(void)msleep(&cywfmSdiob.startCancel, &cywfmSdiob.startMtx, 0,
		    "cywfmrt", hz / 10);
	}
	cywfmSdiobStartState(step == CYWFM_START_STEP_RUN ?
	    CYWFM_START_RUNNING : CYWFM_START_CANCELLED);
	mtx_unlock(&cywfmSdiob.startMtx);
	state = step == CYWFM_START_STEP_RUN ? cywfmStart(sc) :
	    CYWFM_START_CANCELLED;
	mtx_lock(&cywfmSdiob.startMtx);
	cywfmSdiobStartState(state);
	printf("cywfm: start thread: %s\n", cywfmSdiob.startText);
	cywfmSdiob.starting = false;
	wakeup(&cywfmSdiob.starting);
	mtx_unlock(&cywfmSdiob.startMtx);
	kthread_exit();
}

/* Set up the softc and start the bring-up thread; returns at once. */
static int
cywfmSdiobAttach(device_t dev)
{
	struct cywfmSoftc *sc = &cywfmSc;
	int error, wlOn = 0;

	if (sc->dev != NULL) {
		device_printf(dev, "one chip only, %s has it\n",
		    device_get_nameunit(sc->dev));
		return (ENXIO);
	}
	if (cywfmSdiobFindFuncs(dev) != 0) {
		device_printf(dev, "the kernel lists no function 2 on this "
		    "card\n");
		return (ENXIO);
	}
	cywfmSdiob.sdiobDev = device_get_parent(dev);
	cywfmSdiob.busChanged = false;
	sc->dev = dev;
	sc->bus = &cywfmSdiobOps;
	mtx_init(&cywfmSdiob.startMtx, "cywfm start", NULL, MTX_DEF);
	cywfmSdiob.startCancel = false;
	cywfmStageCancel(false);
	cywfmRecoverReset();
	cywfmInit(sc);
	/* WL_ON on the Pi 5's GIO exists on bus mmcbr only (cywfm_gio.c). */
	if (TUNABLE_INT_FETCH("hw.cywfm.pi5_wl_on", &wlOn) != 0 && wlOn != 0)
		printf("cywfm: hw.cywfm.pi5_wl_on=%d: not available on bus "
		    "sdiob, nothing done\n", wlOn);
	cywfmSdiob.starting = true;
	error = kthread_add(cywfmSdiobStartThread, sc, NULL, NULL, 0, 0,
	    "cywfm start");
	if (error == 0)
		return (0);
	device_printf(dev, "no start thread (error %d)\n", error);
	cywfmSdiob.starting = false;
	(void)cywfmStop(sc);	/* after cywfmInit() alone: no chip traffic */
	strlcpy(cywfmSdiob.startText, "none", sizeof(cywfmSdiob.startText));
	mtx_destroy(&cywfmSdiob.startMtx);
	sc->dev = NULL;
	sc->bus = NULL;
	return (error);
}

/*
 * Ask the start thread to end at its next stage and wait for it, then
 * undo the bring-up.  EBUSY while the thread is still inside a command
 * after CYWFM_SDIOB_DETACH_MS: its code must stay loaded.  The request
 * to end stays, so the thread stops at its next stage and a later
 * unload finds it gone.
 */
static int
cywfmSdiobDetach(device_t dev)
{
	struct cywfmSoftc *sc = &cywfmSc;
	enum cywfmDetachStep step;
	u_int waited;
	int error;

	mtx_lock(&cywfmSdiob.startMtx);
	cywfmSdiob.startCancel = true;
	cywfmStageCancel(true);
	wakeup(&cywfmSdiob.startCancel);
	for (waited = 0; (step = cywfmDetachNext(cywfmSdiob.starting,
	    cywfmFirmwareReading(), waited, CYWFM_SDIOB_DETACH_MS,
	    CYWFM_SDIOB_DETACH_FILES_MS)) == CYWFM_DETACH_WAIT;
	    waited += CYWFM_SDIOB_DETACH_TICK_MS)
		(void)msleep(&cywfmSdiob.starting, &cywfmSdiob.startMtx, 0,
		    "cywfmsd", MAX(1, CYWFM_SDIOB_DETACH_TICK_MS * hz / 1000));
	mtx_unlock(&cywfmSdiob.startMtx);
	if (step == CYWFM_DETACH_BUSY_FILES) {
		device_printf(dev, "the start thread is reading the firmware "
		    "files after %u s, which a kldunload's linker lock blocks; "
		    "not detaching; it ends after the read, try again\n",
		    CYWFM_SDIOB_DETACH_FILES_MS / 1000);
		return (EBUSY);
	}
	if (step == CYWFM_DETACH_BUSY) {
		device_printf(dev, "the start thread is still in the stage "
		    "after %s after %u s; not detaching, try again\n",
		    cywfmStageName(), CYWFM_SDIOB_DETACH_MS / 1000);
		return (EBUSY);
	}
	/*
	 * The recovery thread runs cywfmStop() and cywfmStart() itself:
	 * wait for it too, with the same limits.  EBUSY keeps the device
	 * attached; the cancel stays, so the next detach finds it gone.
	 */
	error = cywfmRecoverCancel();
	if (error != 0)
		return (error);
	/* The thread's last instructions, as for the poll thread. */
	pause("cywfmsx", 1);
	error = cywfmStop(sc);
	if (error != 0)
		return (error);
	strlcpy(cywfmSdiob.startText, "none", sizeof(cywfmSdiob.startText));
	mtx_destroy(&cywfmSdiob.startMtx);
	sc->dev = NULL;
	sc->bus = NULL;
	return (0);
}

static device_method_t cywfmSdiobMethods[] = {
	DEVMETHOD(device_probe,		cywfmSdiobProbe),
	DEVMETHOD(device_attach,	cywfmSdiobAttach),
	DEVMETHOD(device_detach,	cywfmSdiobDetach),
	DEVMETHOD_END
};

static driver_t cywfmSdiobDriver = {
	"cywfm",
	cywfmSdiobMethods,
	0
};

DRIVER_MODULE(cywfm, sdiob, cywfmSdiobDriver, NULL, NULL);
MODULE_DEPEND(cywfm, sdiob, 1, 1, 1);
MODULE_DEPEND(cywfm, cam, 1, 1, 1);
