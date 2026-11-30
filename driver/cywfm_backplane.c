/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: SDIO function 1, the chip's backplane clock, 32-bit access to
 * backplane registers and transfers to and from the chip's memory.
 *
 * Function 1 is the chip's window onto its internal bus (cywfm_chip.h).
 * Before any backplane register answers, the chip has to run its ALP
 * clock: the host requests it in the clock control register of function
 * 1, waits until the chip reports it running and then keeps it forced
 * on.  Every step leaves a flag in the softc so that
 * cywfmBackplaneDown() undoes exactly what was done.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_chip.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

/*
 * Function 1 block size.  It also caps a byte-mode CMD53: the card takes
 * at most min(block size, 512) bytes in one (the 512-byte write of the
 * first iteration 4b run failed with EIO).
 */
#define	CYWFM_F1_BLOCK_SIZE	64
#define	CYWFM_READY_TRIES	100
#define	CYWFM_READY_DELAY_MS	10
#define	CYWFM_ALP_TRIES		100
#define	CYWFM_ALP_DELAY_MS	1
#define	CYWFM_KSO_TRIES		50
#define	CYWFM_KSO_DELAY_MS	2

/* Set or clear the enable bit of function func in the CCCR. */
int
cywfmFuncSetEnable(struct cywfmSoftc *sc, uint8_t func, bool on)
{
	uint8_t enable;
	int error;

	enable = 0;
	error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_IO_ENABLE, &enable);
	if (error != 0)
		return (error);
	if (on)
		enable |= 1u << func;
	else
		enable &= ~(1u << func);
	return (cywfmRwDirect(sc, true, 0, CYWFM_CCCR_IO_ENABLE, &enable));
}

/*
 * Set the block size of function func: through the bus layer where the
 * kernel keeps its own copy of it, otherwise into the function's FBR.
 */
int
cywfmFuncSetBlockSize(struct cywfmSoftc *sc, uint8_t func, uint16_t size)
{
	uint32_t addr;
	uint8_t byte;
	int error;

	if (sc->bus->setBlockSize != NULL)
		return (sc->bus->setBlockSize(sc, func, size));
	if (!cywfmBlockSizeAddr(func, &addr))
		return (EINVAL);
	byte = size & 0xff;
	error = cywfmRwDirect(sc, true, 0, addr, &byte);
	byte = size >> 8;
	if (error == 0)
		error = cywfmRwDirect(sc, true, 0, addr + 1, &byte);
	if (error != 0)
		printf("cywfm: cannot set the function %u block size\n", func);
	return (error);
}

/* Set the block size of function 1, enable it and wait until ready. */
int
cywfmFunc1Enable(struct cywfmSoftc *sc)
{
	uint8_t ready;
	int error, tries;

	error = cywfmFuncSetBlockSize(sc, 1, CYWFM_F1_BLOCK_SIZE);
	if (error != 0)
		return (error);

	error = cywfmFuncSetEnable(sc, 1, true);
	if (error != 0)
		return (error);
	sc->func1Enabled = true;
	for (tries = 0; tries < CYWFM_READY_TRIES; tries++) {
		ready = 0;
		error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_IO_READY,
		    &ready);
		if (error != 0)
			return (error);
		if (ready & (1u << 1)) {
			printf("cywfm: function 1 ready\n");
			return (0);
		}
		cywfmDelayMs(CYWFM_READY_DELAY_MS);
	}
	printf("cywfm: function 1 did not become ready\n");
	return (ETIMEDOUT);
}

/*
 * Set the keep-SDIO-on bit until the chip reports its SDIO side awake,
 * at most CYWFM_KSO_TRIES times CYWFM_KSO_DELAY_MS.  *csr is the last
 * sleep CSR read, *tries the polls it took.  No message: the load
 * (cywfmKeepSdioOn()) and the bus sleep (cywfm_sleepbus.c) log.
 */
int
cywfmKsoWake(struct cywfmSoftc *sc, uint8_t *csr, int *tries)
{
	int error = 0;

	for (*tries = 0; *tries < CYWFM_KSO_TRIES; (*tries)++) {
		*csr = CYWFM_SLEEP_KSO;
		error = cywfmRwDirect(sc, true, 1, CYWFM_F1_SLEEPCSR, csr);
		*csr = 0;
		if (error == 0)
			error = cywfmRwDirect(sc, false, 1, CYWFM_F1_SLEEPCSR,
			    csr);
		if (error == 0 && cywfmSleepAwake(*csr))
			return (0);
		cywfmDelayMs(CYWFM_KSO_DELAY_MS);
	}
	return (error != 0 ? error : ETIMEDOUT);
}

/*
 * Tell the chip to keep its SDIO side awake and wait until it says it
 * is.  A firmware that ran before may have let the chip sleep; no
 * backplane register answers then.  Needed only where the chip is not
 * power-cycled between loads.
 */
int
cywfmKeepSdioOn(struct cywfmSoftc *sc)
{
	uint8_t csr;
	int error, tries;

	error = cywfmKsoWake(sc, &csr, &tries);
	if (error == 0) {
		if (tries != 0 || cywfmDebug)
			printf("cywfm: SDIO side awake after %d poll(s), "
			    "sleep CSR %#x\n", tries, csr);
		return (0);
	}
	printf("cywfm: chip does not wake up, sleep CSR %#x (error %d); "
	    "a power cycle of the board resets it\n", csr, error);
	return (error);
}

/* Request the ALP clock, wait for it and keep it forced on. */
int
cywfmAlpClock(struct cywfmSoftc *sc)
{
	uint8_t csr;
	int error, tries;

	csr = CYWFM_CLK_INIT_REQ;
	error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error != 0)
		return (error);
	sc->alpForced = true;
	csr = 0;
	error = cywfmRwDirect(sc, false, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error != 0)
		return (error);
	if (!cywfmClkReqAccepted(CYWFM_CLK_INIT_REQ, csr)) {
		printf("cywfm: clock request %#x not taken, reads %#x\n",
		    CYWFM_CLK_INIT_REQ, csr);
		return (EIO);
	}
	for (tries = 0; !cywfmClkAlpUp(csr); tries++) {
		if (tries == CYWFM_ALP_TRIES) {
			printf("cywfm: ALP clock not up, clock CSR %#x\n",
			    csr);
			return (ETIMEDOUT);
		}
		cywfmDelayMs(CYWFM_ALP_DELAY_MS);
		error = cywfmRwDirect(sc, false, 1, CYWFM_F1_CHIPCLKCSR, &csr);
		if (error != 0)
			return (error);
	}
	csr = CYWFM_CLK_ALP_FORCED;
	error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error != 0)
		return (error);
	printf("cywfm: ALP clock up after %d poll(s)\n", tries);
	return (0);
}

/* Point the function 1 window at the 32 KB that hold addr. */
static int
cywfmBpSetWindow(struct cywfmSoftc *sc, uint32_t addr)
{
	static const uint32_t regAddr[3] = {
		CYWFM_F1_SBADDR_LOW, CYWFM_F1_SBADDR_MID, CYWFM_F1_SBADDR_HIGH
	};
	uint32_t window;
	uint8_t regs[3];
	int error, i;

	window = cywfmBpWindow(addr);
	if (sc->bpWindowValid && sc->bpWindow == window)
		return (0);
	sc->bpWindowValid = false;
	cywfmBpWindowRegs(window, regs);
	for (i = 0; i < 3; i++) {
		error = cywfmRwDirect(sc, true, 1, regAddr[i], &regs[i]);
		if (error != 0)
			return (error);
	}
	sc->bpWindow = window;
	sc->bpWindowValid = true;
	return (0);
}

/* 32-bit read or write of the backplane register at addr. */
static int
cywfmBpAccess32(struct cywfmSoftc *sc, bool write, uint32_t addr,
    uint8_t buf[4])
{
	uint32_t f1Addr;
	int error;

	if (!cywfmBpAddr(addr, &f1Addr))
		return (EINVAL);
	error = cywfmBpSetWindow(sc, addr);
	if (error != 0)
		return (error);
	return (cywfmRwExtended(sc, write, 1, f1Addr, true, buf, 4));
}

int
cywfmBpRead32(struct cywfmSoftc *sc, uint32_t addr, uint32_t *val)
{
	uint8_t buf[4];
	int error;

	error = cywfmBpAccess32(sc, false, addr, buf);
	if (error == 0)
		*val = le32dec(buf);
	return (error);
}

int
cywfmBpWrite32(struct cywfmSoftc *sc, uint32_t addr, uint32_t val)
{
	uint8_t buf[4];

	le32enc(buf, val);
	return (cywfmBpAccess32(sc, true, addr, buf));
}

/*
 * Move len bytes between buf and backplane memory at addr (4-byte
 * aligned), in commands of at most CYWFM_F1_BLOCK_SIZE bytes that do
 * not cross a window.  A last piece that is not whole words goes through a
 * bounce buffer: a write pads it with zeros, a read drops the extra
 * bytes, so up to three bytes after addr + len are written or read.
 */
int
cywfmBpMemRw(struct cywfmSoftc *sc, bool write, uint32_t addr, void *buf,
    size_t len)
{
	uint8_t bounce[CYWFM_F1_BLOCK_SIZE];
	uint8_t *p = buf;
	uint32_t f1Addr;
	size_t chunk, xfer;
	int error;

	if ((addr & 3) != 0)
		return (EINVAL);
	while (len > 0) {
		chunk = cywfmBpChunk(addr, len, CYWFM_F1_BLOCK_SIZE);
		xfer = roundup2(chunk, 4);
		(void)cywfmBpAddr(addr, &f1Addr);
		error = cywfmBpSetWindow(sc, addr);
		if (error != 0)
			return (error);
		if (xfer == chunk) {
			error = cywfmRwExtended(sc, write, 1, f1Addr, true, p,
			    xfer);
		} else {
			memset(bounce, 0, xfer);
			if (write)
				memcpy(bounce, p, chunk);
			error = cywfmRwExtended(sc, write, 1, f1Addr, true,
			    bounce, xfer);
			if (error == 0 && !write)
				memcpy(p, bounce, chunk);
		}
		if (error != 0)
			return (error);
		addr += chunk;
		p += chunk;
		len -= chunk;
	}
	return (0);
}

/*
 * Undo cywfmFunc2Enable, cywfmAlpClock (which also drops a forced HT
 * clock) and cywfmFunc1Enable; errors are only logged.
 */
void
cywfmBackplaneDown(struct cywfmSoftc *sc)
{
	uint8_t csr;

	sc->bpWindowValid = false;
	if (sc->func2Enabled) {
		if (cywfmFuncSetEnable(sc, 2, false) != 0)
			printf("cywfm: cannot disable function 2\n");
		sc->func2Enabled = false;
	}
	if (sc->alpForced) {
		csr = 0;
		if (cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr) != 0)
			printf("cywfm: cannot release the ALP clock\n");
		sc->alpForced = false;
	}
	if (sc->func1Enabled) {
		if (cywfmFuncSetEnable(sc, 1, false) != 0)
			printf("cywfm: cannot disable function 1\n");
		sc->func1Enabled = false;
	}
}
