/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: named variables and 32-bit commands over the control channel
 * (iteration 6; split from cywfm_ctl.c in T54).
 *
 * Named variables go through the get and set commands; the firmware's
 * error code comes back as an errno (EOPNOTSUPP for a name it does not
 * know) and in the log with its number.  Every function here may sleep
 * and is called with no lock held.
 *
 * The *If forms (T54, docs/multi-vap.md section 1.3) name the firmware
 * interface the command goes to and, for a variable, the bsscfg: a
 * bsscfg index of 0 to 15 sends the "bsscfg:" prefix (cywfm_wlif.c),
 * CYWFM_WLIF_PLAIN the plain name.  The plain forms are the *If forms
 * with interface 0 and the plain name, the bytes of every command
 * before T54.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wlif.h"

/* A refused or failed variable command, with its bsscfg if prefixed. */
static void
cywfmVarLog(const char *op, const char *name, int bss, int error,
    int32_t status)
{
	char label[CYWFM_BCDC_NAME_MAX + sizeof("@15")];

	if (bss == CYWFM_WLIF_PLAIN)
		strlcpy(label, name, sizeof(label));
	else
		snprintf(label, sizeof(label), "%s@%d", name, bss);
	if (status != 0)
		printf("cywfm: %s %s: firmware error %d (%s), errno %d\n", op,
		    label, status, cywfmBcdcStatusName(status), error);
	else if (error != 0)
		printf("cywfm: %s %s: errno %d\n", op, label, error);
}

/*
 * The request of a variable command: name, NUL, value; with the
 * "bsscfg:" prefix and index unless bss is CYWFM_WLIF_PLAIN.  False when
 * the name is refused or the value does not fit.
 */
static bool
cywfmVarReq(uint8_t *req, size_t size, const char *name, int bss,
    const uint8_t *val, size_t valLen, size_t *reqLen)
{

	if (bss == CYWFM_WLIF_PLAIN)
		return (cywfmBcdcVar(req, size, name, val, valLen, reqLen) ==
		    CYWFM_BCDC_OK);
	return (bss >= 0 && cywfmWlIfVar(req, size, name, (uint8_t)bss, val,
	    valLen, reqLen) == CYWFM_WLIF_OK);
}

/* Read a variable; the answer's buffer holds the value. */
int
cywfmVarGet(struct cywfmSoftc *sc, const char *name, uint8_t *out,
    size_t outSize, size_t *outLen)
{

	return (cywfmVarGetIn(sc, name, NULL, 0, out, outSize, outLen));
}

/*
 * Read a variable that takes input: name, NUL, then inLen bytes (for
 * "sta_info" the station's address).  With no input the request is
 * the name and its NUL alone, as cywfmVarGet() has always sent it.
 */
int
cywfmVarGetIn(struct cywfmSoftc *sc, const char *name, const uint8_t *in,
    size_t inLen, uint8_t *out, size_t outSize, size_t *outLen)
{

	return (cywfmVarGetIf(sc, 0, CYWFM_WLIF_PLAIN, name, in, inLen, out,
	    outSize, outLen));
}

/* cywfmVarGetIn() on firmware interface ifIdx for bsscfg bss. */
int
cywfmVarGetIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
    const char *name, const uint8_t *in, size_t inLen, uint8_t *out,
    size_t outSize, size_t *outLen)
{
	uint8_t req[CYWFM_VAR_MAX];
	size_t reqLen;
	int32_t status;
	int error;

	if (!cywfmVarReq(req, sizeof(req), name, bss, in, inLen, &reqLen)) {
		printf("cywfm: get: variable name refused%s\n",
		    inLen > 0 ? " or input too long" : "");
		return (EINVAL);
	}
	error = cywfmCtlCallIf(sc, ifIdx, CYWFM_BCDC_CMD_GET_VAR, false, req,
	    reqLen, MAX(reqLen, outSize), out, outSize, outLen, &status);
	cywfmVarLog("get", name, bss, error, status);
	return (error);
}

/* Write a variable: name, NUL, value. */
int
cywfmVarSet(struct cywfmSoftc *sc, const char *name, const uint8_t *val,
    size_t valLen)
{

	return (cywfmVarSetIf(sc, 0, CYWFM_WLIF_PLAIN, name, val, valLen));
}

/* cywfmVarSet() on firmware interface ifIdx for bsscfg bss. */
int
cywfmVarSetIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
    const char *name, const uint8_t *val, size_t valLen)
{
	uint8_t req[CYWFM_VAR_MAX];
	size_t reqLen;
	int32_t status;
	int error;

	if (!cywfmVarReq(req, sizeof(req), name, bss, val, valLen, &reqLen)) {
		printf("cywfm: set: variable name refused or value too long\n");
		return (EINVAL);
	}
	error = cywfmCtlCallIf(sc, ifIdx, CYWFM_BCDC_CMD_SET_VAR, true, req,
	    reqLen, reqLen, NULL, 0, NULL, &status);
	cywfmVarLog("set", name, bss, error, status);
	return (error);
}

int
cywfmVarGetInt(struct cywfmSoftc *sc, const char *name, uint32_t *val)
{

	return (cywfmVarGetIntIf(sc, 0, CYWFM_WLIF_PLAIN, name, val));
}

/* cywfmVarGetInt() on firmware interface ifIdx for bsscfg bss (T54). */
int
cywfmVarGetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
    const char *name, uint32_t *val)
{
	uint8_t buf[4];
	size_t len;
	int error;

	error = cywfmVarGetIf(sc, ifIdx, bss, name, NULL, 0, buf, sizeof(buf),
	    &len);
	if (error != 0)
		return (error);
	if (len < sizeof(buf)) {
		printf("cywfm: get %s: %zu bytes, need 4\n", name, len);
		return (EIO);
	}
	*val = cywfmBcdcGetLe32(buf);
	return (0);
}

int
cywfmVarSetInt(struct cywfmSoftc *sc, const char *name, uint32_t val)
{

	return (cywfmVarSetIntIf(sc, 0, CYWFM_WLIF_PLAIN, name, val));
}

/* cywfmVarSetInt() on firmware interface ifIdx for bsscfg bss (T54). */
int
cywfmVarSetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
    const char *name, uint32_t val)
{
	uint8_t buf[4];

	cywfmBcdcPutLe32(buf, val);
	return (cywfmVarSetIf(sc, ifIdx, bss, name, buf, sizeof(buf)));
}

/*
 * Set command cmd with a 32-bit value; a firmware refusal is logged
 * with its status.
 */
int
cywfmCmdSetInt(struct cywfmSoftc *sc, uint32_t cmd, uint32_t val)
{

	return (cywfmCmdSetIntIf(sc, 0, cmd, val));
}

/* cywfmCmdSetInt() on firmware interface ifIdx (T54). */
int
cywfmCmdSetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd,
    uint32_t val)
{
	uint8_t buf[4];
	int32_t status;
	int error;

	cywfmBcdcPutLe32(buf, val);
	status = 0;
	error = cywfmCtlCallIf(sc, ifIdx, cmd, true, buf, sizeof(buf),
	    sizeof(buf), NULL, 0, NULL, &status);
	if (error != 0)
		printf("cywfm: command %u = %u: firmware status %d, errno "
		    "%d\n", cmd, val, status, error);
	return (error);
}

/*
 * Get command cmd: inLen input bytes at the start of a buffer of
 * outSize bytes (at least inLen); up to outSize bytes of the answer go
 * to out.  A firmware refusal is logged with its status.
 */
int
cywfmCmdGet(struct cywfmSoftc *sc, uint32_t cmd, const uint8_t *in,
    size_t inLen, uint8_t *out, size_t outSize, size_t *outLen)
{

	return (cywfmCmdGetIf(sc, 0, cmd, in, inLen, out, outSize, outLen));
}

/* cywfmCmdGet() on firmware interface ifIdx. */
int
cywfmCmdGetIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd,
    const uint8_t *in, size_t inLen, uint8_t *out, size_t outSize,
    size_t *outLen)
{
	int32_t status;
	int error;

	error = cywfmCtlCallIf(sc, ifIdx, cmd, false, in, inLen,
	    MAX(inLen, outSize), out, outSize, outLen, &status);
	if (error != 0)
		printf("cywfm: get command %u: firmware status %d, errno %d\n",
		    cmd, status, error);
	return (error);
}
