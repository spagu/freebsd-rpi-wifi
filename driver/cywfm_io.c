/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": SDIO I/O on top of the controller access in
 * cywfm_host.c: CMD52 (one register byte), CMD53 (a run of bytes) and
 * the switch of the bus to a wider data path and a faster clock.
 *
 * CMD53 runs in byte mode only.  The stock controller driver, built
 * without MMCCAM as in GENERIC, ignores the block size of a request: it
 * programs blocks of min(len, 512) bytes (dev/sdhci/sdhci.c,
 * sdhci_start_data).  Byte mode up to 512 bytes therefore maps onto one
 * controller block of exactly the requested length.  The card itself
 * takes at most the function's block size in byte mode (64 bytes on
 * function 1, see cywfmBpMemRw).  Block mode works only with a
 * function block size of 512, which function 2 has: it is in
 * cywfm_ioblock.c, behind hw.cywfm.f2_block (T57b).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "cywfm_hs.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

/*
 * The request buffer is aligned to its size (cywfm_var.h, T63); that
 * keeps it inside one page only while its size divides the page.
 */
CTASSERT(powerof2(CYWFM_XFER_MAX) && PAGE_SIZE % CYWFM_XFER_MAX == 0);

/* Check the flags of an R5 answer and log what went wrong. */
int
cywfmR5Status(uint32_t opcode, uint8_t func, uint32_t addr, uint32_t resp,
    uint8_t *data)
{
	enum cywfmStatus status;

	status = cywfmR5Check(resp, data);
	if (status != CYWFM_OK) {
		printf("cywfm: CMD%u fn %u addr %#x: %s\n", opcode, func, addr,
		    cywfmStatusName(status));
		return (EIO);
	}
	return (0);
}

/* CMD52: read or write one register byte. */
int
cywfmMmcbrRwDirect(struct cywfmSoftc *sc, bool write, uint8_t func, uint32_t addr,
    uint8_t *data)
{
	uint32_t arg, resp;
	int error;

	if (!cywfmCmd52Arg(write, func, addr, *data, &arg))
		return (EINVAL);
	error = cywfmCommand(sc, SD_IO_RW_DIRECT, arg,
	    MMC_RSP_R5 | MMC_CMD_AC, NULL, &resp);
	if (error != 0)
		return (error);
	return (cywfmR5Status(SD_IO_RW_DIRECT, func, addr, resp, data));
}

/*
 * CMD53 in byte mode: transfer len bytes (1-512) between buf and the
 * card, starting at addr of function func.  With incrAddr the card
 * advances the address after each byte, otherwise it stays (a FIFO).
 * The data passes through the softc buffer (see cywfm_var.h).
 */
int
cywfmMmcbrRwExtended(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, bool incrAddr, void *buf, size_t len)
{
	struct mmc_data *data = &sc->reqData;
	uint32_t arg, resp;
	uint8_t flags;
	int error;

	if (len == 0 || len > CYWFM_XFER_MAX ||
	    !cywfmCmd53Arg(write, func, addr, false, incrAddr, (uint32_t)len,
	    &arg))
		return (EINVAL);
	if (cywfmHostRequestStuck(sc))
		return (EBUSY);
	memset(data, 0, sizeof(*data));
	data->data = sc->reqBuf;
	data->len = len;
	data->flags = write ? MMC_DATA_WRITE : MMC_DATA_READ;
	if (write)
		memcpy(sc->reqBuf, buf, len);
	error = cywfmCommand(sc, SD_IO_RW_EXTENDED, arg,
	    MMC_RSP_R5 | MMC_CMD_ADTC, data, &resp);
	if (error != 0) {
		printf("cywfm: CMD53 fn %u addr %#x len %zu: error %d\n", func,
		    addr, len, error);
		return (error);
	}
	error = cywfmR5Status(SD_IO_RW_EXTENDED, func, addr, resp, &flags);
	if (error == 0 && !write)
		memcpy(buf, sc->reqBuf, len);
	return (error);
}

/*
 * Raise the bus to width bits (1 or 4) and the given clock.  The card
 * is switched first, over the command line, then the host; a read of
 * the register at the new settings confirms that the bus still works.
 * A card that cannot do 4 bits stays at 1.
 */
int
cywfmBusSetUp(struct cywfmSoftc *sc, u_int width, u_int clock)
{
	uint8_t cap, busIf, check;
	int error;

	if (width != 1 && width != 4) {
		printf("cywfm: bus width %u not supported\n", width);
		return (EINVAL);
	}
	if (width == 4) {
		cap = 0;
		error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_CARD_CAP, &cap);
		if (error != 0)
			return (error);
		if (!cywfmCard4Bit(cap)) {
			printf("cywfm: card capability %#x: 1-bit card\n", cap);
			width = 1;
		}
	}
	error = cywfmCardSetWidth(sc, width, &busIf);
	if (error != 0)
		return (error);
	sc->busFast = true;
	clock = cywfmClockSelect(clock, mmcbr_get_f_max(sc->mmcDev), false);
	sc->busClock = cywfmHostSetBus(sc, width, clock);
	sc->busWidth = width;

	check = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_BUS_IF, &check);
	if (error != 0) {
		printf("cywfm: no answer at %u bit, %u Hz\n", width,
		    sc->busClock);
		return (error);
	}
	if (check != busIf) {
		printf("cywfm: bus interface reads %#x, wrote %#x\n", check,
		    busIf);
		return (EIO);
	}
	printf("cywfm: bus %u bit, %u Hz\n", width, sc->busClock);
	cywfmMmcbrBlockSetUp(sc);
	return (0);
}

/*
 * Undo cywfmBusSetUp: card back to 1 bit, host to 1 bit and ID clock.
 * The host is not reconfigured under a request that is still in the
 * controller; a later unload attempt finishes the job.
 */
void
cywfmBusRestore(struct cywfmSoftc *sc)
{
	uint8_t busIf;

	if (!sc->busFast)
		return;
	cywfmHsDown(sc);
	(void)cywfmCardSetWidth(sc, 1, &busIf);
	if (cywfmHostRequestStuck(sc))
		return;
	sc->busClock = cywfmHostSetBus(sc, 1, SD_MMC_CARD_ID_FREQUENCY);
	sc->busWidth = 1;
	sc->busFast = false;
	sc->f2BlockMax = 0;
}
