/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the switch of the bus to high speed, 50 MHz (T56,
 * docs/bus-high-speed.md), on either bus layer.  It runs after stage
 * "chipid", so that a backplane read through the data lines can check
 * the new settings against the chip ID register read at default speed:
 *
 *   1. read the card's bus speed register (CCCR 0x13), decide
 *   2. card: write the high-speed enable code, read it back
 *   3. host: high-speed timing, clock up to 50 MHz (the host rounds it
 *      down to what its divider makes)
 *   4. check: the chip ID register read CYWFM_HS_CHECKS times
 *
 * A failure after step 2 takes the host back to normal timing and the
 * clock in use before, then the card back to default speed, and reads
 * the chip ID once more; the bring-up goes on at default speed.  Only a
 * bus that fails that last read too ends the bring-up.
 *
 * hw.cywfm.bus_hs is -1 by default: the board profile's busHsOn decides
 * (cywfm_board.c), and only on a bus layer that takes profile defaults.
 * With 0, or -1 on a board that has it off, nothing is read or written,
 * and the stage list is the same as before.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/sysctl.h>

#include "cywfm_chip.h"
#include "cywfm_hs.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

#define	CYWFM_HS_CHECKS		8
#define	CYWFM_HS_WHY_LEN	48

static int	cywfmBusHs = CYWFM_TUNE_BOARD;
static struct {
	u_int	on;		/* card and host in high speed */
	u_int	speedReg;	/* CCCR 0x13 as read before the switch */
	u_int	fallbacks;	/* switches undone after a failed check */
	u_int	clockWas;	/* clock before the switch, Hz */
	char	why[CYWFM_HS_WHY_LEN];
} cywfmHs = { .why = "off" };

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, bus_hs, CTLFLAG_RWTUN, &cywfmBusHs, 0,
    "-1: board profile, 0: default speed, at most 25 MHz; 1: high speed, "
    "up to 50 MHz, after stage chipid (next load)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_hs_set, CTLFLAG_RD, &cywfmHs.on, 0,
    "Bus in high speed (1) or default speed (0)");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, bus_hs_why, CTLFLAG_RD, cywfmHs.why, 0,
    "Outcome of the high-speed decision at the last load");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_speed_reg, CTLFLAG_RD, &cywfmHs.speedReg,
    0, "Card bus speed register (CCCR 0x13) as read before the switch");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, bus_hs_fallbacks, CTLFLAG_RD,
    &cywfmHs.fallbacks, 0, "High-speed switches undone after a failed check");

static void
cywfmHsSetWhy(enum cywfmHsWhy why)
{

	strlcpy(cywfmHs.why, cywfmHsWhyName(why), sizeof(cywfmHs.why));
}

/* cywfmInit(): the high-speed state of a new load. */
void
cywfmHsReset(void)
{

	memset(&cywfmHs, 0, sizeof(cywfmHs));
	cywfmHsSetWhy(CYWFM_HS_OFF);
}

/* Card side: the bus speed register with or without the enable code. */
static int
cywfmHsCard(struct cywfmSoftc *sc, bool hs)
{
	uint8_t reg, value;
	int error;

	reg = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_SPEED, &reg);
	if (error != 0)
		return (error);
	value = cywfmSpeedValue(reg, hs);
	error = cywfmRwDirect(sc, true, 0, CYWFM_CCCR_SPEED, &value);
	if (error != 0)
		return (error);
	reg = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_SPEED, &reg);
	if (error != 0)
		return (error);
	return (cywfmSpeedIsHs(reg) == hs ? 0 : EIO);
}

/* The chip ID register through the data lines, n times. */
static int
cywfmHsCheck(struct cywfmSoftc *sc, int n)
{
	uint32_t reg;
	int error, i;

	for (i = 0; i < n; i++) {
		error = cywfmBpRead32(sc, CYWFM_CHIPCOMMON_BASE +
		    CYWFM_CC_CHIPID, &reg);
		if (error != 0)
			return (error);
		if (reg != sc->chipIdReg) {
			printf("cywfm: high speed: chip ID reads %#x, "
			    "expected %#x\n", reg, sc->chipIdReg);
			return (EIO);
		}
	}
	return (0);
}

/* Host back to normal timing and the old clock, then the card. */
static int
cywfmHsBack(struct cywfmSoftc *sc)
{
	u_int reached;
	int error;

	if (cywfmRequestStuck(sc))
		return (EBUSY);
	error = cywfmHsHostSet(sc, false, cywfmHs.clockWas, &reached);
	if (error == 0)
		sc->busClock = reached;
	(void)cywfmHsCard(sc, false);
	cywfmHs.on = 0;
	return (error);
}

/* Steps 2 to 4; errno, with the bus back at default speed on failure. */
static int
cywfmHsSwitch(struct cywfmSoftc *sc, uint32_t hostMax)
{
	u_int clock, reached;
	int error;

	cywfmHs.clockWas = sc->busClock;
	reached = 0;
	error = cywfmHsCard(sc, true);
	if (error != 0) {
		printf("cywfm: high speed: card refused (error %d)\n", error);
		(void)cywfmHsCard(sc, false);
		cywfmHsSetWhy(CYWFM_HS_REFUSED);
		return (0);
	}
	clock = cywfmClockSelect(CYWFM_SDIO_HS_CLOCK, hostMax, true);
	error = cywfmHsHostSet(sc, true, clock, &reached);
	if (error == 0) {
		cywfmHs.on = 1;
		sc->busClock = reached;
		error = cywfmHsCheck(sc, CYWFM_HS_CHECKS);
	}
	if (error == 0) {
		cywfmHsSetWhy(CYWFM_HS_ON);
		printf("cywfm: bus %u bit, %u Hz, high speed\n", sc->busWidth,
		    sc->busClock);
		return (0);
	}
	printf("cywfm: high speed failed at %u Hz (error %d), back to "
	    "%u Hz\n", reached, error, cywfmHs.clockWas);
	cywfmHs.fallbacks++;
	cywfmHsSetWhy(CYWFM_HS_FELL_BACK);
	error = cywfmHsBack(sc);
	if (error == 0)
		error = cywfmHsCheck(sc, 1);
	return (error);
}

/*
 * After stage "chipid": decide and switch.  False only when the bus no
 * longer works at default speed either.
 */
bool
cywfmHsUp(struct cywfmSoftc *sc)
{
	struct cywfmHsInput in;
	enum cywfmHsWhy why;
	uint8_t reg;
	int error;

	cywfmHs.on = 0;
	memset(&in, 0, sizeof(in));
	in.enabled = cywfmBoardTune(cywfmBusHs,
	    sc->bus->boardTune && sc->boardInfo->busHsOn);
	in.busOurs = sc->busFast;
	if (in.enabled && in.busOurs) {
		reg = 0;
		error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_SPEED, &reg);
		if (error == 0)
			error = cywfmHsHostCaps(sc, &in.hostHs, &in.hostMax);
		if (error != 0) {
			printf("cywfm: high speed: no capabilities (error "
			    "%d)\n", error);
			in.hostHs = false;
		}
		in.speedReg = reg;
		cywfmHs.speedReg = reg;
	}
	why = cywfmHsDecide(&in);
	cywfmHsSetWhy(why);
	if (why == CYWFM_HS_OFF)
		return (true);
	if (why != CYWFM_HS_GO) {
		printf("cywfm: high speed not used: %s\n", cywfmHsWhyName(why));
		return (cywfmStageDone("speed"));
	}
	error = cywfmHsSwitch(sc, in.hostMax);
	if (error != 0) {
		printf("cywfm: bus lost after the high-speed fallback "
		    "(error %d)\n", error);
		return (false);
	}
	return (cywfmStageDone("speed"));
}

/* Unload: back to default speed before the bus is taken down. */
void
cywfmHsDown(struct cywfmSoftc *sc)
{

	if (cywfmHs.on)
		(void)cywfmHsBack(sc);
}
