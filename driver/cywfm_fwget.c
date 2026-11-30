/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: hw.cywfm.fw_get, firmware variables and get commands read by
 * hand (diagnostics; docs/sysctl.md).  Writing a request runs it,
 * reading gives the summary of the last one; the request forms are
 * parsed by cywfm_fwprobe.c:
 *
 *   name         read the variable: length, first word and text; a text
 *                longer than the summary holds goes to the log whole
 *                (the word list of "cap" is about 300 bytes)
 *   name/x       as name, and the whole answer in hex in the log, 16
 *                bytes per line with the offset (T43b: "counters")
 *   name:hex     write up to 64 bytes to the variable; the firmware's
 *                refusal is logged with its status (T42 probes)
 *   name+hex     read the variable with input bytes after its name
 *                ("sta_info" + a station's address), answer in hex
 *   number[/len][+hex]  a get command with an answer of len bytes
 *                (GET_ASSOCLIST 159, GET_BCNPRD 75, ...), answer in hex
 *
 * A variable read starts with a buffer of 448 bytes (896 for "counters",
 * so that its read is not refused first and counted); while the firmware
 * answers "buffer too short" (errno 55) it is read again with a buffer
 * twice as long, up to 8192 bytes (T43d: "counters" needs more than one
 * transfer).  The answer is the whole buffer, zeros after the value.
 *
 * The command form sends only the get commands of cywfmFwProbeGetCmd()
 * and refuses every other number with EPERM; a text it cannot parse
 * gets EINVAL.  "@n" at the end (T54) reads or writes the variable of
 * bsscfg n with the "bsscfg:" prefix on interface 0, or sends the
 * command to firmware interface n; interface_create and
 * interface_remove are refused with EPERM in every form.  The access point tests (docs/hostap-test-plan.md) read
 * through it what the firmware does not report by events.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sysctl.h>

#include "cywfm_bcdc.h"
#include "cywfm_fwprobe.h"
#include "cywfm_start.h"
#include "cywfm_var.h"
#include "cywfm_wlif.h"

#define	CYWFM_FWGET_LEN		160	/* text of hw.cywfm.fw_get */
#define	CYWFM_FWGET_ROW		16	/* bytes per line of the hex dump */
#define	CYWFM_FWGET_LABEL	(CYWFM_FWGET_LEN + sizeof("@15"))

MALLOC_DECLARE(M_CYWFM);

CTASSERT(CYWFM_FWPROBE_OUT_MAX <= CYWFM_CTL_RX_MAX);
CTASSERT(CYWFM_FWPROBE_VAR_COUNTERS <= CYWFM_FWPROBE_OUT_MAX);

static char	cywfmFwGetText[CYWFM_FWGET_LEN];

static int	cywfmSysctlFwGet(SYSCTL_HANDLER_ARGS);

SYSCTL_DECL(_hw_cywfm);
SYSCTL_PROC(_hw_cywfm, OID_AUTO, fw_get,
    CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, 0, cywfmSysctlFwGet,
    "A", "Write a firmware variable name to read it; read the result");

/* The answer in hex, 16 bytes per line with the offset. */
static void
cywfmFwGetDump(const char *label, const uint8_t *val, size_t len)
{
	size_t off;

	for (off = 0; off < len; off += CYWFM_FWGET_ROW)
		printf("cywfm: fw_get %s +%03zx: %*D\n", label, off,
		    (int)MIN(len - off, CYWFM_FWGET_ROW), val + off, " ");
}

/* The summary of a read: the errno, or length, first word and text. */
static void
cywfmFwGetSummary(const char *label, int error, const uint8_t *val,
    size_t len)
{
	char *text;
	size_t textLen;

	if (error != 0) {
		snprintf(cywfmFwGetText, sizeof(cywfmFwGetText),
		    "%s: errno %d", label, error);
	} else {
		/* On the heap: the answer can be 8192 bytes long. */
		text = malloc(CYWFM_FWPROBE_OUT_MAX + 1, M_CYWFM, M_WAITOK);
		textLen = cywfmBcdcString(text, CYWFM_FWPROBE_OUT_MAX + 1, val,
		    len);
		snprintf(cywfmFwGetText, sizeof(cywfmFwGetText),
		    "%s: %zu bytes, word %#x, text \"%.*s\"", label, len,
		    len >= 4 ? cywfmBcdcGetLe32(val) : 0,
		    CYWFM_FWGET_LEN / 2 - 1, text);
		if (textLen >= CYWFM_FWGET_LEN / 2)
			printf("cywfm: fw_get %s whole text: \"%s\"\n", label,
			    text);
		free(text, M_CYWFM);
	}
	printf("cywfm: fw_get %s\n", cywfmFwGetText);
}

/* The bsscfg of a variable request: "@n", else the plain name. */
static int
cywfmFwGetBss(const struct cywfmFwProbe *probe)
{

	return (probe->at ? probe->atIdx : CYWFM_WLIF_PLAIN);
}

/*
 * Read a variable into val (CYWFM_CTL_RX_MAX bytes), with a longer
 * buffer each time the firmware finds the last one too short.
 */
static int
cywfmFwGetVar(const struct cywfmFwProbe *probe, uint8_t *val, size_t *len)
{
	size_t size;
	int error;

	for (size = cywfmFwProbeVarLen(probe->name);; size = cywfmBcdcGrowLen(size)) {
		error = cywfmVarGetIf(&cywfmSc, 0, cywfmFwGetBss(probe),
		    probe->name, probe->in, probe->inLen, val, size, len);
		if (error != ENOBUFS || cywfmBcdcGrowLen(size) == 0)
			return (error);
		printf("cywfm: fw_get %s: %zu bytes too short, read again "
		    "with %zu\n", probe->name, size, cywfmBcdcGrowLen(size));
	}
}

/*
 * Run one parsed request; the set form has a summary of its own.  The
 * label is the name or "cmd n", with "@n" when given.
 */
static void
cywfmFwGetRun(const struct cywfmFwProbe *probe)
{
	char label[CYWFM_FWGET_LABEL];
	uint8_t *val;
	size_t len;
	int error;

	if (probe->kind == CYWFM_FWPROBE_CMD)
		snprintf(label, sizeof(label), "cmd %u", probe->cmd);
	else
		strlcpy(label, probe->name, sizeof(label));
	if (probe->at)
		snprintf(label + strlen(label), sizeof(label) - strlen(label),
		    "@%u", probe->atIdx);
	if (probe->kind == CYWFM_FWPROBE_SET) {
		error = cywfmVarSetIf(&cywfmSc, 0, cywfmFwGetBss(probe),
		    probe->name, probe->in, probe->inLen);
		snprintf(cywfmFwGetText, sizeof(cywfmFwGetText),
		    "%s: set %zu bytes, errno %d", label, probe->inLen, error);
		printf("cywfm: fw_get %s\n", cywfmFwGetText);
		return;
	}
	len = 0;
	val = malloc(CYWFM_CTL_RX_MAX, M_CYWFM, M_WAITOK | M_ZERO);
	if (probe->kind == CYWFM_FWPROBE_CMD) {
		error = cywfmCmdGetIf(&cywfmSc, probe->at ? probe->atIdx : 0,
		    probe->cmd, probe->in, probe->inLen, val, probe->outLen,
		    &len);
	} else
		error = cywfmFwGetVar(probe, val, &len);
	if (error == 0 && probe->kind != CYWFM_FWPROBE_GET)
		cywfmFwGetDump(label, val, len);
	cywfmFwGetSummary(label, error, val, len);
	free(val, M_CYWFM);
}

static int
cywfmSysctlFwGet(SYSCTL_HANDLER_ARGS)
{
	char buf[CYWFM_FWGET_LEN];
	struct cywfmFwProbe probe;
	enum cywfmFwProbeResult res;
	int error;

	strlcpy(buf, cywfmFwGetText, sizeof(buf));
	error = sysctl_handle_string(oidp, buf, sizeof(buf), req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	res = cywfmFwProbeParse(buf, &probe);
	if (res != CYWFM_FWPROBE_OK) {
		printf("cywfm: fw_get refused: %s\n",
		    cywfmFwProbeResultName(res));
		return (res == CYWFM_FWPROBE_NOT_GET ||
		    res == CYWFM_FWPROBE_REFUSED ? EPERM : EINVAL);
	}
	/* No control channel lock before attach, after unload (T29i). */
	error = cywfmLifeEnter();
	if (error != 0)
		return (error);
	cywfmFwGetRun(&probe);
	cywfmLifeExit();
	return (0);
}
