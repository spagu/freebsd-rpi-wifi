#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Counts the first join of each module load in syslog or test logs.
#
#   sh tools/join-count.sh [-s] [-t] [-l] FILE...
#
# Default: the totals (first join failed in N of M loads, by cause, by band,
# first load after boot against reload, by module version).  -t prints one
# line per load instead: number, time, version, how it was loaded, band,
# channel, result of the first join, attempts, attempt of the first
# success, seconds from "wlan0 created" to success, channel:result chain.
# -s treats the files as one log, oldest first (messages.0, messages).
# -l reads test logs of tools/reload-test.sh and tools/irqfix-test.sh: the
# "join-summary:" line of each cycle (docs/development.md) instead of the
# module's own lines; the totals have the first join, its cause and the
# version, -t one line per cycle (number, start, version, first join,
# attempts, attempt of the first success, seconds to it); -s has no
# meaning there.
# The logs are only read.  Results: docs/boards.md, the Pi 5 first join.

mode=summary
stream=0
awkFile=join-count.awk
usage="usage: $0 [-s] [-t] [-l] FILE..."
while getopts stl opt; do
	case $opt in
	s) stream=1 ;;
	t) mode=table ;;
	l) awkFile=join-count-log.awk ;;
	*) echo "$usage" >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -gt 0 ] || { echo "$usage" >&2; exit 2; }
dir=$(cd "$(dirname "$0")" && pwd)
exec awk -v mode=$mode -v stream=$stream -f "$dir/$awkFile" "$@"
