/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the firmware's Bluetooth coexistence mode, read once at load
 * (T59, docs/bt-coex.md).  Read only: the module writes no coexistence
 * setting.  The value is the one the NVRAM file gave the firmware
 * ("btc_mode"); hw.cywfm.btc_mode shows it, or -1 when the firmware
 * did not answer.  A failed read never stops the load.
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

SYSCTL_DECL(_hw_cywfm);
SYSCTL_INT(_hw_cywfm, OID_AUTO, btc_mode, CTLFLAG_RD, &cywfmBtcMode, 0,
    "Bluetooth coexistence mode the firmware reported at load "
    "(btc_mode from the NVRAM file), -1 if not read");

/* Read "btc_mode" from the firmware and keep it for the sysctl. */
void
cywfmBtcRead(struct cywfmSoftc *sc)
{
	uint32_t mode;
	int error;

	cywfmBtcMode = -1;
	error = cywfmVarGetInt(sc, "btc_mode", &mode);
	if (error != 0) {
		printf("cywfm: btc_mode not read (error %d), left as the "
		    "firmware has it\n", error);
		return;
	}
	cywfmBtcMode = (int)MIN(mode, (uint32_t)INT_MAX);
	printf("cywfm: btc_mode = %u (Bluetooth coexistence, from the "
	    "NVRAM file; read only)\n", mode);
}
