/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: CPU operations of the ARM Cortex-R4 (CYW43455, CYW43456).  The
 * CPU core has a halt bit in its I/O control and holds the RAM banks
 * itself.  The firmware's reset vector goes to backplane address 0
 * before the halt bit is dropped.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_erom.h"
#include "cywfm_var.h"

/* Reset the CPU core keeping only the halt bit, then the 802.11 core. */
static int
cywfmCr4Halt(struct cywfmSoftc *sc)
{
	uint32_t ioctl, resetCtl;
	int error;

	error = cywfmCoreState(sc, sc->cpuCore, &ioctl, &resetCtl);
	if (error != 0)
		return (error);
	printf("cywfm: CPU %s (I/O control %#x, reset %#x)\n",
	    cywfmCoreIsUp(ioctl, resetCtl) ? "up" : "down", ioctl, resetCtl);
	error = cywfmCoreReset(sc, sc->cpuCore, ioctl & CYWFM_IOCTL_CR4_HALT,
	    CYWFM_IOCTL_CR4_HALT, CYWFM_IOCTL_CR4_HALT);
	if (error == 0)
		error = cywfmD11Reset(sc);
	if (error == 0)
		error = cywfmCoreState(sc, sc->cpuCore, &ioctl, &resetCtl);
	if (error != 0)
		return (error);
	if (!cywfmCr4IsHalted(ioctl, resetCtl)) {
		printf("cywfm: CPU not halted (I/O control %#x, reset %#x)\n",
		    ioctl, resetCtl);
		return (EIO);
	}
	printf("cywfm: CPU halted (I/O control %#x), 802.11 core reset\n",
	    ioctl);
	return (0);
}

/* Sum the RAM banks of the CPU core. */
static int
cywfmCr4RamSize(struct cywfmSoftc *sc, uint32_t *size, u_int *banks)
{
	uint32_t cap, bankInfo;
	u_int bank;
	int error;

	error = cywfmBpRead32(sc, sc->cpuCore->base + CYWFM_CR4_CAP, &cap);
	if (error != 0)
		return (error);
	*banks = cywfmCr4NumBanks(cap);
	*size = 0;
	for (bank = 0; bank < *banks; bank++) {
		error = cywfmBpWrite32(sc, sc->cpuCore->base +
		    CYWFM_CR4_BANKIDX, bank);
		if (error == 0)
			error = cywfmBpRead32(sc, sc->cpuCore->base +
			    CYWFM_CR4_BANKINFO, &bankInfo);
		if (error != 0) {
			printf("cywfm: RAM bank %u unreadable (error %d)\n",
			    bank, error);
			return (error);
		}
		*size += cywfmCr4BankBytes(bankInfo);
	}
	return (0);
}

/* Reset the CPU core once more, this time without the halt bit. */
static int
cywfmCr4Release(struct cywfmSoftc *sc)
{

	return (cywfmCoreReset(sc, sc->cpuCore, CYWFM_IOCTL_CR4_HALT, 0, 0));
}

const struct cywfmCpuOps cywfmCr4Ops = {
	.name = "ARM Cortex-R4",
	.resetVector = true,
	.halt = cywfmCr4Halt,
	.ramSize = cywfmCr4RamSize,
	.release = cywfmCr4Release,
};
