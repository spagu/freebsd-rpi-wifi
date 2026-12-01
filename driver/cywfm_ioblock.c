/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm, bus "mmcbr": CMD53 in block mode on function 2 (T57b), behind
 * the loader tunable hw.cywfm.f2_block.
 *
 * The tunable is -1 by default: the board profile's f2BlockOn decides
 * (cywfm_board.c).  0 is off and any other value on.
 *
 * Off: every CMD53 runs in byte mode of at most one block, as before
 * (cywfm_io.c).  On, and when the card says it
 * takes multi-block commands (CCCR card capability, SMB), cywfmF2Rw()
 * moves the whole 512-byte blocks of a transfer longer than one block
 * in one block-mode CMD53 of up to CYWFM_BLOCK_XFER_MAX bytes and the
 * rest in byte mode, the rule of the Linux SDIO core
 * (cywfmCmd53Next()).
 *
 * Why function 2 only: the controller driver of GENERIC, built without
 * MMCCAM, ignores the block size of a request and programs blocks of
 * min(len, 512) bytes, howmany(len, 512) of them, with the multi-block
 * mode above 512 bytes (dev/sdhci/sdhci.c of 15.1, sdhci_start_data()
 * lines 2010-2011, sdhci_set_transfer_mode() line 1731).  A block-mode
 * CMD53 of n blocks therefore matches the controller only when the
 * function's block size is 512, which is function 2's
 * (CYWFM_F2_BLOCK_SIZE, cywfmFunc2Enable()); function 1 runs at 64.
 * The request has no stop command, so the controller sends no CMD12.
 *
 * Run on the Pi 4, the Zero 2 W and the Pi 5: see docs/glom.md, section 4.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include <dev/mmc/bridge.h>
#include <dev/mmc/mmcreg.h>
#include <dev/mmc/mmcbrvar.h>

#include "cywfm_chip.h"
#include "cywfm_sdio.h"
#include "cywfm_var.h"

CTASSERT(CYWFM_BLOCK_XFER_MAX % CYWFM_F2_BLOCK_SIZE == 0);

static int	cywfmF2BlockTun = CYWFM_TUNE_BOARD;

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, f2_block, CTLFLAG_RDTUN, &cywfmF2BlockTun,
    0, "-1: board profile, 0: off, 1: CMD53 in block mode on function 2 "
    "(loader tunable, mmcbr)");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, f2_block_max, CTLFLAG_RD,
    &cywfmSc.f2BlockMax, 0,
    "Function 2 blocks per block-mode CMD53, 0: byte mode only");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, f2_block_cmds, CTLFLAG_RD,
    &cywfmSc.f2BlockCmds, 0, "Block-mode CMD53 sent on function 2");

/*
 * Hook of cywfmBusSetUp(), once the bus runs at its width and clock:
 * switch block mode on when the tunable asks for it and the card can.
 */
void
cywfmMmcbrBlockSetUp(struct cywfmSoftc *sc)
{
	uint8_t cap;

	sc->f2BlockMax = 0;
	sc->f2BlockCmds = 0;
	if (!cywfmBoardTune(cywfmF2BlockTun,
	    sc->bus->boardTune && sc->boardInfo->f2BlockOn))
		return;
	cap = 0;
	if (cywfmRwDirect(sc, false, 0, CYWFM_CCCR_CARD_CAP, &cap) != 0) {
		printf("cywfm: function 2 block mode off: card capability "
		    "not read\n");
		return;
	}
	if (!cywfmCardMultiBlock(cap)) {
		printf("cywfm: function 2 block mode off: card capability "
		    "%#x has no multi-block\n", cap);
		return;
	}
	sc->f2BlockMax = CYWFM_BLOCK_XFER_MAX / CYWFM_F2_BLOCK_SIZE;
	printf("cywfm: function 2 block mode on, up to %u blocks of %u "
	    "bytes per CMD53\n", sc->f2BlockMax, CYWFM_F2_BLOCK_SIZE);
}

/*
 * CMD53 in block mode: blocks of 512 bytes between buf and the FIFO at
 * addr of function 2.  The data passes through the softc's block
 * buffer, for the reason given at sc->reqBuf (cywfm_var.h).
 */
int
cywfmMmcbrRwBlocks(struct cywfmSoftc *sc, bool write, uint8_t func,
    uint32_t addr, void *buf, u_int blocks)
{
	struct mmc_data *data = &sc->reqData;
	uint32_t arg, resp;
	size_t len;
	uint8_t flags;
	int error;

	if (func != 2 || blocks == 0 || blocks > sc->f2BlockMax ||
	    !cywfmCmd53Arg(write, func, addr, true, false, blocks, &arg))
		return (EINVAL);
	len = (size_t)blocks * CYWFM_F2_BLOCK_SIZE;
	if (cywfmHostRequestStuck(sc))
		return (EBUSY);
	memset(data, 0, sizeof(*data));
	data->data = sc->reqBlockBuf;
	data->len = len;
	data->flags = write ? MMC_DATA_WRITE : MMC_DATA_READ;
	if (blocks > 1)
		data->flags |= MMC_DATA_MULTI;
	if (write)
		memcpy(sc->reqBlockBuf, buf, len);
	error = cywfmCommand(sc, SD_IO_RW_EXTENDED, arg,
	    MMC_RSP_R5 | MMC_CMD_ADTC, data, &resp);
	if (error != 0) {
		printf("cywfm: CMD53 fn %u addr %#x %u blocks: error %d\n",
		    func, addr, blocks, error);
		return (error);
	}
	sc->f2BlockCmds++;
	error = cywfmR5Status(SD_IO_RW_EXTENDED, func, addr, resp, &flags);
	if (error == 0 && !write)
		memcpy(buf, sc->reqBlockBuf, len);
	return (error);
}
