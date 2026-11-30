/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* cywfm: interrupt status filter, see cywfm_irq.h. */

#include "cywfm_irq.h"

bool
cywfmIrqDmaOwned(uint32_t signalMask)
{

	return ((signalMask & CYWFM_INT_DATA_XFER) == 0);
}

uint32_t
cywfmIrqFilterStatus(uint32_t status, uint32_t signalMask)
{

	if (status == CYWFM_INT_GONE || !cywfmIrqDmaOwned(signalMask))
		return (status);
	return (status & ~CYWFM_INT_DATA_XFER);
}
