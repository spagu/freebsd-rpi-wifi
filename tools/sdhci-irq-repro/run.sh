#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# One run of the shared SDHCI interrupt reproducer on a Raspberry Pi 4
# with root on the SD card: a writer appends a line to a file on the
# card and calls fsync(1) after each, sdhcirepro.ko sends CMD52 to the
# Arasan slot, and once a second the writer's counter and the module's
# counters are printed.  A lost write keeps the writer still until the
# SD request times out (10 s) and the machine goes down, so a pause of
# -t seconds (default 12) counts as lost; shorter pauses are slow writes
# and only the longest one is reported.  Stream the output to another
# machine: after a reset its last line is the time of the loss.
#
#   run.sh [-k ko] [-s seconds] [-t stall] [-w file] [-H hide] [-W watch]
#
#   -k  module (default ./sdhcirepro.ko)
#   -s  seconds of commands (default 60)
#   -t  seconds without a line that count as a lost write (default 12)
#   -w  writer file on the SD card (default /root/sdhcirepro-writer.txt)
#   -H  debug.sdhcirepro.hide: 1 hides the bits (fix, default), 0 stock
#   -W  debug.sdhcirepro.watch: 1 counts (default), 0 installs nothing
#
# With -H 0 or -W 0 on a stock kernel the machine is expected to go down
# about 10 s after the writer stops: run it only on a machine you can
# reach, with nothing else writing to the card.

set -u
ko=./sdhcirepro.ko
secs=60
wfile=/root/sdhcirepro-writer.txt
hide=1
watch=1
stall=12
while getopts k:s:t:w:H:W: o; do
	case $o in
	k) ko=$OPTARG ;;
	s) secs=$OPTARG ;;
	t) stall=$OPTARG ;;
	w) wfile=$OPTARG ;;
	H) hide=$OPTARG ;;
	W) watch=$OPTARG ;;
	*) echo "usage: $0 [-k ko] [-s s] [-t s] [-w file] [-H 0|1] [-W 0|1]" >&2
	   exit 64 ;;
	esac
done
cnt=/tmp/sdhcirepro-writer.count

say() { echo "$(date +%T) $*"; }
count() { cat "$cnt" 2>/dev/null || echo 0; }
ctr() { sysctl -n "debug.sdhcirepro.$1" 2>/dev/null || echo -; }

writer() {
	n=0
	while :; do
		n=$((n + 1))
		echo "line $n $(date +%s)" >> "$wfile"
		fsync "$wfile"
		echo "$n" > "$cnt"
	done
}

cleanup() {
	kill "$wpid" 2>/dev/null
	kldstat -q -n sdhcirepro && kldunload sdhcirepro
	for t in mmc_unit watch hide seconds; do
		kenv -u "debug.sdhcirepro.$t" 2>/dev/null
	done
}

# A driver holding the Arasan host would make kldload sleep for ever.
if kldstat -q -n cywfm; then
	say "cywfm is loaded: unload it first"
	exit 1
fi
: > "$wfile"
echo 0 > "$cnt"
writer </dev/null >/dev/null 2>&1 &
wpid=$!
trap cleanup EXIT INT TERM
sleep 2
[ "$(count)" -gt 0 ] || { say "writer does not move before the load"; exit 2; }

say "$(uname -rv | cut -c1-60)"
say "pio_mode=$(kenv -q hw.bcm2835.sdhci.pio_mode) watch=$watch hide=$hide seconds=$secs"
kenv debug.sdhcirepro.watch="$watch" >/dev/null
kenv debug.sdhcirepro.hide="$hide" >/dev/null
kenv debug.sdhcirepro.seconds="$secs" >/dev/null
sync
kldload "$ko" || exit 1
t0=$(date +%s)
say "loaded, writer $(count)"

last=$(count)
still=0
longest=0
while :; do
	sleep 1
	now=$(count)
	el=$(( $(date +%s) - t0 ))
	say "t=$el writer $now cmds $(ctr cmds) errors $(ctr errors) seen $(ctr seen_0)/$(ctr seen_1) hidden $(ctr hidden)"
	if [ "$now" = "$last" ]; then
		still=$((still + 1))
		[ "$still" -gt "$longest" ] && longest=$still
		if [ "$still" -ge "$stall" ]; then
			say "WRITER STALLED at line $now since $((el - still)) s after the load"
			vmstat -i | grep -E 'gic0,s126|bcm_dma|sdhci' || true
			exit 3
		fi
	else
		still=0
	fi
	last=$now
	[ "$el" -ge "$((secs + 2))" ] && break
done
say "done: no write lost in $secs s, writer $(count) lines, longest pause $longest s"
