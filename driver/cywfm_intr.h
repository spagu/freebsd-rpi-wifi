/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: SDIO card interrupt (T55), the kernel-independent part, so that
 * it can be tested on the host.  Specification: docs/card-interrupt.md.
 *
 * The chip asks for attention by pulling DAT1 low (in-band interrupt)
 * while its SDIO device core has a bit of the interrupt status register
 * set that the host interrupt mask passes.  Two switches lie between
 * that and the host:
 *
 *   card    the interrupt enable register of the CCCR (function 0): the
 *           master bit and one bit per function
 *   host    the card interrupt bit of the SDHCI status enable and signal
 *           enable registers of the Wi-Fi slot
 *
 * The status bit of the card interrupt cannot be cleared by writing 1:
 * it follows DAT1.  The host masks it while the poll thread works and
 * unmasks it when the thread goes to sleep.
 */

#ifndef _CYWFM_INTR_H_
#define	_CYWFM_INTR_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

/* CCCR: interrupt enable and interrupt pending (SDIO 2.00, 6.9). */
#define	CYWFM_CCCR_INT_ENABLE	0x04
#define	CYWFM_CCCR_INT_PENDING	0x05
#define	CYWFM_CCCR_IEN_MASTER	0x01
#define	CYWFM_CCCR_IEN_FUNC1	0x02
#define	CYWFM_CCCR_IEN_FUNC2	0x04
/* What the module enables: master, function 1 and function 2. */
#define	CYWFM_CCCR_IEN_WIFI	(CYWFM_CCCR_IEN_MASTER | \
	CYWFM_CCCR_IEN_FUNC1 | CYWFM_CCCR_IEN_FUNC2)

/* SDHCI registers and bit of dev/sdhci/sdhci.h. */
#define	CYWFM_SDHCI_INT_ENABLE	0x34
#define	CYWFM_SDHCI_SIGNAL_ENABLE 0x38
#define	CYWFM_INT_CARD		0x00000100u
/* Read value of a controller that does not answer (cywfm_irq.h). */
#define	CYWFM_INTR_GONE		0xffffffffu

/* What hw.cywfm.card_intr gets at the start of polling. */
enum cywfmIntrMode {
	CYWFM_INTR_OFF = 0,	/* tunable 0: poll only, as before T55 */
	CYWFM_INTR_NO_ROUTE,	/* the bus layer has no card interrupt */
	CYWFM_INTR_ON		/* try: card and host enables */
};

enum cywfmIntrMode cywfmIntrDecide(int tunable, bool route);

/*
 * Value for the CCCR interrupt enable register: the module's bits added
 * to the current value, or 0 to switch every function off.
 */
uint8_t		cywfmIntrCccrValue(uint8_t current, bool on);

/* True when a read-back of the register holds the module's bits. */
bool		cywfmIntrCccrHeld(uint8_t readBack);

/* SDHCI enable register with the card interrupt bit set or cleared. */
uint32_t	cywfmIntrHostMask(uint32_t reg, bool on);

/*
 * Interrupt status as the generic SDHCI handler should see it.  On the
 * Wi-Fi slot (ours) the card interrupt bit is taken out and *seen says
 * whether it was there; the stock handler does not know the bit, would
 * report it as unexpected and could not clear it.  Other slots and a
 * controller that does not answer pass unchanged.
 */
uint32_t	cywfmIntrFilterStatus(uint32_t status, bool ours, bool *seen);

/*
 * True when the poll thread should sleep: it has a wait in ticks and no
 * card interrupt came since its last round began.
 */
bool		cywfmIntrSleep(bool pending, int wait);

#endif /* _CYWFM_INTR_H_ */
