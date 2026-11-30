/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Bus sleep (T58, docs/bus-sleep.md) with no kernel dependencies: the
 * registers of the chip's save/restore engine, the test whether a chip
 * has it (cywfm_srcap.c) and the state machine that decides when the
 * poll thread lets the chip sleep and when it wakes it (cywfm_sleep.c).
 * Both files are compiled into the kernel module and into the host
 * tests (tests/test_sleep.c).  The register access is in
 * cywfm_sleepbus.c.
 */

#ifndef _CYWFM_SLEEP_H_
#define	_CYWFM_SLEEP_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

/* Chip common registers, offsets from its base (or the PMU core's). */
#define	CYWFM_CC_CAPS		0x004	/* capabilities */
#define	CYWFM_CC_CAPS_PMU	0x10000000u	/* a PMU is present */
#define	CYWFM_CC_CAPS_EXT	0x0ac	/* extended capabilities */
#define	CYWFM_CC_CAPS_EXT_AOB	0x00000040u	/* PMU in its own core */
#define	CYWFM_CC_SR_CTL1	0x508	/* save/restore control 1 */
#define	CYWFM_PMU_CAPS		0x604	/* PMU capabilities */
#define	CYWFM_PMU_CAPS_REV	0x000000ffu	/* PMU revision */
#define	CYWFM_PMU_CHIPCTL_ADDR	0x650	/* chip control, index */
#define	CYWFM_PMU_CHIPCTL_DATA	0x654	/* chip control, value */
#define	CYWFM_PMU_CHIPCTL_SR	3	/* index of chip control 3 */
#define	CYWFM_PMU_CC3_SR_ENABLE	0x00000004u	/* engine enabled */
#define	CYWFM_SR_PMU_REV_MIN	17	/* older PMUs have no engine */
#define	CYWFM_SR_CC_REV_PMU	35	/* own PMU core possible from here */

/* Chip numbers in the chip ID register. */
#define	CYWFM_CHIP_4345		0x4345	/* CYW43455 */

/* Function 1 and vendor CCCR registers of the engine. */
#define	CYWFM_F1_WAKEUPCTRL	0x1001e	/* wake-up control */
#define	CYWFM_WAKEUP_HTWAIT	0x02	/* wake waits for the HT clock */
#define	CYWFM_CCCR_BRCM_CARDCAP	0xf0	/* vendor card capability */
#define	CYWFM_CARDCAP_CMD14	0x02	/* CMD14 supported */
#define	CYWFM_CARDCAP_CMD14_EXT	0x04	/* CMD14 extension */
#define	CYWFM_CLK_CSR_MASK	0x1f	/* request and force bits */

/* How a chip's engine is detected. */
enum cywfmSrProbe {
	CYWFM_SR_PROBE_NONE,	/* not a chip of these boards: no engine */
	CYWFM_SR_PROBE_CHIPCTL3, /* PMU chip control 3, enable bit */
	CYWFM_SR_PROBE_SRCTL1	/* chip common save/restore control 1 */
};

enum cywfmSrProbe cywfmSrProbeFor(uint16_t chipId, unsigned pmuRev);
bool	cywfmSrPmuRev(uint32_t ccCaps, uint32_t pmuCaps, unsigned *rev);
bool	cywfmSrPmuOwnCore(unsigned ccRev, uint32_t ccCapsExt);
bool	cywfmSrCapable(enum cywfmSrProbe probe, uint32_t reg);
uint8_t	cywfmSrWakeCtl(uint8_t current);
uint8_t	cywfmSrCardCap(void);
uint8_t	cywfmSrClkCsr(void);
uint8_t	cywfmKsoValue(bool on);
bool	cywfmKsoCleared(uint8_t sleepCsr);
bool	cywfmSleepNeedsAlp(uint8_t clkCsr);

/* What the poll thread does next (cywfmSleepSm*()). */
enum cywfmSleepAct {
	CYWFM_SLEEP_GO,		/* awake: poll */
	CYWFM_SLEEP_SKIP,	/* asleep, nothing due: no bus access */
	CYWFM_SLEEP_WAKE,	/* wake the chip, then poll */
	CYWFM_SLEEP_STAY,	/* stay awake */
	CYWFM_SLEEP_SLEEP	/* let the chip sleep */
};

#define	CYWFM_SLEEP_MS_MAX	10000	/* idle and check times, ms */

/*
 * The state machine.  Times are milliseconds of a free-running clock;
 * differences are taken modulo 2^32.  Only the poll thread uses it.
 */
struct cywfmSleepSm {
	bool		on;		/* sleeping allowed now */
	bool		asleep;		/* KSO cleared (or maybe cleared) */
	bool		checkWake;	/* woken only to look, nothing asked */
	uint32_t	idleMs;		/* idle time before a sleep */
	uint32_t	checkMs;	/* asleep: look at the chip this often */
	uint32_t	lastActive;	/* last round with work */
	uint32_t	sleptAt;
	uint32_t	sleeps;		/* sleeps that took */
	uint32_t	wakes;		/* wakes that took */
	uint32_t	wakeTimeouts;	/* wakes that failed */
	uint32_t	sleepFails;	/* sleeps that failed */
};

void	cywfmSleepSmInit(struct cywfmSleepSm *sm, bool on, uint32_t idleMs,
	    uint32_t checkMs, uint32_t now);
enum cywfmSleepAct cywfmSleepSmBefore(struct cywfmSleepSm *sm, uint32_t now,
	    bool work);
bool	cywfmSleepSmWoke(struct cywfmSleepSm *sm, uint32_t now, bool ok);
enum cywfmSleepAct cywfmSleepSmAfter(struct cywfmSleepSm *sm, uint32_t now,
	    bool active);
bool	cywfmSleepSmSlept(struct cywfmSleepSm *sm, uint32_t now, bool ok);
uint32_t cywfmSleepSmWaitMs(const struct cywfmSleepSm *sm, uint32_t now,
	    uint32_t pollMs);

#endif /* _CYWFM_SLEEP_H_ */
