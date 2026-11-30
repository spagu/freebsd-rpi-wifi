/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * High-speed bus: the card's bus speed register and the decision
 * whether to switch.  See cywfm_hs.h.
 */

#include "cywfm_hs.h"
#include "cywfm_sdio.h"

/* The card says it can run the high-speed timing (bit SHS, read only). */
bool
cywfmSpeedHasHs(uint8_t speedReg)
{

	return ((speedReg & CYWFM_SPEED_SHS) != 0);
}

/* The bus speed select field holds the high-speed code. */
bool
cywfmSpeedIsHs(uint8_t speedReg)
{

	return ((speedReg & CYWFM_SPEED_BSS_MASK) == CYWFM_SPEED_EHS);
}

/*
 * Value to write to the bus speed register: the select field cleared
 * and, for high speed, the enable code put in; the other bits as read.
 */
uint8_t
cywfmSpeedValue(uint8_t current, bool hs)
{
	uint8_t value;

	value = current & ~CYWFM_SPEED_BSS_MASK;
	if (hs)
		value |= CYWFM_SPEED_EHS;
	return (value);
}

/*
 * Switch or not, checked in this order: the tunable, who owns the bus,
 * what the host offers, what the card supports.  A host whose highest
 * clock is the default-speed maximum gains nothing from the switch.
 */
enum cywfmHsWhy
cywfmHsDecide(const struct cywfmHsInput *in)
{

	if (!in->enabled)
		return (CYWFM_HS_OFF);
	if (!in->busOurs)
		return (CYWFM_HS_BUS_KERNEL);
	if (!in->hostHs)
		return (CYWFM_HS_HOST_NO_HS);
	if (in->hostMax <= CYWFM_SDIO_DS_CLOCK)
		return (CYWFM_HS_HOST_SLOW);
	if (!cywfmSpeedHasHs(in->speedReg))
		return (CYWFM_HS_CARD_NO_HS);
	return (CYWFM_HS_GO);
}

static const char *const cywfmHsWhyNames[] = {
	[CYWFM_HS_GO] = "switching",
	[CYWFM_HS_OFF] = "off",
	[CYWFM_HS_BUS_KERNEL] = "bus left to the kernel",
	[CYWFM_HS_HOST_NO_HS] = "host offers no high speed",
	[CYWFM_HS_HOST_SLOW] = "host clock at most 25 MHz",
	[CYWFM_HS_CARD_NO_HS] = "card without high speed",
	[CYWFM_HS_ON] = "on",
	[CYWFM_HS_FELL_BACK] = "check failed, back at default speed",
	[CYWFM_HS_REFUSED] = "card refused the switch",
};

const char *
cywfmHsWhyName(enum cywfmHsWhy why)
{

	if ((unsigned)why >= sizeof(cywfmHsWhyNames) /
	    sizeof(cywfmHsWhyNames[0]))
		return ("unknown");
	return (cywfmHsWhyNames[why]);
}
