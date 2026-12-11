/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": WL_ON on the Raspberry Pi 5, GIO pin 28 of
 * the SoC, which the boot firmware raises once and the OS otherwise
 * never sees (docs/pi5-wlon-design.md).  Compiled, not run.
 *
 * hw.cywfm.pi5_wl_on, read once per load in the stage before "powered":
 *
 *   0  nothing: no mapping, no read, no wait (the default).
 *   1  check: the guards, then one read of the data and direction words
 *      of GIO bank 0, logged; nothing is written.
 *   2  power-cycle the chip: the same, then the line low, 100 ms, high,
 *      250 ms; the chip then counts as a cold one.
 *
 * Guards (cywfm_wlonrule.c), each failure logged once with its reason,
 * after which the module does exactly what it does with 0: the board
 * profile has the line, the board was found by SMBIOS and not by
 * hw.cywfm.board, its product name matches, the boot firmware is on
 * the list (worproject v0.3), the SKU is a Pi 5 Model B revision code,
 * no GPIO driver without the WL_ON pin is attached, and, on the own
 * route, the range of bank 0 can be reserved in nexus's memory manager
 * and the line is an output driven high.
 *
 * Route: when an attached gpio(4) controller names the board's WL_ON
 * pin "WL_ON", the line is driven through it (cywfm_giogpio.c), with no
 * mapping of ours.  Otherwise, and on every kernel without such a
 * controller, the own mapping below does the work.
 *
 * On the own route the range is held only while the stage runs: a
 * child of nexus0 that no driver attaches to (and that is disabled, so
 * none probes it) owns it, and both are gone when the stage ends.  The
 * line is left high, as the firmware had it, so unload changes nothing
 * here.
 *
 * Each write is a read-modify-write of the bank's data word inside
 * spinlock_enter() (interrupts off on this CPU): read, store the word
 * with one bit changed, read back.  If anything but the line's bit
 * differs, the module writes once more only to put the line high again
 * if it is low, logs both words and stops the bring-up.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/rman.h>
#include <sys/sysctl.h>

#include <machine/bus.h>
#include <machine/resource.h>

#include "cywfm_var.h"
#include "cywfm_wlonrule.h"

#define	CYWFM_GIO_CHILD	"cywfm_gio"

struct cywfmGio {
	device_t	child;		/* of nexus0, owns the range */
	struct resource	*res;
	int		rid;
	int		pin;
};

static int	cywfmPi5WlOn = CYWFM_GIO_MODE_OFF;
static char	cywfmGioStateText[CYWFM_GIO_TEXT_LEN] = "off";

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, pi5_wl_on, CTLFLAG_RWTUN, &cywfmPi5WlOn, 0,
    "Pi 5: WL_ON on GIO 28 at load: 0 off, 1 check only, 2 power-cycle "
    "the chip (compiled, not run)");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, pi5_wl_on_state, CTLFLAG_RD,
    cywfmGioStateText, 0, "What hw.cywfm.pi5_wl_on did at this load");

void
cywfmGioSetState(enum cywfmGioState state, enum cywfmGioGuard guard,
    uint32_t word1, uint32_t word2)
{

	cywfmGioText(cywfmGioStateText, sizeof(cywfmGioStateText), state,
	    guard, word1, word2);
}

/* A guard failed: one log line, and the module goes on as with 0. */
void
cywfmGioNotUsed(enum cywfmGioGuard guard, const char *detail)
{

	printf("cywfm: WL_ON on GIO: not used: %s%s\n",
	    cywfmGioGuardText(guard), detail);
	cywfmGioSetState(CYWFM_GIO_STATE_NOT_USED, guard, 0, 0);
}

/* Guards 0-4; on a failure the SMBIOS strings go into the log line. */
static bool
cywfmGioGuardsHold(struct cywfmSoftc *sc, bool managePins,
    enum cywfmGioRoute *route)
{
	const struct cywfmBoard *board = sc->boardInfo;
	struct cywfmGioFacts f;
	enum cywfmGioGuard guard;
	char *override, *product, *vendor, *version, *sku;
	char detail[CYWFM_GIO_TEXT_LEN + 48];

	override = kern_getenv("hw.cywfm.board");
	product = kern_getenv("smbios.system.product");
	vendor = kern_getenv("smbios.bios.vendor");
	version = kern_getenv("smbios.bios.version");
	sku = kern_getenv("smbios.system.sku");
	memset(&f, 0, sizeof(f));
	f.managePins = managePins;
	f.boardHasGio = board->gioBase != 0;
	f.boardProduct = board->product;
	f.boardOverride = override != NULL && override[0] != '\0';
	f.product = product;
	f.biosVendor = vendor;
	f.biosVersion = version;
	f.sku = sku;
	cywfmGioGpioScan(board, &f.gpioAttached, &f.gpioWlOn);
	guard = cywfmGioGuardCheck(&f);
	if (guard != CYWFM_GIO_GUARD_OK) {
		snprintf(detail, sizeof(detail), " (product \"%s\", firmware "
		    "\"%s\" \"%s\", SKU \"%s\")", product != NULL ? product :
		    "", vendor != NULL ? vendor : "",
		    version != NULL ? version : "", sku != NULL ? sku : "");
		cywfmGioNotUsed(guard, detail);
	}
	*route = cywfmGioRouteOf(&f);
	freeenv(sku);
	freeenv(version);
	freeenv(vendor);
	freeenv(product);
	freeenv(override);
	return (guard == CYWFM_GIO_GUARD_OK);
}

/*
 * Reserve bank 0 in nexus's memory manager for a child of nexus0 and
 * map it.  Fails when another device owns any part of the range.
 */
static int
cywfmGioReserve(struct cywfmGio *g, uint64_t base)
{
	devclass_t dc;
	device_t nexus;

	g->child = NULL;
	g->res = NULL;
	g->rid = 0;
	bus_topo_lock();
	dc = devclass_find("nexus");
	nexus = (dc != NULL) ? devclass_get_device(dc, 0) : NULL;
	if (nexus != NULL)
		g->child = BUS_ADD_CHILD(nexus, 0, CYWFM_GIO_CHILD, -1);
	if (g->child != NULL) {
		device_quiet(g->child);
		device_disable(g->child);
	}
	bus_topo_unlock();
	if (g->child == NULL)
		return (ENXIO);
	g->res = bus_alloc_resource(g->child, SYS_RES_MEMORY, &g->rid, base,
	    base + CYWFM_GIO_BANK_SIZE - 1, CYWFM_GIO_BANK_SIZE, RF_ACTIVE);
	return (g->res != NULL ? 0 : EBUSY);
}

/* Unmap, give the range back and remove the child. */
static void
cywfmGioUnreserve(struct cywfmGio *g)
{

	if (g->res != NULL)
		(void)bus_release_resource(g->child, SYS_RES_MEMORY, g->rid,
		    g->res);
	g->res = NULL;
	if (g->child != NULL) {
		bus_topo_lock();
		(void)device_delete_child(device_get_parent(g->child),
		    g->child);
		bus_topo_unlock();
	}
	g->child = NULL;
}

/*
 * Drive the line, as short as the kernel allows: interrupts off on
 * this CPU from the read to the read-back.  True when the read-back is
 * the read word with only the line's bit changed.
 */
static bool
cywfmGioWrite(struct cywfmGio *g, bool high, uint32_t *before,
    uint32_t *after)
{

	spinlock_enter();
	*before = bus_read_4(g->res, CYWFM_GIO_DATA);
	bus_write_4(g->res, CYWFM_GIO_DATA, cywfmGioWord(*before, g->pin,
	    high));
	*after = bus_read_4(g->res, CYWFM_GIO_DATA);
	spinlock_exit();
	return (cywfmGioWriteOk(*before, *after, g->pin, high));
}

/*
 * A read-back showed another bit changed: log both words, put the line
 * high again if it is low (one more checked write, then none), stop.
 */
static int
cywfmGioFail(struct cywfmGio *g, uint32_t before, uint32_t after)
{
	uint32_t b2, a2;

	printf("cywfm: GIO bank 0 changed outside bit %d: before 0x%08x "
	    "after 0x%08x\n", g->pin, before, after);
	cywfmGioSetState(CYWFM_GIO_STATE_FAILED, CYWFM_GIO_GUARD_OK, before,
	    after);
	if ((after & (1u << g->pin)) == 0) {
		(void)cywfmGioWrite(g, true, &b2, &a2);
		printf("cywfm: WL_ON put back high: before 0x%08x after "
		    "0x%08x; no more writes until the next load\n", b2, a2);
	}
	return (EIO);
}

/* The power cycle on a line that passed every guard. */
static int
cywfmGioCycle(struct cywfmGio *g, uint32_t d0, uint32_t r0)
{
	const struct cywfmWlOnStep *step;
	uint32_t before, after = d0;
	unsigned i;

	for (i = 0; (step = cywfmWlOnStepAt(i)) != NULL; i++) {
		if (!cywfmGioWrite(g, step->high, &before, &after))
			return (cywfmGioFail(g, before, after));
		if (!cywfmGioOutputsKept(d0, r0, after, g->pin))
			return (cywfmGioFail(g, d0, after));
		cywfmDelayMs(step->waitMs);
	}
	printf("cywfm: WL_ON cycled: low %u ms, settle %u ms, data 0x%08x\n",
	    cywfmWlOnStepAt(0)->waitMs, cywfmWlOnStepAt(1)->waitMs, after);
	cywfmGioSetState(CYWFM_GIO_STATE_CYCLED, CYWFM_GIO_GUARD_OK, after, 0);
	return (0);
}

/* Map, read the two words once, check the line, cycle it with 2. */
static int
cywfmGioRun(struct cywfmGio *g, enum cywfmGioMode mode, bool *cycled)
{
	char pwr[32], bt[32], line[32];
	uint32_t d0, r0;

	d0 = bus_read_4(g->res, CYWFM_GIO_DATA);
	r0 = bus_read_4(g->res, CYWFM_GIO_IODIR);
	cywfmGioPinText(line, sizeof(line), d0, r0, g->pin);
	cywfmGioPinText(pwr, sizeof(pwr), d0, r0, CYWFM_GIO_PWR_PIN);
	cywfmGioPinText(bt, sizeof(bt), d0, r0, CYWFM_GIO_BT_PIN);
	printf("cywfm: GIO bank 0: data 0x%08x dir 0x%08x (%s, %s, %s)\n",
	    d0, r0, line, pwr, bt);
	if (!cywfmGioLineAsFirmware(d0, r0, g->pin)) {
		cywfmGioNotUsed(CYWFM_GIO_GUARD_LINE, "");
		return (0);
	}
	if (mode == CYWFM_GIO_MODE_CHECK) {
		printf("cywfm: WL_ON on GIO: checked, nothing written\n");
		cywfmGioSetState(CYWFM_GIO_STATE_CHECKED, CYWFM_GIO_GUARD_OK,
		    d0, r0);
		return (0);
	}
	if (cywfmGioCycle(g, d0, r0) != 0)
		return (EIO);
	*cycled = true;
	return (0);
}

/*
 * The stage before "powered" on a board whose pins stay with the boot
 * firmware.  *stage is true when mode 1 or 2 was asked for: the caller
 * then completes stage "pins" (so that hw.cywfm.stop_after=pins ends
 * the load right after this, whatever the guards said).  *cycled is
 * true when the chip was switched off and on.  A non-zero return stops
 * the bring-up (a read-back showed a change outside the line).  Every
 * other outcome leaves the board as it was.
 */
int
cywfmGioUp(struct cywfmSoftc *sc, bool managePins, bool *stage,
    bool *cycled)
{
	struct cywfmGio g;
	enum cywfmGioRoute route;
	enum cywfmGioMode mode;
	int error;

	*stage = *cycled = false;
	/* The default: no mapping, no read, no wait, no log line. */
	if (cywfmPi5WlOn == CYWFM_GIO_MODE_OFF)
		return (0);

	mode = cywfmGioModeParse(cywfmPi5WlOn);
	if (mode == CYWFM_GIO_MODE_BAD) {
		printf("cywfm: hw.cywfm.pi5_wl_on=%d is not 0, 1 or 2: off\n",
		    cywfmPi5WlOn);
		return (0);
	}
	*stage = true;
	if (!cywfmGioGuardsHold(sc, managePins, &route))
		return (0);
	if (route == CYWFM_GIO_ROUTE_GPIO)
		return (cywfmGioGpioRun(sc->boardInfo, mode, cycled));
	g.pin = sc->boardInfo->gioWlOnPin;
	if (cywfmGioReserve(&g, sc->boardInfo->gioBase) != 0) {
		cywfmGioUnreserve(&g);
		cywfmGioNotUsed(CYWFM_GIO_GUARD_RESERVE, "");
		return (0);
	}
	error = cywfmGioRun(&g, mode, cycled);
	cywfmGioUnreserve(&g);
	return (error);
}
