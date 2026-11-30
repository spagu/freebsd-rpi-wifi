/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": the host side of the SDIO card interrupt (T55,
 * docs/card-interrupt.md).
 *
 * Stock sdhci(4) never enables the card interrupt: sdhci_init() leaves
 * SDHCI_INT_CARD_INT out of slot->intmask, and sdhci_generic_intr()
 * treats the bit as unexpected, writes it back (which does not clear it:
 * the bit follows DAT1) and dumps the registers.  The classic MMC stack
 * has no method for it either (dev/mmc/mmcbr_if.m).  So the module does
 * both halves itself:
 *
 *   enable  under the slot lock: the bit into slot->intmask, so that
 *           every later write of the signal enable by sdhci(4) keeps it,
 *           and into the status and signal enable registers
 *           (read-modify-write: during a platform DMA transfer the two
 *           registers differ on purpose, cywfm_irqfix.c)
 *   take    in the sdhci_read_4 wrapper of cywfm_irqfix.c, which sees
 *           every status read of sdhci_generic_intr(): on the Wi-Fi slot
 *           the bit is hidden from the handler, masked in all three
 *           places, and the poll thread is woken
 *
 * So the card interrupt needs the wrapper: hw.cywfm.irq_fix=1 on every
 * board of this route, not only on the Pi 4 with its shared line.  The
 * wrapper exists for sdhci_bcm only: on another controller (sdhci_acpi on
 * the Pi 5) the module says so and polls.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/atomic.h>
#include <machine/bus.h>

#include <dev/mmc/bridge.h>
#include <dev/sdhci/sdhci.h>

#include "sdhci_if.h"

#include "cywfm_intr.h"
#include "cywfm_var.h"

CTASSERT(CYWFM_INT_CARD == SDHCI_INT_CARD_INT);
CTASSERT(CYWFM_SDHCI_INT_ENABLE == SDHCI_INT_ENABLE);
CTASSERT(CYWFM_SDHCI_SIGNAL_ENABLE == SDHCI_SIGNAL_ENABLE);

static struct sdhci_slot *cywfmCardSlot;	/* Wi-Fi slot while enabled */
static device_t		cywfmCardBridge;
static bool		cywfmCardMasked;	/* under the slot lock */

/* Card interrupt bit in slot->intmask and both enables; slot lock held. */
static void
cywfmCardHostSet(device_t dev, struct sdhci_slot *slot, bool on)
{
	uint32_t reg;

	slot->intmask = cywfmIntrHostMask(slot->intmask, on);
	reg = SDHCI_READ_4(dev, slot, SDHCI_INT_ENABLE);
	SDHCI_WRITE_4(dev, slot, SDHCI_INT_ENABLE, cywfmIntrHostMask(reg, on));
	reg = SDHCI_READ_4(dev, slot, SDHCI_SIGNAL_ENABLE);
	SDHCI_WRITE_4(dev, slot, SDHCI_SIGNAL_ENABLE,
	    cywfmIntrHostMask(reg, on));
	cywfmCardMasked = !on;
}

/*
 * Bus operation cardIntr: on enables, or re-enables after a take; off
 * disables and forgets the slot.
 */
int
cywfmCardHostIntr(struct cywfmSoftc *sc, bool on)
{
	struct sdhci_slot *slot;

	slot = cywfmCardSlot;
	if (on && slot == NULL) {
		if (strcmp(device_get_name(sc->bridgeDev),
		    CYWFM_BRIDGE_DRIVER) != 0) {
			/* The filter exists for sdhci_bcm only. */
			printf("cywfm: card interrupt: controller %s has no "
			    "status filter on this bus layer, polling only\n",
			    device_get_nameunit(sc->bridgeDev));
			return (ENXIO);
		}
		if (!cywfmIrqFixIsActive()) {
			printf("cywfm: card interrupt needs the status filter "
			    "(hw.cywfm.irq_fix=1)\n");
			return (ENXIO);
		}
		slot = device_get_ivars(sc->mmcDev);
		if (slot == NULL)
			return (ENXIO);
		cywfmCardBridge = sc->bridgeDev;
		cywfmCardMasked = true;
		atomic_store_rel_ptr((volatile uintptr_t *)&cywfmCardSlot,
		    (uintptr_t)slot);
	}
	if (slot == NULL)
		return (0);
	mtx_lock(&slot->mtx);
	if (!on || cywfmCardMasked)
		cywfmCardHostSet(cywfmCardBridge, slot, on);
	mtx_unlock(&slot->mtx);
	/* Masked under the lock, so no status read shows the bit any more. */
	if (!on)
		atomic_store_rel_ptr((volatile uintptr_t *)&cywfmCardSlot, 0);
	return (0);
}

/*
 * From the sdhci_read_4 wrapper, for a read of the interrupt status.
 * sdhci_generic_intr() holds the slot lock; a status read without it
 * (none in 15.1 that reaches here) only gets the bit hidden.
 */
uint32_t
cywfmCardHostStatus(device_t dev, struct sdhci_slot *slot, uint32_t status)
{
	struct sdhci_slot *ours;
	uint32_t shown;
	bool seen;

	ours = (struct sdhci_slot *)atomic_load_acq_ptr(
	    (volatile uintptr_t *)&cywfmCardSlot);
	shown = cywfmIntrFilterStatus(status, ours != NULL && slot == ours,
	    &seen);
	if (seen && mtx_owned(&slot->mtx)) {
		if (!cywfmCardMasked)
			cywfmCardHostSet(dev, slot, false);
		cywfmCardIntrSignal(&cywfmSc);
	}
	return (shown);
}
