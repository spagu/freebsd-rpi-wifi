/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: whether GPIO 48-53 may be switched to inputs on a board the
 * module has no profile for, decided without the kernel so that it can
 * be tested on the host (tests/test_cardpins.c).
 *
 * The pins are free to take only when all six read the Arasan
 * function ("alt3") at load.  The check of the host controller that
 * runs before the pins are set up (cywfmFindHost()) has already refused
 * an Arasan controller with a card on it, so Arasan on these pins means
 * no card there.  Any other reading, or a pin whose function could not
 * be read (an empty string), leaves the pins alone.
 */

#ifndef _CYWFM_CARDPINS_H_
#define	_CYWFM_CARDPINS_H_

#define	CYWFM_CARD_PINS		6	/* GPIO 48-53 */
#define	CYWFM_ARASAN_FUNC	"alt3"	/* Arasan controller on a pin */

/*
 * funcs: the function of GPIO 48 to 53, as strings.  Returns 1 when the
 * pins may be freed, else 0.
 */
int cywfmCardPinsFreeable(const char *const funcs[CYWFM_CARD_PINS]);

#endif /* _CYWFM_CARDPINS_H_ */
