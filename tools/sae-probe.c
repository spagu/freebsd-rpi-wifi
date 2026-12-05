/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * sae-probe: the userland end of the private requests of external SAE
 * (docs/wpa3-sae.md, driver/cywfm_extauth.h), for the board runs of
 * docs/wpa3-sae-plan.md, without wpa_supplicant.  FreeBSD only; build on
 * the board:
 *
 *	cc -I driver -o sae-probe tools/sae-probe.c
 *
 *	sae-probe caps <if>
 *	sae-probe listen <if> [seconds]
 *	sae-probe join <if> <ssid> <bssid> fail|badcommit|hold [seconds]
 *	sae-probe tx <if>
 *
 * The routing socket is opened before anything starts, so no notice can
 * arrive before it listens, and this program is the only reader of the
 * driver's ring during a test.  Addresses are printed masked to their last
 * two bytes; the SSID is never printed, and no key is involved.  Exit
 * status 0, or 1 when a request that should have worked failed, 2 for a
 * usage error.
 */

#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sockio.h>

#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>

#include <net80211/ieee80211.h>
#include <net80211/ieee80211_ioctl.h>

#include <err.h>
#include <errno.h>
#include <ifaddrs.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cywfm_extauth.h"

#define	RECORD_BUF	(sizeof(struct cywfmXaRecord) + CYWFM_XA_FRAME_MAX)
#define	BODY_PEEK	8	/* body bytes printed per frame */
#define	SAE_GROUP_1	1	/* a group SAE does not allow */
#define	SAE_FFC1_LEN	96	/* scalar and element of group 1 */
#define	STATUS_FAIL	1	/* 802.11 "unspecified failure" */
#define	START_WAIT	10	/* seconds for the start record of a join */
#define	POLL_MS		200

static int routeSock = -1;	/* opened first, before any request */
static int ctlSock = -1;
static const char *ifName;

static void
usage(void)
{

	fprintf(stderr, "usage: sae-probe caps <if>\n"
	    "       sae-probe listen <if> [seconds]\n"
	    "       sae-probe join <if> <ssid> <bssid> fail|badcommit|hold "
	    "[seconds]\n"
	    "       sae-probe tx <if>\n");
	exit(2);
}

/* Last two bytes of an address; buf holds 24. */
static const char *
maskAddr(const uint8_t *a, char *buf, size_t size)
{

	snprintf(buf, size, "**:**:**:**:%02x:%02x", a[4], a[5]);
	return (buf);
}

/* The name of the errno a request can end in; the number for the rest. */
static const char *
errnoName(int error, char *buf, size_t size)
{
	static const struct {
		int		error;
		const char	*name;
	} names[] = {
		{ EPERM, "EPERM" }, { ENOENT, "ENOENT" }, { EIO, "EIO" },
		{ ENXIO, "ENXIO" }, { EBUSY, "EBUSY" }, { EINVAL, "EINVAL" },
		{ EOPNOTSUPP, "EOPNOTSUPP" }, { ENOTCONN, "ENOTCONN" },
		{ ETIMEDOUT, "ETIMEDOUT" }, { EMSGSIZE, "EMSGSIZE" },
	};
	size_t i;

	for (i = 0; i < nitems(names); i++)
		if (names[i].error == error)
			return (names[i].name);
	snprintf(buf, size, "errno %d", error);
	return (buf);
}

static void
printResult(const char *what, int error)
{
	char buf[24];

	if (error == 0)
		printf("%s: 0\n", what);
	else
		printf("%s: %s\n", what, errnoName(error, buf, sizeof(buf)));
}

/* One ioctl on the interface; the errno, 0 on success. */
static int
request(unsigned long cmd, uint16_t type, void *data, uint16_t *len)
{
	struct ieee80211req ireq;

	memset(&ireq, 0, sizeof(ireq));
	strlcpy(ireq.i_name, ifName, sizeof(ireq.i_name));
	ireq.i_type = type;
	ireq.i_len = *len;
	ireq.i_data = data;
	if (ioctl(ctlSock, cmd, &ireq) < 0)
		return (errno);
	*len = ireq.i_len;
	return (0);
}

/* Set a parameter (i_val), as driver_bsd.c's set80211param(). */
static int
setParam(uint16_t type, uint16_t val)
{
	struct ieee80211req ireq;

	memset(&ireq, 0, sizeof(ireq));
	strlcpy(ireq.i_name, ifName, sizeof(ireq.i_name));
	ireq.i_type = type;
	ireq.i_val = val;
	return (ioctl(ctlSock, SIOCS80211, &ireq) < 0 ? errno : 0);
}

static void
openSockets(void)
{

	routeSock = socket(PF_ROUTE, SOCK_RAW, 0);
	if (routeSock < 0)
		err(1, "socket(PF_ROUTE)");
	ctlSock = socket(AF_INET, SOCK_DGRAM, 0);
	if (ctlSock < 0)
		err(1, "socket(AF_INET)");
}

static void
printCaps(void)
{
	struct cywfmXaCaps caps;
	uint16_t len = sizeof(caps);
	int error;

	memset(&caps, 0, sizeof(caps));
	error = request(SIOCG80211, CYWFM_XA_IOC_CAPS, &caps, &len);
	if (error != 0) {
		printResult("caps", error);
		return;
	}
	printf("caps: version %u, flags 0x%x (%s), body limit %u\n",
	    caps.version, caps.flags,
	    (caps.flags & CYWFM_XA_CAP_SAE) != 0 ? "SAE offered" :
	    "nothing offered", caps.bodyMax);
}

/* Set by printRecord() for a kind 1 record with action start. */
static bool sawStart;

static void
printRecord(const uint8_t *buf, size_t size)
{
	const struct cywfmXaRecord *r = (const void *)buf;
	char addr[24];
	size_t i, body;

	if (r->kind == CYWFM_XA_KIND_REQUEST && r->action == CYWFM_XA_ACT_START)
		sawStart = true;
	if (r->kind != CYWFM_XA_KIND_FRAME) {
		/* Not a line with "recv" and "frame": a start or an abort. */
		printf("request: seq %u, action %s, ssid length %u, bssid %s, "
		    "freq %u\n", r->seq,
		    r->action == CYWFM_XA_ACT_ABORT ? "abort" : "start",
		    r->ssidLen, maskAddr(r->bssid, addr, sizeof(addr)),
		    r->freq);
		return;
	}
	printf("recv frame: seq %u, ssid length %u, bssid %s, freq %u, "
	    "length %u", r->seq, r->ssidLen,
	    maskAddr(r->bssid, addr, sizeof(addr)), r->freq, r->len);
	if (size >= sizeof(*r) + r->len && r->len > CYWFM_XA_HDR_LEN) {
		body = r->len - CYWFM_XA_HDR_LEN;
		printf(", body");
		for (i = 0; i < MIN(body, BODY_PEEK); i++)
			printf(" %02x", buf[sizeof(*r) + CYWFM_XA_HDR_LEN + i]);
	}
	printf("\n");
}

/* RECV until ENOENT, printing every record; returns the count. */
static int
drain(void)
{
	uint8_t *buf;
	uint16_t len;
	int error, n = 0;

	buf = malloc(RECORD_BUF);
	if (buf == NULL)
		err(1, "malloc");
	for (;;) {
		len = (uint16_t)RECORD_BUF;
		error = request(SIOCG80211, CYWFM_XA_IOC_RECV, buf, &len);
		if (error == ENOENT)
			break;
		if (error != 0) {
			printResult("drain", error);
			break;
		}
		printRecord(buf, len);
		n++;
	}
	free(buf);
	return (n);
}

/*
 * Wait up to ms for a routing message that is our notice; true when one
 * came (and prints it).  Other routing messages are read and ignored.
 */
static bool
waitNotice(int ms)
{
	char msg[2048];
	struct pollfd pfd;
	const struct if_announcemsghdr *ifan = (const void *)msg;
	const struct cywfmXaNotify *n;
	ssize_t got;

	pfd.fd = routeSock;
	pfd.events = POLLIN;
	if (poll(&pfd, 1, ms) <= 0)
		return (false);
	got = read(routeSock, msg, sizeof(msg));
	if (got < (ssize_t)(sizeof(*ifan) + sizeof(*n)) ||
	    ifan->ifan_type != RTM_IEEE80211 ||
	    ifan->ifan_what != CYWFM_XA_RTM ||
	    strcmp(ifan->ifan_name, ifName) != 0)
		return (false);
	n = (const void *)(ifan + 1);
	printf("notice: version %u, kind %u, seq %u\n", n->version, n->kind,
	    n->seq);
	return (true);
}

/* Print notices and records for the given seconds; returns the records. */
static int
listenFor(int seconds)
{
	time_t end = time(NULL) + seconds;
	int n = 0;

	n += drain();
	while (time(NULL) < end)
		if (waitNotice(POLL_MS))
			n += drain();
	return (n);
}

static void
cmdListen(int seconds)
{

	printf("listen: %s, %d s\n", ifName, seconds);
	listenFor(seconds);
}

/* The address of the interface, for the transmitter of a frame. */
static void
ownAddr(uint8_t *addr)
{
	struct ifaddrs *ifap, *ifa;
	const struct sockaddr_dl *sdl;

	memset(addr, 0, ETHER_ADDR_LEN);
	if (getifaddrs(&ifap) != 0)
		return;
	for (ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
		if (ifa->ifa_addr == NULL ||
		    ifa->ifa_addr->sa_family != AF_LINK ||
		    strcmp(ifa->ifa_name, ifName) != 0)
			continue;
		sdl = (const void *)ifa->ifa_addr;
		if (sdl->sdl_alen == ETHER_ADDR_LEN)
			memcpy(addr, LLADDR(sdl), ETHER_ADDR_LEN);
		break;
	}
	freeifaddrs(ifap);
}

/*
 * An SAE commit for group 1 (a 768-bit MODP group, which SAE does not
 * allow): the 24-byte header, algorithm 3, sequence 1, status 0, group,
 * then a scalar and an element of made-up bytes.  Returns the length.
 */
static size_t
mkCommit(uint8_t *f, const uint8_t *bssid)
{
	size_t n, i;

	memset(f, 0, CYWFM_XA_FRAME_MAX);
	f[0] = 0xb0;			/* management, Authentication */
	memcpy(f + 4, bssid, ETHER_ADDR_LEN);
	ownAddr(f + 10);
	memcpy(f + 16, bssid, ETHER_ADDR_LEN);
	n = CYWFM_XA_HDR_LEN;
	f[n++] = 3;			/* algorithm: SAE */
	n++;
	f[n++] = 1;			/* sequence: commit */
	n++;
	n += 2;				/* status 0 */
	f[n++] = SAE_GROUP_1;
	n++;
	for (i = 0; i < 2 * SAE_FFC1_LEN; i++)
		f[n++] = (uint8_t)(i + 1);
	return (n);
}

static int
sendTx(const uint8_t *bssid)
{
	uint8_t *f;
	uint16_t len;
	size_t n;
	int error;

	f = malloc(CYWFM_XA_FRAME_MAX);
	if (f == NULL)
		err(1, "malloc");
	n = mkCommit(f, bssid);
	len = (uint16_t)n;
	error = request(SIOCS80211, CYWFM_XA_IOC_TX, f, &len);
	free(f);
	return (error);
}

static int
sendStatus(const uint8_t *bssid, const char *ssid, uint16_t status)
{
	struct cywfmXaStatus st;
	uint16_t len = sizeof(st);

	memset(&st, 0, sizeof(st));
	st.version = CYWFM_XA_VERSION;
	st.status = status;
	memcpy(st.bssid, bssid, ETHER_ADDR_LEN);
	st.ssidLen = (uint8_t)strlen(ssid);
	memcpy(st.ssid, ssid, st.ssidLen);
	return (request(SIOCS80211, CYWFM_XA_IOC_STATUS, &st, &len));
}

/* tx: no external authentication runs; ENOTCONN is the answer. */
static int
cmdTx(void)
{
	static const uint8_t bssid[ETHER_ADDR_LEN] = {
		0x02, 0x00, 0x00, 0x00, 0x00, 0x01
	};
	int error;

	error = sendTx(bssid);
	printResult("tx", error);
	return (error == ENOTCONN ? 0 : 1);
}

/*
 * The RSN element of the join: CCMP group and pairwise, AKM 8 (SAE),
 * capabilities MFPR and MFPC; the ones wpa_supplicant would give.
 */
static const uint8_t rsnIe[] = {
	48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
	1, 0, 0x00, 0x0f, 0xac, 8, 0xc0, 0x00
};

/* The join, as driver_bsd.c starts a WPA2 one; the errno, 0 on success. */
static int
startJoin(const char *ssid, const uint8_t *bssid)
{
	struct ieee80211req ireq;
	struct ieee80211req_mlme mlme;
	uint16_t len;
	int error;

	error = setParam(IEEE80211_IOC_WPA, 2);
	if (error == 0)
		error = setParam(IEEE80211_IOC_PRIVACY, 1);
	if (error == 0)
		error = setParam(IEEE80211_IOC_AUTHMODE, IEEE80211_AUTH_WPA);
	if (error != 0)
		return (error);
	/*
	 * IEEE80211_IOC_APPIE rides on a plain ieee80211req: the frame
	 * type in i_val, the element in i_data, its length in i_len
	 * (sys/net80211/ieee80211_ioctl.h, releng/15.1).
	 */
	memset(&ireq, 0, sizeof(ireq));
	strlcpy(ireq.i_name, ifName, sizeof(ireq.i_name));
	ireq.i_type = IEEE80211_IOC_APPIE;
	ireq.i_val = IEEE80211_APPIE_WPA;
	ireq.i_len = sizeof(rsnIe);
	ireq.i_data = (void *)(uintptr_t)rsnIe;
	if (ioctl(ctlSock, SIOCS80211, &ireq) < 0)
		return (errno);
	len = (uint16_t)strlen(ssid);
	error = request(SIOCS80211, IEEE80211_IOC_SSID, (void *)(uintptr_t)ssid,
	    &len);
	if (error != 0)
		return (error);
	len = ETHER_ADDR_LEN;
	error = request(SIOCS80211, IEEE80211_IOC_BSSID,
	    (void *)(uintptr_t)bssid, &len);
	if (error != 0)
		return (error);
	memset(&mlme, 0, sizeof(mlme));
	mlme.im_op = IEEE80211_MLME_ASSOC;
	/*
	 * The BSSID, as driver_bsd.c sets it: setmlme_assoc_sta() takes
	 * im_macaddr as the scan entry to join (mlmelookup() matches it
	 * against se_macaddr, then the SSID), sys/net80211/ieee80211_ioctl.c
	 * 1543-1556 and 1570-1590 (ieee80211_ioctl_setmlme() passes it at
	 * 1650); a zero address finds no entry and gives ENOENT.
	 */
	memcpy(mlme.im_macaddr, bssid, ETHER_ADDR_LEN);
	mlme.im_ssid_len = (uint8_t)strlen(ssid);
	memcpy(mlme.im_ssid, ssid, mlme.im_ssid_len);
	len = sizeof(mlme);
	return (request(SIOCS80211, IEEE80211_IOC_MLME, &mlme, &len));
}

/* Wait for a record of kind 1, action start, for up to seconds. */
static bool
waitStart(int seconds)
{
	time_t end = time(NULL) + seconds;

	sawStart = false;
	while (time(NULL) < end) {
		if (waitNotice(POLL_MS))
			(void)drain();
		if (sawStart)
			return (true);
	}
	return (false);
}

static int
cmdJoin(const char *ssid, const char *bssidText, const char *mode,
    int seconds)
{
	uint8_t bssid[ETHER_ADDR_LEN];
	unsigned v[ETHER_ADDR_LEN];
	char addr[24];
	int error, i, status = 0;

	if (sscanf(bssidText, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3],
	    &v[4], &v[5]) != ETHER_ADDR_LEN || strlen(ssid) == 0 ||
	    strlen(ssid) > IEEE80211_NWID_LEN)
		usage();
	for (i = 0; i < ETHER_ADDR_LEN; i++)
		bssid[i] = (uint8_t)v[i];
	if (strcmp(mode, "fail") != 0 && strcmp(mode, "badcommit") != 0 &&
	    strcmp(mode, "hold") != 0)
		usage();
	printf("join: %s, ssid length %zu, bssid %s, mode %s, %d s\n",
	    ifName, strlen(ssid), maskAddr(bssid, addr, sizeof(addr)), mode,
	    seconds);
	error = startJoin(ssid, bssid);
	printResult("join request", error);
	if (error != 0)
		return (1);
	if (!waitStart(MIN(seconds, START_WAIT))) {
		printf("no start record\n");
		return (1);
	}
	if (strcmp(mode, "hold") == 0) {
		listenFor(seconds);
		return (0);
	}
	if (strcmp(mode, "badcommit") == 0) {
		error = sendTx(bssid);
		printResult("tx", error);
		if (error != 0)
			status = 1;
		listenFor(MIN(seconds, START_WAIT));
	}
	error = sendStatus(bssid, ssid, STATUS_FAIL);
	printResult("status", error);
	return (error != 0 || status != 0 ? 1 : 0);
}

static int
seconds(const char *text)
{
	char *end;
	long v;

	v = strtol(text, &end, 10);
	if (*text == '\0' || *end != '\0' || v < 1 || v > 3600)
		usage();
	return ((int)v);
}

int
main(int argc, char **argv)
{

	if (argc < 3)
		usage();
	ifName = argv[2];
	openSockets();
	if (strcmp(argv[1], "caps") == 0 && argc == 3) {
		printCaps();
		return (0);
	}
	if (strcmp(argv[1], "listen") == 0 && argc <= 4) {
		cmdListen(argc == 4 ? seconds(argv[3]) : 30);
		return (0);
	}
	if (strcmp(argv[1], "join") == 0 && (argc == 6 || argc == 7))
		return (cmdJoin(argv[3], argv[4], argv[5],
		    argc == 7 ? seconds(argv[6]) : 30));
	if (strcmp(argv[1], "tx") == 0 && argc == 3)
		return (cmdTx());
	usage();
	return (2);
}
