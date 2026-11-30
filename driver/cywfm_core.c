/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: control of one core through its wrapper (agent) registers:
 * is-up test, disable, reset.  The sequence follows OpenBSD bwfm(4): a
 * core is disabled by forcing its clocks and asserting reset, and reset
 * by disabling it and then releasing reset with only its clock on.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_erom.h"
#include "cywfm_var.h"

#define	CYWFM_RESET_TRIES	50
#define	CYWFM_RESET_DELAY_US	40

/* Read or write a register of a core's wrapper. */
static int
cywfmWrapRead(struct cywfmSoftc *sc, const struct cywfmCore *core,
    uint32_t reg, uint32_t *val)
{

	return (cywfmBpRead32(sc, core->wrap + reg, val));
}

static int
cywfmWrapWrite(struct cywfmSoftc *sc, const struct cywfmCore *core,
    uint32_t reg, uint32_t val)
{
	uint32_t readBack;
	int error;

	/* Reading the register back makes the write take effect first. */
	error = cywfmBpWrite32(sc, core->wrap + reg, val);
	if (error == 0)
		error = cywfmBpRead32(sc, core->wrap + reg, &readBack);
	return (error);
}

/* Is-up test: clock on, clocks not forced, out of reset. */
int
cywfmCoreState(struct cywfmSoftc *sc, const struct cywfmCore *core,
    uint32_t *ioctl, uint32_t *resetCtl)
{
	int error;

	error = cywfmWrapRead(sc, core, CYWFM_WRAP_IOCTL, ioctl);
	if (error == 0)
		error = cywfmWrapRead(sc, core, CYWFM_WRAP_RESET_CTL, resetCtl);
	return (error);
}

/*
 * Put a core into reset: I/O control bits preReset with clocks forced,
 * reset asserted, then inReset with clocks forced.  A core already in
 * reset only gets the inReset bits.
 */
int
cywfmCoreDisable(struct cywfmSoftc *sc, const struct cywfmCore *core,
    uint32_t preReset, uint32_t inReset)
{
	uint32_t val;
	int error, tries;

	error = cywfmWrapRead(sc, core, CYWFM_WRAP_RESET_CTL, &val);
	if (error != 0)
		return (error);
	if ((val & CYWFM_RESET_CTL_RESET) == 0) {
		error = cywfmWrapWrite(sc, core, CYWFM_WRAP_IOCTL,
		    preReset | CYWFM_IOCTL_FGC | CYWFM_IOCTL_CLK);
		if (error == 0)
			error = cywfmWrapWrite(sc, core, CYWFM_WRAP_RESET_CTL,
			    CYWFM_RESET_CTL_RESET);
		for (tries = 0; error == 0; tries++) {
			error = cywfmWrapRead(sc, core, CYWFM_WRAP_RESET_CTL,
			    &val);
			if (error != 0 || (val & CYWFM_RESET_CTL_RESET) != 0)
				break;
			if (tries == CYWFM_RESET_TRIES) {
				printf("cywfm: core %#x does not enter reset\n",
				    core->id);
				return (ETIMEDOUT);
			}
			DELAY(CYWFM_RESET_DELAY_US);
		}
		if (error != 0)
			return (error);
	}
	return (cywfmWrapWrite(sc, core, CYWFM_WRAP_IOCTL,
	    inReset | CYWFM_IOCTL_FGC | CYWFM_IOCTL_CLK));
}

/* Disable a core, release its reset and leave postReset with the clock on. */
int
cywfmCoreReset(struct cywfmSoftc *sc, const struct cywfmCore *core,
    uint32_t preReset, uint32_t inReset, uint32_t postReset)
{
	uint32_t val;
	int error, tries;

	error = cywfmCoreDisable(sc, core, preReset, inReset);
	for (tries = 0; error == 0; tries++) {
		error = cywfmWrapRead(sc, core, CYWFM_WRAP_RESET_CTL, &val);
		if (error != 0 || (val & CYWFM_RESET_CTL_RESET) == 0)
			break;
		if (tries == CYWFM_RESET_TRIES) {
			printf("cywfm: core %#x stays in reset\n", core->id);
			return (ETIMEDOUT);
		}
		error = cywfmWrapWrite(sc, core, CYWFM_WRAP_RESET_CTL, 0);
		DELAY(CYWFM_RESET_DELAY_US);
	}
	if (error != 0)
		return (error);
	return (cywfmWrapWrite(sc, core, CYWFM_WRAP_IOCTL,
	    postReset | CYWFM_IOCTL_CLK));
}
