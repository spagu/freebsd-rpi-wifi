/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: CPU operations of the ARM Cortex-M3 with a separate memory
 * core (chip number 43430).  The steps and their order are those of
 * OpenBSD bwfm(4) (bwfm_chip_cm3_set_passive, bwfm_chip_cm3_set_active,
 * bwfm_chip_socram_ramsize) and Linux brcmfmac (the functions of the
 * same names in chip.c); this code is written from that description.
 *
 * The CPU has no halt bit: it is halted by holding its core in reset,
 * and started by releasing that reset.  It boots from the start of its
 * RAM, which is backplane address 0, so no reset vector is written.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_chip.h"
#include "cywfm_erom.h"
#include "cywfm_var.h"

/* Bring the memory core up unless it already is. */
static int
cywfmCm3MemUp(struct cywfmSoftc *sc)
{
	uint32_t ioctl, resetCtl;
	int error;

	error = cywfmCoreState(sc, sc->memCore, &ioctl, &resetCtl);
	if (error == 0 && !cywfmCoreIsUp(ioctl, resetCtl))
		error = cywfmCoreReset(sc, sc->memCore, 0, 0, 0);
	return (error);
}

/*
 * Put the CPU core into reset, reset the 802.11 core and the memory
 * core.  The 43430 maps bank 3 of its RAM elsewhere after a reset; that
 * is switched off, or the firmware would not be where it is written.
 */
static int
cywfmCm3Halt(struct cywfmSoftc *sc)
{
	uint32_t base = sc->memCore->base, ioctl, resetCtl;
	int error;

	error = cywfmCoreState(sc, sc->cpuCore, &ioctl, &resetCtl);
	if (error != 0)
		return (error);
	printf("cywfm: CPU %s (I/O control %#x, reset %#x)\n",
	    cywfmCoreIsUp(ioctl, resetCtl) ? "up" : "down", ioctl, resetCtl);
	error = cywfmCoreDisable(sc, sc->cpuCore, 0, 0);
	if (error == 0)
		error = cywfmD11Reset(sc);
	if (error == 0)
		error = cywfmCoreReset(sc, sc->memCore, 0, 0, 0);
	if (error == 0 && sc->chipId == CYWFM_CHIP_43430) {
		error = cywfmBpWrite32(sc, base + CYWFM_SOCRAM_BANKIDX,
		    CYWFM_SOCRAM_REMAP_BANK);
		if (error == 0)
			error = cywfmBpWrite32(sc, base + CYWFM_SOCRAM_BANKPDA,
			    0);
	}
	if (error == 0)
		error = cywfmCoreState(sc, sc->cpuCore, &ioctl, &resetCtl);
	if (error != 0)
		return (error);
	if ((resetCtl & CYWFM_RESET_CTL_RESET) == 0) {
		printf("cywfm: CPU not in reset (I/O control %#x, reset "
		    "%#x)\n", ioctl, resetCtl);
		return (EIO);
	}
	printf("cywfm: CPU held in reset (I/O control %#x), 802.11 and "
	    "memory cores reset\n", ioctl);
	return (0);
}

/* Sum the RAM banks of the memory core. */
static int
cywfmCm3RamSize(struct cywfmSoftc *sc, uint32_t *size, u_int *banks)
{
	uint32_t base = sc->memCore->base, coreInfo, bankInfo;
	u_int bank;
	int error;

	if (!cywfmSocramHasBanks(sc->memCore->rev)) {
		printf("cywfm: memory core rev %u has a layout the module "
		    "does not read\n", sc->memCore->rev);
		return (ENXIO);
	}
	error = cywfmCm3MemUp(sc);
	if (error == 0)
		error = cywfmBpRead32(sc, base + CYWFM_SOCRAM_COREINFO,
		    &coreInfo);
	if (error != 0)
		return (error);
	*banks = cywfmSocramNumBanks(coreInfo, sc->memCore->rev);
	*size = 0;
	for (bank = 0; bank < *banks; bank++) {
		/* Memory type RAM is 0 in the upper bits of the index. */
		error = cywfmBpWrite32(sc, base + CYWFM_SOCRAM_BANKIDX, bank);
		if (error == 0)
			error = cywfmBpRead32(sc, base + CYWFM_SOCRAM_BANKINFO,
			    &bankInfo);
		if (error != 0) {
			printf("cywfm: RAM bank %u unreadable (error %d)\n",
			    bank, error);
			return (error);
		}
		*size += cywfmSocramBankBytes(bankInfo);
	}
	return (0);
}

/* Release the CPU core's reset; the memory core has to be up by then. */
static int
cywfmCm3Release(struct cywfmSoftc *sc)
{
	uint32_t ioctl, resetCtl;
	int error;

	error = cywfmCoreState(sc, sc->memCore, &ioctl, &resetCtl);
	if (error != 0)
		return (error);
	if (!cywfmCoreIsUp(ioctl, resetCtl)) {
		printf("cywfm: memory core down before the start (I/O "
		    "control %#x, reset %#x)\n", ioctl, resetCtl);
		return (EIO);
	}
	return (cywfmCoreReset(sc, sc->cpuCore, 0, 0, 0));
}

const struct cywfmCpuOps cywfmCm3Ops = {
	.name = "ARM Cortex-M3 with a memory core",
	.resetVector = false,
	.halt = cywfmCm3Halt,
	.ramSize = cywfmCm3RamSize,
	.release = cywfmCm3Release,
};
