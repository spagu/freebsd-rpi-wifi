/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * throttled: ask the Raspberry Pi firmware whether it has seen the supply
 * voltage drop.  Read-only: one property request through /dev/vcio.
 *
 * Bits of the answer: 0 under-voltage now, 1 frequency capped now,
 * 2 throttled now, 16 under-voltage since boot, 17 capped since boot,
 * 18 throttled since boot.
 *
 * build: cc -o throttled throttled.c        run as root: ./throttled
 */

#include <sys/ioctl.h>

#include <err.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#define	VCIO_DEVICE		"/dev/vcio"
#define	VCIO_PROPERTY		_IOWR(100, 0, char *)
#define	TAG_GET_THROTTLED	0x00030046
#define	UNDER_VOLTAGE_NOW	(1u << 0)
#define	UNDER_VOLTAGE_SEEN	(1u << 16)

int
main(void)
{
	/* size, request code, tag, value size, request length, value, end */
	uint32_t msg[7] = { sizeof(msg), 0, TAG_GET_THROTTLED, 4, 0, 0, 0 };
	uint32_t *msgPtr = msg;
	int fd;

	fd = open(VCIO_DEVICE, O_RDWR);
	if (fd < 0)
		err(1, "%s", VCIO_DEVICE);
	if (ioctl(fd, VCIO_PROPERTY, &msgPtr) < 0)
		err(1, "property request");
	close(fd);
	printf("throttled %#x: under-voltage now %s, since boot %s\n", msg[5],
	    (msg[5] & UNDER_VOLTAGE_NOW) ? "yes" : "no",
	    (msg[5] & UNDER_VOLTAGE_SEEN) ? "yes" : "no");
	return (0);
}
