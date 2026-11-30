/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * SDIO protocol helpers with no kernel dependencies: command argument
 * encoding, response decoding, CIS parsing and the values written to
 * the card's common registers to change the bus.  Implemented in
 * cywfm_sdio.c (commands, responses) and cywfm_cccr.c (card registers);
 * both are compiled into the kernel module and into the host test
 * binary (tests/).
 *
 * Bit layouts follow the SDIO Simplified Specification, Part E1.
 */

#ifndef _CYWFM_SDIO_H_
#define	_CYWFM_SDIO_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_SDIO_MAX_FUNC	7
#define	CYWFM_SDIO_MAX_ADDR	0x1ffff

/* Card Common Control Registers (function 0). */
#define	CYWFM_CCCR_REVISION	0x00
#define	CYWFM_CCCR_IO_ENABLE	0x02
#define	CYWFM_CCCR_IO_READY	0x03
#define	CYWFM_CCCR_IO_ABORT	0x06
#define	CYWFM_CCCR_IO_ABORT_RES	0x08	/* I/O card reset */
#define	CYWFM_CCCR_BUS_IF	0x07	/* bus interface control */
#define	CYWFM_CCCR_CARD_CAP	0x08
#define	CYWFM_CCCR_CARD_CAP_SMB	0x02	/* multi-block CMD53 (block mode) */
#define	CYWFM_CCCR_CARD_CAP_LSC	0x40	/* low-speed card */
#define	CYWFM_CCCR_CARD_CAP_4BLS 0x80	/* low-speed card does 4 bits */
#define	CYWFM_CCCR_CIS_POINTER	0x09	/* 3 bytes, little endian */

/* Bus clocks: identification, default speed, high speed (cywfm_hs.h). */
#define	CYWFM_SDIO_ID_CLOCK	400000		/* identification */
#define	CYWFM_SDIO_DS_CLOCK	25000000	/* default speed maximum */
#define	CYWFM_SDIO_HS_CLOCK	50000000	/* high speed maximum */

/* CIS tuple codes. */
#define	CYWFM_CISTPL_NULL	0x00
#define	CYWFM_CISTPL_MANFID	0x20
#define	CYWFM_CISTPL_END	0xff

/* How much of the common CIS the module reads before parsing. */
#define	CYWFM_CIS_READ_LEN	256

enum cywfmStatus {
	CYWFM_OK = 0,
	CYWFM_ERR_CRC,		/* R5: CRC error on the previous command */
	CYWFM_ERR_ILLEGAL,	/* R5: illegal command */
	CYWFM_ERR_GENERAL,	/* R5: general or unknown error */
	CYWFM_ERR_FUNCTION,	/* R5: invalid function number */
	CYWFM_ERR_RANGE,	/* R5: argument out of range */
	CYWFM_ERR_TRUNCATED,	/* CIS: tuple runs past the buffer */
	CYWFM_ERR_NOTFOUND	/* CIS: no manufacturer tuple */
};

/* Decoded R4 (answer to CMD5, IO_SEND_OP_COND). */
struct cywfmR4 {
	bool		ready;		/* card finished power-up */
	uint8_t		numFuncs;	/* I/O functions, 0-7 */
	bool		memPresent;	/* combo card with memory */
	uint32_t	ocr;		/* 24-bit voltage window */
};

/*
 * One CMD53 of a longer run (cywfmCmd53Next): blocks in block mode,
 * bytes in byte mode, and the bytes it moves either way.
 */
struct cywfmCmd53Piece {
	bool		blockMode;
	uint32_t	count;		/* blocks or bytes, the argument's */
	size_t		len;		/* bytes moved */
};

/* Manufacturer tuple of the common CIS. */
struct cywfmCisInfo {
	uint16_t	vendor;
	uint16_t	device;
};

bool	cywfmCmd52Arg(bool write, uint8_t func, uint32_t addr, uint8_t data,
	    uint32_t *arg);
bool	cywfmCmd53Arg(bool write, uint8_t func, uint32_t addr, bool blockMode,
	    bool incrAddr, uint32_t count, uint32_t *arg);
bool	cywfmCmd53Next(size_t left, uint32_t blockSize, uint32_t maxBlocks,
	    struct cywfmCmd53Piece *piece);
void	cywfmR4Decode(uint32_t resp, struct cywfmR4 *r4);
enum cywfmStatus cywfmR5Check(uint32_t resp, uint8_t *data);
uint16_t cywfmR6Rca(uint32_t resp);
uint32_t cywfmOcrSelect(uint32_t hostOcr, uint32_t cardOcr);
enum cywfmStatus cywfmCisParse(const uint8_t *buf, size_t len,
	    struct cywfmCisInfo *info);
const char *cywfmStatusName(enum cywfmStatus status);
bool	cywfmBusIfValue(uint8_t current, unsigned width, uint8_t *value);
bool	cywfmCard4Bit(uint8_t cardCap);
bool	cywfmCardMultiBlock(uint8_t cardCap);
bool	cywfmBlockSizeAddr(uint8_t func, uint32_t *addr);
uint32_t cywfmClockSelect(uint32_t want, uint32_t hostMax, bool hs);

#endif /* _CYWFM_SDIO_H_ */
