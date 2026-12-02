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
#include <sys/priv.h>
#include <sys/sysctl.h>

#include "cywfm_var.h"

/*
 * Ask the firmware for "btc_mode"; the value, or -1 when it did not
 * answer.  No lock held, may sleep.  When no poll thread runs (a partial
 * start, the unload) the answer is -1 without a command and without a
 * log line: that is the expected state, not a failure.
 */
static int
cywfmBtcGet(struct cywfmSoftc *sc, int *value)
{
	uint32_t mode;
	bool up;
	int error;

	mtx_lock(&sc->pollMtx);
	up = sc->pollTd != NULL && !sc->pollStop && !sc->pollEnding;
	mtx_unlock(&sc->pollMtx);
	*value = -1;
	if (!up)
		return (ENXIO);
	error = cywfmVarGetInt(sc, "btc_mode", &mode);
	if (error == 0)
		*value = (int)MIN(mode, (uint32_t)INT_MAX);
	return (error);
}

/*
 * The firmware's value at the time of the read.  Root only: each read
 * sends a command and queues on the control path.  The size probe is
 * answered with a local value, without a command.
 */
static int
cywfmSysctlBtcMode(SYSCTL_HANDLER_ARGS)
{
	int error, value;

	error = priv_check(req->td, PRIV_DRIVER);
	if (error != 0)
		return (error);
	value = -1;
	if (req->oldptr == NULL)
		return (sysctl_handle_int(oidp, &value, 0, req));
	/* No control channel lock before attach, after unload. */
	error = cywfmLifeEnter();
	if (error != 0)
		return (error);
	(void)cywfmBtcGet(&cywfmSc, &value);
	cywfmLifeExit();
	return (sysctl_handle_int(oidp, &value, 0, req));
}

SYSCTL_DECL(_hw_cywfm);
SYSCTL_PROC(_hw_cywfm, OID_AUTO, btc_mode,
    CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_MPSAFE | CTLFLAG_SKIP, NULL, 0,
    cywfmSysctlBtcMode, "I", "Bluetooth coexistence mode the firmware holds, read from it at "
    "each call, -1 if it did not answer");

/* Read "btc_mode" at load, log it and keep it for the sysctl. */
void
cywfmBtcRead(struct cywfmSoftc *sc)
{
	int error, value;

	error = cywfmBtcGet(sc, &value);
	if (error != 0) {
		printf("cywfm: btc_mode not read (error %d), left as the "
		    "firmware has it\n", error);
		return;
	}
	printf("cywfm: btc_mode = %d (Bluetooth coexistence, read from the "
	    "firmware at load)\n", value);
}
