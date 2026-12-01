/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: firmware download and start.  With the CPU halted
 * (cywfm_cores.c) and the files placed in RAM (sc->fwLayout,
 * cywfm_firmware.c):
 *
 *   cywfmFwDownload   write the code and the packed NVRAM, read both
 *                     back and compare (hw.cywfm.fw_verify)
 *   cywfmCpuStart     clear the SDIO core's interrupt status, write the
 *                     reset vector to address 0 (Cortex-R4 only),
 *                     release the CPU
 *   cywfmHtClock      request the HT clock and keep it forced on
 *   cywfmFunc2Enable  tell the firmware the framing version, set the
 *                     function 2 block size (CYWFM_F2_BLOCK_SIZE),
 *                     enable function 2, wait until it is ready, set the
 *                     interrupt sources of the SDIO core
 *
 * The order and the values follow OpenBSD bwfm(4) and Linux brcmfmac;
 * this code is written from that description.  The card interrupt
 * enables of the CCCR stay off: the module polls (iteration 5), and a
 * card interrupt would arrive on the interrupt shared with the SD card
 * (docs/hardware.md, Finding 4).
 *
 * Failure leaves the CPU halted (before cywfmCpuStart) or running
 * whatever it got; unload powers the chip down through WL_ON, and a
 * load without the WL_ON cycle resets the CPU core before the next
 * download, so a reload starts over either way.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include "cywfm_chip.h"
#include "cywfm_erom.h"
#include "cywfm_fw.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

#define	CYWFM_HT_TIMEOUT_MS	1000
#define	CYWFM_F2_TIMEOUT_MS	3000	/* as brcmfmac's F2 ready wait */
#define	CYWFM_FW_READY_MS	1000	/* first interrupt of a warm start */
#define	CYWFM_FW_READY_DELAY_MS	5
#define	CYWFM_F2_READY		(1u << 2)	/* CCCR I/O ready, function 2 */

SYSCTL_DECL(_hw_cywfm);

static int	cywfmFwVerify = 1;

SYSCTL_INT(_hw_cywfm, OID_AUTO, fw_verify, CTLFLAG_RWTUN, &cywfmFwVerify, 0,
    "Read the firmware and NVRAM back after download and compare");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, download_ms, CTLFLAG_RD,
    &cywfmSc.downloadMs, 0, "Time to write firmware and NVRAM, ms");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, verify_ms, CTLFLAG_RD, &cywfmSc.verifyMs,
    0, "Time to read them back and compare, ms (0: not checked)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ht_ms, CTLFLAG_RD, &cywfmSc.htMs, 0,
    "CPU release until the HT clock ran, ms");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, func2_ms, CTLFLAG_RD, &cywfmSc.func2Ms, 0,
    "Function 2 enable until ready, ms");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, reset_vector, CTLFLAG_RD,
    &cywfmSc.fwLayout.resetVector, 0, "First word of the firmware code");

static sbintime_t cywfmStartTime;	/* CPU released */

static u_int
cywfmMsSince(sbintime_t start)
{

	return ((u_int)sbttoms(sbinuptime() - start));
}

/* Read len bytes of chip memory at addr back and compare with want. */
static int
cywfmMemVerify(struct cywfmSoftc *sc, const char *what, uint32_t addr,
    const uint8_t *want, size_t len)
{
	uint8_t buf[CYWFM_XFER_MAX];
	size_t chunk, i, off;
	int error;

	for (off = 0; off < len; off += chunk) {
		chunk = MIN(len - off, sizeof(buf));
		error = cywfmBpMemRw(sc, false, addr + off, buf, chunk);
		if (error != 0) {
			printf("cywfm: %s read-back failed at %#zx (error "
			    "%d)\n", what, addr + off, error);
			return (error);
		}
		if (memcmp(buf, want + off, chunk) == 0)
			continue;
		for (i = 0; buf[i] == want[off + i]; i++)
			;
		printf("cywfm: %s differs at %#zx: wrote %#04x, reads "
		    "%#04x\n", what, addr + off + i, want[off + i], buf[i]);
		return (EIO);
	}
	return (0);
}

/*
 * The firmware replaces the NVRAM trailer in the last word of RAM with
 * a pointer to its shared area once it runs.  Log which of the two the
 * word holds; it tells a CPU that never ran from one that stopped later.
 */
static void
cywfmFwRanCheck(struct cywfmSoftc *sc)
{
	const struct cywfmFwLayout *lay = &sc->fwLayout;
	uint32_t last, trailer;

	trailer = le32dec(sc->nvram + lay->nvramLen - 4);
	if (cywfmBpRead32(sc, lay->nvramAddr + lay->nvramLen - 4, &last) != 0)
		return;
	printf("cywfm: last RAM word %#x: %s\n", last, last == trailer ?
	    "NVRAM trailer, the firmware has not run" :
	    "changed, the firmware ran");
}

/*
 * The pointer word, the shared area and the trap record of the firmware
 * that halted, from the poll thread, which owns the bus.  Every address
 * and length that comes from the chip is checked by the cywfm_fw.c
 * helpers before it is used; the assert strings are not followed.  At
 * most 5 bus commands.  A failed or implausible read returns its reason
 * and changes nothing else.
 */
static int
cywfmTrapReadRun(struct cywfmSoftc *sc, struct cywfmTrapRec *tr)
{
	uint8_t buf[CYWFM_TRAP_REC_LEN];
	uint32_t addr, shared, trapAddr, word;
	unsigned int n;
	int error, first;
	bool found, hasTrap;

	first = 0;
	found = false;
	shared = 0;
	for (n = 0; n < CYWFM_TRAP_READ_CANDIDATES && !found; n++) {
		error = cywfmTrapPointerAddr(sc->ramBase, sc->ramSize, n,
		    &addr);
		if (error == 0)
			error = cywfmBpRead32(sc, addr, &word);
		if (error == 0)
			error = cywfmTrapSharedAddr(word, sc->ramBase,
			    sc->ramSize, &shared);
		if (error == 0) {
			found = true;
			continue;
		}
		if (first == 0)
			first = error;
		if (error > 0)
			break;		/* the bus failed: no second try */
	}
	if (!found)
		return (first);
	error = cywfmBpMemRw(sc, false, shared, buf, CYWFM_TRAP_SHARED_LEN);
	if (error != 0)
		return (error);
	trapAddr = 0;
	hasTrap = false;
	error = cywfmTrapShared(buf, CYWFM_TRAP_SHARED_LEN, sc->ramBase,
	    sc->ramSize, tr, &trapAddr, &hasTrap);
	if (error != 0)
		return (error);
	if (!hasTrap)
		return (0);		/* an assert flagged, no trap record */
	error = cywfmBpMemRw(sc, false, trapAddr, buf, CYWFM_TRAP_REC_LEN);
	if (error != 0)
		return (error);
	return (cywfmTrapRecord(buf, CYWFM_TRAP_REC_LEN, tr));
}

int
cywfmTrapRead(struct cywfmSoftc *sc, struct cywfmTrapRec *tr)
{
	int error;

	memset(tr, 0, sizeof(*tr));
	error = cywfmTrapReadRun(sc, tr);
	if (error != 0 && cywfmDebug != 0)
		printf("cywfm: trap record: not read (%s %d)\n",
		    error < 0 ? "code" : "error", error);
	return (error);
}

/*
 * A chip that is not power-cycled between loads (Pi 5) still shows the
 * HT clock and "function 2 ready" of the firmware before, so both pass
 * before the new firmware listens, and the first frame written then
 * fails or is lost.  Wait for the first mailbox or frame interrupt of
 * the new firmware (it reports "ready" through the mailbox); the bits
 * stay set for the poll thread.  A firmware that raises none is given
 * the whole time and then used as before.
 */
static void
cywfmFwReadyWait(struct cywfmSoftc *sc)
{
	sbintime_t start;
	uint32_t status;

	start = sbinuptime();
	status = 0;
	do {
		if (cywfmBpRead32(sc, sc->sdioCore->base +
		    CYWFM_SDIOD_INTSTATUS, &status) != 0)
			return;
		if ((status & CYWFM_SDIOD_INT_HMB_SW) != 0) {
			printf("cywfm: chip not power-cycled: first "
			    "interrupt of the firmware %u ms after function "
			    "2\n", cywfmMsSince(start));
			return;
		}
		cywfmDelayMs(CYWFM_FW_READY_DELAY_MS);
	} while (cywfmMsSince(start) < CYWFM_FW_READY_MS);
	printf("cywfm: chip not power-cycled: no interrupt of the firmware "
	    "in %u ms, status %#x\n", cywfmMsSince(start), status);
}

/* Write the code and the NVRAM, then check both if hw.cywfm.fw_verify. */
int
cywfmFwDownload(struct cywfmSoftc *sc)
{
	const struct cywfmFwLayout *lay = &sc->fwLayout;
	const uint8_t *code = sc->fw[CYWFM_FW_CODE]->data;
	sbintime_t start;
	int error;

	sc->downloadMs = sc->verifyMs = 0;
	start = sbinuptime();
	sc->ioQuiet = true;
	error = cywfmBpMemRw(sc, true, lay->codeAddr, __DECONST(void *, code),
	    lay->codeLen);
	if (error == 0)
		error = cywfmBpMemRw(sc, true, lay->nvramAddr, sc->nvram,
		    lay->nvramLen);
	sc->ioQuiet = false;
	if (error != 0) {
		printf("cywfm: download failed (error %d)\n", error);
		return (error);
	}
	sc->downloadMs = cywfmMsSince(start);
	printf("cywfm: firmware %u bytes at %#x, NVRAM %u bytes at %#x, "
	    "written in %u ms\n", lay->codeLen, lay->codeAddr, lay->nvramLen,
	    lay->nvramAddr, sc->downloadMs);
	if (cywfmDebug)
		printf("cywfm: image of %u bytes written in about %u commands "
		    "of up to %u bytes; per-command lines are off during the "
		    "download and the read-back\n", lay->codeLen +
		    lay->nvramLen, howmany(lay->codeLen, CYWFM_F1_BLOCK_SIZE) +
		    howmany(lay->nvramLen, CYWFM_F1_BLOCK_SIZE),
		    (u_int)CYWFM_F1_BLOCK_SIZE);

	if (!cywfmFwVerify) {
		printf("cywfm: read-back check off (hw.cywfm.fw_verify=0)\n");
		return (0);
	}
	start = sbinuptime();
	sc->ioQuiet = true;
	error = cywfmMemVerify(sc, "firmware", lay->codeAddr, code,
	    lay->codeLen);
	if (error == 0)
		error = cywfmMemVerify(sc, "NVRAM", lay->nvramAddr, sc->nvram,
		    lay->nvramLen);
	sc->ioQuiet = false;
	if (error != 0)
		return (error);
	sc->verifyMs = cywfmMsSince(start);
	printf("cywfm: read-back matches, checked in %u ms\n", sc->verifyMs);
	return (0);
}

/*
 * Clear the SDIO core's interrupts, write the reset vector if the CPU
 * takes one (cpuOps), run the CPU.
 */
int
cywfmCpuStart(struct cywfmSoftc *sc)
{
	uint32_t vector;
	int error;

	vector = 0;
	error = cywfmBpWrite32(sc, sc->sdioCore->base + CYWFM_SDIOD_INTSTATUS,
	    CYWFM_SDIOD_INT_ALL);
	if (error == 0 && sc->cpuOps->resetVector) {
		error = cywfmBpWrite32(sc, 0, sc->fwLayout.resetVector);
		if (error == 0)
			error = cywfmBpRead32(sc, 0, &vector);
	}
	if (error != 0) {
		printf("cywfm: reset vector not written (error %d)\n", error);
		return (error);
	}
	error = sc->cpuOps->release(sc);
	if (error != 0) {
		printf("cywfm: CPU not released (error %d)\n", error);
		return (error);
	}
	cywfmStartTime = sbinuptime();
	sc->cpuHalted = false;
	if (sc->cpuOps->resetVector)
		printf("cywfm: CPU released, reset vector %#x (reads %#x)\n",
		    sc->fwLayout.resetVector, vector);
	else
		printf("cywfm: CPU released, it starts at the RAM base\n");
	return (0);
}

/*
 * Poll the byte at addr of function func until a bit of mask is set or
 * timeoutMs passed.  *val holds the last value read.
 */
static int
cywfmPollByte(struct cywfmSoftc *sc, uint8_t func, uint32_t addr,
    uint8_t mask, u_int timeoutMs, uint8_t *val)
{
	sbintime_t start;
	int error;

	start = sbinuptime();
	for (;;) {
		*val = 0;
		error = cywfmRwDirect(sc, false, func, addr, val);
		if (error != 0)
			return (error);
		if ((*val & mask) != 0)
			return (0);
		if (cywfmMsSince(start) >= timeoutMs)
			return (ETIMEDOUT);
		cywfmDelayMs(1);
	}
}

/* Request the HT clock from the started chip and keep it forced on. */
int
cywfmHtClock(struct cywfmSoftc *sc)
{
	uint8_t csr;
	int error;

	csr = CYWFM_CLK_HT_REQ;
	error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error == 0)
		error = cywfmPollByte(sc, 1, CYWFM_F1_CHIPCLKCSR,
		    CYWFM_CLK_HT_AVAIL, CYWFM_HT_TIMEOUT_MS, &csr);
	sc->htMs = cywfmMsSince(cywfmStartTime);
	if (error != 0) {
		printf("cywfm: HT clock not up %u ms after start, clock CSR "
		    "%#x (error %d)\n", sc->htMs, csr, error);
		cywfmFwRanCheck(sc);
		return (error);
	}
	csr |= CYWFM_CLK_FORCE_HT;
	error = cywfmRwDirect(sc, true, 1, CYWFM_F1_CHIPCLKCSR, &csr);
	if (error != 0)
		return (error);
	printf("cywfm: HT clock up %u ms after start\n", sc->htMs);
	return (0);
}

/*
 * Enable function 2, the frame channel, once the firmware is up, and
 * pass the firmware's mailbox and wake-up interrupts to the host side of
 * the SDIO core.
 */
int
cywfmFunc2Enable(struct cywfmSoftc *sc)
{
	sbintime_t start;
	uint32_t base = sc->sdioCore->base;
	uint8_t ready, mark;
	int error;

	error = cywfmBpWrite32(sc, base + CYWFM_SDIOD_TOSBMBOXDATA,
	    CYWFM_SDIOD_MBOX_VERSION(CYWFM_SDPCM_PROT_VERSION));
	if (error != 0)
		return (error);
	error = cywfmFuncSetBlockSize(sc, 2, CYWFM_F2_BLOCK_SIZE);
	if (error != 0)
		return (error);
	start = sbinuptime();
	error = cywfmFuncSetEnable(sc, 2, true);
	if (error != 0)
		return (error);
	sc->func2Enabled = true;
	ready = 0;
	error = cywfmPollByte(sc, 0, CYWFM_CCCR_IO_READY, CYWFM_F2_READY,
	    CYWFM_F2_TIMEOUT_MS, &ready);
	sc->func2Ms = cywfmMsSince(start);
	if (error != 0) {
		printf("cywfm: function 2 not ready after %u ms, I/O ready %#x "
		    "(error %d)\n", sc->func2Ms, ready, error);
		cywfmFwRanCheck(sc);
		return (error);
	}
	mark = CYWFM_WATERMARK;
	error = cywfmBpWrite32(sc, base + CYWFM_SDIOD_HOSTINTMASK,
	    CYWFM_SDIOD_HOSTINTS);
	if (error == 0)
		error = cywfmRwDirect(sc, true, 1, CYWFM_F1_WATERMARK, &mark);
	if (error != 0) {
		printf("cywfm: interrupt mask or watermark not set (error "
		    "%d)\n", error);
		return (error);
	}
	printf("cywfm: function 2 ready after %u ms, %u ms after start\n",
	    sc->func2Ms, cywfmMsSince(cywfmStartTime));
	cywfmFwRanCheck(sc);
	if (sc->bus->warm || sc->warmChip)
		cywfmFwReadyWait(sc);
	return (0);
}
