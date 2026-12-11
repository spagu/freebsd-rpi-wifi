/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: pin routing and the order of the chip's power-up, done at load
 * time so that the module needs as little boot configuration as the
 * board allows.  What is done depends on the board (cywfm_board.c):
 *
 * Raspberry Pi 4.  On a stock boot the Arasan controller is routed to
 * GPIO 48-53.  The Wi-Fi chip is wired to GPIO 34-39, so the first
 * group is switched to plain inputs and the second to alternate
 * function 3; then WL_ON (cywfm_wlon.c) is driven low and high.
 *
 * Raspberry Pi Zero 2 W.  GPIO 48-53 carry the SD card and are left
 * alone.  The chip is switched on while GPIO 34-39 are inputs, the data
 * and command lines with pull-ups, and the lines go to the controller
 * afterwards: switched on with the lines already on the controller it
 * does not answer (docs/boards.md).
 *
 * The SoC GPIO driver exposes the pin function only through its sysctl
 * nodes (dev.gpio.N.pin.M.function); those are used from the kernel.
 *
 * Any other board (no profile), GPIO 48-53: freed only when all six
 * read the Arasan function (alt3).  The host check that runs before
 * (cywfmFindHost()) has already refused an Arasan controller with a
 * card on it.  Otherwise they are left alone, as on the Zero 2 W: on a
 * Raspberry Pi 3 they carry the SD card.
 *
 * Everything taken over is recorded in the softc and put back by
 * cywfmPinsRestore().
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/gpio.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus.h>

#include "gpio_if.h"

#include "cywfm_cardpins.h"
#include "cywfm_var.h"
#include "cywfm_wlonrule.h"

#define	CYWFM_SOC_GPIO_UNIT	"@7e200000"
#define	CYWFM_FW_GPIO_PARENT	"bcm2835_firmware"
#define	CYWFM_CLK_PIN		34	/* the one line without a pull-up */

static const struct {
	int		pin;
	const char	*func;
} cywfmMux[CYWFM_NUM_MUX_PINS] = {
	{ 48, "input" }, { 49, "input" }, { 50, "input" },
	{ 51, "input" }, { 52, "input" }, { 53, "input" },
	{ 34, CYWFM_ARASAN_FUNC }, { 35, CYWFM_ARASAN_FUNC },
	{ 36, CYWFM_ARASAN_FUNC }, { 37, CYWFM_ARASAN_FUNC },
	{ 38, CYWFM_ARASAN_FUNC }, { 39, CYWFM_ARASAN_FUNC },
};

/*
 * Locate the SoC GPIO controller and, on boards that have WL_ON there,
 * the firmware expander.
 */
static int
cywfmFindGpio(struct cywfmSoftc *sc)
{
	devclass_t dc;
	device_t dev, parent;
	driver_t *driver;
	const char *nodeName;
	bool needExpander = sc->boardInfo->wlOnSocPin < 0;
	int unit;

	sc->socGpioUnit = -1;
	sc->socGpioDev = sc->fwGpioDev = NULL;
	bus_topo_lock();
	dc = devclass_find("gpio");
	for (unit = 0; dc != NULL && unit < devclass_get_maxunit(dc); unit++) {
		dev = devclass_get_device(dc, unit);
		if (dev == NULL || !device_is_attached(dev))
			continue;
		parent = device_get_parent(dev);
		driver = (parent != NULL) ? device_get_driver(parent) : NULL;
		nodeName = ofw_bus_get_name(dev);
		if (driver != NULL &&
		    strcmp(driver->name, CYWFM_FW_GPIO_PARENT) == 0) {
			sc->fwGpioDev = dev;
		} else if (nodeName != NULL &&
		    strstr(nodeName, CYWFM_SOC_GPIO_UNIT) != NULL) {
			sc->socGpioUnit = unit;
			sc->socGpioDev = dev;
		}
	}
	bus_topo_unlock();
	if (sc->socGpioUnit < 0 || (needExpander && sc->fwGpioDev == NULL)) {
		printf("cywfm: GPIO controllers not found (SoC unit %d, "
		    "expander %s)\n", sc->socGpioUnit,
		    sc->fwGpioDev != NULL ? "found" : "missing");
		return (ENXIO);
	}
	return (0);
}

/* Name of the sysctl node holding the function of one SoC pin. */
static void
cywfmMuxName(struct cywfmSoftc *sc, int pin, char *name, size_t len)
{

	snprintf(name, len, "dev.gpio.%d.pin.%d.function", sc->socGpioUnit,
	    pin);
}

/* Read the function of one SoC pin into old. */
static int
cywfmMuxGet(struct cywfmSoftc *sc, int pin, char *old)
{
	char name[48];
	size_t oldLen = CYWFM_FUNC_NAME_LEN;
	int error;

	cywfmMuxName(sc, pin, name, sizeof(name));
	memset(old, 0, CYWFM_FUNC_NAME_LEN);
	error = kernel_sysctlbyname(curthread, name, old, &oldLen,
	    NULL, 0, NULL, 0);
	old[CYWFM_FUNC_NAME_LEN - 1] = '\0';
	if (error != 0)
		printf("cywfm: %s: error %d\n", name, error);
	return (error);
}

/* Read the function of one SoC pin into old (if not NULL), then set it. */
static int
cywfmMuxSet(struct cywfmSoftc *sc, int pin, const char *func, char *old)
{
	char name[48], value[CYWFM_FUNC_NAME_LEN];
	int error;

	if (old != NULL) {
		error = cywfmMuxGet(sc, pin, old);
		if (error != 0)
			return (error);
	}
	cywfmMuxName(sc, pin, name, sizeof(name));
	strlcpy(value, func, sizeof(value));
	error = kernel_sysctlbyname(curthread, name, NULL, NULL, value,
	    strlen(value) + 1, NULL, 0);
	if (error != 0)
		printf("cywfm: %s: error %d\n", name, error);
	return (error);
}

/*
 * Whether GPIO 48-53 may be freed on a board without a profile: all six
 * on the Arasan function.  A pin that cannot be read counts as not.
 */
static bool
cywfmCardPinsSafe(struct cywfmSoftc *sc)
{
	char buf[CYWFM_CARD_PINS][CYWFM_FUNC_NAME_LEN];
	const char *funcs[CYWFM_CARD_PINS];
	int i;

	for (i = 0; i < CYWFM_CARD_PINS; i++) {
		if (cywfmMuxGet(sc, cywfmMux[i].pin, buf[i]) != 0)
			buf[i][0] = '\0';
		funcs[i] = buf[i];
	}
	return (cywfmCardPinsFreeable(funcs) != 0);
}

/*
 * Set table entries first to last-1 to their functions, or all to func
 * when it is not NULL.  With save, the old functions are recorded for
 * cywfmPinsRestore().
 */
static int
cywfmMuxRange(struct cywfmSoftc *sc, int first, int last, const char *func,
    bool save)
{
	int error, i;

	for (i = first; i < last; i++) {
		error = cywfmMuxSet(sc, cywfmMux[i].pin,
		    func != NULL ? func : cywfmMux[i].func,
		    save ? sc->muxSaved[i] : NULL);
		if (error != 0)
			return (error);
		if (save)
			sc->numMuxSaved = i + 1 - sc->muxFirst;
	}
	return (0);
}

/* Pull-ups on the command and data lines while they are inputs. */
static int
cywfmLinesPullUp(struct cywfmSoftc *sc)
{
	int error, i;

	for (i = CYWFM_CARD_PINS; i < CYWFM_NUM_MUX_PINS; i++) {
		if (cywfmMux[i].pin == CYWFM_CLK_PIN)
			continue;
		error = GPIO_PIN_SETFLAGS(sc->socGpioDev, cywfmMux[i].pin,
		    GPIO_PIN_INPUT | GPIO_PIN_PULLUP);
		if (error != 0) {
			printf("cywfm: no pull-up on GPIO %d: error %d\n",
			    cywfmMux[i].pin, error);
			return (error);
		}
	}
	return (0);
}

/* Drive WL_ON high after its low time and let the chip settle. */
static int
cywfmWlOnRise(struct cywfmSoftc *sc)
{
	int error;

	cywfmDelayMs(CYWFM_WL_ON_LOW_MS);
	error = cywfmWlOnSet(sc, true);
	if (error != 0)
		printf("cywfm: cannot switch the chip on: error %d\n", error);
	cywfmDelayMs(CYWFM_WL_ON_SETTLE_MS);
	return (error);
}

/*
 * Route the controller to the Wi-Fi chip and switch the chip on, in the
 * order the board needs.
 */
int
cywfmPinsSetUp(struct cywfmSoftc *sc)
{
	const struct cywfmBoard *board = sc->boardInfo;
	bool freeCard;
	int error;

	error = cywfmFindGpio(sc);
	if (error != 0)
		return (error);
	freeCard = board->freeCardPins;
	if (freeCard && board->compatible == NULL && !cywfmCardPinsSafe(sc)) {
		printf("cywfm: unlisted board: GPIO 48-53 not on alt3, "
		    "left alone\n");
		freeCard = false;
	}
	sc->muxFirst = freeCard ? 0 : CYWFM_CARD_PINS;
	sc->numMuxSaved = 0;
	if (!board->pullUpStart) {
		/* Lines to the controller first, then the power cycle. */
		error = cywfmMuxRange(sc, sc->muxFirst, CYWFM_NUM_MUX_PINS,
		    NULL, true);
		if (error == 0)
			error = cywfmWlOnTake(sc);
		if (error == 0)
			error = cywfmWlOnRise(sc);
		return (error);
	}
	/* Chip off, lines to pulled-up inputs, chip on, lines over. */
	error = cywfmWlOnTake(sc);
	if (error == 0)
		error = cywfmMuxRange(sc, sc->muxFirst, CYWFM_NUM_MUX_PINS,
		    "input", true);
	if (error == 0)
		error = cywfmLinesPullUp(sc);
	if (error == 0)
		error = cywfmWlOnRise(sc);
	if (error == 0)
		error = cywfmMuxRange(sc, sc->muxFirst, CYWFM_NUM_MUX_PINS,
		    NULL, false);
	return (error);
}

/* Undo cywfmPinsSetUp(), in reverse order, as far as it got. */
void
cywfmPinsRestore(struct cywfmSoftc *sc)
{
	int i;

	cywfmWlOnRelease(sc);
	for (i = sc->muxFirst + sc->numMuxSaved - 1; i >= sc->muxFirst; i--)
		(void)cywfmMuxSet(sc, cywfmMux[i].pin, sc->muxSaved[i], NULL);
	sc->numMuxSaved = 0;
}
