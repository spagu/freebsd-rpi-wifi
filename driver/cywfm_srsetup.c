/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the chip's save/restore engine (T58, docs/bus-sleep.md,
 * section 2): whether the chip has it, read from the chip common and
 * PMU registers, and its set-up after function 2 is ready (wake-up
 * control, vendor card capability, clock request).  Runs in the load
 * thread before the poll thread starts, only with hw.cywfm.bus_sleep
 * set (cywfm_sleepbus.c).  The decisions are in cywfm_srcap.c.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/sysctl.h>

#include "cywfm_chip.h"
#include "cywfm_sleep.h"
#include "cywfm_var.h"

static int	cywfmBusSleepSr = -1;	/* -1 not probed, 0 none, 1 set up */

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, bus_sleep_sr, CTLFLAG_RD, &cywfmBusSleepSr,
    0, "Save/restore engine: -1 not probed, 0 not there or failed, 1 set up");

/* cywfmInit(): the engine is not probed at a new load. */
void
cywfmSrReset(void)
{

	cywfmBusSleepSr = -1;
}

/* Read the register that tells whether the engine is there. */
static int
cywfmSrRead(struct cywfmSoftc *sc, enum cywfmSrProbe *probe, uint32_t *reg)
{
	const struct cywfmCore *cc, *pmu;
	uint32_t caps, capsExt, pmuCaps;
	unsigned pmuRev;
	int error;

	*probe = CYWFM_SR_PROBE_NONE;
	cc = cywfmCoreFind(sc->cores, sc->numCores, CYWFM_CORE_CHIPCOMMON);
	error = cywfmBpRead32(sc, cc->base + CYWFM_CC_CAPS, &caps);
	if (error == 0)
		error = cywfmBpRead32(sc, cc->base + CYWFM_CC_CAPS_EXT,
		    &capsExt);
	if (error != 0)
		return (error);
	pmu = NULL;
	if (cywfmSrPmuOwnCore(cc->rev, capsExt))
		pmu = cywfmCoreFind(sc->cores, sc->numCores, CYWFM_CORE_PMU);
	if (pmu == NULL)
		pmu = cc;
	pmuCaps = 0;
	if ((caps & CYWFM_CC_CAPS_PMU) != 0)
		error = cywfmBpRead32(sc, pmu->base + CYWFM_PMU_CAPS, &pmuCaps);
	if (error != 0 || !cywfmSrPmuRev(caps, pmuCaps, &pmuRev))
		return (error);
	*probe = cywfmSrProbeFor((uint16_t)sc->chipId, pmuRev);
	printf("cywfm: bus sleep: chip common rev %u, caps %#x/%#x, PMU rev "
	    "%u in %s\n", cc->rev, caps, capsExt, pmuRev,
	    pmu == cc ? "chip common" : "its own core");
	if (*probe == CYWFM_SR_PROBE_CHIPCTL3) {
		error = cywfmBpWrite32(sc, pmu->base + CYWFM_PMU_CHIPCTL_ADDR,
		    CYWFM_PMU_CHIPCTL_SR);
		if (error == 0)
			error = cywfmBpRead32(sc,
			    pmu->base + CYWFM_PMU_CHIPCTL_DATA, reg);
	} else if (*probe == CYWFM_SR_PROBE_SRCTL1)
		error = cywfmBpRead32(sc, cc->base + CYWFM_CC_SR_CTL1, reg);
	return (error);
}

/* Wake-up control, vendor card capability, then the clock request. */
static int
cywfmSrInit(struct cywfmSoftc *sc)
{
	uint8_t val;
	int error;

	val = 0;
	error = cywfmRwDirect(sc, false, 1, CYWFM_F1_WAKEUPCTRL, &val);
	if (error != 0)
		return (error);
	val = cywfmSrWakeCtl(val);
	error = cywfmRwDirect(sc, true, 1, CYWFM_F1_WAKEUPCTRL, &val);
	val = cywfmSrCardCap();
	if (error == 0)
		error = cywfmRwDirect(sc, true, 0, CYWFM_CCCR_BRCM_CARDCAP,
		    &val);
	val = cywfmSrClkCsr();
	if (error == 0)
		error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &val);
	return (error);
}

/*
 * Probe and set up the engine; true when it is set up.  The result
 * stays readable in hw.cywfm.bus_sleep_sr.
 */
bool
cywfmSrSetUp(struct cywfmSoftc *sc)
{
	enum cywfmSrProbe probe;
	uint32_t reg;
	int error;
	bool on;

	on = false;
	reg = 0;
	error = cywfmSrRead(sc, &probe, &reg);
	if (error == 0 && cywfmSrCapable(probe, reg)) {
		error = cywfmSrInit(sc);
		on = error == 0;
	}
	cywfmBusSleepSr = on ? 1 : 0;
	printf("cywfm: save/restore engine %s: probe %d, register %#x "
	    "(error %d)\n", on ? "set up" : "not used", probe, reg, error);
	return (on);
}
