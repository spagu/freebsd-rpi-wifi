/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Host-side tests for driver/cywfm_irq.c. */

#include <stdio.h>

#include "cywfm_irq.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* Signal enable of the SD card slot outside a DMA transfer (run 3). */
#define	SIGNAL_IDLE	0x01ff003bu
/* The same with the data bits masked by bcm_sdhci_start_dma_seg(). */
#define	SIGNAL_DMA	(SIGNAL_IDLE & ~CYWFM_INT_DATA_XFER)

static void
testConstants(void)
{

	/* Values of dev/sdhci/sdhci.h, 15.0. */
	CHECK(CYWFM_SDHCI_INT_STATUS == 0x30);
	CHECK(CYWFM_INT_DATA_XFER == 0x32u);
}

static void
testDmaPhase(void)
{

	/* Buffer ready during DMA: hidden, the DMA callback handles it. */
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_SPACE_AVAIL, SIGNAL_DMA) == 0);
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_DATA_AVAIL, SIGNAL_DMA) == 0);
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_DATA_END, SIGNAL_DMA) == 0);
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_DATA_XFER, SIGNAL_DMA) == 0);

	/* Errors and command bits still reach the generic handler. */
	CHECK(cywfmIrqFilterStatus(0x00108001u | CYWFM_INT_SPACE_AVAIL,
	    SIGNAL_DMA) == 0x00108001u);
	CHECK(cywfmIrqFilterStatus(0x00000001u, SIGNAL_DMA) == 0x00000001u);
	CHECK(cywfmIrqFilterStatus(0, SIGNAL_DMA) == 0);
}

static void
testOutsideDma(void)
{

	/* PIO and transfer end with the data bits signalled: unchanged. */
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_SPACE_AVAIL, SIGNAL_IDLE) ==
	    CYWFM_INT_SPACE_AVAIL);
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_DATA_END | 0x1u, SIGNAL_IDLE) ==
	    (CYWFM_INT_DATA_END | 0x1u));

	/* Controller gone: all ones pass so the handler can see it. */
	CHECK(cywfmIrqFilterStatus(0xffffffffu, SIGNAL_IDLE) == 0xffffffffu);
	CHECK(cywfmIrqFilterStatus(0xffffffffu, SIGNAL_DMA) == 0xffffffffu);

	/*
	 * Tuning keeps only DATA_AVAIL in the mask; that is not the DMA
	 * state, so nothing is hidden.
	 */
	CHECK(cywfmIrqFilterStatus(CYWFM_INT_DATA_AVAIL | CYWFM_INT_DATA_END,
	    CYWFM_INT_DATA_AVAIL) ==
	    (CYWFM_INT_DATA_AVAIL | CYWFM_INT_DATA_END));
}

static void
testDmaOwned(void)
{

	CHECK(cywfmIrqDmaOwned(SIGNAL_DMA));
	CHECK(!cywfmIrqDmaOwned(SIGNAL_IDLE));
	CHECK(!cywfmIrqDmaOwned(CYWFM_INT_DATA_AVAIL));
	CHECK(cywfmIrqDmaOwned(0));
}

int
main(void)
{

	testConstants();
	testDmaPhase();
	testOutsideDma();
	testDmaOwned();
	if (failures != 0) {
		printf("test_irq: %d failure(s)\n", failures);
		return (1);
	}
	printf("test_irq: all passed\n");
	return (0);
}
