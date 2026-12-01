/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * High-speed bus (T56, docs/bus-high-speed.md): the card's bus speed
 * register and the decision whether to switch.  cywfm_hs.c has no
 * kernel dependencies and is compiled into the host tests (tests/);
 * cywfm_hsbus.c runs the switch on either bus layer, and the host side
 * comes from the layer's own file (cywfm_hshost.c on "mmcbr",
 * cywfm_sdiob_cam.c on "sdiob").
 *
 * Bit layout from the SDIO Simplified Specification, Part E1, CCCR
 * register 0x13; the same values are in the 15.1 sources
 * (sys/dev/mmc/mmcreg.h:575-583, SD_IO_CCCR_SPEED, CCCR_SPEED_SHS,
 * CCCR_SPEED_EHS).
 */

#ifndef _CYWFM_HS_H_
#define	_CYWFM_HS_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

#define	CYWFM_CCCR_SPEED	0x13	/* bus speed select */
#define	CYWFM_SPEED_SHS		0x01	/* card supports high speed */
#define	CYWFM_SPEED_BSS_MASK	0x0e	/* bus speed select field */
#define	CYWFM_SPEED_EHS		0x02	/* enable high speed (SDR25) */

/* Why the bus goes to high speed or not. */
enum cywfmHsWhy {
	CYWFM_HS_GO = 0,	/* switch */
	CYWFM_HS_OFF,		/* off by the tunable or the profile */
	CYWFM_HS_BUS_KERNEL,	/* bus left as the kernel set it */
	CYWFM_HS_HOST_NO_HS,	/* host does not offer high speed */
	CYWFM_HS_HOST_SLOW,	/* host cannot go above 25 MHz */
	CYWFM_HS_CARD_NO_HS,	/* card does not support high speed */
	CYWFM_HS_ON,		/* switched, check passed */
	CYWFM_HS_FELL_BACK,	/* switched, check failed, back at 25 MHz */
	CYWFM_HS_REFUSED	/* card did not take the enable bit */
};

/* What the decision looks at. */
struct cywfmHsInput {
	bool		enabled;	/* tunable or board profile */
	bool		busOurs;	/* the module set width and clock */
	bool		hostHs;		/* host has MMC_CAP_HSPEED */
	uint32_t	hostMax;	/* host's highest clock, Hz */
	uint8_t		speedReg;	/* CCCR 0x13 as read */
};

bool	cywfmSpeedHasHs(uint8_t speedReg);
bool	cywfmSpeedIsHs(uint8_t speedReg);
uint8_t	cywfmSpeedValue(uint8_t current, bool hs);
enum cywfmHsWhy cywfmHsDecide(const struct cywfmHsInput *in);
const char *cywfmHsWhyName(enum cywfmHsWhy why);

#ifdef _KERNEL
struct cywfmSoftc;

/* cywfm_hsbus.c: the switch, after stage "chipid", and its undoing. */
bool	cywfmHsUp(struct cywfmSoftc *sc);
void	cywfmHsDown(struct cywfmSoftc *sc);

/* Host side, from the bus layer's file. */
int	cywfmHsHostCaps(struct cywfmSoftc *sc, bool *hostHs,
	    uint32_t *hostMax);
int	cywfmHsHostSet(struct cywfmSoftc *sc, bool hs, u_int clock,
	    u_int *reached);
#endif

#endif /* _CYWFM_HS_H_ */
