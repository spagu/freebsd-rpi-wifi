/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * vcio-clocks: ask the Raspberry Pi firmware about its clocks through
 * /dev/vcio.  Read-only: every request carries "get" tags of the mailbox
 * property interface only (0x0003xxxx); the program contains no "set" tag
 * (0x00038xxx), so it cannot change a clock.
 *
 * For each clock id it prints one line: state (bit 0 on, bit 1 missing),
 * rate, measured rate, maximum and minimum rate, all rates in Hz.  A tag
 * the firmware did not answer prints as "-".  Default ids: 1 (EMMC, the
 * Arasan controller) and 12 (EMMC2, the SD card controller of the Pi 4);
 * ids given on the command line are read in addition.
 *
 * build: cc -o vcio-clocks vcio-clocks.c    run as root: ./vcio-clocks [id ...]
 */

#include <sys/ioctl.h>

#include <err.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define	VCIO_DEVICE		"/dev/vcio"
#define	VCIO_PROPERTY		_IOWR(100, 0, char *)
#define	TAG_GET_CLOCK_STATE	0x00030001
#define	TAG_GET_CLOCK_RATE	0x00030002
#define	TAG_GET_MAX_CLOCK_RATE	0x00030004
#define	TAG_GET_MIN_CLOCK_RATE	0x00030007
#define	TAG_GET_CLOCK_MEASURED	0x00030047
#define	REQUEST_OK		0x80000000u

static const uint32_t getTags[] = {
	TAG_GET_CLOCK_STATE,
	TAG_GET_CLOCK_RATE,
	TAG_GET_CLOCK_MEASURED,
	TAG_GET_MAX_CLOCK_RATE,
	TAG_GET_MIN_CLOCK_RATE,
};
static const char *tagNames[] = { "state", "rate", "measured", "max", "min" };

#define	TAG_COUNT	(sizeof(getTags) / sizeof(getTags[0]))
#define	TAG_WORDS	5	/* tag, value size, request length, id, value */

/*
 * Send one get tag for one clock; store the answer in *value.
 * Returns 0 when the firmware answered the tag, -1 otherwise.
 */
static int
getClock(int fd, uint32_t tag, uint32_t clockId, uint32_t *value)
{
	uint32_t msg[2 + TAG_WORDS + 1];
	uint32_t *msgPtr = msg;

	msg[0] = sizeof(msg);
	msg[1] = 0;
	msg[2] = tag;
	msg[3] = 8;
	msg[4] = 4;
	msg[5] = clockId;
	msg[6] = 0;
	msg[7] = 0;
	if (ioctl(fd, VCIO_PROPERTY, &msgPtr) < 0)
		err(1, "property request, tag %#x id %u", tag, clockId);
	/*
	 * The firmware on the Pi 4 (revision 1614255040) leaves bit 31 of
	 * the tag's length word clear, so only the request code, the
	 * length and the echoed clock id are checked.
	 */
	if (msg[1] != REQUEST_OK || (msg[4] & 0xffff) < 8 || msg[5] != clockId)
		return (-1);
	*value = msg[6];
	return (0);
}

static void
printClock(int fd, uint32_t clockId)
{
	uint32_t value;
	size_t i;

	printf("clock %u:", clockId);
	for (i = 0; i < TAG_COUNT; i++) {
		if (getClock(fd, getTags[i], clockId, &value) < 0)
			printf(" %s -", tagNames[i]);
		else if (getTags[i] == TAG_GET_CLOCK_STATE)
			printf(" %s %#x", tagNames[i], value);
		else
			printf(" %s %u", tagNames[i], value);
	}
	printf("\n");
}

int
main(int argc, char **argv)
{
	char *end;
	unsigned long clockId;
	int fd, i;

	fd = open(VCIO_DEVICE, O_RDWR);
	if (fd < 0)
		err(1, "%s", VCIO_DEVICE);
	printClock(fd, 1);
	printClock(fd, 12);
	for (i = 1; i < argc; i++) {
		clockId = strtoul(argv[i], &end, 0);
		if (*argv[i] == '\0' || *end != '\0' || clockId > UINT32_MAX)
			errx(1, "bad clock id: %s", argv[i]);
		printClock(fd, (uint32_t)clockId);
	}
	close(fd);
	return (0);
}
