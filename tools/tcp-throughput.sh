#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# TCP throughput over wlan0, board side.  The board listens with nc(1)
# and counts or sends the bytes with dd(1); the other machine connects
# with tools/tcp-throughput-host.py (or any client that sends or reads
# the same number of bytes).  No iperf, only FreeBSD base tools: nc, dd,
# sockstat, timeout.
#
#   sh tools/tcp-throughput.sh -d to   [-p port] [-b bytes] [-n runs]
#   sh tools/tcp-throughput.sh -d from [-p port] [-b bytes] [-n runs]
#   sh tools/tcp-throughput.sh -d to -s 1      (also sample the driver)
#
#   to     towards the board: the client sends, the board receives and
#          counts.  The clock starts at the first byte and stops at the
#          end of the stream.
#   from   from the board: the board sends zeros as soon as the client
#          has connected (the clock starts then, not at the listen) and
#          stops when dd has written them all.
#
# One line per run, then a summary:
#
#   run 1/3 to: 268435456 bytes in 21.512 s = 99.87 Mbit/s
#   summary to: 3 of 3 runs complete, median 99.87 Mbit/s, min 98.10, max 101.20
#   result to: PASS
#
# With -s SECONDS (default off) the script also reads the transmit counters
# of the module with sysctl -n (reads only) before the run, every SECONDS
# during it and after it, and writes the samples to the file LOG.samples.
# After each run one line tells which limit the transmit queue ran into:
#
#   tx-class: credit=a flow=b round=c waits_per_poll=w poll_us_max=u
#
# credit, flow and round are the rises of hw.cywfm.tx_drop.queue_full_credit,
# _flow and _round (drops with the credit window shut, with flow control
# holding the priority, and with the gate open: the poll thread had not come
# round yet); waits_per_poll is the rise of tx_waits over the rise of polls;
# poll_us_max the highest poll_us sampled.  A module without the class
# counters gives "tx-class: not available".  The samples start when the run
# is listening, so the wait for the client is part of them.  The class with
# most drops names the bound; waits_per_poll and poll_us_max confirm credit
# or round.  The file holds counters only, no address.
#
# Each run listens on the same port again; the client retries until it
# connects.  A run that gets fewer bytes than asked, or none, is logged
# as it is and does not enter the summary.  The script ends with the
# listener gone, also on INT, TERM and HUP.  It touches no module, no
# interface and no system configuration, and it prints no address: the
# log can go into a report as it is.  Without -s it runs no sysctl; with -s
# the sysctl runs only read.
#
# Settings (an option wins over its variable):
#   CYWFM_TCP_DIR    to or from                       (-d, no default)
#   CYWFM_TCP_PORT   listen port, default 9100        (-p)
#   CYWFM_TCP_BYTES  bytes per run, a multiple of 65536, default 268435456 (-b)
#   CYWFM_TCP_RUNS   number of runs, default 3        (-n)
#   CYWFM_TCP_WAIT   seconds to wait for the client to connect, default 120
#   CYWFM_TCP_LIMIT  seconds a connected run may take, default 120
#   CYWFM_TCP_MIN    least median in Mbit/s for PASS, default 0 (none)
#   CYWFM_TCP_SAMPLE seconds between samples, default 0 (off)   (-s)
#   CYWFM_TCP_LOG    log file, default /tmp/cywfm-tcp.log
#
# Exit status: 0 every run complete (and the median at least
# CYWFM_TCP_MIN), 1 a run failed or the median is too low or the port is
# in use, 2 a tool is missing, 64 wrong arguments.
#
# The root shell of the boards is csh: run it as `sh tools/tcp-throughput.sh'.

set -u

usage() {
	echo "usage: $0 -d to|from [-p port] [-b bytes] [-n runs] [-s seconds]" >&2
	exit 64
}

isNum() {
	case $1 in
	'' | *[!0-9]*) return 1 ;;
	esac
	return 0
}

dir=${CYWFM_TCP_DIR:-}
port=${CYWFM_TCP_PORT:-9100}
bytes=${CYWFM_TCP_BYTES:-268435456}
runs=${CYWFM_TCP_RUNS:-3}
waitSecs=${CYWFM_TCP_WAIT:-120}
limit=${CYWFM_TCP_LIMIT:-120}
minRate=${CYWFM_TCP_MIN:-0}
log=${CYWFM_TCP_LOG:-/tmp/cywfm-tcp.log}
sample=${CYWFM_TCP_SAMPLE:-0}

while getopts "d:p:b:n:s:" opt; do
	case $opt in
	d) dir=$OPTARG ;;
	p) port=$OPTARG ;;
	b) bytes=$OPTARG ;;
	n) runs=$OPTARG ;;
	s) sample=$OPTARG ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || usage

case $dir in
to | from) ;;
*) usage ;;
esac
for v in "$port" "$bytes" "$runs" "$waitSecs" "$limit" "$sample"; do
	isNum "$v" || usage
done
[ "$port" -ge 1 ] && [ "$port" -le 65535 ] || usage
[ "$runs" -ge 1 ] || usage
[ "$bytes" -ge 65536 ] && [ $((bytes % 65536)) -eq 0 ] || usage
case $minRate in
'' | *[!0-9.]*) usage ;;
esac

tools="nc dd sockstat timeout pkill"
[ "$sample" -eq 0 ] || tools="$tools sysctl date"
for tool in $tools; do
	if ! command -v "$tool" >/dev/null 2>&1; then
		echo "tcp-throughput: $tool not found" >&2
		exit 2
	fi
done

blocks=$((bytes / 65536))
total=$((waitSecs + limit))
pid=
samplePid=
sampleVars="tx_waits polls poll_us tx_queued tx_queue_peak flow_stops fc_mask tx_drop.queue_full tx_drop.queue_full_credit tx_drop.queue_full_flow tx_drop.queue_full_round"
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-tcp.XXXXXX") || exit 1

say() {
	echo "$*" | tee -a "$log"
}

# One sample line: the time, then name=value for each counter ("-" when the
# module has none).
sampleLine() {
	sl=$(date +%s)
	for sv in $sampleVars; do
		sval=$(sysctl -n "hw.cywfm.$sv" 2>/dev/null) || sval=-
		sl="$sl $sv=${sval:--}"
	done
	echo "$sl"
}

# The sampler of a run: one line now, then one every $sample seconds.
sampleStart() {
	[ "$sample" -gt 0 ] || return 0
	sampleLine > "$work/samples"
	( while :; do sleep "$sample"; sampleLine >> "$work/samples"; done ) &
	samplePid=$!
}

sampleStop() {
	if [ -n "$samplePid" ]; then
		pkill -P "$samplePid" 2>/dev/null
		kill "$samplePid" 2>/dev/null
		wait "$samplePid" 2>/dev/null
		samplePid=
	fi
}

# After a run: the last sample, the samples into LOG.samples and the
# tx-class line from the first and the last of them.
sampleReport() {
	[ "$sample" -gt 0 ] || return 0
	sampleStop
	sampleLine >> "$work/samples"
	{ echo "run $1/$runs $dir"; cat "$work/samples"; } >> "$log.samples"
	say "$(awk -F'[ =]' '
	    { for (i = 2; i < NF; i += 2) v[NR, $i] = $(i + 1) }
	    END {
	        c = "tx_drop.queue_full_credit"; f = "tx_drop.queue_full_flow"; r = "tx_drop.queue_full_round"
	        if (v[1, c] == "-" || v[1, f] == "-" || v[1, r] == "-" || v[1, c] == "") {
	            print "tx-class: not available"; exit }
	        dc = v[NR, c] - v[1, c]; df = v[NR, f] - v[1, f]; dr = v[NR, r] - v[1, r]
	        if (dc < 0 || df < 0 || dr < 0) {
	            print "tx-class: not available, the counters went down (the module restarted)"; exit }
	        dp = v[NR, "polls"] - v[1, "polls"]
	        w = (dp > 0) ? sprintf("%.2f", (v[NR, "tx_waits"] - v[1, "tx_waits"]) / dp) : "-"
	        m = "-"
	        for (k = 1; k <= NR; k++)
	            if (v[k, "poll_us"] ~ /^[0-9]+$/ && (m == "-" || v[k, "poll_us"] + 0 > m + 0)) m = v[k, "poll_us"]
	        printf "tx-class: credit=%d flow=%d round=%d waits_per_poll=%s poll_us_max=%s\n", dc, df, dr, w, m
	    }' "$work/samples")"
}

# Stop the listener of a run in progress, then the work directory.
cleanup() {
	sampleStop
	if [ -n "$pid" ]; then
		pkill -P "$pid" 2>/dev/null
		kill "$pid" 2>/dev/null
		wait "$pid" 2>/dev/null
		pkill -f "nc -l $port" 2>/dev/null
		pid=
	fi
	rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

# Return when the client is connected; end the run when it is not.
gate() {
	g=0
	max=$((waitSecs * 10))
	while [ -z "$(sockstat -c -q -P tcp -p "$port" 2>/dev/null)" ]; do
		g=$((g + 1))
		if [ "$g" -gt "$max" ]; then
			pkill -f "nc -l $port" 2>/dev/null
			exit 1
		fi
		sleep 0.1
	done
}

# Mbit/s from bytes and seconds; empty when the time is not positive.
mbit() {
	awk -v b="$1" -v s="$2" 'BEGIN { if (s > 0) printf "%.2f", b * 8 / s / 1000000 }'
}

# The dd summary of FreeBSD: "N bytes transferred in S secs (R bytes/sec)".
ddResult() {
	sed -n 's/^\([0-9][0-9]*\) bytes transferred in \([0-9.][0-9.]*\) secs.*/\1 \2/p' "$1" | tail -1
}

# One run: listen, wait for the client, move the bytes, read the dd line.
oneRun() {
	: > "$work/dd"
	if [ "$dir" = to ]; then
		( timeout "$total" nc -l "$port" 2>/dev/null |
		    { dd of=/dev/null bs=1 count=1 2>/dev/null
		      dd of=/dev/null bs=64k 2>"$work/dd"; } ) &
	else
		( { gate; dd if=/dev/zero bs=64k count="$blocks" 2>"$work/dd"; } |
		    timeout "$total" nc -l "$port" >/dev/null 2>&1 ) &
	fi
	pid=$!
	wait "$pid" 2>/dev/null
	pid=
}

: > "$log"
if [ -n "$(sockstat -l -q -P tcp -p "$port" 2>/dev/null)" ]; then
	say "tcp-throughput: port $port is in use"
	exit 1
fi
say "tcp-throughput: $dir, port $port, $bytes bytes, $runs runs; start the client now"
if [ "$sample" -gt 0 ]; then
	: > "$log.samples"
	say "tcp-throughput: sampling the transmit counters every $sample s into $log.samples"
fi

: > "$work/rates"
good=0
i=1
while [ "$i" -le "$runs" ]; do
	sampleStart
	oneRun
	sampleReport "$i"
	set -- $(ddResult "$work/dd")
	if [ $# -ne 2 ] || [ "$1" -eq 0 ]; then
		say "run $i/$runs $dir: FAILED, no connection or no data"
	else
		got=$1
		secs=$2
		rate=$(mbit "$got" "$secs")
		# The first byte of a run towards the board starts the clock
		# and is not part of dd's count.
		[ "$dir" = to ] && got=$((got + 1))
		secsText=$(awk -v s="$secs" 'BEGIN { printf "%.3f", s }')
		if [ "$got" -ne "$bytes" ]; then
			say "run $i/$runs $dir: short, $got of $bytes bytes in $secsText s, not counted"
		elif [ -z "$rate" ]; then
			say "run $i/$runs $dir: FAILED, no time measured"
		else
			say "run $i/$runs $dir: $got bytes in $secsText s = $rate Mbit/s"
			echo "$rate" >> "$work/rates"
			good=$((good + 1))
		fi
	fi
	i=$((i + 1))
	[ "$i" -le "$runs" ] && sleep 1
done

if [ "$good" -eq 0 ]; then
	say "summary $dir: 0 of $runs runs complete, no result"
	say "result $dir: FAIL"
	exit 1
fi
set -- $(sort -n "$work/rates" | awk '
    { v[NR] = $1 }
    END { m = (NR % 2) ? v[(NR + 1) / 2] : (v[NR / 2] + v[NR / 2 + 1]) / 2
          printf "%.2f %.2f %.2f", m, v[1], v[NR] }')
say "summary $dir: $good of $runs runs complete, median $1 Mbit/s, min $2, max $3"
if [ "$good" -ne "$runs" ]; then
	say "result $dir: FAIL"
	exit 1
fi
if ! awk -v m="$1" -v t="$minRate" 'BEGIN { exit !(m + 0 >= t + 0) }'; then
	say "result $dir: FAIL, median $1 is below $minRate Mbit/s"
	exit 1
fi
say "result $dir: PASS"
exit 0
