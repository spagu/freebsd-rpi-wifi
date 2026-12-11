/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The decision whether GPIO 48-53 may be freed on an unlisted board.
 * See cywfm_cardpins.h.
 */

#ifndef _KERNEL
#include <string.h>
#else
#include <sys/param.h>
#include <sys/systm.h>
#endif

#include "cywfm_cardpins.h"

int
cywfmCardPinsFreeable(const char *const funcs[CYWFM_CARD_PINS])
{
	int i;

	for (i = 0; i < CYWFM_CARD_PINS; i++)
		if (strcmp(funcs[i], CYWFM_ARASAN_FUNC) != 0)
			return (0);
	return (1);
}
