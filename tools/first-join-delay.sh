#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# First join after a load, at a fixed delay after wlan0 is created: tells
# the delay from the scans that a first join normally follows.  Per load the
# script loads the module, creates wlan0 (country CYWFM_COUNTRY, default
# GB), waits the delay with nothing else running (no scan from this
# script), starts wpa_supplicant with CYWFM_WPA, and records
#   - whether the first join attempt succeeded (the "first=" of the
#     join-summary line, tools/join-summary.sh),
#   - the seconds from the start of wpa_supplicant to COMPLETED and to an
#     address on wlan0 (whole seconds, polled every second),
#   - the driver's counters after the join (CYWFM_JOIN_VARS), and
#     "scans0", the scan counter when wpa_supplicant started (scans the
#     module counted before the join began; its own scans come after),
#   - the refused scans of the load: the "scan N not started: errno 16"
#     lines of the syslog (the busy= of the join-summary line) next to the
#     scan_busy counter.  They are called same or differs only when
#     hw.cywfm.restarts did not move between the load and the end of the
#     join (the counters start at 0 with every start, the syslog does not);
#     otherwise restarts-moved, and n/a without the counter.  scan_busy also
#     counts the refusals of a probe burst (hw.cywfm.join_seq_burst), which
#     leave no "errno 16" line.  With join_seq_burst other than 0 a mismatch
#     is therefore reported as differs-burst, information and not an error;
#     with 0 or an unreadable value the comparison is strict (differs).
# Loads go round the delays (2, 8, 30, 2, 8, 30, ...), so a slow hour hits
# every delay alike.  The summary gives per delay the counts with their
# denominators and the median seconds.  It is a measurement: the exit status
# is 0 when every load ran and the board is back, 1 otherwise.
#
# Before the destroy wpa_supplicant (and dhclient with CYWFM_DHCP=1) are
# stopped and waited for with pwait -t CYWFM_STOP_WAIT (default 10) s, so the
# destroy runs alone; the order that aborted a Pi 5 is in
# tools/teardown-race-test.sh.
#
# The run takes wlan0 down: start it detached (nohup sh
# tools/first-join-delay.sh ... &).  At the end, also after a failed load or
# INT, TERM, HUP, wpa_supplicant is stopped, wlan0 destroyed, the test
# module unloaded, the kenv values (also those of CYWFM_TUNE, which are
# removed again when they were unset) put back, /boot/modules/cywfm.ko
# loaded and the network of rc.conf started (tools/board-lib.sh; exit 1
# when no address comes within CYWFM_NET_WAIT s).  Nothing is written to
# /etc/rc.conf, /boot/loader.conf or /boot/modules.
#
# Needs next to it: board-lib.sh, kenv-keep.sh, join-summary.sh and
# join-count.awk.  CYWFM_WPA is a wpa_supplicant.conf with
# ctrl_interface=/var/run/wpa_supplicant (refused without one, exit 2);
# keep it outside the repository, it holds the passphrase.  The log has
# neither network name, passphrase nor MAC address.
#
#   CYWFM_WPA        the configuration file (required)
#   CYWFM_DELAYS     seconds, separated by spaces (default "2 8 30")
#   CYWFM_COUNTRY    country of wlan0 (default GB)
#   CYWFM_UP         1 (default) brings wlan0 up at once, so the delay is
#                    spent up; 0 leaves it down until wpa_supplicant starts
#   CYWFM_WPA_WAIT   seconds to wait for COMPLETED (default 60)
#   CYWFM_ADDR_WAIT  seconds to wait for an address after COMPLETED
#                    (default 30)
#   CYWFM_DHCP       1 runs `dhclient wlan0` after COMPLETED (default 0: the
#                    system's devd does it, as at boot)
#   CYWFM_JOIN_VARS  counters read after each load (default "scans
#                    scan_results join_ie_differs join_ie_rejoins
#                    join_unsolicited ctl_timeouts ctl_fw_errors scan_busy
#                    scan_join_cancels restarts"; a module without one
#                    shows "-")
#   CYWFM_TUNE       "name=value ..." set as hw.cywfm.<name> for every
#                    load, for example join_seq_burst=1
#   CYWFM_SYSLOG, CYWFM_LOG
#
# Written, host-tested (tests/test_first_join_delay.sh), not run on a board.
#
# usage: CYWFM_WPA=<file> first-join-delay.sh [loads per delay] [module] [log]

loadsPer=${1:-10}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-${CYWFM_LOG:-/tmp/cywfm-first-join.log}}
wpaConf=${CYWFM_WPA:-}
delays=${CYWFM_DELAYS:-2 8 30}
country=${CYWFM_COUNTRY:-GB}
upNow=${CYWFM_UP:-1}
wpaWait=${CYWFM_WPA_WAIT:-60}
addrWait=${CYWFM_ADDR_WAIT:-30}
useDhcp=${CYWFM_DHCP:-0}
joinVars=${CYWFM_JOIN_VARS:-scans scan_results join_ie_differs join_ie_rejoins join_unsolicited ctl_timeouts ctl_fw_errors scan_busy scan_join_cancels restarts}
tune=${CYWFM_TUNE:-}

if [ -z "$wpaConf" ] || [ ! -r "$wpaConf" ]; then
	echo "first-join-delay: CYWFM_WPA must name a readable wpa_supplicant.conf" >&2
	exit 2
fi
# Without a control interface wpa_cli sees no state: every load would wait
# CYWFM_WPA_WAIT s and log COMPLETED and the address as "-".
if ! grep -q '^[[:space:]]*ctrl_interface=' "$wpaConf"; then
	echo "first-join-delay: $wpaConf has no ctrl_interface= line; wpa_cli needs it" >&2
	exit 2
fi
for numV in loadsPer wpaWait addrWait; do
	eval "numVal=\$$numV"
	case $numVal in
	''|*[!0-9]*)
		echo "first-join-delay: $numV must be a number, got '$numVal'" >&2
		exit 2 ;;
	esac
done
[ "$loadsPer" -ge 1 ] || { echo "first-join-delay: loads per delay must be at least 1" >&2; exit 2; }
for dly in $delays; do
	case $dly in
	''|*[!0-9]*) echo "first-join-delay: CYWFM_DELAYS holds '$dly', a number of seconds is wanted" >&2; exit 2 ;;
	esac
done
set -- $delays
[ $# -gt 0 ] || { echo "first-join-delay: CYWFM_DELAYS is empty" >&2; exit 2; }
case $country in
[A-Z][A-Z]) ;;
*)	echo "first-join-delay: CYWFM_COUNTRY must be two capital letters, got '$country'" >&2; exit 2 ;;
esac
case $upNow in 0|1) ;; *) echo "first-join-delay: CYWFM_UP must be 0 or 1" >&2; exit 2 ;; esac
case $useDhcp in 0|1) ;; *) echo "first-join-delay: CYWFM_DHCP must be 0 or 1" >&2; exit 2 ;; esac
case $(echo "$joinVars" | tr -d 'a-z0-9_. ') in
'') ;;
*)	echo "first-join-delay: CYWFM_JOIN_VARS has characters a counter name does not" >&2; exit 2 ;;
esac

blDir=$(dirname "$0")
for helper in board-lib.sh join-summary.sh; do
	if [ ! -r "$blDir/$helper" ]; then
		echo "first-join-delay: $blDir/$helper missing (copy tools/$helper next to the script)" >&2
		exit 2
	fi
done
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-fjd.XXXXXX") || exit 1
. "$blDir/board-lib.sh"
blInit
blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }
joinToolsDir=$blDir
. "$blDir/join-summary.sh"

results=$work/results
wpaPid=$work/wpa.pid
blWpaPid=$wpaPid
: > "$results"
tunSaved=0
ran=0
total=0
rc=0

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$blDone" = 1 ] || blRestore
	rm -rf "$work"
}

# The join processes, stopped and waited for (tools/board-lib.sh).
stopJoin() {
	blJoinStop 1 "$useDhcp"
}

# scan_busy against the refused-scan lines of the load: same, differs,
# restarts-moved or n/a; differs-burst when the numbers differ with
# join_seq_burst on.  Arguments: lines counter restarts-before restarts-after
# join_seq_burst.
busyVerdict() {
	case "$1:$2:$3:$4" in
	:*|*::*|*:-:*|*:-|*:) echo n/a; return ;;
	esac
	if [ "$3" != "$4" ]; then echo restarts-moved
	elif [ "$1" = "$2" ]; then echo same
	else
		case "$5" in
		''|-|0) echo differs ;;
		*) echo differs-burst ;;
		esac
	fi
}

# Per delay: loads, first attempt joined, joined, address, median seconds.
summary() {
	for sumD in $delays; do
		awk -v d="$sumD" '
		$1 == "delay=" d { n++
			for (k = 2; k <= NF; k++) {
				split($k, kv, "=")
				if (kv[1] == "first" && kv[2] == "ok") f++
				if (kv[1] == "joined" && kv[2] != "-") { j++; js[j] = kv[2] }
				if (kv[1] == "addr" && kv[2] != "-") { a++; as[a] = kv[2] }
			} }
		function med(arr, c,   i, k, t) {
			if (c == 0) return "-"
			for (i = 2; i <= c; i++) { t = arr[i]; k = i - 1
				while (k > 0 && arr[k] + 0 > t + 0) { arr[k + 1] = arr[k]; k-- }
				arr[k + 1] = t }
			return (c % 2) ? arr[(c + 1) / 2] : (arr[c / 2] + arr[c / 2 + 1]) / 2 }
		END { printf "summary: delay %s s: loads %d; first attempt joined %d of %d; reached COMPLETED %d of %d (median %s s); address %d of %d (median %s s)\n", d, n, f, n, j, n, med(js, j), a, n, med(as, a) }' "$results"
	done
}

finish() {
	stopJoin
	summary | while read -r sumLine; do blStep "$sumLine"; done
	blStep "summary: scan_busy against the log lines: same $(grep -c 'busycheck=same' "$results") of $ran, differs $(grep -c 'busycheck=differs$' "$results"), restarts moved $(grep -c 'busycheck=restarts-moved' "$results"), not comparable $(grep -c 'busycheck=n/a' "$results"), differs with burst $(grep -c 'busycheck=differs-burst' "$results")"
	blStep "summary: loads run $ran of $total"
	blRestore
	restoreRc=$?
	[ "$1" = 0 ] || rc=1
	[ "$restoreRc" = 0 ] || rc=1
	[ "$ran" -eq "$total" ] || rc=1
	exit $rc
}

onSignal() {
	trap '' INT TERM HUP
	blStep "interrupted"
	finish 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

: > "$log"
set -- $delays
total=$(($# * loadsPer))
blStep "first-join-delay: $loadsPer loads per delay of: $delays; country $country; up at create $upNow; tunables: ${tune:-none}"
kenvSaveAll $(blTuneNames "$tune") stop_after
tunSaved=1
blTune "$tune"
blGuard || { blRestore; exit 2; }
if kldstat -q -m cywfm; then
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || { blStep "start: kldunload failed"; finish 1; }
fi

n=1
while [ "$n" -le "$loadsPer" ]; do
	for dly in $delays; do
		blStep "load $((ran + 1)) of $total: delay $dly s"
		blTune "$tune"
		kenv -u hw.cywfm.stop_after 2>/dev/null
		lines=$(joinSyslogMark)
		blLoad "$module" || { blStep "kldload failed"; finish 1; }
		stage=$(sysctl -n hw.cywfm.stage 2>/dev/null)
		joined=-
		addr=-
		scans0=-
		busyVal=-
		burstVal=-
		restarts0=-
		restarts1=-
		if [ "$stage" != net80211 ]; then
			blStep "stage is $stage, not net80211"
		elif ! ifconfig wlan0 create wlandev cywfm0 country "$country" >/dev/null 2>&1; then
			blStep "ifconfig wlan0 create failed"
		else
			[ "$upNow" = 0 ] || ifconfig wlan0 up
			sleep "$dly"
			scans0=$(sysctl -n hw.cywfm.scans 2>/dev/null)
			restarts0=$(sysctl -n hw.cywfm.restarts 2>/dev/null)
			wpa_supplicant -B -P "$wpaPid" -i wlan0 -c "$wpaConf" >/dev/null 2>&1
			t=0
			while [ "$t" -lt "$wpaWait" ]; do
				if wpa_cli -i wlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED'; then
					joined=$t
					break
				fi
				sleep 1
				t=$((t + 1))
			done
			if [ "$joined" != - ]; then
				[ "$useDhcp" = 0 ] || dhclient wlan0 >/dev/null 2>&1 &
				ta=0
				while [ "$ta" -lt "$addrWait" ]; do
					if blHasAddr; then
						addr=$((joined + ta))
						break
					fi
					sleep 1
					ta=$((ta + 1))
				done
			fi
			busyVal=$(sysctl -n hw.cywfm.scan_busy 2>/dev/null)
			burstVal=$(sysctl -n hw.cywfm.join_seq_burst 2>/dev/null)
			restarts1=$(sysctl -n hw.cywfm.restarts 2>/dev/null)
			counters=
			for v in $joinVars; do
				cv=$(sysctl -n "hw.cywfm.$v" 2>/dev/null | tr ' ' _)
				counters="$counters $v=${cv:--}"
			done
			blStep "load $((ran + 1)): COMPLETED after $joined s, address after $addr s, scans0 $scans0,$counters"
		fi
		stopJoin
		ifconfig wlan0 destroy 2>/dev/null
		kldunload cywfm || { blStep "kldunload failed"; finish 1; }
		sum=$(joinSummary "$lines")
		blStep "load $((ran + 1)): $sum"
		first=$(echo "$sum" | sed -n 's/.*first=\([a-z-]*\).*/\1/p')
		busyLines=$(echo "$sum" | sed -n 's/.* busy=\([0-9]*\).*/\1/p')
		verdict=$(busyVerdict "$busyLines" "$busyVal" "$restarts0" "$restarts1" "$burstVal")
		blStep "load $((ran + 1)): refused scan lines ${busyLines:--}, scan_busy ${busyVal:--}: $verdict"
		echo "delay=$dly first=${first:-none} joined=$joined addr=$addr scans0=$scans0 busycheck=$verdict" >> "$results"
		ran=$((ran + 1))
		sleep 1
	done
	n=$((n + 1))
done
blStep "done: $ran loads"
finish 0
