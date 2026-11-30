/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The request text of hw.cywfm.fw_get (cywfm_fwget.c), parsed with no
 * kernel dependencies, compiled into the kernel module and into the
 * host tests (tests/test_fwprobe.c).  Five forms:
 *
 *   name             read the variable, summary only
 *   name/x           read the variable, whole answer in hex in the log
 *   name:hex         write up to 64 bytes to the variable
 *   name+hex         read the variable with up to 64 input bytes after
 *                    the name and its NUL (sta_info + station address),
 *                    whole answer in hex
 *   number[/len][+hex]  send the get command of that number with an
 *                    answer buffer of len bytes (1-8192, default 4) that
 *                    starts with the input bytes, whole answer in hex
 *
 * hex is two digits per byte, nothing between them.  Variable names
 * may hold a colon ("bus:rxglom", "bsscfg:ssid"), so the colon of the
 * write form is the last one, after a "bus:" or "bsscfg:" prefix, and
 * only when nothing but hex digits follows it; any other text is a
 * name, a read.  "bus:dead" is therefore a read, never a write of
 * 0xdead to "bus", and "mpc:0g" a read of the name "mpc:0g".  A text that starts
 * with a digit is a command: no firmware variable name does.  Only the
 * get commands of cywfmFwProbeGetCmd() are sent, so that the command
 * form cannot change the chip's state; its set flag is never set.
 *
 * Every form takes the suffix "@n" at its end (T54, n from 0 to 15): a
 * variable goes with the "bsscfg:" prefix for bsscfg n (cywfm_wlif.h;
 * "@0" too, to compare with the plain read) on interface 0, a command
 * to firmware interface n: "ssid@1", "cur_etheraddr/x@1",
 * "wsec:00000000@1", "117@1".
 *
 * Refused by name in every form, so that a diagnostic text cannot
 * create or remove a firmware interface (docs/multi-vap.md section 6):
 * "interface_create" (a get in the firmware's sense, which creates one)
 * and "interface_remove" (cywfmFwProbeRefusedName()), also behind a
 * prefix ("bsscfg:interface_remove").
 */

#ifndef _CYWFM_FWPROBE_H_
#define	_CYWFM_FWPROBE_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_FWPROBE_IN_MAX	64	/* input or value bytes */
/* Answer of a command: what the control path carries (CYWFM_CTL_RX_MAX, T43e). */
#define	CYWFM_FWPROBE_OUT_MAX	8192
#define	CYWFM_FWPROBE_OUT_DEF	4	/* one 32-bit word */
/* First buffer of a variable read: "cap" fits; "counters" needs twice. */
#define	CYWFM_FWPROBE_VAR_DEF	448
#define	CYWFM_FWPROBE_VAR_COUNTERS	896

enum cywfmFwProbeKind {
	CYWFM_FWPROBE_GET,	/* name */
	CYWFM_FWPROBE_DUMP,	/* name/x */
	CYWFM_FWPROBE_SET,	/* name:hex */
	CYWFM_FWPROBE_GET_IN,	/* name+hex */
	CYWFM_FWPROBE_CMD	/* number[/len][+hex] */
};

enum cywfmFwProbeResult {
	CYWFM_FWPROBE_OK = 0,
	CYWFM_FWPROBE_BAD_HEX,	/* odd digit count, other characters, long */
	CYWFM_FWPROBE_BAD_NUMBER,	/* command number or length */
	CYWFM_FWPROBE_NOT_GET,	/* not one of the get commands */
	CYWFM_FWPROBE_BAD_INDEX,	/* "@n": n missing or above 15 */
	CYWFM_FWPROBE_REFUSED	/* a variable that changes interfaces */
};

struct cywfmFwProbe {
	enum cywfmFwProbeKind kind;
	const char	*name;		/* variable, inside the parsed text */
	uint32_t	cmd;		/* command number (CMD) */
	size_t		outLen;		/* answer buffer (CMD) */
	uint8_t		in[CYWFM_FWPROBE_IN_MAX];	/* input or value */
	size_t		inLen;
	bool		at;		/* "@n" given */
	uint8_t		atIdx;		/* n: bsscfg, or interface (CMD) */
};

enum cywfmFwProbeResult cywfmFwProbeParse(char *text,
	    struct cywfmFwProbe *probe);
size_t	cywfmFwProbeVarLen(const char *name);
bool	cywfmFwProbeGetCmd(uint32_t cmd);
bool	cywfmFwProbeRefusedName(const char *name);
const char *cywfmFwProbeResultName(enum cywfmFwProbeResult result);

#endif /* _CYWFM_FWPROBE_H_ */
