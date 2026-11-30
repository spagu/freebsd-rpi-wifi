/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The chip's save/restore engine (T58, docs/bus-sleep.md): which chips
 * have it, how that is read, and the register values that set it up and
 * move the chip between sleep and wake.  No kernel dependencies.
 *
 * The facts come from OpenBSD bwfm(4) (bwfm_chip_sr_capable(),
 * bwfm_sdio_preinit()) and Linux brcmfmac (brcmf_chip_sr_capable(),
 * brcmf_sdio_sr_init(), brcmf_sdio_kso_control()); this file is written
 * from that description and covers only the two chips of the boards.
 */

#include "cywfm_chip.h"
#include "cywfm_sleep.h"

/*
 * Which register tells whether the engine is there.  A PMU older than
 * revision 17 has none.  The CYW43455 has an enable bit in chip control
 * 3 of the PMU; on the 43430 any value in save/restore control 1 of the
 * chip common core means it is set up.  Other chips: none (the module
 * knows no others).
 */
enum cywfmSrProbe
cywfmSrProbeFor(uint16_t chipId, unsigned pmuRev)
{

	if (pmuRev < CYWFM_SR_PMU_REV_MIN)
		return (CYWFM_SR_PROBE_NONE);
	switch (chipId) {
	case CYWFM_CHIP_4345:
		return (CYWFM_SR_PROBE_CHIPCTL3);
	case CYWFM_CHIP_43430:
		return (CYWFM_SR_PROBE_SRCTL1);
	default:
		return (CYWFM_SR_PROBE_NONE);
	}
}

/*
 * PMU revision from the chip common capabilities and the PMU
 * capabilities; false when the chip has no PMU.
 */
bool
cywfmSrPmuRev(uint32_t ccCaps, uint32_t pmuCaps, unsigned *rev)
{

	if ((ccCaps & CYWFM_CC_CAPS_PMU) == 0)
		return (false);
	*rev = pmuCaps & CYWFM_PMU_CAPS_REV;
	return (true);
}

/*
 * True when the PMU registers are in a PMU core of their own (chip
 * common revision 35 or later with the always-on bus bit); otherwise
 * they are in the chip common core.
 */
bool
cywfmSrPmuOwnCore(unsigned ccRev, uint32_t ccCapsExt)
{

	return (ccRev >= CYWFM_SR_CC_REV_PMU &&
	    (ccCapsExt & CYWFM_CC_CAPS_EXT_AOB) != 0);
}

/* The engine is there, from the register that probe names. */
bool
cywfmSrCapable(enum cywfmSrProbe probe, uint32_t reg)
{

	switch (probe) {
	case CYWFM_SR_PROBE_CHIPCTL3:
		return ((reg & CYWFM_PMU_CC3_SR_ENABLE) != 0);
	case CYWFM_SR_PROBE_SRCTL1:
		return (reg != 0);
	default:
		return (false);
	}
}

/* Wake-up control: a wake waits for the HT clock, other bits kept. */
uint8_t
cywfmSrWakeCtl(uint8_t current)
{

	return (current | CYWFM_WAKEUP_HTWAIT);
}

/* Vendor card capability: CMD14 and its extension. */
uint8_t
cywfmSrCardCap(void)
{

	return (CYWFM_CARDCAP_CMD14 | CYWFM_CARDCAP_CMD14_EXT);
}

/*
 * Clock control with the engine on: HT forced, nothing requested; the
 * chip's own requests are no longer ignored.
 */
uint8_t
cywfmSrClkCsr(void)
{

	return (CYWFM_CLK_FORCE_HT);
}

/* Sleep control value: keep the SDIO side on (wake) or not (sleep). */
uint8_t
cywfmKsoValue(bool on)
{

	return (on ? CYWFM_SLEEP_KSO : 0);
}

/* The chip took the sleep: its keep-SDIO-on bit reads 0. */
bool
cywfmKsoCleared(uint8_t sleepCsr)
{

	return ((sleepCsr & CYWFM_SLEEP_KSO) == 0);
}

/*
 * Before a sleep: with no request or force bit set in the clock control
 * register, the ALP request goes in first.
 */
bool
cywfmSleepNeedsAlp(uint8_t clkCsr)
{

	return ((clkCsr & CYWFM_CLK_CSR_MASK) == 0);
}
