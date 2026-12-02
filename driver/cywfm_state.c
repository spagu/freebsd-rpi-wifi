/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* The text of hw.cywfm.chip_state; see cywfm_state.h. */

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdio.h>
#include <string.h>
#endif

#include "cywfm_state.h"

/*
 * Append " name=value" or " name=?" to buf, a string of at most len - 1
 * characters.  A field that does not fit is cut; buf stays terminated.
 */
void
cywfmStateAdd(char *buf, size_t len, const char *name, int error,
    uint32_t val)
{
	size_t used;

	used = strlen(buf);
	if (used >= len)
		return;
	if (error != 0)
		snprintf(buf + used, len - used, " %s=?", name);
	else
		snprintf(buf + used, len - used, " %s=%#x", name, val);
}

/*
 * The size probe of a read (no output buffer yet) is answered with this
 * in place of the line: a string as long as buf holds, so that the caller
 * sizes its buffer for any line that follows.
 */
void
cywfmStateProbe(char *buf, size_t len)
{

	if (len == 0)
		return;
	memset(buf, ' ', len - 1);
	buf[len - 1] = '\0';
}
