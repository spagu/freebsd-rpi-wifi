/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * fallback SECONDS: the last fallback reboot of a test boot.  Locks
 * itself into memory, sleeps, then calls reboot(2) without a sync.  It
 * needs nothing from the disk once it runs, so it still works when the
 * SD card no longer answers and /sbin/reboot cannot be started any more.
 * Started by boottest.sh; build on the board with
 * cc -O2 -static -o /root/t29b/fallback fallback.c
 */

#include <sys/types.h>
#include <sys/mman.h>
#include <sys/reboot.h>

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int
main(int argc, char **argv)
{
	unsigned int seconds;

	if (argc != 2 || (seconds = (unsigned int)strtoul(argv[1], NULL,
	    10)) == 0) {
		fprintf(stderr, "usage: fallback seconds\n");
		return (2);
	}
	if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
		perror("fallback: mlockall");
	while (seconds > 0)
		seconds = sleep(seconds);
	(void)reboot(RB_AUTOBOOT | RB_NOSYNC);
	perror("fallback: reboot");
	return (1);
}
