/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * sdhcirepro: reproducer for the shared SDHCI interrupt of the BCM2711
 * (Raspberry Pi 4), standalone, for a stock GENERIC kernel.
 *
 * The Arasan controller (sdhci_bcm0, the Wi-Fi slot) and EMMC2
 * (sdhci_bcm1, the SD card) share gic0,s126, so both handlers run on an
 * interrupt of either.  While bcm2835_sdhci moves a block with the
 * platform DMA engine it masks the data transfer bits in
 * SDHCI_SIGNAL_ENABLE only; they keep latching in SDHCI_INT_STATUS, and
 * sdhci_generic_intr() of the SD card slot, run by an interrupt of the
 * Arasan, consumes the event the DMA callback waits for.
 *
 * The module makes the Arasan interrupt: it powers its slot, clocks it at
 * 400 kHz and sends CMD52 reads in a loop.  No card answers (or the Wi-Fi
 * chip answers, whichever is powered): each command ends in a command
 * complete or a command timeout interrupt.  It needs no firmware, does
 * not touch pins or GPIOs and never sends to the SD card slot.  Run a
 * writer that appends to a file on the SD card and calls fsync(1) next to
 * it (writer.sh); on a stock kernel the writer stops within seconds and
 * the machine goes down after the 10 s request timeout.
 *
 * With watch=1 (default) a wrapper around the sdhci_read_4 method of the
 * sdhci_bcm class counts, per controller, the status reads in which the
 * generic handler would see data transfer bits while the slot has them
 * masked (sysctl debug.sdhcirepro.seen_N): each is an event the stock
 * kernel mishandles.  With hide=1 (default) the wrapper also hides those
 * bits, which is the proposed fix, and nothing is lost: the counts are
 * the evidence without a crash.  hide=0 leaves the stock behaviour.
 * watch=0 installs nothing.
 *
 * Tunables (kenv before kldload): debug.sdhcirepro.mmc_unit (0),
 * .watch (1), .hide (1), .seconds (60, 0 = until unload),
 * .burst (32 commands), .pause_ms (10 between bursts).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/kobj.h>
#include <sys/kthread.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/atomic.h>
#include <machine/bus.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcbrvar.h>
#include <dev/mmc/mmcreg.h>
#include <dev/ofw/ofw_bus.h>
#include <dev/sdhci/sdhci.h>

#include "mmcbr_if.h"
#include "sdhci_if.h"

#define	BRIDGE		"sdhci_bcm"
#define	ARASAN_NODE	"7e300000"
#define	DATA_XFER	(SDHCI_INT_DATA_AVAIL | SDHCI_INT_SPACE_AVAIL | \
			    SDHCI_INT_DATA_END)
#define	MAX_UNITS	2

static int	reproUnit, reproWatch = 1, reproHide = 1, reproSeconds = 60;
static int	reproBurst = 32, reproPauseMs = 10;
static u_int	reproCmds, reproErrors, reproSeen[MAX_UNITS], reproHidden;
static volatile int reproStop, reproStuck;
static volatile u_int reproInWrap;
static struct proc *reproProc;
static device_t	reproMmc, reproBridge;
static struct mtx reproMtx;

static kobj_class_t	reproClass;
static kobj_method_t	*reproOrigTable;
static struct kobj_method *reproTable;	/* writable copy, never freed */
static size_t		reproTableLen, reproRead4Idx;
static sdhci_read_4_t	*reproOrigRead4;

static SYSCTL_NODE(_debug, OID_AUTO, sdhcirepro, CTLFLAG_RW | CTLFLAG_MPSAFE,
    0, "shared SDHCI interrupt reproducer");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, mmc_unit, CTLFLAG_RDTUN, &reproUnit,
    0, "mmc bus on the Arasan controller");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, watch, CTLFLAG_RDTUN, &reproWatch,
    0, "count status reads with masked data bits");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, hide, CTLFLAG_RDTUN, &reproHide, 0,
    "also hide them from the generic handler (the fix)");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, seconds, CTLFLAG_RWTUN,
    &reproSeconds, 0, "run time, 0 until unload");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, burst, CTLFLAG_RWTUN, &reproBurst,
    0, "commands per burst");
SYSCTL_INT(_debug_sdhcirepro, OID_AUTO, pause_ms, CTLFLAG_RWTUN,
    &reproPauseMs, 0, "pause between bursts, ms");
SYSCTL_UINT(_debug_sdhcirepro, OID_AUTO, cmds, CTLFLAG_RD, &reproCmds, 0,
    "commands sent");
SYSCTL_UINT(_debug_sdhcirepro, OID_AUTO, errors, CTLFLAG_RD, &reproErrors,
    0, "commands that ended in an error (timeouts expected)");
SYSCTL_UINT(_debug_sdhcirepro, OID_AUTO, seen_0, CTLFLAG_RD, &reproSeen[0],
    0, "sdhci_bcm0: status reads with data bits while masked");
SYSCTL_UINT(_debug_sdhcirepro, OID_AUTO, seen_1, CTLFLAG_RD, &reproSeen[1],
    0, "sdhci_bcm1: status reads with data bits while masked");
SYSCTL_UINT(_debug_sdhcirepro, OID_AUTO, hidden, CTLFLAG_RD, &reproHidden,
    0, "status reads with the bits hidden");

/* sdhci_read_4 of sdhci_bcm: count, and with hide=1 filter, the status. */
static uint32_t
reproRead4(device_t dev, struct sdhci_slot *slot, bus_size_t off)
{
	uint32_t val;
	int unit;

	atomic_add_int(&reproInWrap, 1);
	val = reproOrigRead4(dev, slot, off);
	if (off == SDHCI_INT_STATUS && val != 0xffffffff &&
	    (val & DATA_XFER) != 0 && (slot->intmask & DATA_XFER) == 0) {
		unit = device_get_unit(dev);
		if (unit >= 0 && unit < MAX_UNITS)
			atomic_add_int(&reproSeen[unit], 1);
		if (reproHide) {
			val &= ~DATA_XFER;
			atomic_add_int(&reproHidden, 1);
		}
	}
	atomic_subtract_int(&reproInWrap, 1);
	return (val);
}

static kobj_method_t **
reproCacheSlot(kobj_class_t cls)
{

	return (&cls->ops->cache[sdhci_read_4_desc.id &
	    (KOBJ_CACHE_SIZE - 1)]);
}

/*
 * The method table is const; point the class at a writable copy with the
 * wrapper in it and set the ops cache slot of sdhci_read_4.  Twice: a
 * lookup that missed just before may write the old entry back.
 */
static int
reproWrapInstall(void)
{
	kobj_class_t cls;
	kobj_method_t *m;
	size_t i, n;

	cls = (kobj_class_t)device_get_driver(reproBridge);
	n = 0;
	reproRead4Idx = SIZE_MAX;
	for (m = cls->methods; m->desc != NULL; m++, n++)
		if (m->desc == &sdhci_read_4_desc)
			reproRead4Idx = n;
	if (reproRead4Idx == SIZE_MAX)
		return (ENXIO);
	reproTable = malloc((n + 1) * sizeof(*reproTable), M_DEVBUF,
	    M_WAITOK | M_ZERO);
	for (i = 0; i <= n; i++)
		reproTable[i] = cls->methods[i];
	reproTableLen = n;
	reproOrigTable = cls->methods;
	reproOrigRead4 = (sdhci_read_4_t *)reproTable[reproRead4Idx].func;
	reproTable[reproRead4Idx].func = (kobjop_t)reproRead4;
	atomic_thread_fence_rel();
	cls->methods = reproTable;
	for (i = 0; i < 2; i++) {
		atomic_store_rel_ptr((volatile uintptr_t *)reproCacheSlot(cls),
		    (uintptr_t)&reproTable[reproRead4Idx]);
		pause("sdhcirp", MAX(1, hz / 1000));
	}
	reproClass = cls;
	return (0);
}

static void
reproWrapRemove(void)
{
	kobj_class_t cls = reproClass;
	kobj_method_t *c;
	size_t i;

	if (cls == NULL)
		return;
	cls->methods = reproOrigTable;
	for (i = 0; i < KOBJ_CACHE_SIZE; i++) {
		c = cls->ops->cache[i];
		if (c >= reproTable && c < reproTable + reproTableLen)
			atomic_store_rel_ptr(
			    (volatile uintptr_t *)&cls->ops->cache[i],
			    (uintptr_t)&reproOrigTable[c - reproTable]);
	}
	reproTable[reproRead4Idx].func = (kobjop_t)reproOrigRead4;
	atomic_thread_fence_seq_cst();
	reproClass = NULL;
	pause("sdhcirp", MAX(1, hz / 100));
	while (atomic_load_acq_int(&reproInWrap) != 0)
		pause("sdhcirp", 1);
}

static void
reproDone(struct mmc_request *req)
{

	mtx_lock(&reproMtx);
	req->flags |= MMC_REQ_DONE;
	mtx_unlock(&reproMtx);
	wakeup(req);
}

/* One CMD52 read of CCCR register 0 of function 0. */
static int
reproCmd52(void)
{
	struct mmc_command cmd;
	struct mmc_request req;
	int error;

	memset(&cmd, 0, sizeof(cmd));
	memset(&req, 0, sizeof(req));
	cmd.opcode = SD_IO_RW_DIRECT;
	cmd.flags = MMC_RSP_R5 | MMC_CMD_AC;
	cmd.mrq = &req;
	req.cmd = &cmd;
	req.done = reproDone;
	error = MMCBR_REQUEST(reproBridge, reproMmc, &req);
	if (error != 0)
		return (error);
	mtx_lock(&reproMtx);
	while ((req.flags & MMC_REQ_DONE) == 0 && error != EWOULDBLOCK)
		error = msleep(&req, &reproMtx, 0, "sdhcirq", 15 * hz);
	mtx_unlock(&reproMtx);
	if ((req.flags & MMC_REQ_DONE) == 0)
		return (EWOULDBLOCK);	/* request on the stack: never return */
	return (cmd.error == MMC_ERR_NONE ? 0 : EIO);
}

static void
reproPower(bool on)
{
	device_t dev = reproMmc;

	if (on) {
		mmcbr_set_vdd(dev, fls(mmcbr_get_host_ocr(dev)) - 1);
		mmcbr_set_bus_mode(dev, pushpull);
		mmcbr_set_chip_select(dev, cs_dontcare);
		mmcbr_set_bus_width(dev, bus_width_1);
		mmcbr_set_power_mode(dev, power_up);
		mmcbr_update_ios(dev);
		pause("sdhcirp", MAX(1, hz / 100));
		mmcbr_set_power_mode(dev, power_on);
		mmcbr_set_clock(dev, 400000);
	} else {
		mmcbr_set_clock(dev, 0);
		mmcbr_set_power_mode(dev, power_off);
		mmcbr_set_vdd(dev, 0);
	}
	mmcbr_update_ios(dev);
}

static void
reproThread(void *arg __unused)
{
	int b, end, error;

	end = ticks + reproSeconds * hz;
	printf("sdhcirepro: sending CMD52 to %s, %d s, watch %d hide %d\n",
	    device_get_nameunit(reproBridge), reproSeconds, reproWatch,
	    reproHide);
	while (!reproStop && (reproSeconds == 0 || ticks - end < 0)) {
		for (b = 0; b < reproBurst && !reproStop; b++) {
			error = reproCmd52();
			atomic_add_int(&reproCmds, 1);
			if (error == EWOULDBLOCK) {
				printf("sdhcirepro: request never completed, "
				    "thread parked, unload refused\n");
				reproStuck = 1;
				for (;;)
					pause("sdhcipk", hz);
			}
			if (error != 0)
				atomic_add_int(&reproErrors, 1);
		}
		pause("sdhcirp", MAX(1, reproPauseMs * hz / 1000));
	}
	printf("sdhcirepro: done, %u commands, seen %u/%u, hidden %u\n",
	    reproCmds, reproSeen[0], reproSeen[1], reproHidden);
	mtx_lock(&reproMtx);
	reproProc = NULL;
	wakeup(&reproProc);
	mtx_unlock(&reproMtx);
	kproc_exit(0);
}

/* The idle mmc bus on the Arasan controller; never the SD card slot. */
static int
reproFindHost(void)
{
	devclass_t dc;
	device_t mmc, bridge, *kids;
	const char *node;
	int error, nkids;

	error = ENXIO;
	bus_topo_lock();
	dc = devclass_find("mmc");
	mmc = dc != NULL ? devclass_get_device(dc, reproUnit) : NULL;
	if (mmc == NULL || !device_is_attached(mmc))
		goto out;
	bridge = device_get_parent(mmc);
	node = ofw_bus_get_name(bridge);
	if (strcmp(device_get_driver(bridge)->name, BRIDGE) != 0 ||
	    node == NULL || strstr(node, ARASAN_NODE) == NULL)
		goto out;
	nkids = 0;
	if (device_get_children(mmc, &kids, &nkids) == 0)
		free(kids, M_TEMP);
	if (nkids != 0) {
		error = EBUSY;
		goto out;
	}
	reproMmc = mmc;
	reproBridge = bridge;
	error = 0;
out:
	bus_topo_unlock();
	if (error != 0)
		printf("sdhcirepro: mmc%d is not an idle bus on the Arasan "
		    "controller\n", reproUnit);
	return (error);
}

static int
reproLoad(void)
{
	int error;

	if ((error = reproFindHost()) != 0)
		return (error);
	if (reproWatch && (error = reproWrapInstall()) != 0)
		return (error);
	if (MMCBR_ACQUIRE_HOST(reproBridge, reproMmc) != 0) {
		reproWrapRemove();
		return (EBUSY);
	}
	reproPower(true);
	reproStop = 0;
	error = kproc_create(reproThread, NULL, &reproProc, 0, 0, "sdhcirepro");
	if (error != 0) {
		reproPower(false);
		(void)MMCBR_RELEASE_HOST(reproBridge, reproMmc);
		reproWrapRemove();
	}
	return (error);
}

static void
reproUnload(void)
{

	mtx_lock(&reproMtx);
	reproStop = 1;
	while (reproProc != NULL)
		msleep(&reproProc, &reproMtx, 0, "sdhcist", hz);
	mtx_unlock(&reproMtx);
	reproPower(false);
	(void)MMCBR_RELEASE_HOST(reproBridge, reproMmc);
	reproWrapRemove();
	printf("sdhcirepro: unloaded, seen %u/%u, hidden %u\n", reproSeen[0],
	    reproSeen[1], reproHidden);
}

static int
reproModevent(module_t mod __unused, int what, void *arg __unused)
{
	int error;

	switch (what) {
	case MOD_LOAD:
		mtx_init(&reproMtx, "sdhcirepro", NULL, MTX_DEF);
		error = reproLoad();
		if (error != 0)
			mtx_destroy(&reproMtx);
		return (error);
	case MOD_UNLOAD:
		/* A request that never came back still points at our stack. */
		if (reproStuck)
			return (EBUSY);
		reproUnload();
		mtx_destroy(&reproMtx);
		return (0);
	default:
		return (EOPNOTSUPP);
	}
}

static moduledata_t reproMod = { "sdhcirepro", reproModevent, NULL };
DECLARE_MODULE(sdhcirepro, reproMod, SI_SUB_DRIVERS, SI_ORDER_ANY);
MODULE_VERSION(sdhcirepro, 1);
