/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: interrupt status filter for the SDHCI controllers of the
 * BCM2711, kernel-independent so that it can be tested on the host.
 *
 * The Arasan controller (Wi-Fi) and EMMC2 (SD card) share one interrupt
 * line.  While bcm2835_sdhci moves a block with the platform DMA engine
 * it removes the data transfer bits from the signal enable register and
 * waits for the DMA callback, which reads those status bits itself.  The
 * stock sdhci_generic_intr() reads the status register without the
 * signal mask, so an interrupt of the other controller makes it consume
 * the bits the DMA callback needs, and the card request hangs
 * (docs/hardware.md, Finding 4).  The filter hides the data transfer
 * bits from the generic handler for exactly that state.
 */

#ifndef _CYWFM_IRQ_H_
#define	_CYWFM_IRQ_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

/* Register and bits of dev/sdhci/sdhci.h. */
#define	CYWFM_SDHCI_INT_STATUS	0x30
#define	CYWFM_INT_DATA_END	0x00000002u
#define	CYWFM_INT_SPACE_AVAIL	0x00000010u
#define	CYWFM_INT_DATA_AVAIL	0x00000020u
/* What bcm2835_sdhci masks during DMA (its DATA_XFER_MASK). */
#define	CYWFM_INT_DATA_XFER	(CYWFM_INT_DATA_END | \
	CYWFM_INT_SPACE_AVAIL | CYWFM_INT_DATA_AVAIL)
/* Read value of a controller that does not answer. */
#define	CYWFM_INT_GONE		0xffffffffu

/*
 * True when the signal mask is the one bcm2835_sdhci sets while its DMA
 * engine owns the data phase: all data transfer bits masked.
 */
bool		cywfmIrqDmaOwned(uint32_t signalMask);

/*
 * Status register value as the generic interrupt handler should see it,
 * given the slot's signal mask (struct sdhci_slot, member intmask).
 */
uint32_t	cywfmIrqFilterStatus(uint32_t status, uint32_t signalMask);

#endif /* _CYWFM_IRQ_H_ */
