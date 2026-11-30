/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: diagnostics that do not touch the Wi-Fi chip.
 *
 * The reset status register of the BCM2711 power management block keeps
 * its value across a reset, so it tells after the fact whether the last
 * restart was a power-on (power loss, brown-out) or a reset requested by
 * software or the watchdog (reboot, panic).  The stock watchdog driver
 * maps the block but does not export the register.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/sysctl.h>

#include <vm/vm.h>
#include <vm/pmap.h>

#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus.h>
#include <dev/ofw/ofw_bus_subr.h>

#include "cywfm_var.h"

#define	CYWFM_SOC_COMPAT	"brcm,bcm2711"
#define	CYWFM_PM_BASE		0xfe100000ul	/* power management block */
#define	CYWFM_PM_RSTS		0x20		/* reset status */

static u_int	cywfmResetStatus;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_UINT(_hw_cywfm, OID_AUTO, reset_status, CTLFLAG_RD, &cywfmResetStatus,
    0, "PM_RSTS read at load: 0x1000 power-on, other bits a requested reset");

/* Read PM_RSTS once; the address is valid on the BCM2711 only. */
void
cywfmDiagResetStatus(void)
{
	char *regs;

	if (!ofw_bus_node_is_compatible(OF_finddevice("/"), CYWFM_SOC_COMPAT))
		return;
	regs = pmap_mapdev(CYWFM_PM_BASE, PAGE_SIZE);
	cywfmResetStatus = *(volatile uint32_t *)(regs + CYWFM_PM_RSTS);
	pmap_unmapdev(regs, PAGE_SIZE);
	printf("cywfm: reset status %#x\n", cywfmResetStatus);
}
