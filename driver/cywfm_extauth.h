/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The private userland interface of external SAE (docs/wpa3-sae.md,
 * section 4): numbers and structures, with no kernel dependencies, for a
 * wpa_supplicant patch, tools/sae-probe.c and the host tests
 * (tests/test_wlsae.c) to include.  Every structure is in host byte
 * order and starts with CYWFM_XA_VERSION; a request with another version
 * gets EINVAL.  The sizes and offsets are checked there with
 * _Static_assert.
 *
 * Requests (SIOCG80211, SIOCS80211, struct ieee80211req, i_type):
 *
 *   CAPS    get  i_data: struct cywfmXaCaps, i_len its size
 *   RECV    get  i_data: a buffer; i_len its size in, the bytes written
 *                out (ENOENT: none left).  The oldest record: struct
 *                cywfmXaRecord, then for a received frame (kind 2) the
 *                frame, header and body.  The buffer must hold
 *                sizeof(struct cywfmXaRecord) + CYWFM_XA_HDR_LEN + bodyMax
 *                of CAPS; a smaller one gets EMSGSIZE with the record kept,
 *                and no size (the kernel copies i_len back only on
 *                success).
 *   TX      set  i_data: one Authentication frame, 24-byte header and
 *                body; i_len the frame length
 *   STATUS  set  i_data: struct cywfmXaStatus
 *
 * A routing message (RTM_IEEE80211, ifan_what CYWFM_XA_RTM) announces
 * a record: struct cywfmXaNotify.
 *
 * Privilege: TX, STATUS and RECV need PRIV_NET80211_VAP_MANAGE, CAPS none.
 */

#ifndef _CYWFM_EXTAUTH_H_
#define	_CYWFM_EXTAUTH_H_

#ifdef _KERNEL
#include <sys/types.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#define	CYWFM_XA_VERSION	1

/*
 * net80211 uses ifan_what 100 to 116 and i_type up to 210
 * (IEEE80211_IOC_IC_NAME); the private block sits well above both.
 */
#define	CYWFM_XA_RTM		0xcf00	/* ifan_what */
#define	CYWFM_XA_IOC_CAPS	0xcf00	/* SIOCG80211 */
#define	CYWFM_XA_IOC_RECV	0xcf01	/* SIOCG80211 */
#define	CYWFM_XA_IOC_TX		0xcf02	/* SIOCS80211 */
#define	CYWFM_XA_IOC_STATUS	0xcf03	/* SIOCS80211 */

#define	CYWFM_XA_CAP_SAE	0x1	/* AKM 8 usable */

#define	CYWFM_XA_KIND_REQUEST	1	/* external authentication request */
#define	CYWFM_XA_KIND_FRAME	2	/* a received Authentication frame */

#define	CYWFM_XA_ACT_START	1
#define	CYWFM_XA_ACT_ABORT	2

#define	CYWFM_XA_AKM_SAE	0x000fac08	/* OUI 00-0f-ac, type 8 */

#define	CYWFM_XA_ADDR_LEN	6
#define	CYWFM_XA_SSID_MAX	32
#define	CYWFM_XA_PMKID_LEN	16
#define	CYWFM_XA_HDR_LEN	24	/* 802.11 header of an Authentication */
#define	CYWFM_XA_BODY_MAX	1024	/* body bytes, each way */
#define	CYWFM_XA_FRAME_MAX	(CYWFM_XA_HDR_LEN + CYWFM_XA_BODY_MAX)

/* The routing message: 8 bytes, so that it fits any mbuf. */
struct cywfmXaNotify {
	uint8_t		version;
	uint8_t		kind;		/* CYWFM_XA_KIND_* of the record */
	uint16_t	reserved;
	uint32_t	seq;		/* sequence number of the record */
};

struct cywfmXaCaps {
	uint8_t		version;
	uint8_t		reserved[3];
	uint32_t	flags;		/* CYWFM_XA_CAP_* */
	uint32_t	bodyMax;	/* largest frame body, each way */
};

struct cywfmXaRecord {
	uint8_t		version;
	uint8_t		kind;		/* CYWFM_XA_KIND_* */
	uint8_t		action;		/* CYWFM_XA_ACT_*, kind 1 */
	uint8_t		ssidLen;
	uint32_t	seq;
	uint16_t	len;		/* bytes of frame after the record */
	uint16_t	freq;		/* MHz of the join, 0: unknown */
	uint32_t	akm;		/* CYWFM_XA_AKM_SAE */
	uint8_t		bssid[CYWFM_XA_ADDR_LEN];
	uint8_t		reserved[2];
	uint8_t		ssid[CYWFM_XA_SSID_MAX];
};

struct cywfmXaStatus {
	uint8_t		version;
	uint8_t		pmkidValid;	/* 1: pmkid holds a PMKID */
	uint16_t	status;		/* 802.11 status code, 0: success */
	uint8_t		bssid[CYWFM_XA_ADDR_LEN];
	uint8_t		ssidLen;
	uint8_t		reserved;
	uint8_t		ssid[CYWFM_XA_SSID_MAX];
	uint8_t		pmkid[CYWFM_XA_PMKID_LEN];
};

#endif /* _CYWFM_EXTAUTH_H_ */
