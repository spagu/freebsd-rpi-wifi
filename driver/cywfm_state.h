/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The text of hw.cywfm.chip_state (docs/sysctl.md): appending one
 * register to the line, and the placeholder that makes the size probe
 * of a read reserve the whole buffer.  cywfm_state.c has no kernel
 * dependencies and is compiled into the host tests (tests/); the
 * registers are read in cywfm_warm.c.
 */

#ifndef _CYWFM_STATE_H_
#define	_CYWFM_STATE_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_STATE_LEN		512	/* text of hw.cywfm.chip_state */
/*
 * Fields of the line cywfmChipStateRead() builds.  The longest line has
 * all of them at their widest: 4 function 1 fields of 8 bit (" name=0xff")
 * and 19 others of 32 bit (" name=0xffffffff"), 457 characters.
 */
#define	CYWFM_STATE_FIELDS	23
#define	CYWFM_STATE_F1_FIELDS	4

void	cywfmStateAdd(char *buf, size_t len, const char *name, int error,
	    uint32_t val);
void	cywfmStateProbe(char *buf, size_t len);

#endif /* _CYWFM_STATE_H_ */
