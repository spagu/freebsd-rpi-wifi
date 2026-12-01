/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: work around the shared interrupt of the two SDHCI controllers
 * from the module, on a stock kernel.
 *
 * sdhci_generic_intr() reads the interrupt status through the
 * sdhci_read_4 method of the bridge driver.  The module gives the
 * sdhci_bcm class a method table in which that method is a wrapper that
 * passes the status through cywfmIrqFilterStatus() (cywfm_irq.c): while
 * the platform DMA owns the data phase of a slot, the data transfer bits
 * are hidden from the generic handler and stay latched for the DMA
 * callback, which reads the register with a direct call that the wrapper
 * does not see.  The class is shared by both controllers, so the SD card
 * slot and the Wi-Fi slot are both covered.
 *
 * The method table of a driver is const (read-only memory), its class
 * and the compiled ops cache are not.  Install: copy the table with the
 * wrapper in it, point the class at the copy and the cache slot of
 * sdhci_read_4 at the wrapper's entry.  Remove: point the class and
 * every cache slot back at the original table, put the original function
 * into the copy and wait for calls still in the wrapper.  The copy is
 * never freed (a few hundred bytes per load), so a lookup that fetched
 * an entry of it just before the switch still finds valid memory and,
 * after the switch, the original function.
 *
 * Counter hw.cywfm.irq_hidden: how many status reads had bits hidden,
 * each one an event that the stock kernel would have mishandled.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/kobj.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/atomic.h>
#include <machine/bus.h>

#include <dev/mmc/bridge.h>
#include <dev/sdhci/sdhci.h>

#include "sdhci_if.h"

#include "cywfm_irq.h"
#include "cywfm_var.h"

CTASSERT(CYWFM_SDHCI_INT_STATUS == SDHCI_INT_STATUS);
CTASSERT(CYWFM_INT_DATA_XFER == (SDHCI_INT_DATA_END |
    SDHCI_INT_SPACE_AVAIL | SDHCI_INT_DATA_AVAIL));

/* Time for callers that fetched a method just before the switch. */
#define	CYWFM_IRQ_DRAIN_MS	10

static int		cywfmIrqFix = 1;
static int		cywfmIrqFixActive;
static u_int		cywfmIrqHidden;
static volatile u_int	cywfmIrqInFlight;

static kobj_class_t	cywfmIrqClass;		/* sdhci_bcm, while patched */
static kobj_method_t	*cywfmIrqOrigTable;
static struct kobj_method *cywfmIrqTable;	/* writable copy, never freed */
static size_t		cywfmIrqTableLen;	/* entries before the end mark */
static size_t		cywfmIrqRead4Idx;
static sdhci_read_4_t	*cywfmIrqOrigRead4;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, irq_fix, CTLFLAG_RWTUN, &cywfmIrqFix, 0,
    "Filter the SDHCI status for the shared interrupt (read at load)");
SYSCTL_INT(_hw_cywfm, OID_AUTO, irq_fix_active, CTLFLAG_RD,
    &cywfmIrqFixActive, 0, "Status filter installed in sdhci_bcm");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, irq_hidden, CTLFLAG_RD, &cywfmIrqHidden, 0,
    "Status reads with data bits hidden from the generic handler");

/* sdhci_read_4 of sdhci_bcm with the status filter. */
static uint32_t
cywfmIrqRead4(device_t dev, struct sdhci_slot *slot, bus_size_t off)
{
	uint32_t val, shown;

	atomic_add_int(&cywfmIrqInFlight, 1);
	val = cywfmIrqOrigRead4(dev, slot, off);
	if (off == SDHCI_INT_STATUS) {
		shown = cywfmIrqFilterStatus(val, slot->intmask);
		if (shown != val)
			atomic_add_int(&cywfmIrqHidden, 1);
		val = cywfmCardHostStatus(dev, slot, shown);	/* T55 */
	}
	atomic_subtract_int(&cywfmIrqInFlight, 1);
	return (val);
}

/* Class of the first attached sdhci_bcm controller, or NULL. */
static kobj_class_t
cywfmIrqBridgeClass(void)
{
	devclass_t dc;
	device_t dev;
	driver_t *driver;
	int unit;

	driver = NULL;
	bus_topo_lock();
	dc = devclass_find(CYWFM_BRIDGE_DRIVER);
	for (unit = 0; dc != NULL && driver == NULL &&
	    unit < devclass_get_maxunit(dc); unit++) {
		dev = devclass_get_device(dc, unit);
		if (dev != NULL && device_is_attached(dev))
			driver = device_get_driver(dev);
	}
	bus_topo_unlock();
	if (driver == NULL || driver->ops == NULL ||
	    strcmp(driver->name, CYWFM_BRIDGE_DRIVER) != 0)
		return (NULL);
	return ((kobj_class_t)driver);
}

/* Cache slot of the ops table that a lookup of desc uses. */
static kobj_method_t **
cywfmIrqCacheSlot(kobj_class_t cls, kobjop_desc_t desc)
{

	return (&cls->ops->cache[desc->id & (KOBJ_CACHE_SIZE - 1)]);
}

/* Install the filter unless hw.cywfm.irq_fix is 0. */
void
cywfmIrqFixInstall(void)
{
	kobj_class_t cls;
	kobj_method_t *m;
	size_t i, n;

	if (!cywfmIrqFix || cywfmIrqClass != NULL)
		return;
	cls = cywfmIrqBridgeClass();
	if (cls == NULL) {
		printf("cywfm: irq fix: no attached %s controller\n",
		    CYWFM_BRIDGE_DRIVER);
		return;
	}
	atomic_store_int(&cywfmIrqHidden, 0);
	n = 0;
	cywfmIrqRead4Idx = SIZE_MAX;
	for (m = cls->methods; m->desc != NULL; m++, n++)
		if (m->desc == &sdhci_read_4_desc)
			cywfmIrqRead4Idx = n;
	if (cywfmIrqRead4Idx == SIZE_MAX) {
		printf("cywfm: irq fix: %s has no sdhci_read_4\n",
		    CYWFM_BRIDGE_DRIVER);
		return;
	}

	/* Copy including the end mark, then swap in the wrapper. */
	cywfmIrqTable = malloc((n + 1) * sizeof(*cywfmIrqTable), M_DEVBUF,
	    M_WAITOK | M_ZERO);
	for (i = 0; i <= n; i++)
		cywfmIrqTable[i] = cls->methods[i];
	cywfmIrqTableLen = n;
	cywfmIrqOrigTable = cls->methods;
	cywfmIrqOrigRead4 = (sdhci_read_4_t *)cywfmIrqTable[cywfmIrqRead4Idx].func;
	cywfmIrqTable[cywfmIrqRead4Idx].func = (kobjop_t)cywfmIrqRead4;

	atomic_thread_fence_rel();
	cls->methods = cywfmIrqTable;
	atomic_store_rel_ptr((volatile uintptr_t *)
	    cywfmIrqCacheSlot(cls, &sdhci_read_4_desc),
	    (uintptr_t)&cywfmIrqTable[cywfmIrqRead4Idx]);
	/*
	 * A lookup that missed before the switch may still write the old
	 * entry back into the slot: set it once more after a moment.
	 */
	cywfmDelayMs(1);
	atomic_store_rel_ptr((volatile uintptr_t *)
	    cywfmIrqCacheSlot(cls, &sdhci_read_4_desc),
	    (uintptr_t)&cywfmIrqTable[cywfmIrqRead4Idx]);

	cywfmIrqClass = cls;
	cywfmIrqFixActive = 1;
	printf("cywfm: irq fix installed in %s\n", CYWFM_BRIDGE_DRIVER);
}

/* True while the status filter is installed in sdhci_bcm. */
bool
cywfmIrqFixIsActive(void)
{

	return (cywfmIrqFixActive != 0);
}

/* Put the original method table back and wait for calls in the wrapper. */
void
cywfmIrqFixRemove(void)
{
	kobj_class_t cls;
	kobj_method_t *cached;
	size_t i;

	cls = cywfmIrqClass;
	if (cls == NULL)
		return;
	cls->methods = cywfmIrqOrigTable;
	for (i = 0; i < KOBJ_CACHE_SIZE; i++) {
		cached = cls->ops->cache[i];
		if (cached >= cywfmIrqTable &&
		    cached < cywfmIrqTable + cywfmIrqTableLen)
			atomic_store_rel_ptr(
			    (volatile uintptr_t *)&cls->ops->cache[i],
			    (uintptr_t)&cywfmIrqOrigTable[cached -
			    cywfmIrqTable]);
	}
	cywfmIrqTable[cywfmIrqRead4Idx].func = (kobjop_t)cywfmIrqOrigRead4;
	atomic_thread_fence_seq_cst();
	cywfmIrqClass = NULL;
	cywfmIrqFixActive = 0;

	cywfmDelayMs(CYWFM_IRQ_DRAIN_MS);
	while (atomic_load_acq_int(&cywfmIrqInFlight) != 0)
		cywfmDelayMs(1);
	/* cywfmIrqTable stays allocated on purpose, see the top. */
	cywfmIrqTable = NULL;
	printf("cywfm: irq fix removed, %u status reads filtered\n",
	    cywfmIrqHidden);
}
