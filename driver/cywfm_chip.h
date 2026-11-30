/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Chip-side helpers with no kernel dependencies: backplane address
 * window arithmetic, the clock control register of SDIO function 1,
 * chip ID decoding and the table of known chips.  cywfm_chip.[ch] is
 * compiled into the kernel module and into the host tests (tests/).
 *
 * The chip's cores sit on an internal 32-bit bus, the backplane.  The
 * host reaches it through SDIO function 1: three window registers hold
 * bits 15-31 of a backplane address, and function 1 addresses 0x0000-
 * 0x7fff map to the 32 KB window.  Adding 0x8000 to that offset selects
 * 32-bit access, which register reads need.
 */

#ifndef _CYWFM_CHIP_H_
#define	_CYWFM_CHIP_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

/* Function 1 registers of the chip's SDIO core. */
#define	CYWFM_F1_SBADDR_LOW	0x1000a	/* window, address bit 15 */
#define	CYWFM_F1_SBADDR_MID	0x1000b	/* window, address bits 16-23 */
#define	CYWFM_F1_SBADDR_HIGH	0x1000c	/* window, address bits 24-31 */
#define	CYWFM_F1_WATERMARK	0x10008	/* function 2 receive watermark */
#define	CYWFM_F1_FRAMECTRL	0x1000d	/* frame control */
#define	CYWFM_F1_CHIPCLKCSR	0x1000e	/* chip clock control/status */
#define	CYWFM_F1_SLEEPCSR	0x1001f	/* sleep control/status */
#define	CYWFM_F1_RFRAMEBCLO	0x1001b	/* receive frame bytes left, low */
#define	CYWFM_F1_RFRAMEBCHI	0x1001c	/* receive frame bytes left, high */
#define	CYWFM_FRAMECTRL_RF_TERM	0x01	/* drop the rest of the receive frame */

/* Bits of the chip clock control/status register. */
#define	CYWFM_CLK_FORCE_ALP	0x01	/* keep the ALP clock running */
#define	CYWFM_CLK_FORCE_HT	0x02	/* keep the HT clock running */
#define	CYWFM_CLK_ALP_REQ	0x08	/* request the ALP clock */
#define	CYWFM_CLK_HT_REQ	0x10	/* request the HT clock */
#define	CYWFM_CLK_HW_REQ_OFF	0x20	/* ignore the chip's own requests */
#define	CYWFM_CLK_ALP_AVAIL	0x40	/* ALP clock is running */
#define	CYWFM_CLK_HT_AVAIL	0x80	/* HT clock is running */

/* Clock requests the module writes, in this order. */
#define	CYWFM_CLK_INIT_REQ	(CYWFM_CLK_HW_REQ_OFF | CYWFM_CLK_ALP_REQ)
#define	CYWFM_CLK_ALP_FORCED	(CYWFM_CLK_HW_REQ_OFF | CYWFM_CLK_FORCE_ALP)

/* Bits of the sleep control/status register. */
#define	CYWFM_SLEEP_KSO		0x01	/* keep the SDIO side on */
#define	CYWFM_SLEEP_DEVON	0x02	/* the chip reports it is on */

/* Backplane addresses. */
#define	CYWFM_BP_WINDOW_SIZE	0x8000
#define	CYWFM_BP_ACCESS_32	0x8000	/* function 1 offset flag */
#define	CYWFM_CHIPCOMMON_BASE	0x18000000u	/* chip common core */
#define	CYWFM_CC_CHIPID		0x00	/* chip ID register */
#define	CYWFM_BUS_AXI		1	/* backplane type with an EROM */

/*
 * Registers of the SDIO device core, offsets from its base, and the
 * values the module writes to start the firmware (as OpenBSD bwfm(4)
 * and Linux brcmfmac do).
 */
#define	CYWFM_SDIOD_INTSTATUS	0x20	/* interrupt status, write 1 clears */
#define	CYWFM_SDIOD_HOSTINTMASK	0x24	/* sources passed to the host */
#define	CYWFM_SDIOD_TOSBMBOX	0x40	/* mailbox interrupt to the chip */
#define	CYWFM_SDIOD_TOSBMBOXDATA 0x48	/* mailbox data to the chip */
#define	CYWFM_SDIOD_TOHOSTMBOXDATA 0x4c	/* mailbox data from the chip */
#define	CYWFM_SDIOD_INT_ALL	0xffffffffu
#define	CYWFM_SDIOD_INT_HMB_SW	0x000000f0u	/* firmware mailbox bits */
#define	CYWFM_SDIOD_INT_FC_STATE 0x00000010u	/* chip asks the host to wait */
#define	CYWFM_SDIOD_INT_FC_CHANGE 0x00000020u	/* that state changed */
#define	CYWFM_SDIOD_INT_FRAME	0x00000040u	/* frames waiting on function 2 */
#define	CYWFM_SDIOD_INT_HOST	0x00000080u	/* mailbox data waiting */
#define	CYWFM_SMB_INT_ACK	0x00000002u	/* host read the mailbox data */
#define	CYWFM_HMB_DATA_FWHALT	0x00000010u	/* firmware stopped (trap) */
#define	CYWFM_SDIOD_INT_CHIPACTIVE 0x20000000u	/* chip woke up */
#define	CYWFM_SDIOD_HOSTINTS	(CYWFM_SDIOD_INT_HMB_SW | \
				 CYWFM_SDIOD_INT_CHIPACTIVE)
#define	CYWFM_SDPCM_PROT_VERSION 4	/* framing version the host speaks */
#define	CYWFM_SDIOD_MBOX_VERSION(v) ((uint32_t)(v) << 16)
#define	CYWFM_WATERMARK		8	/* function 2 watermark, bytes */

/*
 * Function 2, the frame channel: block size and the address of its FIFO
 * (any address works; brcmfmac uses the 32-bit access flag over offset
 * 0, and so does the module).
 */
#define	CYWFM_F2_BLOCK_SIZE	512
#define	CYWFM_F2_FIFO_ADDR	CYWFM_BP_ACCESS_32

/* Decoded chip ID register of the chip common core. */
struct cywfmChipId {
	uint16_t	id;		/* chip number, e.g. 0x4345 */
	uint8_t		rev;		/* chip revision */
	uint8_t		package;	/* package option */
	uint8_t		numCores;	/* cores on the backplane */
	uint8_t		busType;	/* backplane type, 1 = AXI */
};

/* A chip the module knows by name. */
struct cywfmChipInfo {
	uint16_t	sdioDevice;	/* card ID in the CIS, 0 if not known */
	uint16_t	chipId;		/* chip number in the chip ID register */
	uint32_t	revMask;	/* chip revisions, bit n = revision n */
	uint32_t	ramBase;	/* backplane address of the CPU's RAM */
	const char	*name;
	const char	*fwBase;	/* firmware file base name */
	bool		tested;		/* has run on hardware */
	uint8_t		monFmt;		/* monitor frame format, below */
};

#define	CYWFM_CHIP_43430	0xa9a6	/* chip number 43430, decimal */

/*
 * How the firmware hands over a received frame after SET_MONITOR
 * (docs/monitor-mode.md section 8; parsed in cywfm_monframe.c):
 *   BARE   the frame alone, a signal written over its bytes 2-3, the FCS
 *          at the end covering the lost duration (BCM43430 family,
 *          measured on the Zero 2 W's 43436s, runs zm1 and zm2)
 *   RXSTS  a 64-byte receive status header, then the frame as received
 *          with its FCS (CYW43455, measured on the Pi 4, run mon3)
 */
#define	CYWFM_MON_FMT_BARE	0
#define	CYWFM_MON_FMT_RXSTS	1

uint32_t cywfmBpWindow(uint32_t addr);
void	cywfmBpWindowRegs(uint32_t window, uint8_t regs[3]);
bool	cywfmBpAddr(uint32_t addr, uint32_t *f1Addr);
bool	cywfmClkReqAccepted(uint8_t request, uint8_t readBack);
bool	cywfmClkAlpUp(uint8_t csr);
bool	cywfmSleepAwake(uint8_t csr);
bool	cywfmClkHtUp(uint8_t csr);
size_t	cywfmBpChunk(uint32_t addr, size_t left, size_t max);
void	cywfmChipIdDecode(uint32_t reg, struct cywfmChipId *chip);
const struct cywfmChipInfo *cywfmChipBySdioDevice(uint16_t sdioDevice);
bool	cywfmChipSdioMatches(uint16_t sdioDevice, uint16_t chipId);
const struct cywfmChipInfo *cywfmChipById(uint16_t chipId, uint8_t rev);

#endif /* _CYWFM_CHIP_H_ */
