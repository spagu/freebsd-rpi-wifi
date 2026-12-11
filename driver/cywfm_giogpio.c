/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": WL_ON on the Raspberry Pi 5 through a gpio(4)
 * controller that names the board's WL_ON pin "WL_ON" (the route of
 * cywfm_gio.c when such a controller is attached).  Compiled, not run:
 * no such controller exists in the tree yet.
 *
 * No reservation of the bank, no register access and no
 * GPIO_PIN_SETFLAGS: the direction stays with the controller's owner.
 * Every access takes the topology lock, finds the controller again and
 * drops the lock; the device pointer is never kept across the waits,
 * because detaching the controller needs the same lock.  The waits run
 * outside it.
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

struct cywfmGioLevel {
	char		unit[32];	/* the controller's name and unit */
	bool		output;
	bool		high;
};

/*
 * The attached controller of devclass "gpio" that names the board's pin
 * "WL_ON", or NULL.  *attached tells whether any controller is
 * attached.  The name is looked up only on a board with a GIO line.
 */
static device_t
cywfmGioGpioFind(const struct cywfmBoard *board, bool *attached)
{
	char name[GPIOMAXNAME];
	devclass_t dc;
	device_t dev, found = NULL;
	int maxPin, unit;

	bus_topo_assert();
	*attached = false;
	dc = devclass_find("gpio");
	for (unit = 0; dc != NULL && unit < devclass_get_maxunit(dc); unit++) {
		dev = devclass_get_device(dc, unit);
		if (dev == NULL || !device_is_attached(dev))
			continue;
		*attached = true;
		if (found != NULL || board->gioBase == 0 ||
		    board->gioWlOnPin < 0 ||
		    GPIO_PIN_MAX(dev, &maxPin) != 0 ||
		    board->gioWlOnPin > maxPin)
			continue;
		memset(name, 0, sizeof(name));
		if (GPIO_PIN_GETNAME(dev, board->gioWlOnPin, name) != 0)
			continue;
		name[sizeof(name) - 1] = '\0';
		if (cywfmGioNameIsWlOn(name))
			found = dev;
	}
	return (found);
}

/* For the guards: is a controller attached, and does one name WL_ON. */
void
cywfmGioGpioScan(const struct cywfmBoard *board, bool *attached, bool *wlOn)
{

	bus_topo_lock();
	*wlOn = cywfmGioGpioFind(board, attached) != NULL;
	bus_topo_unlock();
}

/* One read of the pin's direction and level. */
static int
cywfmGioGpioRead(const struct cywfmBoard *board, struct cywfmGioLevel *l)
{
	uint32_t flags, value;
	device_t dev;
	bool attached;
	int error;

	bus_topo_lock();
	dev = cywfmGioGpioFind(board, &attached);
	if (dev == NULL) {
		bus_topo_unlock();
		return (ENXIO);
	}
	strlcpy(l->unit, device_get_nameunit(dev), sizeof(l->unit));
	error = GPIO_PIN_GETFLAGS(dev, board->gioWlOnPin, &flags);
	if (error == 0)
		error = GPIO_PIN_GET(dev, board->gioWlOnPin, &value);
	bus_topo_unlock();
	if (error == 0) {
		l->output = (flags & GPIO_PIN_OUTPUT) != 0;
		l->high = value == GPIO_PIN_HIGH;
	}
	return (error);
}

/* Drive the pin, then read it back; l->high is the read-back. */
static int
cywfmGioGpioWrite(const struct cywfmBoard *board, bool high,
    struct cywfmGioLevel *l)
{
	uint32_t value;
	device_t dev;
	bool attached;
	int error;

	bus_topo_lock();
	dev = cywfmGioGpioFind(board, &attached);
	if (dev == NULL) {
		bus_topo_unlock();
		return (ENXIO);
	}
	strlcpy(l->unit, device_get_nameunit(dev), sizeof(l->unit));
	error = GPIO_PIN_SET(dev, board->gioWlOnPin,
	    high ? GPIO_PIN_HIGH : GPIO_PIN_LOW);
	if (error == 0)
		error = GPIO_PIN_GET(dev, board->gioWlOnPin, &value);
	bus_topo_unlock();
	if (error == 0)
		l->high = value == GPIO_PIN_HIGH;
	return (error);
}

/*
 * A write failed or the read-back is not the level written: log it, put
 * the line high again (one more write, result logged, then none), stop.
 */
static int
cywfmGioGpioFail(const struct cywfmBoard *board, int error,
    struct cywfmGioLevel *l)
{
	int error2;

	if (error == 0)
		error = EIO;
	printf("cywfm: WL_ON through gpio(4): pin %d error %d\n",
	    board->gioWlOnPin, error);
	cywfmGioSetState(CYWFM_GIO_STATE_FAILED_GPIO, CYWFM_GIO_GUARD_OK,
	    board->gioWlOnPin, error);
	error2 = cywfmGioGpioWrite(board, true, l);
	printf("cywfm: WL_ON put back high through gpio(4): error %d, now "
	    "%s; no more writes until the next load\n", error2,
	    error2 != 0 ? "unknown" : l->high ? "high" : "low");
	return (EIO);
}

/* The power cycle: the steps of cywfmWlOnStepAt, a wait after each. */
static int
cywfmGioGpioCycle(const struct cywfmBoard *board, struct cywfmGioLevel *l)
{
	const struct cywfmWlOnStep *step;
	unsigned i;
	int error;

	for (i = 0; (step = cywfmWlOnStepAt(i)) != NULL; i++) {
		l->high = !step->high;
		error = cywfmGioGpioWrite(board, step->high, l);
		if (error != 0 || l->high != step->high)
			return (cywfmGioGpioFail(board, error, l));
		cywfmDelayMs(step->waitMs);
	}
	printf("cywfm: WL_ON cycled through %s: low %u ms, settle %u ms\n",
	    l->unit, cywfmWlOnStepAt(0)->waitMs, cywfmWlOnStepAt(1)->waitMs);
	cywfmGioSetState(CYWFM_GIO_STATE_CYCLED_GPIO, CYWFM_GIO_GUARD_OK,
	    board->gioWlOnPin, 0);
	return (0);
}

/*
 * Mode 1 or 2 through the controller.  Not an output driven high, or a
 * read error: not used, the load goes on as with 0.  A non-zero return
 * stops the bring-up.
 */
int
cywfmGioGpioRun(const struct cywfmBoard *board, enum cywfmGioMode mode,
    bool *cycled)
{
	struct cywfmGioLevel l;
	char text[64];
	uint32_t data, dir;
	int error;

	memset(&l, 0, sizeof(l));
	error = cywfmGioGpioRead(board, &l);
	if (error != 0) {
		snprintf(text, sizeof(text), " (gpio(4): cannot read pin %d: "
		    "error %d)", board->gioWlOnPin, error);
		cywfmGioNotUsed(CYWFM_GIO_GUARD_LINE, text);
		return (0);
	}
	cywfmGioWordsOf(l.output, l.high, board->gioWlOnPin, &data, &dir);
	cywfmGioPinText(text, sizeof(text), data, dir, board->gioWlOnPin);
	printf("cywfm: WL_ON through gpio(4): %s: %s\n", l.unit, text);
	if (!cywfmGioLineAsFirmware(data, dir, board->gioWlOnPin)) {
		cywfmGioNotUsed(CYWFM_GIO_GUARD_LINE, "");
		return (0);
	}
	if (mode == CYWFM_GIO_MODE_CHECK) {
		printf("cywfm: WL_ON on GIO: checked, nothing written\n");
		cywfmGioSetState(CYWFM_GIO_STATE_CHECKED_GPIO,
		    CYWFM_GIO_GUARD_OK, board->gioWlOnPin, 0);
		return (0);
	}
	if (cywfmGioGpioCycle(board, &l) != 0)
		return (EIO);
	*cycled = true;
	return (0);
}
