/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: card identification.  CMD5 until the card is ready,
 * CMD3 and CMD7 to address and select it, the manufacturer tuple of the
 * common CIS.  Results go to the softc, from where cywfm.c exports them.
 * Bus "mmcbr" only; on "sdiob" the kernel has done this.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "cywfm_chip.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

#define	CYWFM_OCR_TRIES		100
#define	CYWFM_OCR_DELAY_MS	10

MALLOC_DECLARE(M_CYWFM);

/* CMD5 until the card reports that power-up has finished. */
int
cywfmOpCond(struct cywfmSoftc *sc)
{
	struct cywfmR4 r4;
	uint32_t resp, window;
	int error, tries;

	error = cywfmCommand(sc, IO_SEND_OP_COND, 0, MMC_RSP_R4 | MMC_CMD_BCR,
	    NULL, &resp);
	if (error != 0) {
		printf("cywfm: no answer to CMD5 (error %d)\n", error);
		return (error);
	}
	cywfmR4Decode(resp, &r4);
	sc->ocr = r4.ocr;
	sc->numFuncs = r4.numFuncs;
	window = cywfmOcrSelect(mmcbr_get_host_ocr(sc->mmcDev), r4.ocr);
	if (window == 0) {
		printf("cywfm: no common voltage, card OCR %#x\n", r4.ocr);
		return (ENXIO);
	}
	for (tries = 0; tries < CYWFM_OCR_TRIES; tries++) {
		error = cywfmCommand(sc, IO_SEND_OP_COND, window,
		    MMC_RSP_R4 | MMC_CMD_BCR, NULL, &resp);
		if (error != 0)
			return (error);
		cywfmR4Decode(resp, &r4);
		if (r4.ready) {
			printf("cywfm: SDIO card, %u function(s), OCR %#x%s\n",
			    r4.numFuncs, r4.ocr,
			    r4.memPresent ? ", memory present" : "");
			return (0);
		}
		cywfmDelayMs(CYWFM_OCR_DELAY_MS);
	}
	printf("cywfm: card did not become ready\n");
	return (ETIMEDOUT);
}

/* CMD3 for the relative address, CMD7 to select the card with it. */
int
cywfmSelect(struct cywfmSoftc *sc)
{
	uint32_t resp;

	if (cywfmCommand(sc, SD_SEND_RELATIVE_ADDR, 0, MMC_RSP_R6 | MMC_CMD_BCR,
	    NULL, &resp) != 0) {
		printf("cywfm: CMD3 failed\n");
		return (EIO);
	}
	sc->rca = cywfmR6Rca(resp);
	if (cywfmCommand(sc, MMC_SELECT_CARD, (uint32_t)sc->rca << 16,
	    MMC_RSP_R1B | MMC_CMD_AC, NULL, NULL) != 0) {
		printf("cywfm: CMD7 failed\n");
		return (EIO);
	}
	return (0);
}

/* Log whether the card ID is one the module knows. */
static void
cywfmCheckSupported(uint16_t device)
{
	const struct cywfmChipInfo *info;

	info = cywfmChipBySdioDevice(device);
	if (info != NULL)
		printf("cywfm: card ID %#06x is in the chip table (%s among "
		    "others); the chip ID register decides\n", device,
		    info->name);
	else
		printf("cywfm: card ID %#06x is not in the chip table\n",
		    device);
}

/* Read the common CIS and extract the manufacturer and card IDs. */
int
cywfmIdentify(struct cywfmSoftc *sc)
{
	struct cywfmCisInfo info;
	enum cywfmStatus status;
	uint8_t *cis, byte;
	uint32_t cisPtr;
	int error, i;

	cisPtr = 0;
	for (i = 0; i < 3; i++) {
		byte = 0;
		error = cywfmRwDirect(sc, false, 0, CYWFM_CCCR_CIS_POINTER + i,
		    &byte);
		if (error != 0)
			return (error);
		cisPtr |= (uint32_t)byte << (8 * i);
	}
	if (cisPtr == 0 || cisPtr > CYWFM_SDIO_MAX_ADDR - CYWFM_CIS_READ_LEN) {
		printf("cywfm: implausible CIS pointer %#x\n", cisPtr);
		return (EIO);
	}

	cis = malloc(CYWFM_CIS_READ_LEN, M_CYWFM, M_WAITOK | M_ZERO);
	error = 0;
	for (i = 0; i < CYWFM_CIS_READ_LEN && error == 0; i++)
		error = cywfmRwDirect(sc, false, 0, cisPtr + i, &cis[i]);
	if (error == 0) {
		status = cywfmCisParse(cis, CYWFM_CIS_READ_LEN, &info);
		if (status == CYWFM_OK) {
			sc->vendor = info.vendor;
			sc->device = info.device;
			printf("cywfm: vendor %#06x device %#06x\n",
			    info.vendor, info.device);
			cywfmCheckSupported(info.device);
		} else {
			printf("cywfm: CIS: %s\n", cywfmStatusName(status));
			error = EIO;
		}
	}
	free(cis, M_CYWFM);
	return (error);
}
