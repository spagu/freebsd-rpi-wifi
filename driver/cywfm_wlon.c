/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the WL_ON line, which powers the Wi-Fi chip.  Low switches the
 * chip off, which also resets it.  Where the line is depends on the
 * board (cywfm_board.c): a pin of the firmware GPIO expander found by
 * its name, or a GPIO of the SoC given by number.
 *
 * The line's mode is recorded when it is taken and put back by
 * cywfmWlOnRelease(), which leaves the chip switched off.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/gpio.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "gpio_if.h"

#include "cywfm_var.h"
#include "cywfm_wlonrule.h"

/* Pin of the expander that carries the line's name, or an error. */
static int
cywfmWlOnByName(device_t dev, uint32_t *found)
{
	char name[GPIOMAXNAME];
	int maxPin, pin;

	if (dev == NULL || GPIO_PIN_MAX(dev, &maxPin) != 0)
		return (ENXIO);
	for (pin = 0; pin <= maxPin; pin++) {
		memset(name, 0, sizeof(name));
		if (GPIO_PIN_GETNAME(dev, pin, name) != 0)
			continue;
		name[sizeof(name) - 1] = '\0';
		if (strcmp(name, CYWFM_WL_ON_NAME) == 0) {
			*found = pin;
			return (0);
		}
	}
	printf("cywfm: no %s pin on %s\n", CYWFM_WL_ON_NAME,
	    device_get_nameunit(dev));
	return (ENXIO);
}

/* Locate the line, remember its mode, make it an output driven low. */
int
cywfmWlOnTake(struct cywfmSoftc *sc)
{
	int error, socPin = sc->boardInfo->wlOnSocPin;

	if (socPin >= 0) {
		sc->wlOnDev = sc->socGpioDev;
		sc->wlOnPin = socPin;
	} else {
		sc->wlOnDev = sc->fwGpioDev;
		error = cywfmWlOnByName(sc->wlOnDev, &sc->wlOnPin);
		if (error != 0)
			return (error);
	}
	if (GPIO_PIN_GETFLAGS(sc->wlOnDev, sc->wlOnPin, &sc->wlOnFlags) != 0)
		sc->wlOnFlags = GPIO_PIN_INPUT;
	error = GPIO_PIN_SETFLAGS(sc->wlOnDev, sc->wlOnPin, GPIO_PIN_OUTPUT);
	if (error == 0) {
		sc->wlOnTaken = true;
		error = cywfmWlOnSet(sc, false);
	}
	if (error != 0)
		printf("cywfm: cannot drive %s: error %d\n", CYWFM_WL_ON_NAME,
		    error);
	return (error);
}

/* Switch the chip on or off. */
int
cywfmWlOnSet(struct cywfmSoftc *sc, bool on)
{

	return (GPIO_PIN_SET(sc->wlOnDev, sc->wlOnPin,
	    on ? GPIO_PIN_HIGH : GPIO_PIN_LOW));
}

/* Switch the chip off and give the line its recorded mode back. */
void
cywfmWlOnRelease(struct cywfmSoftc *sc)
{

	if (!sc->wlOnTaken)
		return;
	(void)cywfmWlOnSet(sc, false);
	(void)GPIO_PIN_SETFLAGS(sc->wlOnDev, sc->wlOnPin,
	    sc->wlOnFlags & (GPIO_PIN_INPUT | GPIO_PIN_OUTPUT));
	sc->wlOnTaken = false;
}
