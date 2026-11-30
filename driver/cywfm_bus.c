/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the way to the chip.  Everything above this file reaches the
 * chip through cywfmRwDirect() (CMD52) and cywfmRwExtended() (CMD53),
 * on function 2 also cywfmRwBlocks() (CMD53 in block mode, T57b);
 * what carries them is one set of bus operations (struct cywfmBusOps in
 * cywfm_var.h), chosen by the build:
 *
 *   mmcbr  cywfm_mmcbr.c: the classic MMC stack of GENERIC, where the
 *          module sends commands through the controller's bridge
 *          interface and does identification, pins and power itself
 *   sdiob  cywfm_sdiob.c: kernels with options MMCCAM, where the module
 *          is a driver on the kernel's SDIO bus
 *
 * hw.cywfm.bus names the one in use.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/sysctl.h>

#include "cywfm_sdio.h"
#include "cywfm_var.h"

SYSCTL_DECL(_hw_cywfm);

static int
cywfmBusNameSysctl(SYSCTL_HANDLER_ARGS)
{
	const struct cywfmBusOps *bus = cywfmSc.bus;
	char name[16];

	strlcpy(name, bus != NULL ? bus->name : "none", sizeof(name));
	return (sysctl_handle_string(oidp, name, sizeof(name), req));
}
SYSCTL_PROC(_hw_cywfm, OID_AUTO, bus, CTLTYPE_STRING | CTLFLAG_RD |
    CTLFLAG_MPSAFE, NULL, 0, cywfmBusNameSysctl, "A",
    "Bus layer in use: mmcbr (classic MMC stack) or sdiob (MMCCAM)");

/* CMD52: read or write one register byte. */
int
cywfmRwDirect(struct cywfmSoftc *sc, bool write, uint8_t func, uint32_t addr,
    uint8_t *data)
{

	return (sc->bus->rwDirect(sc, write, func, addr, data));
}

/*
 * CMD53: transfer len bytes (1 to CYWFM_XFER_MAX) between buf and the
 * card, starting at addr of function func.  With incrAddr the card
 * advances the address after each byte, otherwise it stays (a FIFO).
 */
int
cywfmRwExtended(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, bool incrAddr, void *buf, size_t len)
{

	if (len == 0 || len > CYWFM_XFER_MAX)
		return (EINVAL);
	return (sc->bus->rwExtended(sc, write, func, addr, incrAddr, buf,
	    len));
}

/*
 * CMD53 in block mode: blocks of the function's block size between buf
 * and the FIFO at addr of function func.  EOPNOTSUPP on a bus without
 * it; callers ask only when sc->f2BlockMax says it is on.
 */
int
cywfmRwBlocks(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, void *buf, u_int blocks)
{

	if (sc->bus->rwBlocks == NULL)
		return (EOPNOTSUPP);
	return (sc->bus->rwBlocks(sc, write, func, addr, buf, blocks));
}

/* True while a request was handed down and never came back. */
bool
cywfmRequestStuck(struct cywfmSoftc *sc)
{

	return (sc->bus->stuck != NULL && sc->bus->stuck(sc));
}

/* Keep other users of a shared controller away while commands run. */
void
cywfmBusHold(struct cywfmSoftc *sc, bool on)
{

	if (sc->bus->hold != NULL)
		sc->bus->hold(sc, on);
}

/* Card side of a bus width change: the bus interface control register. */
int
cywfmCardSetWidth(struct cywfmSoftc *sc, u_int width, uint8_t *written)
{
	uint8_t busIf;
	int error;

	busIf = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_BUS_IF, &busIf);
	if (error != 0)
		return (error);
	if (!cywfmBusIfValue(busIf, width, written))
		return (EINVAL);
	return (cywfmRwDirect(sc, true, 0, CYWFM_CCCR_BUS_IF, written));
}
