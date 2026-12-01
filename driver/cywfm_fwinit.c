/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: what the driver tells and asks the running firmware once
 * (iteration 6), through the named variables of cywfm_ctl.c:
 *
 *   settings  the values the firmware needs before use, each with its
 *             reason (table below)
 *   version   the firmware's version string ("ver") and MAC address
 *             ("cur_etheraddr")
 *   clm       the regulatory blob in chunks ("clmload"), its result
 *             ("clmload_status") and version ("clmver")
 *
 * The results are exported through sysctl.  A chunk of the blob plus
 * its headers fits one 512-byte transfer, so every control frame goes
 * out in a single CMD53 (cywfm_frame.c).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include "cywfm_bcdc.h"
#include "cywfm_glom.h"
#include "cywfm_var.h"

#define	CYWFM_CLM_VAR		"clmload"
/* Data per chunk: a variable's request less its name and the header. */
#define	CYWFM_CLM_CHUNK		(CYWFM_VAR_MAX - sizeof(CYWFM_CLM_VAR) -	\
				    CYWFM_CLM_HDR_LEN)

SYSCTL_DECL(_hw_cywfm);
SYSCTL_STRING(_hw_cywfm, OID_AUTO, fw_version, CTLFLAG_RD, cywfmSc.fwVersion,
    sizeof(cywfmSc.fwVersion), "Version string of the running firmware");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, mac, CTLFLAG_RD, cywfmSc.macText,
    sizeof(cywfmSc.macText), "MAC address the firmware reports");
SYSCTL_STRING(_hw_cywfm, OID_AUTO, clm_version, CTLFLAG_RD,
    cywfmSc.clmVersion, sizeof(cywfmSc.clmVersion),
    "Version of the regulatory blob in the firmware");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, clm_chunks, CTLFLAG_RD, &cywfmSc.clmChunks,
    0, "Chunks of the regulatory blob sent");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, clm_ms, CTLFLAG_RD, &cywfmSc.clmMs, 0,
    "Regulatory blob upload, ms");

/*
 * Settings before use.  bus:txglom = 0: the firmware must not
 * aggregate the frames it sends to the host, because the receive path
 * does not take them (docs/driver-plan.md, decision on aggregated
 * frames).  The name
 * is the chip's view: its transmit is the host's receive.  It is 1 with
 * hw.cywfm.glom_rx (cywfm_glomrx.c).
 */
static const struct {
	const char	*name;
	uint32_t	value;
	const char	*reason;
} cywfmSettings[] = {
	{ "bus:txglom", 0, "receive path takes no aggregated frames" },
};

int
cywfmFwSettings(struct cywfmSoftc *sc)
{
	const char *reason;
	uint32_t value;
	size_t i;
	int error;

	for (i = 0; i < nitems(cywfmSettings); i++) {
		value = cywfmSettings[i].value;
		reason = cywfmSettings[i].reason;
		cywfmGlomSetting(cywfmSettings[i].name, &value, &reason);
		error = cywfmVarSetInt(sc, cywfmSettings[i].name, value);
		if (error != 0)
			return (error);
		printf("cywfm: set %s = %u (%s)\n", cywfmSettings[i].name,
		    value, reason);
	}
	cywfmBtcRead(sc);	/* read only, never fails the load */
	return (0);
}

/* Firmware version string and MAC address. */
int
cywfmFwIdentify(struct cywfmSoftc *sc)
{
	uint8_t buf[CYWFM_FW_VERSION_LEN];
	size_t len;
	int error;

	error = cywfmVarGet(sc, "ver", buf, sizeof(buf), &len);
	if (error != 0)
		return (error);
	(void)cywfmBcdcString(sc->fwVersion, sizeof(sc->fwVersion), buf,
	    len);
	printf("cywfm: firmware %s\n", sc->fwVersion);

	error = cywfmVarGet(sc, "cur_etheraddr", buf, CYWFM_MAC_LEN, &len);
	if (error != 0)
		return (error);
	if (len < CYWFM_MAC_LEN) {
		printf("cywfm: MAC address: %zu bytes, need %d\n", len,
		    CYWFM_MAC_LEN);
		return (EIO);
	}
	memcpy(sc->mac, buf, CYWFM_MAC_LEN);
	snprintf(sc->macText, sizeof(sc->macText), "%6D", sc->mac, ":");
	printf("cywfm: MAC address %s\n", sc->macText);
	return (0);
}

/* Send the regulatory blob in chunks, check the result, read its version. */
int
cywfmClmLoad(struct cywfmSoftc *sc)
{
	const struct firmware *fw = sc->fw[CYWFM_FW_CLM];
	uint8_t chunk[CYWFM_CLM_HDR_LEN + CYWFM_CLM_CHUNK];
	uint8_t ver[CYWFM_CLM_VERSION_LEN];
	const uint8_t *data;
	size_t off, n, len;
	sbintime_t start;
	uint32_t status;
	int error;

	if (!sc->fwHasClm) {
		printf("cywfm: no regulatory blob for this firmware, it uses "
		    "the data built into it\n");
		error = cywfmVarGet(sc, "clmver", ver, sizeof(ver), &len);
		if (error == 0) {
			(void)cywfmBcdcString(sc->clmVersion,
			    sizeof(sc->clmVersion), ver, len);
			printf("cywfm: regulatory data version: %s\n",
			    sc->clmVersion);
		}
		return (0);
	}
	if (fw == NULL || fw->datasize == 0) {
		printf("cywfm: no regulatory blob loaded\n");
		return (ENOENT);
	}
	data = fw->data;
	start = sbinuptime();
	for (off = 0; off < fw->datasize; off += n) {
		n = MIN(fw->datasize - off, CYWFM_CLM_CHUNK);
		(void)cywfmBcdcClmChunk(chunk, sizeof(chunk), data + off, n,
		    off == 0, off + n == fw->datasize, &len);
		error = cywfmVarSet(sc, CYWFM_CLM_VAR, chunk, len);
		if (error != 0) {
			printf("cywfm: regulatory blob: chunk at %zu refused\n",
			    off);
			return (error);
		}
		sc->clmChunks++;
	}
	sc->clmMs = (u_int)sbttoms(sbinuptime() - start);
	error = cywfmVarGetInt(sc, "clmload_status", &status);
	if (error != 0)
		return (error);
	if (status != 0) {
		printf("cywfm: regulatory blob: firmware load status %u\n",
		    status);
		return (EIO);
	}
	printf("cywfm: regulatory blob: %zu bytes in %u chunks, %u ms\n",
	    fw->datasize, sc->clmChunks, sc->clmMs);

	error = cywfmVarGet(sc, "clmver", ver, sizeof(ver), &len);
	if (error != 0)
		return (error);
	(void)cywfmBcdcString(sc->clmVersion, sizeof(sc->clmVersion), ver,
	    len);
	printf("cywfm: regulatory blob version: %s\n", sc->clmVersion);
	return (0);
}
