/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * A second firmware interface (T54, docs/multi-vap.md), with no kernel
 * dependencies, compiled into the kernel module and into the host tests
 * (tests/test_wlif.c).
 *
 * Per-BSS variable ("bsscfg:" prefix, docs/multi-vap.md section 1.3):
 *
 *   "bsscfg:" (7 bytes, no NUL), name, NUL, bsscfg index (32 bits,
 *   little endian), value
 *
 * sent with the get (262) or set (263) command.  Linux brcmfmac sends
 * the plain name for bsscfg 0 and the prefix for every other one; that
 * choice is the caller's (cywfm_ctlvar.c), cywfmWlIfVar() always writes
 * the prefix, so that hw.cywfm.fw_get can compare "name@0" with the
 * plain read.
 *
 * Interface creation (section 1.1): a get of the variable
 * "interface_create" on interface 0, plain name, with the request
 * structure as its input; all fields little endian, the MAC address of
 * the request taken (flag WL_INTERFACE_MAC_USE, 0x2):
 *
 *   version 1, 20 bytes: 0 version (16), 4 flags (32; 0x1 AP), 8 MAC,
 *              16 wlc_index (32)
 *   version 2, 20 bytes: 0 version, 4 flags, 8 MAC, 14 iftype (8;
 *              1 AP, 0 station), 16 wlc_index
 *   version 3, 28 bytes: 0 version, 2 len (16), 4 fixed_len (16),
 *              6 iftype, 7 wlc_index (8), 8 flags, 12 MAC, 18 BSSID,
 *              24 if_index (8)
 *
 * Linux sends len, fixed_len, wlc_index, BSSID and if_index as 0 (a
 * zeroed structure), and so does cywfmWlIfCreate().  The answer to a
 * request is the structure as the firmware left it; Linux does not use
 * it, the driver logs it (cywfmWlIfCreateAnswer()).  The version a
 * firmware takes is read with the same variable and a 32-bit input of
 * 0; the answer's first word is the version (cywfmWlIfCreateVer()).
 * Which version these firmwares take is unverified (probe B1).
 *
 * IF event (54, section 1.2): 5 bytes of event data, ifidx, action
 * (1 add, 2 delete, 3 change), flags (0x1: no host interface), bsscfg
 * index, role (0 station, 1 AP, 2 WDS, 3 P2P GO, 4 P2P client).
 *
 * The address of the second interface (section 1.1): the primary's with
 * the locally administered bit set and byte 3 XORed with 0xa0, 0xc0 for
 * the next one, alternating (Linux brcmf_set_vif_sta_macaddr()).
 *
 * The map (section 3.1) ties the driver's interface entries ("slots",
 * 0 the primary) to the firmware's interface and bsscfg indexes, which
 * the IF event reports; events are routed by bsscfg, data by interface.
 *
 * The layouts are the ones Linux brcmfmac uses (fwil.c, fwil_types.h,
 * fweh.h, cfg80211.c); this code is written from that description.
 * Event data come from a device: every length is checked before use.
 */

#ifndef _CYWFM_WLIF_H_
#define	_CYWFM_WLIF_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_WLIF_PREFIX	"bsscfg:"
#define	CYWFM_WLIF_PREFIX_LEN	7
#define	CYWFM_WLIF_IDX_MAX	15	/* interface and bsscfg indexes */
#define	CYWFM_WLIF_PLAIN	(-1)	/* no prefix: the plain name */
#define	CYWFM_WLIF_NIDX		(CYWFM_WLIF_IDX_MAX + 1)
#define	CYWFM_WLIF_ADDR_LEN	6

/* interface_create. */
#define	CYWFM_WLIF_CREATE_NAME	"interface_create"
#define	CYWFM_WLIF_CREATE_VMAX	3
#define	CYWFM_WLIF_CREATE_LEN	28	/* the longest structure, version 3 */
#define	CYWFM_WLIF_FLAG_AP	0x1	/* version 1: an access point */
#define	CYWFM_WLIF_FLAG_MAC_USE	0x2	/* take the request's address */
#define	CYWFM_WLIF_TYPE_STA	0
#define	CYWFM_WLIF_TYPE_AP	1

/* IF event. */
#define	CYWFM_WLIF_EV_LEN	5
#define	CYWFM_WLIF_ADD		1
#define	CYWFM_WLIF_DEL		2
#define	CYWFM_WLIF_CHANGE	3
#define	CYWFM_WLIF_EV_NOIF	0x1	/* no host interface wanted */
#define	CYWFM_WLIF_ROLE_STA	0
#define	CYWFM_WLIF_ROLE_AP	1

enum cywfmWlIfResult {
	CYWFM_WLIF_OK = 0,
	CYWFM_WLIF_NO_ROOM,	/* does not fit the output buffer */
	CYWFM_WLIF_BAD_NAME,	/* variable name empty, long or not ASCII */
	CYWFM_WLIF_BAD_INDEX,	/* interface or bsscfg index above 15 */
	CYWFM_WLIF_BAD_VERSION,	/* interface_create version not 1-3 */
	CYWFM_WLIF_SHORT,	/* fewer bytes than the structure */
	CYWFM_WLIF_BAD_ACTION,	/* IF event action not 1-3 */
	CYWFM_WLIF_BUSY		/* index taken by another slot */
};

/* Decoded IF event data. */
struct cywfmWlIfEvent {
	uint8_t		ifIdx;
	uint8_t		action;
	uint8_t		flags;
	uint8_t		bssIdx;
	uint8_t		role;		/* not checked: logged by name */
};

/* What the answer to an interface_create request holds. */
struct cywfmWlIfCreated {
	uint8_t		addr[CYWFM_WLIF_ADDR_LEN];
	int		ifIdx;		/* version 3 only, else -1 */
};

/* Slot of each firmware interface and bsscfg index, -1: none. */
struct cywfmWlIfMap {
	int8_t		byIf[CYWFM_WLIF_NIDX];
	int8_t		byBss[CYWFM_WLIF_NIDX];
};

enum cywfmWlIfResult cywfmWlIfVar(uint8_t *buf, size_t bufSize,
	    const char *name, uint8_t bssIdx, const uint8_t *val,
	    size_t valLen, size_t *outLen);
enum cywfmWlIfResult cywfmWlIfCreate(uint8_t *buf, size_t bufSize,
	    unsigned int ver, bool ap, const uint8_t *addr, size_t *outLen);
enum cywfmWlIfResult cywfmWlIfCreateAnswer(const uint8_t *buf, size_t len,
	    unsigned int ver, struct cywfmWlIfCreated *out);
enum cywfmWlIfResult cywfmWlIfCreateVer(const uint8_t *buf, size_t len,
	    unsigned int *ver);
enum cywfmWlIfResult cywfmWlIfEventParse(const uint8_t *data, size_t len,
	    struct cywfmWlIfEvent *ev);
void	cywfmWlIfMac(const uint8_t *primary, unsigned int n, uint8_t *out);
bool	cywfmWlIfMacOk(const uint8_t *addr);
void	cywfmWlIfMapInit(struct cywfmWlIfMap *map);
enum cywfmWlIfResult cywfmWlIfMapAdd(struct cywfmWlIfMap *map,
	    unsigned int slot, unsigned int ifIdx, unsigned int bssIdx);
void	cywfmWlIfMapDel(struct cywfmWlIfMap *map, unsigned int slot);
int	cywfmWlIfMapByIf(const struct cywfmWlIfMap *map, unsigned int ifIdx);
int	cywfmWlIfMapByBss(const struct cywfmWlIfMap *map, unsigned int bssIdx);
bool	cywfmWlIfRemovable(unsigned int ifIdx, unsigned int bssIdx);
const char *cywfmWlIfActionName(uint8_t action);
const char *cywfmWlIfRoleName(uint8_t role);
const char *cywfmWlIfResultName(enum cywfmWlIfResult result);

#endif /* _CYWFM_WLIF_H_ */
