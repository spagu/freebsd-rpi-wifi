/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_fwprobe.c: every form of the
 * hw.cywfm.fw_get text, the old ones as they were parsed before, and
 * the refusals.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_bcdc.h"
#include "cywfm_fwprobe.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static struct cywfmFwProbe probe;
static char text[200];

/* Parse a copy of s. */
static enum cywfmFwProbeResult
parse(const char *s)
{

	strncpy(text, s, sizeof(text) - 1);
	return (cywfmFwProbeParse(text, &probe));
}

/* The three forms that were there before (T41-T43b). */
static void
testOldForms(void)
{
	char hex[2 * CYWFM_FWPROBE_IN_MAX + 3];
	size_t i;

	CHECK(parse("cap") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_GET && strcmp(probe.name, "cap") ==
	    0 && probe.inLen == 0);
	CHECK(parse("counters/x") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_DUMP &&
	    strcmp(probe.name, "counters") == 0);
	/* A long read name is cut at 31 bytes, as before. */
	CHECK(parse("abcdefghijklmnopqrstuvwxyz0123456789") == CYWFM_FWPROBE_OK);
	CHECK(strlen(probe.name) == CYWFM_BCDC_NAME_MAX - 1);

	CHECK(parse("mpc:01000000") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_SET && strcmp(probe.name, "mpc") ==
	    0);
	CHECK(probe.inLen == 4 && probe.in[0] == 1 && probe.in[3] == 0);
	CHECK(parse("+:00") == CYWFM_FWPROBE_OK);	/* below the digits */
	CHECK(probe.kind == CYWFM_FWPROBE_SET);
	CHECK(parse("x:aBcD") == CYWFM_FWPROBE_OK);
	CHECK(probe.inLen == 2 && probe.in[0] == 0xab && probe.in[1] == 0xcd);
	CHECK(parse("x:") == CYWFM_FWPROBE_OK && probe.inLen == 0);
	CHECK(parse("x:0") == CYWFM_FWPROBE_BAD_HEX);
	/* Not hex after the colon: the colon belongs to a name, a read. */
	CHECK(parse("x:0g") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_GET && strcmp(probe.name, "x:0g") == 0);
	CHECK(parse("x:g0") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_GET);
	CHECK(parse("x:00 11") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_GET);
	/* The set form does not cut the name (T42). */
	CHECK(parse("abcdefghijklmnopqrstuvwxyz0123456789:00") ==
	    CYWFM_FWPROBE_OK && strlen(probe.name) == 36);

	/* 64 bytes are taken, 65 are not. */
	hex[0] = 'x';
	hex[1] = ':';
	for (i = 0; i < 2 * CYWFM_FWPROBE_IN_MAX; i++)
		hex[2 + i] = "0123456789abcdef"[i % 16];
	hex[2 + i] = '\0';
	CHECK(parse(hex) == CYWFM_FWPROBE_OK);
	CHECK(probe.inLen == CYWFM_FWPROBE_IN_MAX && probe.in[63] == 0xef);
	strcat(hex, "00");
	CHECK(parse(hex) == CYWFM_FWPROBE_BAD_HEX);
}

/* name+hex: a variable read with input bytes. */
static void
testInputForm(void)
{

	CHECK(parse("sta_info+020000000001") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_GET_IN &&
	    strcmp(probe.name, "sta_info") == 0);
	CHECK(probe.inLen == 6 && probe.in[0] == 2 && probe.in[5] == 1);
	CHECK(parse("sta_info+") == CYWFM_FWPROBE_OK && probe.inLen == 0);
	CHECK(parse("sta_info+0201x") == CYWFM_FWPROBE_BAD_HEX);
	/* A colon still means a write, wherever the plus is. */
	CHECK(parse("a+b:00") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_SET && strcmp(probe.name, "a+b") ==
	    0);
}

/* number[/len][+hex]: a get command. */
static void
testCmdForm(void)
{

	CHECK(parse("75") == CYWFM_FWPROBE_OK);
	CHECK(probe.kind == CYWFM_FWPROBE_CMD && probe.cmd == 75);
	CHECK(probe.outLen == CYWFM_FWPROBE_OUT_DEF && probe.inLen == 0);
	CHECK(parse("159/484+50000000") == CYWFM_FWPROBE_OK);
	CHECK(probe.cmd == 159 && probe.outLen == 484 && probe.inLen == 4);
	CHECK(probe.in[0] == 0x50 && probe.in[1] == 0);
	/* T43e: up to the control path's limit, 128 stations of ASSOCLIST. */
	CHECK(CYWFM_FWPROBE_OUT_MAX == 8192);
	CHECK(parse("159/1") == CYWFM_FWPROBE_OK && probe.outLen == 1);
	CHECK(parse("159/485") == CYWFM_FWPROBE_OK && probe.outLen == 485);
	CHECK(parse("159/772+80000000") == CYWFM_FWPROBE_OK &&
	    probe.outLen == 772 && probe.inLen == 4);
	CHECK(parse("159/8192") == CYWFM_FWPROBE_OK && probe.outLen == 8192);
	CHECK(parse("75/8192@1") == CYWFM_FWPROBE_OK && probe.outLen == 8192 &&
	    probe.atIdx == 1);
	/* The limit does not open the list of commands. */
	CHECK(parse("3/8192") == CYWFM_FWPROBE_NOT_GET);
	CHECK(parse("1/8") == CYWFM_FWPROBE_OK && probe.outLen == 8);
	/* The buffer grows to hold the input. */
	CHECK(parse("159+50000000aabb") == CYWFM_FWPROBE_OK &&
	    probe.outLen == 6);
	CHECK(parse("117/1") == CYWFM_FWPROBE_OK && probe.outLen == 1);

	CHECK(parse("159/0") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/8193") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/9999") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/4x") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159x") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("15900") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/48400") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159/00001") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(parse("159+5") == CYWFM_FWPROBE_BAD_HEX);
	/* More input bytes than the length: the buffer grows to the input. */
	CHECK(parse("159/2+0102030405") == CYWFM_FWPROBE_OK &&
	    probe.outLen == 5 && probe.inLen == 5);
	/* A digit first is a command, even with a colon. */
	CHECK(parse("1:00") == CYWFM_FWPROBE_BAD_NUMBER);
}

/* Sets and actions are refused, every get of the list is taken. */
static void
testGetOnly(void)
{
	static const uint32_t gets[] = { 1, 12, 19, 21, 23, 25, 46, 75, 77,
	    85, 98, 107, 117, 127, 133, 135, 159, 164, 217, 242, 245 };
	static const uint32_t others[] = { 0, 2, 3, 20, 22, 26, 47, 50, 52,
	    76, 78, 86, 108, 118, 121, 122, 134, 158, 165, 201, 243, 244, 262, 263,
	    9999 };
	size_t i;

	for (i = 0; i < sizeof(gets) / sizeof(gets[0]); i++)
		CHECK(cywfmFwProbeGetCmd(gets[i]));
	for (i = 0; i < sizeof(others) / sizeof(others[0]); i++)
		CHECK(!cywfmFwProbeGetCmd(others[i]));
	CHECK(parse("3") == CYWFM_FWPROBE_NOT_GET);
	CHECK(parse("118/4+01000000") == CYWFM_FWPROBE_NOT_GET);
	CHECK(parse("263/4") == CYWFM_FWPROBE_NOT_GET);
}

static void
testNames(void)
{

	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_OK), "ok") == 0);
	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_BAD_HEX),
	    "bad hex bytes") == 0);
	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_BAD_NUMBER),
	    "bad command number or length") == 0);
	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_NOT_GET),
	    "not a get command") == 0);
	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_BAD_INDEX),
	    "bad index after @ (0-15)") == 0);
	CHECK(strcmp(cywfmFwProbeResultName(CYWFM_FWPROBE_REFUSED),
	    "creates or removes a firmware interface") == 0);
	CHECK(strcmp(cywfmFwProbeResultName((enum cywfmFwProbeResult)9),
	    "unknown result") == 0);
}

/* T54: "@n" on every form, cut off before the form is parsed. */
static void
testAtForm(void)
{

	CHECK(parse("ssid") == CYWFM_FWPROBE_OK && !probe.at);
	CHECK(parse("ssid@0") == CYWFM_FWPROBE_OK && probe.at &&
	    probe.atIdx == 0 && probe.kind == CYWFM_FWPROBE_GET &&
	    strcmp(probe.name, "ssid") == 0);
	/* The suffix is the last part: "/x" goes before it. */
	CHECK(parse("cur_etheraddr@1/x") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("cur_etheraddr/x@1") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_DUMP && probe.atIdx == 1 &&
	    strcmp(probe.name, "cur_etheraddr") == 0);
	CHECK(parse("wsec:00000000@15") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_SET && probe.atIdx == 15 &&
	    probe.inLen == 4 && strcmp(probe.name, "wsec") == 0);
	CHECK(parse("sta_info+0a0b0c0d0e0f@1") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_GET_IN && probe.inLen == 6);
	/* Commands: interface n, still only the get commands. */
	CHECK(parse("117@1") == CYWFM_FWPROBE_OK &&
	    probe.kind == CYWFM_FWPROBE_CMD && probe.cmd == 117 &&
	    probe.atIdx == 1);
	CHECK(parse("159/40+0a000000@2") == CYWFM_FWPROBE_OK &&
	    probe.outLen == 40 && probe.inLen == 4 && probe.atIdx == 2);
	CHECK(parse("2@1") == CYWFM_FWPROBE_NOT_GET);
	/* Bad indexes. */
	CHECK(parse("ssid@16") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("ssid@") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("ssid@1x") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("ssid@001") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("ssid@-1") == CYWFM_FWPROBE_BAD_INDEX);
}

/*
 * T54: interface_create creates an interface although it is a get, and
 * interface_remove deletes one: refused in every form, with or without
 * "@n"; a longer or shorter name passes.
 */
static void
testRefused(void)
{

	CHECK(parse("interface_create") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_create/x") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_create+00000000") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_create:0100") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_create@0") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_remove@1") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_remove:") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("interface_creates") == CYWFM_FWPROBE_OK);
	CHECK(parse("interface") == CYWFM_FWPROBE_OK);
	/* A bad hex value is reported as such first. */
	CHECK(parse("interface_create:0") == CYWFM_FWPROBE_BAD_HEX);
	CHECK(cywfmFwProbeRefusedName("interface_create"));
	CHECK(!cywfmFwProbeRefusedName("ssid"));
}

/* One request of the documents: kind, name and, for an "@n", the index. */
static void
checkDoc(const char *req, enum cywfmFwProbeKind kind, const char *name,
    int atIdx)
{

	if (parse(req) != CYWFM_FWPROBE_OK || probe.kind != kind ||
	    strcmp(probe.name, name) != 0 ||
	    probe.at != (atIdx >= 0) || (atIdx >= 0 && probe.atIdx != atIdx)) {
		printf("FAIL documented request: %s\n", req);
		failures++;
	}
}

/* dst = src without its trailing "/x". */
static void
strlcpyName(char *dst, const char *src)
{
	size_t len = strlen(src) - 2;

	memcpy(dst, src, len);
	dst[len] = '\0';
}

/*
 * Names with a colon ("bus:" family, "bsscfg:" prefix) are reads, and
 * every request that the documents show parses as the document says.
 */
static void
testDocumented(void)
{
	static const char *const plain[] = { "arp_ol", "arpoe", "ndoe",
	    "arp_version", "pkt_filter_mode", "pfn", "wowl", "wowl_cap",
	    "apsta", "mpc", "roam_off", "csa", "cap", "nmode", "vhtmode",
	    "rxchain", "txstreams", "chanspec", "maxassoc", "counters",
	    "wme_counters", "wsec", "wpa_auth", "ssid", "ap_isolate", "mfp",
	    "mimo_bw_cap", "btc_flags", "wme_bss_disable", "event_msgs",
	    "bus:txglomalign", "bus:rxglom", "bus:txglom", "bsscfg:ssid" };
	static const char *const dump[] = { "arp_hostip/x", "nd_hostip/x",
	    "arp_stats/x", "pkt_filter_list/x", "chanspecs/x", "dfs_status/x",
	    "counters/x", "wme_counters/x", "event_msgs/x", "bus:rxglom/x",
	    "bsscfg:ssid/x" };
	static const char *const withIn[] = { "mkeep_alive+00",
	    "bss+00000000", "bw_cap+01000000", "bw_cap+02000000",
	    "chanspecs+00e00000", "btc_params+08000000",
	    "sta_info+020000000001", "bsscfg:sta_info+0a0b0c0d0e0f",
	    "pkt_filter_stats+64000000/x" };
	static const char *const cmds[] = { "1", "75", "77", "85", "107", "242",
	    "245", "117@1", "159/772+80000000", "159/484+50000000" };
	char bare[64];
	size_t i;

	for (i = 0; i < sizeof(plain) / sizeof(plain[0]); i++)
		checkDoc(plain[i], CYWFM_FWPROBE_GET, plain[i], -1);
	for (i = 0; i < sizeof(dump) / sizeof(dump[0]); i++) {
		strlcpyName(bare, dump[i]);
		checkDoc(dump[i], CYWFM_FWPROBE_DUMP, bare, -1);
	}
	CHECK(parse("pkt_filter_stats+64000000/x") == CYWFM_FWPROBE_OK &&
	    probe.inLen == 4 && probe.in[0] == 0x64);
	for (i = 0; i < sizeof(withIn) / sizeof(withIn[0]); i++) {
		CHECK(parse(withIn[i]) == CYWFM_FWPROBE_OK &&
		    probe.kind == CYWFM_FWPROBE_GET_IN);
	}
	for (i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
		CHECK(parse(cmds[i]) == CYWFM_FWPROBE_OK &&
		    probe.kind == CYWFM_FWPROBE_CMD);
	}
	checkDoc("ssid@0", CYWFM_FWPROBE_GET, "ssid", 0);
	checkDoc("ssid@1", CYWFM_FWPROBE_GET, "ssid", 1);
	checkDoc("chanspec@1", CYWFM_FWPROBE_GET, "chanspec", 1);
	checkDoc("cur_etheraddr@1", CYWFM_FWPROBE_GET, "cur_etheraddr", 1);
	checkDoc("cur_etheraddr/x@1", CYWFM_FWPROBE_DUMP, "cur_etheraddr", 1);
	checkDoc("wsec:00000000@1", CYWFM_FWPROBE_SET, "wsec", 1);
	checkDoc("bus:rxglom@0", CYWFM_FWPROBE_GET, "bus:rxglom", 0);
	checkDoc("bsscfg:ssid@1", CYWFM_FWPROBE_GET, "bsscfg:ssid", 1);
	checkDoc("mpc:01000000", CYWFM_FWPROBE_SET, "mpc", -1);

	/* A colon name read keeps its text; the write after a prefix works. */
	CHECK(parse("bus:rxglom") == CYWFM_FWPROBE_OK && probe.inLen == 0);
	checkDoc("bus:rxglom:01", CYWFM_FWPROBE_SET, "bus:rxglom", -1);
	CHECK(probe.inLen == 1 && probe.in[0] == 1);
	checkDoc("bsscfg:wsec_key:00", CYWFM_FWPROBE_SET, "bsscfg:wsec_key",
	    -1);
	/* A hex-looking tail after a prefix is still a read, never a write. */
	checkDoc("bus:dead", CYWFM_FWPROBE_GET, "bus:dead", -1);
	checkDoc("bsscfg:cafe", CYWFM_FWPROBE_GET, "bsscfg:cafe", -1);
	checkDoc("bus:", CYWFM_FWPROBE_GET, "bus:", -1);
	/* An unknown family: the last colon followed by hex is a write. */
	checkDoc("foo:bar", CYWFM_FWPROBE_GET, "foo:bar", -1);
	checkDoc("foo:bar:00", CYWFM_FWPROBE_SET, "foo:bar", -1);

	/* Still refused. */
	CHECK(parse("bus:rxglom:0") == CYWFM_FWPROBE_BAD_HEX);
	CHECK(parse("bus:dead:abc") == CYWFM_FWPROBE_BAD_HEX);
	CHECK(parse("mpc:010") == CYWFM_FWPROBE_BAD_HEX);
	CHECK(parse("bus:txglom@16") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("bus:rxglom@") == CYWFM_FWPROBE_BAD_INDEX);
	CHECK(parse("sta_info+0201x") == CYWFM_FWPROBE_BAD_HEX);
	CHECK(parse("bsscfg:interface_remove") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("bsscfg:interface_create@1") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("bus:interface_create:00") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("bsscfg:interface_remove+00") == CYWFM_FWPROBE_REFUSED);
	CHECK(parse("3:00") == CYWFM_FWPROBE_BAD_NUMBER);
	CHECK(cywfmFwProbeRefusedName("bsscfg:interface_remove"));
	CHECK(!cywfmFwProbeRefusedName("bsscfg:ssid"));
}

/* The buffer of a variable's first read: "counters" needs two transfers. */
static void
testVarLen(void)
{

	CHECK(cywfmFwProbeVarLen("counters") == CYWFM_FWPROBE_VAR_COUNTERS);
	CHECK(CYWFM_FWPROBE_VAR_COUNTERS == 2 * CYWFM_FWPROBE_VAR_DEF);
	CHECK(cywfmFwProbeVarLen("cap") == CYWFM_FWPROBE_VAR_DEF);
	CHECK(cywfmFwProbeVarLen("wme_counters") == CYWFM_FWPROBE_VAR_DEF);
	CHECK(cywfmFwProbeVarLen("counters2") == CYWFM_FWPROBE_VAR_DEF);
	CHECK(cywfmFwProbeVarLen("") == CYWFM_FWPROBE_VAR_DEF);
}

int
main(void)
{

	testOldForms();
	testInputForm();
	testCmdForm();
	testGetOnly();
	testNames();
	testAtForm();
	testRefused();
	testDocumented();
	testVarLen();
	if (failures != 0) {
		printf("test_fwprobe: %d failures\n", failures);
		return (1);
	}
	printf("test_fwprobe: ok\n");
	return (0);
}
