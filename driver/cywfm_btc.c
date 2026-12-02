/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the firmware's Bluetooth coexistence mode (docs/bt-coex.md).
 * Read only: the module writes no coexistence setting.  It is read and
 * logged once at load; hw.cywfm.btc_mode asks the firmware again at each
 * read, because the value at load is not always the one the firmware
 * holds later.  -1 when the firmware did not answer.  A failed read
 * never stops the load.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/limits.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_var.h"

static int cywfmBtcMode = -1;

/* Ask the firmware for "btc_mode"; keep the answer, or -1, for the sysctl. */
static int
cywfmBtcGet(struct cywfmSoftc *sc, uint32_t *mode)
{
	int error;

	error = cywfmVarGetInt(sc, "btc_mode", mode);
	cywfmBtcMode = (error == 0) ? (int)MIN(*mode, (uint32_t)INT_MAX) : -1;
	return (error);
}

/* The firmware's value at the time of the read; no lock held, may sleep. */
static int
cywfmSysctlBtcMode(SYSCTL_HANDLER_ARGS)
{
	uint32_t mode;
	int error;

	/* No control channel lock before attach, after unload. */
	error = cywfmLifeEnter();
	if (error != 0)
		return (error);
	(void)cywfmBtcGet(&cywfmSc, &mode);
	cywfmLifeExit();
	return (sysctl_handle_int(oidp, &cywfmBtcMode, 0, req));
}

SYSCTL_DECL(_hw_cywfm);
SYSCTL_PROC(_hw_cywfm, OID_AUTO, btc_mode,
    CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, 0, cywfmSysctlBtcMode,
    "I", "Bluetooth coexistence mode the firmware holds, read from it at "
    "each call, -1 if it did not answer");

/* Read "btc_mode" at load, log it and keep it for the sysctl. */
void
cywfmBtcRead(struct cywfmSoftc *sc)
{
	uint32_t mode;
	int error;

	error = cywfmBtcGet(sc, &mode);
	if (error != 0) {
		printf("cywfm: btc_mode not read (error %d), left as the "
		    "firmware has it\n", error);
		return;
	}
	printf("cywfm: btc_mode = %u (Bluetooth coexistence, read from the "
	    "firmware at load)\n", mode);
}
