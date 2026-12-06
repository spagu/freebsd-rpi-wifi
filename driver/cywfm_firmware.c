/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the firmware files.  Picks their names from the chip table,
 * the board's own choices (cywfm_board.c) and the board name of the
 * device tree, loads them through firmware(9)
 * from /boot/firmware and packs the NVRAM text into the form the chip
 * takes (cywfm_fw.c).  Nothing here touches the chip.
 *
 * firmware(9) in FreeBSD 15.1 keeps a file read from /boot/firmware in
 * its table after the last firmware_put(): the put queues the unload
 * task only for an image that came from a module (kern/subr_firmware.c
 * 468-469), so the entry goes only when some other image's put runs
 * that task (lines 528-533).  A file changed on disk is in practice
 * seen only after a reboot, and a reload of the module does not read
 * it again.
 *
 * A name not yet in that table, and so every missing board-specific
 * name at each bring-up, goes to the firmware taskqueue, which takes the
 * kernel linker lock (kern/subr_firmware.c loadimage(), 15.1 lines
 * 347-359: linker_reference_module() before the file read) while the
 * caller sleeps without a limit (line 422).  A kldunload holds that lock
 * through the module's unload event, so the sdiob detach does not wait
 * long for a start thread in here: cywfmFirmwareReading().
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <machine/atomic.h>

#include <dev/ofw/openfirm.h>

#include "cywfm_board.h"
#include "cywfm_chip.h"
#include "cywfm_fw.h"
#include "cywfm_var.h"

MALLOC_DECLARE(M_CYWFM);
SYSCTL_DECL(_hw_cywfm);

SYSCTL_STRING(_hw_cywfm, OID_AUTO, board, CTLFLAG_RD, cywfmSc.board,
    sizeof(cywfmSc.board), "Board name from the device tree root, or "
    "from this tunable when there is no device tree");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, fw_bytes, CTLFLAG_RD,
    &cywfmSc.fwBytes[CYWFM_FW_CODE], 0, "Size of the firmware code file");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, clm_bytes, CTLFLAG_RD,
    &cywfmSc.fwBytes[CYWFM_FW_CLM], 0, "Size of the regulatory file");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, nvram_bytes, CTLFLAG_RD,
    &cywfmSc.nvramLen, 0, "Size of the packed NVRAM");

static volatile u_int cywfmFwReading;	/* inside firmware_get_flags() */

/* From any thread: a bring-up waits in firmware(9) for a file now. */
bool
cywfmFirmwareReading(void)
{

	return (atomic_load_acq_int(&cywfmFwReading) != 0);
}

static const char *const kindName[CYWFM_FW_NUM_KINDS] = {
	[CYWFM_FW_CODE] = "firmware",
	[CYWFM_FW_CLM] = "regulatory data",
	[CYWFM_FW_NVRAM] = "NVRAM",
};

/*
 * Board name of a machine without a device tree: the loader tunable
 * hw.cywfm.board, otherwise by the SMBIOS product name.
 */
static void
cywfmBoardNoTree(struct cywfmSoftc *sc)
{
	const char *name;
	char *product;

	if (TUNABLE_STR_FETCH("hw.cywfm.board", sc->board,
	    sizeof(sc->board)) != 0 && sc->board[0] != '\0')
		return;
	product = kern_getenv("smbios.system.product");
	name = cywfmBoardByProduct(product);
	if (name != NULL)
		strlcpy(sc->board, name, sizeof(sc->board));
	freeenv(product);
}

/*
 * Board name (first string of the root "compatible" property, or "" if
 * none) and the profile that goes with it.  Runs before anything
 * touches a pin.  A machine booted without a device tree (ACPI) has no
 * such property: there the loader tunable hw.cywfm.board gives the
 * name, in the device tree's spelling, or the SMBIOS product name
 * does.
 */
void
cywfmBoardDetect(struct cywfmSoftc *sc)
{
	phandle_t root;

	sc->board[0] = '\0';
	root = OF_finddevice("/");
	if (root == -1 ||
	    OF_getprop(root, "compatible", sc->board, sizeof(sc->board)) <= 0)
		cywfmBoardNoTree(sc);
	sc->board[sizeof(sc->board) - 1] = '\0';
	if (sc->board[0] != '\0' && !cywfmFwBoardValid(sc->board)) {
		printf("cywfm: board name \"%s\" not usable in a file name\n",
		    sc->board);
		sc->board[0] = '\0';
	}
	sc->boardInfo = cywfmBoardFind(sc->board);
	printf("cywfm: board %s, handled as %s\n", sc->board[0] != '\0' ?
	    sc->board : "unknown", sc->boardInfo->name);
}

/*
 * Load one file: the board-specific name first, then the plain one.
 * The missing-file message names every path tried.
 */
static int
cywfmFwGet(struct cywfmSoftc *sc, const char *base, enum cywfmFwKind kind)
{
	char boardName[CYWFM_FW_NAME_LEN], plainName[CYWFM_FW_NAME_LEN];
	char *name;

	boardName[0] = '\0';
	if (sc->board[0] != '\0')
		(void)cywfmFwName(boardName, sizeof(boardName), base,
		    sc->board, kind);
	if (cywfmFwName(plainName, sizeof(plainName), base, NULL, kind) != 0)
		return (ENAMETOOLONG);

	name = boardName[0] != '\0' ? boardName : plainName;
	atomic_store_rel_int(&cywfmFwReading, 1);
	sc->fw[kind] = firmware_get_flags(name, FIRMWARE_GET_NOWARN);
	if (sc->fw[kind] == NULL && name == boardName) {
		name = plainName;
		sc->fw[kind] = firmware_get_flags(name, FIRMWARE_GET_NOWARN);
	}
	atomic_store_rel_int(&cywfmFwReading, 0);
	if (sc->fw[kind] == NULL) {
		printf("cywfm: %s file missing: /boot/firmware/%s%s%s; "
		    "tools/fetch-firmware.sh installs it\n", kindName[kind],
		    boardName[0] != '\0' ? boardName : "",
		    boardName[0] != '\0' ? " or /boot/firmware/" : "",
		    plainName);
		return (ENOENT);
	}
	sc->fwBytes[kind] = sc->fw[kind]->datasize;
	printf("cywfm: %s: %s, %zu bytes\n", kindName[kind], name,
	    sc->fw[kind]->datasize);
	return (0);
}

/* Pack the NVRAM text into sc->nvram. */
static int
cywfmNvramLoad(struct cywfmSoftc *sc)
{
	const struct firmware *fw = sc->fw[CYWFM_FW_NVRAM];
	size_t size, len;
	int n;

	size = cywfmNvramPackedMax(fw->datasize);
	sc->nvram = malloc(size, M_CYWFM, M_WAITOK | M_ZERO);
	n = cywfmNvramPack(fw->data, fw->datasize, sc->nvram, size, &len);
	if (n < 0) {
		printf("cywfm: NVRAM %s not usable (parser error %d)\n",
		    fw->name, n);
		return (EINVAL);
	}
	sc->nvramLen = len;
	printf("cywfm: NVRAM packed: %d entries, %zu bytes\n", n, len);
	return (0);
}

/*
 * Load the three files of the chip, pack the NVRAM and place both in
 * the chip's RAM (sc->fwLayout).  On failure the files loaded so far
 * stay referenced until cywfmFirmwareRelease().
 */
int
cywfmFirmwareLoad(struct cywfmSoftc *sc)
{
	const struct cywfmChipInfo *info;
	const struct cywfmBoardFw *boardFw;
	const struct firmware *code;
	const char *fwBase;
	int error, kind, n;

	info = cywfmChipById(sc->chipId, (uint8_t)sc->chipRev);
	if (info == NULL || info->fwBase == NULL) {
		printf("cywfm: no firmware known for chip %#x rev %u\n",
		    sc->chipId, sc->chipRev);
		return (ENXIO);
	}
	/* The board's own choice for this chip goes before the chip table. */
	fwBase = info->fwBase;
	sc->fwHasClm = true;
	boardFw = cywfmBoardFwFind(sc->boardInfo, (uint16_t)sc->chipId,
	    (uint8_t)sc->chipRev);
	if (boardFw != NULL) {
		fwBase = boardFw->fwBase;
		sc->fwHasClm = boardFw->hasClm;
		printf("cywfm: on this board the chip takes %s files\n",
		    fwBase);
	}
	for (kind = 0; kind < CYWFM_FW_NUM_KINDS; kind++) {
		if (kind == CYWFM_FW_CLM && !sc->fwHasClm)
			continue;
		error = cywfmFwGet(sc, fwBase, kind);
		if (error != 0)
			return (error);
	}
	error = cywfmNvramLoad(sc);
	if (error != 0)
		return (error);
	code = sc->fw[CYWFM_FW_CODE];
	n = cywfmFwLayout(code->data, code->datasize, sc->nvramLen,
	    sc->ramBase, sc->ramSize, &sc->fwLayout);
	if (n != 0) {
		printf("cywfm: firmware (%zu bytes) and NVRAM (%u bytes) do "
		    "not fit RAM of %u bytes at %#x (layout error %d)\n",
		    code->datasize, sc->nvramLen, sc->ramSize, sc->ramBase, n);
		return (EFBIG);
	}
	return (0);
}

/* Drop the file references and the packed NVRAM. */
void
cywfmFirmwareRelease(struct cywfmSoftc *sc)
{
	int kind;

	for (kind = 0; kind < CYWFM_FW_NUM_KINDS; kind++) {
		if (sc->fw[kind] != NULL)
			firmware_put(sc->fw[kind], FIRMWARE_UNLOAD);
		sc->fw[kind] = NULL;
		sc->fwBytes[kind] = 0;
	}
	free(sc->nvram, M_CYWFM);
	sc->nvram = NULL;
	sc->nvramLen = 0;
}
