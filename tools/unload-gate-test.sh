#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Unload and load cywfm N times while K readers hit one OID, and count what
# each reader got, by errno, inside the unload window and outside it.  The
# readers are tools/sysctl-read (sysctl(8) prints nothing when a read
# fails, so it cannot show the ENXIO that the lifetime gate returns from the
# start of an unload).  Per cycle the log has the return code and the
# duration of kldunload, the outcomes of the readers, and the new kernel
# lines that name a panic.  An unload must wait for a read that is in
# flight: use CYWFM_READ=fw_get with a slow variable and read the duration.
#
# The run takes wlan0 down, the board's only network when it sits on
# Wi-Fi: start it detached (nohup sh tools/unload-gate-test.sh ... &) and
# read the log.  At the end, also after a failed cycle or INT, TERM, HUP,
# the script destroys wlan0, unloads the test module, puts the kenv values
# back, loads /boot/modules/cywfm.ko and starts the network of rc.conf
# (tools/board-lib.sh).  It exits 1 when no address comes within
# CYWFM_NET_WAIT seconds; it does not restart the board and never writes
# /etc/rc.conf, /boot/loader.conf or /boot/modules.
#
# Needs next to it: board-lib.sh, kenv-keep.sh and sysctl-read.c (built
# with cc into the work directory) or a built sysctl-read.
#
#   CYWFM_READ      chip_state (default), btc_mode, or fw_get (a write)
#   CYWFM_FW_VAR    the text written with CYWFM_READ=fw_get (default
#                   counters/x)
#   CYWFM_READERS   K readers in parallel (default 4)
#   CYWFM_BUFSIZE   buffer of a read in bytes (default 4096); 100 on
#                   chip_state must give ENOMEM and no panic: then set
#                   CYWFM_ALLOW="ENOMEM ENXIO ENOENT"
#   CYWFM_ALLOW     results that do not fail a cycle (default "ok ENXIO
#                   ENOENT"; others: EPERM, other, untracked)
#   CYWFM_INTERVAL  microseconds a reader sleeps between calls (default 1000)
#   CYWFM_DWELL     seconds the module is loaded before the unload (default 3)
#   CYWFM_AFTER     seconds the readers go on after the unload (default 2)
#   CYWFM_TUNE      "name=value ..." set as hw.cywfm.<name> before each load
#   CYWFM_SYSCTL_READ, CYWFM_TIME (default /usr/bin/time), CYWFM_LOG
#
# A cycle passes when kldunload returned 0, every result is allowed and no
# new line of the kernel buffer says "panic".  Written, host-tested
# (tests/test_unload_gate.sh), not run on a board.
#
# usage: [CYWFM_READ=chip_state] [CYWFM_READERS=4] unload-gate-test.sh [cycles] [module] [log]

cycles=${1:-10}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-${CYWFM_LOG:-/tmp/cywfm-unload-gate.log}}
what=${CYWFM_READ:-chip_state}
readers=${CYWFM_READERS:-4}
bufSize=${CYWFM_BUFSIZE:-4096}
allow=${CYWFM_ALLOW:-ok ENXIO ENOENT}
interval=${CYWFM_INTERVAL:-1000}
dwell=${CYWFM_DWELL:-3}
after=${CYWFM_AFTER:-2}
fwVar=${CYWFM_FW_VAR:-counters/x}
tune=${CYWFM_TUNE:-}
timeBin=${CYWFM_TIME:-/usr/bin/time}

for numV in cycles readers bufSize interval dwell after; do
	eval "numVal=\$$numV"
	case $numVal in
	''|*[!0-9]*)
		echo "unload-gate-test: $numV must be a number, got '$numVal'" >&2
		exit 2 ;;
	esac
done
[ "$cycles" -ge 1 ] && [ "$readers" -ge 1 ] && [ "$bufSize" -ge 1 ] || {
	echo "unload-gate-test: cycles, CYWFM_READERS and CYWFM_BUFSIZE must be at least 1" >&2
	exit 2
}
case $fwVar in
''|*[!A-Za-z0-9_/:+@.-]*)
	echo "unload-gate-test: CYWFM_FW_VAR '$fwVar' has characters a firmware variable does not" >&2
	exit 2 ;;
esac
case $what in
chip_state|btc_mode) oid=hw.cywfm.$what; readArgs= ;;
fw_get) oid=hw.cywfm.fw_get; readArgs="-w $fwVar" ;;
*)	echo "unload-gate-test: CYWFM_READ must be chip_state, btc_mode or fw_get, got '$what'" >&2
	exit 2 ;;
esac

blDir=$(dirname "$0")
if [ ! -r "$blDir/board-lib.sh" ]; then
	echo "unload-gate-test: $blDir/board-lib.sh missing (copy tools/board-lib.sh next to the script)" >&2
	exit 2
fi
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-gate.XXXXXX") || exit 1
. "$blDir/board-lib.sh"
blInit
blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }
blReader || { rm -rf "$work"; exit 2; }

marker=$work/unloading
pids=
passed=0
ran=0
enxioCycles=0
maxSecs=0
tunSaved=0
rc=0

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$blDone" = 1 ] || blRestore
	rm -rf "$work"
}

stopReaders() {
	for gP in $pids; do
		kill "$gP" 2>/dev/null
	done
	for gP in $pids; do
		wait "$gP" 2>/dev/null
	done
	pids=
}

summary() {
	blStep "summary: cycles passed $passed of $ran (of $cycles asked); ENXIO inside the unload window in $enxioCycles of $ran; longest kldunload $maxSecs s; read $what, $readers readers, buffer $bufSize"
}

finish() {
	stopReaders
	summary
	blRestore
	restoreRc=$?
	[ "$1" = 0 ] && [ "$passed" -eq "$ran" ] && [ "$ran" -eq "$cycles" ] || rc=1
	[ "$restoreRc" = 0 ] || rc=1
	exit $rc
}

onSignal() {
	trap '' INT TERM HUP
	blStep "interrupted"
	finish 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

panicLines() {
	dmesg 2>/dev/null | grep -ci panic
}

# "phase result[ len] count" lines of every reader of the cycle, summed
# per phase, one text per phase.
outcomes() {
	cat "$work"/r.* 2>/dev/null | awk '
	{ p = ""; r = ""; l = ""; v = ""; c = 0
	  for (k = 1; k <= NF; k++) {
		split($k, kv, "=")
		if (kv[1] == "phase") p = kv[2]
		else if (kv[1] == "result") r = kv[2]
		else if (kv[1] == "len") l = kv[2]
		else if (kv[1] == "value") v = kv[2]
		else if (kv[1] == "errno") r = r kv[2]
		else if (kv[1] == "count") c = kv[2]
	  }
	  if (p == "") next
	  name = r
	  if (r == "ok" && l != "") name = r "/len" l
	  if (v != "") name = name "/value" v
	  n[p " " name] += c
	  if (!(p in seen)) { seen[p] = 1; order[++np] = p }
	}
	END {
		for (i = 1; i <= np; i++) {
			p = order[i]; s = p ":"
			for (key in n) {
				split(key, kk, " ")
				if (kk[1] == p) s = s " " kk[2] "=" n[key]
			}
			printf "%s%s", (i > 1 ? " | " : ""), s
		}
		print ""
	}'
}

# Results of the cycle that are not in $allow (none: empty).
unexpected() {
	cat "$work"/r.* 2>/dev/null | awk -v allow=" $allow " '
	{ for (k = 1; k <= NF; k++) if ($k ~ /^result=/) {
		r = substr($k, 8)
		if (index(allow, " " r " ") == 0) bad[r] = 1 } }
	END { for (r in bad) printf "%s ", r; print "" }'
}

enxioInside() {
	cat "$work"/r.* 2>/dev/null | awk '
	/phase=in / && /result=ENXIO/ { for (k = 1; k <= NF; k++) if ($k ~ /^count=/) s += substr($k, 7) }
	END { print s + 0 }'
}

: > "$log"
blStep "unload-gate-test: $cycles cycles, $readers readers of $oid${readArgs:+ ($readArgs)}, buffer $bufSize, allow: $allow"
kenvSaveAll $(blTuneNames "$tune")
tunSaved=1
blTune "$tune"
blGuard || { blRestore; exit 2; }

if kldstat -q -m cywfm; then
	blStep "start: module loaded, $(sysctl -n hw.cywfm.version 2>/dev/null)"
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || { blStep "start: kldunload failed"; finish 1; }
fi

i=1
while [ "$i" -le "$cycles" ]; do
	blStep "cycle $i: kldload"
	blTune "$tune"
	panicsBefore=$(panicLines)
	blLoad "$module" || { blStep "cycle $i: kldload failed"; finish 1; }
	ran=$((ran + 1))
	blStep "cycle $i: stage $(sysctl -n hw.cywfm.stage 2>/dev/null) version $(sysctl -n hw.cywfm.version 2>/dev/null)"
	rm -f "$marker" "$work"/r.*
	k=1
	while [ "$k" -le "$readers" ]; do
		"$reader" -n 0 -b "$bufSize" -i "$interval" -m "$marker" -v \
		    $readArgs "$oid" > "$work/r.$k" 2>&1 &
		pids="$pids $!"
		k=$((k + 1))
	done
	sleep "$dwell"
	: > "$marker"
	if [ -x "$timeBin" ]; then
		"$timeBin" -p kldunload cywfm 2> "$work/time.out"
		unloadRc=$?
		secs=$(sed -n 's/^real[[:space:]]*//p' "$work/time.out" | head -1)
	else
		t0=$(date +%s)
		kldunload cywfm
		unloadRc=$?
		secs=$(($(date +%s) - t0))
	fi
	rm -f "$marker"
	sleep "$after"
	stopReaders
	secs=${secs:-0}
	maxSecs=$(echo "$secs $maxSecs" | awk '{ print ($1 > $2) ? $1 : $2 }')
	blStep "cycle $i: kldunload returned $unloadRc after $secs s"
	blStep "cycle $i: $(outcomes)"
	bad=$(unexpected)
	inside=$(enxioInside)
	[ "$inside" -eq 0 ] || enxioCycles=$((enxioCycles + 1))
	panicsNow=$(panicLines)
	newPanics=$((panicsNow - panicsBefore))
	[ "$newPanics" -gt 0 ] || newPanics=0
	blStep "cycle $i: ENXIO inside the window $inside; new panic lines $newPanics; results not allowed: ${bad:-none}"
	if [ "$unloadRc" = 0 ] && [ -z "$bad" ] && [ "$newPanics" = 0 ]; then
		passed=$((passed + 1))
	else
		blStep "cycle $i: FAILED"
		[ "$unloadRc" = 0 ] || finish 1
	fi
	sleep 1
	i=$((i + 1))
done
blStep "done: $cycles cycles"
finish 0
