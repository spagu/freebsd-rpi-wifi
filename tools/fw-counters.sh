#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Decodes the firmware's frame counters from a log.
#
#   sh tools/fw-counters.sh [FILE...]
#
# The log holds one or more dumps of `sysctl hw.cywfm.fw_get=counters/x`
# (docs/sysctl.md, "The counters answer"), as the module prints them
# ("fw_get counters +000: 0a 00 50 03 ..."), between other lines and with
# any syslog prefix.  Without a file the log is read from stdin.  One dump:
# the form, version and length found, then every counter of the table with
# its value ("absent" where the form has none).  Two or more dumps: the
# first, the last and the difference of each counter (32-bit wrap handled).
# A dump that is too short, has a gap, or whose length word disagrees with
# the bytes is named on stderr and the exit status is 1.

dir=$(cd "$(dirname "$0")" && pwd)
exec awk -f "$dir/fw-counters.awk" "$@"
