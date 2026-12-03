#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Teardown race: N loads, each with a joined wlan0 that is then taken down
# and destroyed in an order that makes an ioctl overlap the destroy.  The
# aim is to tell a clean teardown from a Fatal data abort, a hang or a
# restart, and to say whether the race was hit at all (the counters
# vap_delete_waits and ioctl_refused of the module).
#
# Per load: load the module, create wlan0 (country CYWFM_COUNTRY, default GB),
# bring it up, start wpa_supplicant with CYWFM_WPA, wait for COMPLETED, with
# CYWFM_DHCP=1 (default) run dhclient and wait for an address, read the
# counters, tear down as the mode of the load says, read the counters again,
# count the new Fatal and panic lines of the syslog, unload.  The loads go
# round the modes of CYWFM_RACE_MODES (default "R W"):
#
#   R  wpa_supplicant and dhclient are killed without waiting, then
#      `ifconfig wlan0 down` and `ifconfig wlan0 destroy` start together
#      (the order of the abort that was seen)
#   W  both processes are waited for with pwait, then the destroy runs alone
#      (control)
#   S  CYWFM_RACE_READERS (default 4) loops of `ifconfig wlan0` and
#      `wpa_cli status` run while `down` and `destroy` start together;
#      wpa_supplicant and dhclient stay up until the destroy is over, so
#      their own ioctls are among the readers
#
# Each step goes to the log and then to the disk (fsync), and the log
# defaults to /var/tmp, so it survives a panic and a reboot.  A destroy that
# has not returned after CYWFM_DESTROY_LIMIT seconds (default 60) is logged
# as a hang; the run then stops and does not restore (a second destroy
# would hang too): the board needs a reboot by hand.
#
# Per mode the summary counts the loads run, joins, destroys that returned
# 0, hangs, Fatal and panic lines, loads in which a restart by the recovery
# happened, loads with vap_delete_waits raised and ioctl_refused in total.  A
# line says whether the race was hit: vap_delete_waits raised in at least one
# R or S load.  The exit status is 0 only when every load ran, joined, and
# ended with a destroy that returned 0 and no hang, Fatal or panic line or
# restart.
#
# What a panic leaves behind: the script logs dumpon -l, savecore -C, the
# newest info.N of /var/crash and kern.panic_reboot_wait_time before the
# first load.  With CYWFM_REQUIRE_DUMP=1 it refuses to start without a dump
# device (nothing is loaded, the old log stays).  After a reboot,
#
#   sh tools/teardown-race-test.sh -p [log]
#
# loads nothing: it prints the last line of the previous log, the step the run
# stopped at, a hang if one was logged and the panic string of an info.N
# newer than the log.  Exit status 0 when the run reached its summary and no
# new info.N exists, 1 otherwise, 2 without a log.
#
# The run takes wlan0 down, the board's only network when it sits on Wi-Fi:
# start it detached (daemon -f -o LOG sh tools/teardown-race-test.sh ...).
# At the end, also after a failed load or INT, TERM, HUP, the script stops
# the join processes, destroys wlan0, unloads the test module, puts the kenv
# values back, loads /boot/modules/cywfm.ko and starts the network of
# rc.conf (tools/board-lib.sh; exit 1 when no address comes within
# CYWFM_NET_WAIT s).  Nothing is written to /etc/rc.conf, /boot/loader.conf
# or /boot/modules, hw.bcm2835.sdhci.pio_mode is not touched, and a load
# with card_guard and irq_fix both 0 is refused.  net.inet6.ip6.auto_linklocal
# is logged, not changed.  The log has no network name, passphrase or MAC
# address.
#
# Needs next to it: board-lib.sh and kenv-keep.sh.  CYWFM_WPA is a
# wpa_supplicant.conf with ctrl_interface=/var/run/wpa_supplicant; keep it
# outside the repository, it holds the passphrase.
#
#   CYWFM_WPA            the configuration file (required except for -p)
#   CYWFM_RACE_MODES     letters R, W, S separated by spaces (default "R W")
#   CYWFM_RACE_READERS   readers of mode S (default 4)
#   CYWFM_DESTROY_LIMIT  seconds before a destroy counts as hung (default 60)
#   CYWFM_COUNTRY        country of wlan0 (default GB)
#   CYWFM_DHCP           1 (default) runs `dhclient wlan0` after COMPLETED
#   CYWFM_WPA_WAIT       seconds to wait for COMPLETED (default 60)
#   CYWFM_ADDR_WAIT      seconds to wait for an address (default 30)
#   CYWFM_REQUIRE_DUMP   1 refuses to start without a dump device (default 0)
#   CYWFM_TUNE           "name=value ..." set as hw.cywfm.<name> for every load
#   CYWFM_STOP_WAIT      seconds to wait for the join processes in mode W
#                        (default 10)
#   CYWFM_CRASH_DIR      where info.N lives (default /var/crash)
#   CYWFM_SYSLOG, CYWFM_SUMMARY_WAIT (seconds to let syslogd catch up before
#   the kernel lines are read, default 2), CYWFM_LOG
#
# Written, host-tested (tests/test_teardown_race.sh), not run on a board.
#
# usage: CYWFM_WPA=<file> teardown-race-test.sh [loads per mode] [module] [log]
#        teardown-race-test.sh -p [log]

pastMode=0
if [ "${1:-}" = -p ]; then
	pastMode=1
	shift
	log=${1:-${CYWFM_LOG:-/var/tmp/cywfm-teardown-race.log}}
else
	loadsPer=${1:-20}
	module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
	log=${3:-${CYWFM_LOG:-/var/tmp/cywfm-teardown-race.log}}
fi
wpaConf=${CYWFM_WPA:-}
modes=${CYWFM_RACE_MODES:-R W}
readers=${CYWFM_RACE_READERS:-4}
destroyLimit=${CYWFM_DESTROY_LIMIT:-60}
country=${CYWFM_COUNTRY:-GB}
useDhcp=${CYWFM_DHCP:-1}
wpaWait=${CYWFM_WPA_WAIT:-60}
addrWait=${CYWFM_ADDR_WAIT:-30}
requireDump=${CYWFM_REQUIRE_DUMP:-0}
tune=${CYWFM_TUNE:-}
syslog=${CYWFM_SYSLOG:-/var/log/messages}

blDir=$(dirname "$0")
if [ ! -r "$blDir/board-lib.sh" ]; then
	echo "teardown-race-test: $blDir/board-lib.sh missing (copy tools/board-lib.sh next to the script)" >&2
	exit 2
fi

if [ "$pastMode" = 0 ]; then
	if [ -z "$wpaConf" ] || [ ! -r "$wpaConf" ]; then
		echo "teardown-race-test: CYWFM_WPA must name a readable wpa_supplicant.conf" >&2
		exit 2
	fi
	for numV in loadsPer readers destroyLimit wpaWait addrWait; do
		eval "numVal=\$$numV"
		case $numVal in
		''|*[!0-9]*|0)
			echo "teardown-race-test: $numV must be a number of at least 1, got '$numVal'" >&2
			exit 2 ;;
		esac
	done
	set -- $modes
	[ $# -gt 0 ] || { echo "teardown-race-test: CYWFM_RACE_MODES is empty" >&2; exit 2; }
	for mode in "$@"; do
		case $mode in
		R|W|S) ;;
		*)	echo "teardown-race-test: CYWFM_RACE_MODES holds '$mode', R, W or S is wanted" >&2; exit 2 ;;
		esac
	done
	case $country in
	[A-Z][A-Z]) ;;
	*)	echo "teardown-race-test: CYWFM_COUNTRY must be two capital letters, got '$country'" >&2; exit 2 ;;
	esac
	case $useDhcp in 0|1) ;; *) echo "teardown-race-test: CYWFM_DHCP must be 0 or 1" >&2; exit 2 ;; esac
	case $requireDump in 0|1) ;; *) echo "teardown-race-test: CYWFM_REQUIRE_DUMP must be 0 or 1" >&2; exit 2 ;; esac
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-race.XXXXXX") || exit 1
. "$blDir/board-lib.sh"
blInit

# The previous run, after a reboot.  Writes nothing to the log.
pastReport() {
	if [ ! -r "$log" ]; then
		echo "teardown-race-test: no log at $log" >&2
		rm -rf "$work"
		exit 2
	fi
	pastRc=0
	echo "previous run: $log"
	echo "last line: $(tail -n 1 "$log" | blMask)"
	echo "last load: $(grep ' load [0-9]* of [0-9]*: mode ' "$log" | tail -n 1 | blMask)"
	if grep -q ' summary: loads run ' "$log"; then
		echo "the run reached its summary"
	else
		echo "the run has no summary: it stopped at the last line above"
		pastRc=1
	fi
	grep ' HANG: ' "$log" | blMask
	pastNew=$(find "$blCrashDir" -name 'info.[0-9]*' -newer "$log" 2>/dev/null)
	if [ -z "$pastNew" ]; then
		echo "no info.N in $blCrashDir newer than the log"
	else
		pastRc=1
		for pastF in $pastNew; do
			echo "new $(basename "$pastF"): $(sed -n 's/^ *Panic String: *//p' "$pastF" | head -1)" | blMask
		done
	fi
	rm -rf "$work"
	exit $pastRc
}
[ "$pastMode" = 0 ] || pastReport

blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }

# What a panic would leave behind, before the log of the last run is touched.
realLog=$log
log=$work/pre.log
: > "$log"
blPanicCheck
haveDump=$?
if [ "$requireDump" = 1 ] && [ "$haveDump" != 0 ]; then
	echo "teardown-race-test: refused: CYWFM_REQUIRE_DUMP=1 and no dump device; nothing was loaded (set one with dumpon, or run with CYWFM_REQUIRE_DUMP=0)" >&2
	rm -rf "$work"
	exit 2
fi
log=$realLog
[ ! -s "$log" ] || cp "$log" "$log.prev"
cat "$work/pre.log" > "$log"

results=$work/results
wpaPid=$work/wpa.pid
blWpaPid=$wpaPid
: > "$results"
tunSaved=0
ran=0
rc=0
readerPids=
idx=0
mode=-

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$blDone" = 1 ] || blRestore
	rm -rf "$work"
}

# A step goes to the log and to the disk before the next one starts.
step() {
	blStep "$@"
	blSync
}

stopReaders() {
	[ -n "$readerPids" ] || return 0
	: > "$work/readers.stop"
	kill $readerPids 2>/dev/null
	for rp in $readerPids; do wait "$rp" 2>/dev/null; done
	readerPids=
}

startReaders() {
	rm -f "$work/readers.stop"
	r=0
	while [ "$r" -lt "$readers" ]; do
		( while [ ! -f "$work/readers.stop" ]; do
			ifconfig wlan0 >/dev/null 2>&1
			wpa_cli -i wlan0 status >/dev/null 2>&1
			sleep 0.01
		done ) &
		readerPids="$readerPids $!"
		r=$((r + 1))
	done
}

# Per mode: loads run, joins, destroys that returned 0, hangs, Fatal and
# panic lines, loads with a restart, loads with vap_delete_waits raised
# (unknown where the module has no counter), ioctl_refused in total; then
# whether the race was hit.
summary() {
	for sumM in $(echo "$modes" | tr ' ' '\n' | awk '!seen[$0]++'); do
		awk -v m="$sumM" -v per="$loadsPer" '
		$1 == "mode=" m {
			n++
			for (i = 2; i <= NF; i++) { split($i, kv, "="); f[kv[1]] = kv[2] }
			if (f["joined"] == 1) j++
			if (f["destroy"] == 0) d++
			if (f["hang"] == 1) h++
			bad += f["bad"]
			if (f["restarts"] == 1) rs++
			if (f["waits"] == 1) w++
			if (f["waits"] == "-") wu++
			ref += f["refused"]
		}
		END { printf "summary: mode %s: loads run %d of %d; joined %d of %d; destroy returned 0 in %d of %d; hangs %d of %d; Fatal/panic lines %d; restarts in %d of %d; vap_delete_waits raised in %d of %d (unknown in %d); ioctl_refused %d in total\n", m, n, per, j, n, d, n, h, n, bad, rs, n, w, n, wu, ref }' "$results"
	done
	awk '
	$1 == "mode=R" || $1 == "mode=S" {
		y++
		for (i = 2; i <= NF; i++) { split($i, kv, "="); if (kv[1] == "waits") v = kv[2] }
		if (v == 1) x++
		if (v == "-") u++
	}
	END {
		if (y == 0) exit
		if (x > 0) printf "summary: race hit: vap_delete_waits raised in %d of %d R and S loads\n", x, y
		else if (u == y) print "summary: race not measured: the module has no vap_delete_waits counter"
		else printf "summary: race not hit: vap_delete_waits stayed 0 in %d R and S loads\n", y
	}' "$results"
	echo "summary: loads run $ran of $total"
}

showSummary() {
	summary | while read -r sumLine; do step "$sumLine"; done
}

finish() {
	stopReaders
	blJoinStop 0 "$useDhcp"
	showSummary
	blRestore
	restoreRc=$?
	[ "$1" = 0 ] || rc=1
	[ "$restoreRc" = 0 ] || rc=1
	[ "$ran" -eq "$total" ] || rc=1
	# A load that did not join, or did not end clean, fails the run.
	grep -qv 'joined=1 destroy=0 hang=0 bad=0 restarts=0' "$results" && rc=1
	exit $rc
}

onSignal() {
	trap '' INT TERM HUP
	step "interrupted"
	finish 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

# A hung destroy: no restore (a second destroy would hang too), the board
# needs a reboot.  The log says where it stopped.
hang() {
	stopReaders
	step "HANG: $1 has not returned after $destroyLimit s (load $idx, mode $mode); the run stops here and does not restore, the board needs a reboot"
	echo "mode=$mode joined=$joined destroy=hang hang=1 bad=0 restarts=0 waits=- refused=0" >> "$results"
	ran=$((ran + 1))
	showSummary
	blDone=1
	exit 1
}

# Waits up to destroyLimit s for the file that a background step writes its
# exit status to; the status is in $rcVal.
waitRc() {
	rcT=0
	while [ ! -s "$1" ]; do
		[ "$rcT" -lt "$destroyLimit" ] || hang "$2"
		sleep 1
		rcT=$((rcT + 1))
	done
	rcVal=$(cat "$1")
}

# The teardown of mode $1: down (R and S) and destroy started together, or
# the destroy alone (W).  Sets destroyRc and destroySecs.
teardown() {
	rm -f "$work/down.rc" "$work/destroy.rc"
	case $1 in
	R)	blJoinStop 0 "$useDhcp" ;;
	W)	blJoinStop 1 "$useDhcp" ;;
	S)	startReaders ;;
	esac
	step "load $idx: teardown $1"
	tStart=$(date +%s)
	if [ "$1" != W ]; then
		( ifconfig wlan0 down >/dev/null 2>&1; echo $? > "$work/down.rc" ) &
	fi
	( ifconfig wlan0 destroy >/dev/null 2>&1; echo $? > "$work/destroy.rc" ) &
	waitRc "$work/destroy.rc" "ifconfig wlan0 destroy"
	destroyRc=$rcVal
	destroySecs=$(($(date +%s) - tStart))
	if [ "$1" != W ]; then
		waitRc "$work/down.rc" "ifconfig wlan0 down"
	fi
	stopReaders
	[ "$1" != S ] || blJoinStop 0 "$useDhcp"
}

# The value of hw.cywfm.$1, or - when the module has no such counter.
counter() {
	cv=$(sysctl -n "hw.cywfm.$1" 2>/dev/null)
	echo "${cv:--}"
}

# $2 minus $1 when both are numbers (never below 0), else 0.
rise() {
	case "$1$2" in
	*[!0-9]*|'') echo 0 ;;
	*)	if [ "$2" -gt "$1" ]; then echo $(($2 - $1)); else echo 0; fi ;;
	esac
}

# One load of mode $1.
oneLoad() {
	mode=$1
	idx=$((ran + 1))
	joined=0
	destroyRc=-
	destroySecs=-
	step "load $idx of $total: mode $mode"
	blTune "$tune"
	kenv -u hw.cywfm.stop_after 2>/dev/null
	mark=$(wc -l < "$syslog" 2>/dev/null | tr -d ' ')
	blLoad "$module" || { step "kldload failed"; finish 1; }
	blSync
	stage=$(sysctl -n hw.cywfm.stage 2>/dev/null)
	waits0=-; waits1=-; wms0=-; wms1=-; ref0=-; ref1=-; rst0=-; rst1=-
	if [ "$stage" != net80211 ]; then
		step "stage is $stage, not net80211"
	elif ! ifconfig wlan0 create wlandev cywfm0 country "$country" >/dev/null 2>&1; then
		step "ifconfig wlan0 create failed"
	else
		step "load $idx: wlan0 created, country $country"
		ifconfig wlan0 up
		wpa_supplicant -B -P "$wpaPid" -i wlan0 -c "$wpaConf" >/dev/null 2>&1
		t=0
		while [ "$t" -lt "$wpaWait" ]; do
			if wpa_cli -i wlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED'; then
				joined=1
				break
			fi
			sleep 1
			t=$((t + 1))
		done
		if [ "$joined" = 1 ]; then
			[ "$useDhcp" = 0 ] || dhclient wlan0 >/dev/null 2>&1 &
			ta=0
			while [ "$ta" -lt "$addrWait" ] && ! blHasAddr; do
				sleep 1
				ta=$((ta + 1))
			done
			step "load $idx: COMPLETED after $t s, address $(blHasAddr && echo yes || echo no)"
		else
			step "load $idx: no COMPLETED within $wpaWait s; the teardown runs anyway"
		fi
		waits0=$(counter vap_delete_waits); wms0=$(counter vap_delete_wait_ms)
		ref0=$(counter ioctl_refused); rst0=$(counter restarts)
		teardown "$mode"
		waits1=$(counter vap_delete_waits); wms1=$(counter vap_delete_wait_ms)
		ref1=$(counter ioctl_refused); rst1=$(counter restarts)
	fi
	blJoinStop 0 "$useDhcp"
	ifconfig wlan0 destroy 2>/dev/null
	sleep "${CYWFM_SUMMARY_WAIT:-2}"
	bad=$(tail -n +$((${mark:-0} + 1)) "$syslog" 2>/dev/null | grep -cE 'Fatal|panic')
	if [ "$bad" -gt 0 ]; then
		tail -n +$((${mark:-0} + 1)) "$syslog" | grep -E 'Fatal|panic' | head -5 |
		    while read -r badLine; do step "kernel: $badLine"; done
	fi
	waitsRaised=$(rise "$waits0" "$waits1")
	[ "$waitsRaised" -gt 0 ] && wr=1 || wr=0
	[ "$waits1" != - ] || wr=-
	rstMoved=$(rise "$rst0" "$rst1")
	[ "$rstMoved" -gt 0 ] && rstFlag=1 || rstFlag=0
	step "load $idx: $mode: joined $joined, destroy exit $destroyRc in $destroySecs s, vap_delete_waits $waits0 to $waits1, vap_delete_wait_ms $wms0 to $wms1, ioctl_refused $ref0 to $ref1, restarts $rst0 to $rst1, new Fatal/panic lines $bad"
	echo "mode=$mode joined=$joined destroy=$destroyRc hang=0 bad=$bad restarts=$rstFlag waits=$wr refused=$(rise "$ref0" "$ref1")" >> "$results"
	kldunload cywfm || { step "kldunload failed"; finish 1; }
	ran=$((ran + 1))
}

set -- $modes
total=$(($# * loadsPer))
step "teardown-race-test: $loadsPer loads per mode of: $modes; readers $readers; destroy limit $destroyLimit s; country $country; dhcp $useDhcp; tunables: ${tune:-none}"
step "teardown-race-test: kernel $(uname -r), net.inet6.ip6.auto_linklocal $(sysctl -n net.inet6.ip6.auto_linklocal 2>/dev/null || echo unknown) (logged, not changed)"
kenvSaveAll $(blTuneNames "$tune") stop_after
tunSaved=1
blTune "$tune"
blGuard || { blRestore; exit 2; }
if kldstat -q -m cywfm; then
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || { step "start: kldunload failed"; finish 1; }
fi

n=1
while [ "$n" -le "$loadsPer" ]; do
	for loadMode in $modes; do
		oneLoad "$loadMode"
	done
	n=$((n + 1))
done
step "done: $ran loads"
finish 0
