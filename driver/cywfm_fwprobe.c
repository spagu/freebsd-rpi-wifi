/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Request text of hw.cywfm.fw_get; see cywfm_fwprobe.h for the forms.
 * The text is cut in place: the name ends where its suffix began.
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_bcdc.h"
#include "cywfm_fwprobe.h"
#include "cywfm_wlif.h"

/*
 * Commands that only read: the get half of a get/set pair, numbers as
 * Linux brcmfmac (fwil.h) and OpenBSD bwfm(4) name them.  The firmware
 * picks the action by the number, not by the set flag, so anything not
 * in this list is refused: a set or an action (UP, DOWN, SCAN, ...)
 * must never go out through a diagnostic read.
 */
static const uint16_t getCmds[] = {
	1,	/* GET_VERSION */
	12,	/* GET_RATE */
	19,	/* GET_INFRA */
	21,	/* GET_AUTH */
	23,	/* GET_BSSID */
	25,	/* GET_SSID */
	46,	/* GET_REGULATORY */
	75,	/* GET_BCNPRD, beacon interval */
	77,	/* GET_DTIMPRD */
	85,	/* GET_PM */
	98,	/* GET_REVINFO */
	107,	/* GET_MONITOR: monitor state (T64b, docs/monitor-mode.md) */
	117,	/* GET_AP */
	127,	/* GET_RSSI */
	133,	/* GET_WSEC */
	135,	/* GET_PHY_NOISE */
	159,	/* GET_ASSOCLIST: in, the capacity; out, count and addresses */
	164,	/* GET_WPA_AUTH */
	217,	/* GET_VALID_CHANNELS */
	242,	/* GET_RADAR: radar detector (T53, docs/hostap-dfs.md) */
	245,	/* GET_SPECT_MANAGMENT: 802.11h mode (T53) */
};

/*
 * Variables never sent, in any form (T54): interface_create makes a
 * firmware interface although it is a get, interface_remove deletes
 * one.  Only the driver's own code (cywfm_iface.c) sends them.
 */
static const char *const refusedNames[] = {
	"interface_create",
	"interface_remove",
};

/*
 * Prefixes that belong to a variable's name, with their colon: the "bus:"
 * family of the chip and the "bsscfg:" prefix of a per-interface name
 * (cywfm_wlif.h).  A colon inside one is never the set separator.
 */
static const char *const namePrefixes[] = {
	"bsscfg:",
	"bus:",
};

#define	NITEMS(a)	(sizeof(a) / sizeof((a)[0]))
#define	CMD_DIGITS	4	/* the highest command number has 3 */
#define	AT_DIGITS	2	/* "@n": n from 0 to 15 */

static int
hexDigit(char c)
{

	if (c >= '0' && c <= '9')
		return (c - '0');
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (c - 'A' + 10);
	return (-1);
}

/* Two hex digits per byte up to the end of the text, at most the max. */
static enum cywfmFwProbeResult
parseHex(const char *s, uint8_t *out, size_t *outLen)
{
	size_t n;
	int hi, lo;

	for (n = 0; *s != '\0'; n++, s += 2) {
		hi = hexDigit(s[0]);
		lo = hi < 0 ? -1 : hexDigit(s[1]);
		if (lo < 0 || n == CYWFM_FWPROBE_IN_MAX)
			return (CYWFM_FWPROBE_BAD_HEX);
		out[n] = (uint8_t)(hi << 4 | lo);
	}
	*outLen = n;
	return (CYWFM_FWPROBE_OK);
}

/* A decimal number of 1 to CMD_DIGITS digits at *s; *s moves past it. */
static bool
parseNumber(const char **s, uint32_t *val)
{
	size_t n;

	*val = 0;
	for (n = 0; **s >= '0' && **s <= '9'; n++, (*s)++) {
		if (n == CMD_DIGITS)
			return (false);
		*val = *val * 10 + (uint32_t)(**s - '0');
	}
	return (n > 0);
}

/* number[/len][+hex], after the check that the text starts with a digit. */
static enum cywfmFwProbeResult
parseCmd(const char *s, struct cywfmFwProbe *probe)
{
	enum cywfmFwProbeResult res;
	uint32_t len;

	probe->kind = CYWFM_FWPROBE_CMD;
	probe->outLen = CYWFM_FWPROBE_OUT_DEF;
	if (!parseNumber(&s, &probe->cmd))
		return (CYWFM_FWPROBE_BAD_NUMBER);
	if (*s == '/') {
		s++;
		if (!parseNumber(&s, &len) || len == 0 ||
		    len > CYWFM_FWPROBE_OUT_MAX)
			return (CYWFM_FWPROBE_BAD_NUMBER);
		probe->outLen = len;
	}
	if (*s == '+') {
		res = parseHex(s + 1, probe->in, &probe->inLen);
		if (res != CYWFM_FWPROBE_OK)
			return (res);
		if (probe->outLen < probe->inLen)	/* room for the input */
			probe->outLen = probe->inLen;
	} else if (*s != '\0')
		return (CYWFM_FWPROBE_BAD_NUMBER);
	return (cywfmFwProbeGetCmd(probe->cmd) ? CYWFM_FWPROBE_OK :
	    CYWFM_FWPROBE_NOT_GET);
}

/*
 * The suffix "@n" at the end of text, cut in place: neither a name nor
 * hex digits hold an '@'.  No suffix is fine.
 */
static enum cywfmFwProbeResult
parseAt(char *text, struct cywfmFwProbe *probe)
{
	const char *s;
	char *at;
	uint32_t n;

	if ((at = strrchr(text, '@')) == NULL)
		return (CYWFM_FWPROBE_OK);
	s = at + 1;
	if (strlen(s) > AT_DIGITS || !parseNumber(&s, &n) || *s != '\0' ||
	    n > CYWFM_WLIF_IDX_MAX)
		return (CYWFM_FWPROBE_BAD_INDEX);
	*at = '\0';
	probe->at = true;
	probe->atIdx = (uint8_t)n;
	return (CYWFM_FWPROBE_OK);
}

/*
 * The colon that makes "name:hex" a write, or NULL.  The rule keeps every
 * read safe: a colon is a name character unless it is the last colon
 * after the name's own prefix (namePrefixes) and everything behind it is
 * hex digits (or nothing).  So "bus:rxglom" and "bsscfg:ssid" are reads,
 * so is "bus:dead" (the prefix is skipped); "mpc:01000000" and
 * "bus:rxglom:01" are writes; "x:0g" is a read of a name that has a
 * colon.  An odd digit count after the colon is a write that the hex
 * parser refuses.
 */
static char *
findSetColon(char *text)
{
	char *sep, *s;
	size_t i, n;

	for (i = 0; i < NITEMS(namePrefixes); i++) {
		n = strlen(namePrefixes[i]);
		if (strncmp(text, namePrefixes[i], n) == 0) {
			text += n;
			break;
		}
	}
	if ((sep = strrchr(text, ':')) == NULL)
		return (NULL);
	for (s = sep + 1; *s != '\0'; s++) {
		if (hexDigit(*s) < 0)
			return (NULL);
	}
	return (sep);
}

/* The forms that name a variable; the name ends where its suffix began. */
static enum cywfmFwProbeResult
parseVar(char *text, struct cywfmFwProbe *probe)
{
	char *sep;
	size_t len;

	if ((sep = findSetColon(text)) != NULL) {
		probe->kind = CYWFM_FWPROBE_SET;
		*sep = '\0';
		return (parseHex(sep + 1, probe->in, &probe->inLen));
	}
	if ((sep = strchr(text, '+')) != NULL) {
		probe->kind = CYWFM_FWPROBE_GET_IN;
		*sep = '\0';
		/* "name+hex/x" (docs/fw-offloads.md): this form dumps anyway. */
		len = strlen(sep + 1);
		if (len >= 2 && strcmp(sep + 1 + len - 2, "/x") == 0)
			sep[1 + len - 2] = '\0';
		return (parseHex(sep + 1, probe->in, &probe->inLen));
	}
	probe->kind = CYWFM_FWPROBE_GET;
	if ((sep = strstr(text, "/x")) != NULL) {
		probe->kind = CYWFM_FWPROBE_DUMP;
		*sep = '\0';
	}
	if (strlen(text) >= CYWFM_BCDC_NAME_MAX)
		text[CYWFM_BCDC_NAME_MAX - 1] = '\0';
	return (CYWFM_FWPROBE_OK);
}

/*
 * Parse the request in text (cut in place) into probe.  The name of the
 * set and input forms is left whole: cywfmBcdcVar() refuses one that is
 * too long (T42); the plain read keeps its old cut at 31 bytes.
 */
enum cywfmFwProbeResult
cywfmFwProbeParse(char *text, struct cywfmFwProbe *probe)
{
	enum cywfmFwProbeResult res;

	memset(probe, 0, sizeof(*probe));
	probe->name = text;
	res = parseAt(text, probe);
	if (res != CYWFM_FWPROBE_OK)
		return (res);
	if (text[0] >= '0' && text[0] <= '9')
		return (parseCmd(text, probe));
	res = parseVar(text, probe);
	if (res == CYWFM_FWPROBE_OK && cywfmFwProbeRefusedName(text))
		res = CYWFM_FWPROBE_REFUSED;
	return (res);
}

/*
 * name is one of the variables never sent (refusedNames), also behind a
 * prefix: the firmware strips "bsscfg:" itself, so "bsscfg:interface_remove"
 * is the same variable.
 */
bool
cywfmFwProbeRefusedName(const char *name)
{
	const char *colon;
	size_t i;

	if ((colon = strrchr(name, ':')) != NULL)
		name = colon + 1;
	for (i = 0; i < NITEMS(refusedNames); i++) {
		if (strcmp(refusedNames[i], name) == 0)
			return (true);
	}
	return (false);
}

/*
 * The buffer to start a read of a variable with: the firmware refuses
 * a too short one (errno 55), which counts in hw.cywfm.ctl_fw_errors
 * and logs, so "counters" (848 bytes, measured on the Pi 4 and the
 * Zero 2 W) starts with the length it needs.
 */
size_t
cywfmFwProbeVarLen(const char *name)
{

	if (strcmp(name, "counters") == 0)
		return (CYWFM_FWPROBE_VAR_COUNTERS);
	return (CYWFM_FWPROBE_VAR_DEF);
}

/* cmd is a command that only reads (getCmds). */
bool
cywfmFwProbeGetCmd(uint32_t cmd)
{
	size_t i;

	for (i = 0; i < NITEMS(getCmds); i++) {
		if (getCmds[i] == cmd)
			return (true);
	}
	return (false);
}

const char *
cywfmFwProbeResultName(enum cywfmFwProbeResult result)
{

	switch (result) {
	case CYWFM_FWPROBE_OK:
		return ("ok");
	case CYWFM_FWPROBE_BAD_HEX:
		return ("bad hex bytes");
	case CYWFM_FWPROBE_BAD_NUMBER:
		return ("bad command number or length");
	case CYWFM_FWPROBE_NOT_GET:
		return ("not a get command");
	case CYWFM_FWPROBE_BAD_INDEX:
		return ("bad index after @ (0-15)");
	case CYWFM_FWPROBE_REFUSED:
		return ("creates or removes a firmware interface");
	default:
		return ("unknown result");
	}
}
