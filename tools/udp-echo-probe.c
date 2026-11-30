/*
 * udp-echo-probe: paced UDP echo from a board to a machine that is not the
 * access point (T38).  The ping floods of T38 go to the access point's own
 * address; this sends datagrams of the same IP size through the access point
 * to another machine and counts the echoes, so the radio path can be told
 * from the access point's own ICMP handling.
 *
 * The far side is tools/udp-echo-server.py.  It may sit behind NAT: the probe
 * binds a local port and waits for one "hello" datagram from the server, then
 * sends to the address and port that hello came from.
 *
 * Build on the board:  cc -O2 -o udp-echo-probe tools/udp-echo-probe.c
 * Usage:  udp-echo-probe <local port> <payload bytes> <count> <interval us>
 * A payload of N bytes gives the same IP packet size as `ping -s N`.
 * Output: "sent S received R lost L (P%) dup D late T" on one line.
 */
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <err.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PROBE_MAX 65000

static uint64_t
nowUs(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000);
}

/*
 * Read the echoes waiting on the socket and mark their sequence numbers.
 * waitMs >= 0: wait that long for the first, then take only what is queued.
 * waitMs < 0: keep reading until no echo came for -waitMs ms (the tail).
 */
static void
drainEchoes(int fd, unsigned char *seen, uint32_t count, uint32_t *got,
    uint32_t *dup, int waitMs)
{
	unsigned char buf[PROBE_MAX];
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int tail = waitMs < 0;
	uint32_t seq;
	ssize_t n;

	if (tail)
		waitMs = -waitMs;
	while (poll(&pfd, 1, waitMs) > 0) {
		n = recv(fd, buf, sizeof(buf), 0);
		if (n < (ssize_t)sizeof(seq))
			continue;
		memcpy(&seq, buf, sizeof(seq));
		seq = ntohl(seq);
		if (seq >= count)
			continue;
		if (seen[seq])
			(*dup)++;
		else {
			seen[seq] = 1;
			(*got)++;
		}
		if (!tail)
			waitMs = 0;
	}
}

int
main(int argc, char **argv)
{
	struct sockaddr_in me, peer;
	socklen_t plen = sizeof(peer);
	unsigned char buf[PROBE_MAX], *seen;
	uint32_t count, i, seq, got = 0, dup = 0, late;
	uint64_t gap, next, t;
	size_t size;
	int fd, bufsz = 1 << 20;

	if (argc != 5)
		errx(2, "usage: udp-echo-probe port bytes count interval_us");
	size = strtoul(argv[2], NULL, 10);
	count = strtoul(argv[3], NULL, 10);
	gap = strtoull(argv[4], NULL, 10);
	if (size < sizeof(seq) || size > PROBE_MAX || count == 0)
		errx(2, "bytes 4..%d, count > 0", PROBE_MAX);
	if ((seen = calloc(count, 1)) == NULL)
		err(1, "calloc");
	if ((fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		err(1, "socket");
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufsz, sizeof(bufsz));
	memset(&me, 0, sizeof(me));
	me.sin_family = AF_INET;
	me.sin_port = htons(strtoul(argv[1], NULL, 10));
	if (bind(fd, (struct sockaddr *)&me, sizeof(me)) < 0)
		err(1, "bind");
	/* The server's hello tells where to send (its NAT mapping). */
	if (recvfrom(fd, buf, sizeof(buf), 0, (struct sockaddr *)&peer,
	    &plen) < 0)
		err(1, "recvfrom");
	if (connect(fd, (struct sockaddr *)&peer, plen) < 0)
		err(1, "connect");
	memset(buf, 0xa5, size);
	next = nowUs();
	for (i = 0; i < count; i++) {
		seq = htonl(i);
		memcpy(buf, &seq, sizeof(seq));
		if (send(fd, buf, size, 0) < 0)
			warn("send %u", i);
		next += gap;
		while ((t = nowUs()) < next)
			drainEchoes(fd, seen, count, &got, &dup,
			    (int)((next - t) / 1000));
	}
	late = got;
	drainEchoes(fd, seen, count, &got, &dup, -500);
	late = got - late;
	printf("sent %u received %u lost %u (%.1f%%) dup %u late %u\n", count,
	    got, count - got, 100.0 * (count - got) / count, dup, late);
	return (0);
}
