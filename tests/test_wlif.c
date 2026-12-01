/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * Host-side tests for driver/cywfm_wlif.c and driver/cywfm_wlifmap.c
 * (second firmware interface): the bsscfg prefix of per-BSS variables, the interface_create
 * structures (hand-built from the layout of Linux fwil_types.h), the IF
 * event, the second address and the interface map.
 */

#include <stdio.h>
#include <string.h>

#include "cywfm_bcdc.h"
#include "cywfm_wlif.h"

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

/* "bsscfg:" name NUL index value, as Linux brcmf_create_bsscfg(). */
static void
testVar(void)
{
	static const uint8_t ssid1[] = {
		'b', 's', 's', 'c', 'f', 'g', ':', 's', 's', 'i', 'd', 0,
		0x01, 0x00, 0x00, 0x00
	};
	static const uint8_t remove1[] = {
		'b', 's', 's', 'c', 'f', 'g', ':', 'i', 'n', 't', 'e', 'r',
		'f', 'a', 'c', 'e', '_', 'r', 'e', 'm', 'o', 'v', 'e', 0,
		0x01, 0x00, 0x00, 0x00
	};
	uint8_t buf[64], val[4] = { 0xaa, 0xbb, 0xcc, 0xdd };
	char name[40];
	size_t len;

	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "ssid", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_OK);
	CHECK(len == sizeof(ssid1) && memcmp(buf, ssid1, len) == 0 &&
	    buf[len] == 0xee);
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "interface_remove", 1, NULL, 0,
	    &len) == CYWFM_WLIF_OK);
	CHECK(len == sizeof(remove1) && memcmp(buf, remove1, len) == 0);
	/* Index 0 still gets the prefix; a value follows the index. */
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "wsec", 0, val, 4, &len) ==
	    CYWFM_WLIF_OK);
	CHECK(len == 7 + 5 + 4 + 4 && memcmp(buf, "bsscfg:wsec", 12) == 0 &&
	    cywfmBcdcGetLe32(buf + 12) == 0 && memcmp(buf + 16, val, 4) == 0);
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "wsec", CYWFM_WLIF_IDX_MAX, val,
	    4, &len) == CYWFM_WLIF_OK && buf[12] == 15);

	/* Exactly full, and one byte short in each part. */
	CHECK(cywfmWlIfVar(buf, 20, "wsec", 1, val, 4, &len) ==
	    CYWFM_WLIF_OK && len == 20);
	CHECK(cywfmWlIfVar(buf, 19, "wsec", 1, val, 4, &len) ==
	    CYWFM_WLIF_NO_ROOM);
	CHECK(cywfmWlIfVar(buf, 15, "wsec", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_NO_ROOM);
	CHECK(cywfmWlIfVar(buf, 11, "wsec", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_NO_ROOM);
	CHECK(cywfmWlIfVar(buf, 6, "wsec", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_NO_ROOM);

	/* Refused: index 16, empty, long and unprintable names. */
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "wsec", 16, NULL, 0, &len) ==
	    CYWFM_WLIF_BAD_INDEX);
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_BAD_NAME);
	CHECK(cywfmWlIfVar(buf, sizeof(buf), "a b", 1, NULL, 0, &len) ==
	    CYWFM_WLIF_BAD_NAME);
	memset(name, 'n', sizeof(name));
	name[CYWFM_BCDC_NAME_MAX - 1] = '\0';
	CHECK(cywfmWlIfVar(buf, sizeof(buf), name, 1, NULL, 0, &len) ==
	    CYWFM_WLIF_OK && len == 7 + 32 + 4);
	name[CYWFM_BCDC_NAME_MAX - 1] = 'n';
	name[CYWFM_BCDC_NAME_MAX] = '\0';
	CHECK(cywfmWlIfVar(buf, sizeof(buf), name, 1, NULL, 0, &len) ==
	    CYWFM_WLIF_BAD_NAME);
}

static const uint8_t mac0[6] = { 0xd8, 0x3a, 0xdd, 0x12, 0x34, 0x56 };

/* interface_create for an access point, versions 1 to 3. */
static void
testCreate(void)
{
	static const uint8_t v1[20] = {
		0x01, 0x00, 0x00, 0x00,		/* version 1, pad */
		0x03, 0x00, 0x00, 0x00,		/* AP | MAC_USE */
		0xda, 0x3a, 0xdd, 0xb2, 0x34, 0x56, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00		/* wlc_index */
	};
	static const uint8_t v2[20] = {
		0x02, 0x00, 0x00, 0x00,
		0x02, 0x00, 0x00, 0x00,		/* MAC_USE */
		0xda, 0x3a, 0xdd, 0xb2, 0x34, 0x56, 0x01, 0x00,	/* iftype AP */
		0x00, 0x00, 0x00, 0x00
	};
	static const uint8_t v3[28] = {
		0x03, 0x00, 0x00, 0x00,		/* version, len 0 */
		0x00, 0x00, 0x01, 0x00,		/* fixed_len 0, iftype AP */
		0x02, 0x00, 0x00, 0x00,		/* MAC_USE */
		0xda, 0x3a, 0xdd, 0xb2, 0x34, 0x56,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00,	/* BSSID */
		0x00, 0x00, 0x00, 0x00		/* if_index, pad */
	};
	uint8_t buf[40], mac[6];
	size_t len;

	cywfmWlIfMac(mac0, 0, mac);
	memset(buf, 0xee, sizeof(buf));
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 1, true, mac, &len) ==
	    CYWFM_WLIF_OK && len == 20 && memcmp(buf, v1, 20) == 0 &&
	    buf[20] == 0xee);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 2, true, mac, &len) ==
	    CYWFM_WLIF_OK && len == 20 && memcmp(buf, v2, 20) == 0);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 3, true, mac, &len) ==
	    CYWFM_WLIF_OK && len == 28 && memcmp(buf, v3, 28) == 0);
	/* A station: no AP flag in version 1, iftype 0 in 2 and 3. */
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 1, false, mac, &len) ==
	    CYWFM_WLIF_OK && buf[4] == 0x02);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 2, false, mac, &len) ==
	    CYWFM_WLIF_OK && buf[14] == 0);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 3, false, mac, &len) ==
	    CYWFM_WLIF_OK && buf[6] == 0);
	/* Refused: versions 0 and 4, a buffer one byte short. */
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 0, true, mac, &len) ==
	    CYWFM_WLIF_BAD_VERSION);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 4, true, mac, &len) ==
	    CYWFM_WLIF_BAD_VERSION);
	CHECK(cywfmWlIfCreate(buf, 19, 1, true, mac, &len) ==
	    CYWFM_WLIF_NO_ROOM);
	CHECK(cywfmWlIfCreate(buf, 27, 3, true, mac, &len) ==
	    CYWFM_WLIF_NO_ROOM);
}

/* The answer to a request, and to the version query. */
static void
testCreateAnswer(void)
{
	struct cywfmWlIfCreated c;
	uint8_t buf[28], mac[6];
	unsigned int ver;
	size_t len;

	cywfmWlIfMac(mac0, 0, mac);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 3, true, mac, &len) ==
	    CYWFM_WLIF_OK);
	buf[24] = 1;			/* the firmware's interface index */
	CHECK(cywfmWlIfCreateAnswer(buf, len, 3, &c) == CYWFM_WLIF_OK &&
	    memcmp(c.addr, mac, 6) == 0 && c.ifIdx == 1);
	CHECK(cywfmWlIfCreateAnswer(buf, len - 1, 3, &c) == CYWFM_WLIF_SHORT);
	CHECK(cywfmWlIfCreate(buf, sizeof(buf), 2, true, mac, &len) ==
	    CYWFM_WLIF_OK);
	CHECK(cywfmWlIfCreateAnswer(buf, len, 2, &c) == CYWFM_WLIF_OK &&
	    memcmp(c.addr, mac, 6) == 0 && c.ifIdx == -1);
	CHECK(cywfmWlIfCreateAnswer(buf, len, 5, &c) ==
	    CYWFM_WLIF_BAD_VERSION);
	cywfmBcdcPutLe32(buf, 3);
	CHECK(cywfmWlIfCreateVer(buf, 4, &ver) == CYWFM_WLIF_OK && ver == 3);
	CHECK(cywfmWlIfCreateVer(buf, 3, &ver) == CYWFM_WLIF_SHORT);
}

/* IF event data as brcmfmac's struct brcmf_if_event. */
static void
testEvent(void)
{
	uint8_t data[6] = { 1, CYWFM_WLIF_ADD, 0, 1, CYWFM_WLIF_ROLE_AP, 9 };
	struct cywfmWlIfEvent ev;

	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_OK &&
	    ev.ifIdx == 1 && ev.action == CYWFM_WLIF_ADD && ev.flags == 0 &&
	    ev.bssIdx == 1 && ev.role == CYWFM_WLIF_ROLE_AP);
	/* Longer data (padding) are fine; shorter are not. */
	CHECK(cywfmWlIfEventParse(data, 6, &ev) == CYWFM_WLIF_OK);
	CHECK(cywfmWlIfEventParse(data, 4, &ev) == CYWFM_WLIF_SHORT);
	data[1] = CYWFM_WLIF_DEL;
	data[2] = CYWFM_WLIF_EV_NOIF;
	data[4] = 7;			/* unknown role: not checked */
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_OK &&
	    ev.flags == CYWFM_WLIF_EV_NOIF && ev.role == 7);
	data[1] = 0;
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_BAD_ACTION);
	data[1] = 4;
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_BAD_ACTION);
	data[1] = CYWFM_WLIF_CHANGE;
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_OK);
	data[0] = 16;
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_BAD_INDEX);
	data[0] = 1;
	data[3] = 16;
	CHECK(cywfmWlIfEventParse(data, 5, &ev) == CYWFM_WLIF_BAD_INDEX);
	CHECK(strcmp(cywfmWlIfActionName(CYWFM_WLIF_ADD), "add") == 0);
	CHECK(strcmp(cywfmWlIfActionName(CYWFM_WLIF_DEL), "delete") == 0);
	CHECK(strcmp(cywfmWlIfActionName(CYWFM_WLIF_CHANGE), "change") == 0);
	CHECK(strcmp(cywfmWlIfActionName(0), "unknown") == 0);
	CHECK(strcmp(cywfmWlIfRoleName(0), "station") == 0);
	CHECK(strcmp(cywfmWlIfRoleName(1), "access point") == 0);
	CHECK(strcmp(cywfmWlIfRoleName(4), "P2P client") == 0);
	CHECK(strcmp(cywfmWlIfRoleName(5), "unknown") == 0);
}

/* The second address: from a universal and from a local primary. */
static void
testMac(void)
{
	static const uint8_t local[6] = { 0x02, 0, 0, 0xa0, 0, 1 };
	uint8_t mac[6];

	cywfmWlIfMac(mac0, 0, mac);
	CHECK(mac[0] == 0xda && mac[1] == 0x3a && mac[2] == 0xdd &&
	    mac[3] == 0xb2 && mac[4] == 0x34 && mac[5] == 0x56);
	CHECK(cywfmWlIfMacOk(mac) && !cywfmWlIfMacOk(mac0));
	cywfmWlIfMac(mac0, 1, mac);
	CHECK(mac[0] == 0xda && mac[3] == (0x12 ^ 0xc0));
	cywfmWlIfMac(mac0, 2, mac);
	CHECK(mac[3] == (0x12 ^ 0xa0));
	/* Already local: byte 0 stays, byte 3 still changes. */
	cywfmWlIfMac(local, 0, mac);
	CHECK(mac[0] == 0x02 && mac[3] == 0x00 && memcmp(mac, local, 6) != 0);
	/* Multicast is never taken. */
	CHECK(!cywfmWlIfMacOk((const uint8_t *)"\x03\0\0\0\0\x01"));
}

/* Slots to firmware indexes: add, replace, refuse, delete. */
static void
testMap(void)
{
	struct cywfmWlIfMap map;

	cywfmWlIfMapInit(&map);
	CHECK(cywfmWlIfMapByIf(&map, 0) == -1 &&
	    cywfmWlIfMapByBss(&map, 0) == -1);
	CHECK(cywfmWlIfMapAdd(&map, 0, 0, 0) == CYWFM_WLIF_OK);
	CHECK(cywfmWlIfMapAdd(&map, 1, 1, 1) == CYWFM_WLIF_OK);
	CHECK(cywfmWlIfMapByIf(&map, 0) == 0 && cywfmWlIfMapByIf(&map, 1) == 1);
	CHECK(cywfmWlIfMapByBss(&map, 1) == 1);
	/* An IF event must not take the primary's indexes. */
	CHECK(cywfmWlIfMapAdd(&map, 1, 0, 2) == CYWFM_WLIF_BUSY);
	CHECK(cywfmWlIfMapAdd(&map, 1, 2, 0) == CYWFM_WLIF_BUSY);
	CHECK(cywfmWlIfMapByIf(&map, 1) == 1);
	/* The same slot again replaces its indexes. */
	CHECK(cywfmWlIfMapAdd(&map, 1, 2, 3) == CYWFM_WLIF_OK);
	CHECK(cywfmWlIfMapByIf(&map, 1) == -1 &&
	    cywfmWlIfMapByIf(&map, 2) == 1);
	CHECK(cywfmWlIfMapByBss(&map, 1) == -1 &&
	    cywfmWlIfMapByBss(&map, 3) == 1);
	CHECK(cywfmWlIfMapAdd(&map, 1, 2, 3) == CYWFM_WLIF_OK);
	/* Out of range. */
	CHECK(cywfmWlIfMapAdd(&map, 1, 16, 3) == CYWFM_WLIF_BAD_INDEX);
	CHECK(cywfmWlIfMapAdd(&map, 1, 2, 16) == CYWFM_WLIF_BAD_INDEX);
	CHECK(cywfmWlIfMapAdd(&map, 16, 4, 4) == CYWFM_WLIF_BAD_INDEX);
	CHECK(cywfmWlIfMapByIf(&map, 16) == -1 &&
	    cywfmWlIfMapByBss(&map, 99) == -1);
	/* Delete: only that slot goes. */
	cywfmWlIfMapDel(&map, 1);
	CHECK(cywfmWlIfMapByIf(&map, 2) == -1 &&
	    cywfmWlIfMapByBss(&map, 3) == -1);
	CHECK(cywfmWlIfMapByIf(&map, 0) == 0 &&
	    cywfmWlIfMapByBss(&map, 0) == 0);
	/* interface_remove never names the primary or an index above 15. */
	CHECK(cywfmWlIfRemovable(1, 1) && cywfmWlIfRemovable(15, 15));
	CHECK(!cywfmWlIfRemovable(0, 1) && !cywfmWlIfRemovable(1, 0));
	CHECK(!cywfmWlIfRemovable(16, 1) && !cywfmWlIfRemovable(1, 16));
}

static void
testNames(void)
{
	int r;

	for (r = CYWFM_WLIF_OK; r <= CYWFM_WLIF_BUSY; r++)
		CHECK(strcmp(cywfmWlIfResultName((enum cywfmWlIfResult)r),
		    "unknown result") != 0);
	CHECK(strcmp(cywfmWlIfResultName((enum cywfmWlIfResult)99),
	    "unknown result") == 0);
}

int
main(void)
{

	testVar();
	testCreate();
	testCreateAnswer();
	testEvent();
	testMac();
	testMap();
	testNames();
	if (failures != 0) {
		printf("test_wlif: %d failures\n", failures);
		return (1);
	}
	printf("test_wlif: ok\n");
	return (0);
}
