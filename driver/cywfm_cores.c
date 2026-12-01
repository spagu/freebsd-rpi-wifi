/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the cores inside the chip.  Reads the enumeration ROM (EROM)
 * through the backplane and parses it (cywfm_erom.c), picks the CPU
 * operations that fit the chip's CPU core and runs the two steps that
 * firmware download needs through them: halt the CPU, read the size of
 * its RAM.  The chip is powered down at unload (WL_ON), which undoes all
 * of it.
 *
 * Two kinds of CPU are known, as in OpenBSD bwfm(4) and Linux brcmfmac:
 *
 *   ARM Cortex-R4   RAM inside the CPU core (cywfm_cr4.c); CYW43455
 *   ARM Cortex-M3   RAM in a separate memory core (cywfm_cm3.c); 43430
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sbuf.h>
#include <sys/sysctl.h>

#include "cywfm_chip.h"
#include "cywfm_erom.h"
#include "cywfm_var.h"

SYSCTL_DECL(_hw_cywfm);

/*
 * Read the EROM and parse it into the core list.  Words are read up to
 * the next end marker; when the parser finds that word inside a
 * descriptor (not the real end), reading goes on.  Returns the number
 * of cores or, below zero, an errno negated or a CYWFM_EROM_* code.
 */
static int
cywfmEromRead(struct cywfmSoftc *sc)
{
	uint32_t word;
	int error, n;

	error = cywfmBpRead32(sc, CYWFM_CHIPCOMMON_BASE + CYWFM_CC_EROMPTR,
	    &sc->eromAddr);
	if (error != 0)
		return (-error);
	if (sc->eromAddr == 0 || (sc->eromAddr & 3) != 0) {
		printf("cywfm: EROM pointer %#x not usable\n", sc->eromAddr);
		return (-EIO);
	}
	sc->eromWords = 0;
	do {
		do {
			if (sc->eromWords == CYWFM_EROM_MAX_WORDS) {
				printf("cywfm: no EROM end in %d words\n",
				    CYWFM_EROM_MAX_WORDS);
				return (-EFBIG);
			}
			error = cywfmBpRead32(sc,
			    sc->eromAddr + 4 * sc->eromWords, &word);
			if (error != 0)
				return (-error);
			sc->erom[sc->eromWords++] = word;
		} while (!cywfmEromIsEnd(word));
		n = cywfmEromParse(sc->erom, sc->eromWords, sc->cores,
		    CYWFM_MAX_CORES);
	} while (n == CYWFM_EROM_NO_END);
	return (n);
}

static int	cywfmCpuSelect(struct cywfmSoftc *sc);

/* Build the core list and locate the cores later stages need. */
int
cywfmCoresScan(struct cywfmSoftc *sc)
{
	const struct cywfmCore *c, *cc, *d11, *sdio;
	int n;
	u_int i;

	sc->d11Core = NULL;
	sc->sdioCore = NULL;
	if (sc->chipBusType != CYWFM_BUS_AXI) {
		printf("cywfm: backplane type %u has no EROM\n",
		    sc->chipBusType);
		return (ENXIO);
	}
	n = cywfmEromRead(sc);
	if (n < 0) {
		printf("cywfm: EROM at %#x not read (%d)\n", sc->eromAddr, n);
		return (EIO);
	}
	sc->numCores = n;
	printf("cywfm: EROM at %#x, %u words, %u cores\n", sc->eromAddr,
	    sc->eromWords, sc->numCores);
	for (i = 0; i < sc->numCores; i++) {
		c = &sc->cores[i];
		printf("cywfm: core %u: %#x %s rev %u designer %#x, "
		    "registers %#x, wrapper %#x\n", i, c->id, cywfmCoreName(c),
		    c->rev, c->designer, c->base, c->wrap);
	}

	cc = cywfmCoreFind(sc->cores, n, CYWFM_CORE_CHIPCOMMON);
	d11 = cywfmCoreFind(sc->cores, n, CYWFM_CORE_80211);
	sdio = cywfmCoreFind(sc->cores, n, CYWFM_CORE_SDIO_DEV);
	if (cc == NULL || d11 == NULL || sdio == NULL) {
		printf("cywfm: chip common, 802.11 or SDIO core missing\n");
		return (ENXIO);
	}
	if (!cywfmCoreUsable(cc) || !cywfmCoreUsable(d11) ||
	    !cywfmCoreUsable(sdio)) {
		printf("cywfm: chip common, 802.11 or SDIO core has no "
		    "register or wrapper region\n");
		return (ENXIO);
	}
	sc->d11Core = d11;
	sc->sdioCore = sdio;
	return (cywfmCpuSelect(sc));
}

/*
 * Choose the CPU operations from the core list: a Cortex-R4, or a
 * Cortex-M3 together with its memory core.  The softc gets the cores and
 * the operations only when all of them can be used, so that a stop after
 * a refusal has no CPU to halt.
 */
static int
cywfmCpuSelect(struct cywfmSoftc *sc)
{
	const struct cywfmCpuOps *ops;
	const struct cywfmCore *cpu, *mem;

	sc->cpuOps = NULL;
	sc->cpuCore = NULL;
	sc->memCore = NULL;
	mem = NULL;
	cpu = cywfmCoreFind(sc->cores, sc->numCores, CYWFM_CORE_ARM_CR4);
	if (cpu != NULL) {
		ops = &cywfmCr4Ops;
	} else {
		cpu = cywfmCoreFind(sc->cores, sc->numCores,
		    CYWFM_CORE_ARM_CM3);
		mem = cywfmCoreFind(sc->cores, sc->numCores,
		    CYWFM_CORE_SOCRAM);
		ops = &cywfmCm3Ops;
		if (cpu == NULL || mem == NULL) {
			printf("cywfm: no CPU the module can start: needs a "
			    "Cortex-R4, or a Cortex-M3 with a memory core\n");
			return (ENXIO);
		}
	}
	if (!cywfmCoreUsable(cpu) || (mem != NULL && !cywfmCoreUsable(mem))) {
		printf("cywfm: CPU or memory core has no register or "
		    "wrapper region\n");
		return (ENXIO);
	}
	sc->cpuCore = cpu;
	sc->memCore = mem;
	sc->cpuOps = ops;
	printf("cywfm: CPU %s\n", sc->cpuOps->name);
	return (0);
}

/* Reset the 802.11 core with its PHY clock on, as every halt does. */
int
cywfmD11Reset(struct cywfmSoftc *sc)
{

	return (cywfmCoreReset(sc, sc->d11Core,
	    CYWFM_IOCTL_D11_PHYRST | CYWFM_IOCTL_D11_PHYCLK,
	    CYWFM_IOCTL_D11_PHYCLK, CYWFM_IOCTL_D11_PHYCLK));
}

/*
 * Read and decode the chip ID register of the chip common core and
 * compare it with what the CIS card ID suggested.
 */
int
cywfmReadChipId(struct cywfmSoftc *sc)
{
	const struct cywfmChipInfo *info, *expected;
	struct cywfmChipId chip;
	uint32_t reg;
	int error;

	error = cywfmBpRead32(sc, CYWFM_CHIPCOMMON_BASE + CYWFM_CC_CHIPID,
	    &reg);
	if (error != 0) {
		printf("cywfm: chip ID read failed (error %d)\n", error);
		return (error);
	}
	cywfmChipIdDecode(reg, &chip);
	sc->chipIdReg = reg;
	sc->chipId = chip.id;
	sc->chipRev = chip.rev;
	sc->chipBusType = chip.busType;
	info = cywfmChipById(chip.id, chip.rev);
	strlcpy(sc->chipName, info != NULL ? info->name : "unknown",
	    sizeof(sc->chipName));
	printf("cywfm: chip %#x (%s) rev %u package %u, %u cores, "
	    "backplane type %u, register %#x\n", chip.id, sc->chipName,
	    chip.rev, chip.package, chip.numCores, chip.busType, reg);
	if (info != NULL && !info->tested)
		printf("cywfm: the %s has not been tested with this module\n",
		    info->name);
	expected = cywfmChipBySdioDevice(sc->device);
	if (expected != NULL && !cywfmChipSdioMatches(sc->device, chip.id))
		printf("cywfm: card ID %#x suggested chip %#x\n", sc->device,
		    expected->chipId);
	return (0);
}

/* Halt the CPU for firmware download and reset the 802.11 core. */
int
cywfmCpuHalt(struct cywfmSoftc *sc)
{
	int error;

	error = sc->cpuOps->halt(sc);
	if (error != 0) {
		printf("cywfm: CPU halt failed (error %d)\n", error);
		return (error);
	}
	sc->cpuHalted = true;
	return (0);
}

/* Size of the CPU's RAM from the chip; the base comes from the chip table. */
int
cywfmRamSize(struct cywfmSoftc *sc)
{
	const struct cywfmChipInfo *info;
	uint32_t size;
	u_int banks;
	int error;

	info = cywfmChipById(sc->chipId, (uint8_t)sc->chipRev);
	if (info == NULL) {
		printf("cywfm: RAM base of chip %#x unknown\n", sc->chipId);
		return (ENXIO);
	}
	error = sc->cpuOps->ramSize(sc, &size, &banks);
	if (error != 0)
		return (error);
	if (size == 0) {
		printf("cywfm: no RAM banks\n");
		return (EIO);
	}
	sc->ramBase = info->ramBase;
	sc->ramSize = size;
	printf("cywfm: RAM %u KB in %u banks at %#x\n", size / 1024, banks,
	    sc->ramBase);
	return (0);
}

/* hw.cywfm.cores: one line per core. */
static int
cywfmSysctlCores(SYSCTL_HANDLER_ARGS)
{
	struct cywfmSoftc *sc = arg1;
	const struct cywfmCore *c;
	struct sbuf sb;
	int error;
	u_int i;

	sbuf_new_for_sysctl(&sb, NULL, 256, req);
	for (i = 0; i < sc->numCores; i++) {
		c = &sc->cores[i];
		sbuf_printf(&sb, "\n%#x %s rev %u regs %#x wrap %#x", c->id,
		    cywfmCoreName(c), c->rev, c->base, c->wrap);
	}
	error = sbuf_finish(&sb);
	sbuf_delete(&sb);
	return (error);
}

/* hw.cywfm.erom: the EROM words as read, for test fixtures. */
static int
cywfmSysctlErom(SYSCTL_HANDLER_ARGS)
{
	struct cywfmSoftc *sc = arg1;

	return (SYSCTL_OUT(req, sc->erom, sc->eromWords * sizeof(uint32_t)));
}

SYSCTL_PROC(_hw_cywfm, OID_AUTO, cores,
    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, &cywfmSc, 0,
    cywfmSysctlCores, "A", "Cores found in the EROM");
SYSCTL_PROC(_hw_cywfm, OID_AUTO, erom,
    CTLTYPE_U32 | CTLFLAG_RD | CTLFLAG_MPSAFE, &cywfmSc, 0,
    cywfmSysctlErom, "IU", "EROM words as read from the chip");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, erom_addr, CTLFLAG_RD, &cywfmSc.eromAddr,
    0, "Backplane address of the EROM");
SYSCTL_BOOL(_hw_cywfm, OID_AUTO, cpu_halted, CTLFLAG_RD, &cywfmSc.cpuHalted,
    0, "CPU halted for firmware download");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ram_base, CTLFLAG_RD, &cywfmSc.ramBase, 0,
    "Backplane address of the CPU's RAM");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ram_size, CTLFLAG_RD, &cywfmSc.ramSize, 0,
    "Size of the CPU's RAM in bytes");
