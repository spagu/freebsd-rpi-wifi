/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* cywfm: SDIO card interrupt, encoders and decisions; see cywfm_intr.h. */

#include "cywfm_intr.h"

enum cywfmIntrMode
cywfmIntrDecide(int tunable, bool route)
{

	if (tunable == 0)
		return (CYWFM_INTR_OFF);
	return (route ? CYWFM_INTR_ON : CYWFM_INTR_NO_ROUTE);
}

uint8_t
cywfmIntrCccrValue(uint8_t current, bool on)
{

	return (on ? (uint8_t)(current | CYWFM_CCCR_IEN_WIFI) : 0);
}

bool
cywfmIntrCccrHeld(uint8_t readBack)
{

	return ((readBack & CYWFM_CCCR_IEN_WIFI) == CYWFM_CCCR_IEN_WIFI);
}

uint32_t
cywfmIntrHostMask(uint32_t reg, bool on)
{

	return (on ? reg | CYWFM_INT_CARD : reg & ~CYWFM_INT_CARD);
}

uint32_t
cywfmIntrFilterStatus(uint32_t status, bool ours, bool *seen)
{

	*seen = false;
	if (!ours || status == CYWFM_INTR_GONE)
		return (status);
	*seen = (status & CYWFM_INT_CARD) != 0;
	return (status & ~CYWFM_INT_CARD);
}

bool
cywfmIntrSleep(bool pending, int wait)
{

	return (!pending && wait != 0);
}
