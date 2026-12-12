#!/bin/sh
#
# Load and unload cywfm N times on the Raspberry Pi and record every step.
#
# Each step is written to the log and flushed to the card before the next
# one starts, so the log still names the last step if the machine stops.
# Run as root, with someone watching the console.
#
# With CYWFM_SYNC=0 nothing is flushed and with CYWFM_DEBUG=0 the module
# logs a few lines per load instead of every command (syslogd writes the
# kernel log to the card).  Together with the module and the log on a
# memory file system the run then hardly writes to the card.
#
# Each cycle must reach the stage in CYWFM_STAGE (default chipid, the
# last stage of iteration 2).  CYWFM_STOP_AFTER is passed to the module
# as hw.cywfm.stop_after; CYWFM_STOP_AFTER=identified CYWFM_STAGE=identified
# runs the iteration 1 path alone.
#
# With CYWFM_SCAN=1 each cycle also creates wlan0 (country CYWFM_COUNTRY
# if set), scans once and logs how many networks the scan lists; that
# needs CYWFM_STAGE=net80211.
#
# With CYWFM_NET=1 (T45; needs CYWFM_STAGE=net80211) each cycle brings
# up the network of rc.conf (service netif start wlan0), pings the
# default router five times a second for CYWFM_HOLD seconds (default 30)
# and samples the flow control mask and the received packets every 2 s.
# A cycle in which the mask is not 0 and nothing was received for 6 s is
# "silent": hw.cywfm.chip_state and the firmware variables in
# CYWFM_FW_VARS are logged then and again 4 s later.  CYWFM_PINGS=N adds
# a ping flood of N packets (CYWFM_PRELOAD in flight, default 8) that is
# still running at the unload.  CYWFM_UNLOAD_RESET sets
# hw.cywfm.unload_reset.  The module's lines of each cycle (from
# /var/log/messages, which keeps what the kernel's message buffer loses
# when it wraps) go into the log, MAC addresses masked; when newsyslog
# rotated it in the cycle, a "syslog rotated" line names the file the
# earlier lines were read from.  The run ends, also when a cycle fails,
# with the module loaded and the network of rc.conf started.  The script
# waits up to CYWFM_NET_WAIT seconds (default 120; a first join has taken
# 45 s) for an address on wlan0.  When none comes it logs what it waited
# for and exits 1; it does not restart the board.  CYWFM_NET_REBOOT=1
# (default off) restarts the board then, for a board that has a console
# and an owner who accepts it; a Pi 5 must not be restarted by a script.
#
# With CYWFM_NET=1 the "counters:" line of a cycle also has the module's
# sae_* counters when it has them (tools/sae-test.sh reads them) and
# scan_noise_odd (scan records with an implausible noise value); a module
# without a counter leaves it out of the line.
#
# Every cycle also logs one "join-summary:" line: start, module version,
# result of the first join, attempts, attempt and time of the first
# success, from the syslog (tools/join-summary.sh; format in
# docs/development.md; tools/join-count.sh -l counts them).  Written,
# host-tested, not run on a board.
#
# CYWFM_DEBUG (default 1, sets hw.cywfm.debug) makes the module log every
# command; a run of many cycles gives logs of tens of MB and a slow
# firmware download.  The script says so on its first line.  Give
# CYWFM_DEBUG=0 for a few lines per load.
#
# CYWFM_RESTORE_BOOT=1 (default off) ends the run, also after a failed
# cycle and on INT, TERM or HUP, as the board started it: wlan0 and the
# test module are removed, the kenv values are put back
# (tools/kenv-keep.sh), /boot/modules/cywfm.ko is loaded and the network
# of rc.conf is started, the way CYWFM_NET=1 does it (the wait and the
# CYWFM_NET_REBOOT option are the same).  Without it a run ends with the test module
# loaded only under CYWFM_NET=1.  The kenv values go back before the
# boot module is loaded, so it starts with what loader.conf gives it.
#
# Board defaults.  CYWFM_CARD_INTR, CYWFM_F2_BLOCK and CYWFM_BUS_HS set
# hw.cywfm.card_intr, f2_block and bus_hs (loader tunables) before each
# load.  One that is not given is removed with kenv -u for the script's
# own loads, so a kenv value left by an earlier run or set in loader.conf
# cannot hide what the board profile chooses.  A run with none of them
# tests the profile defaults (on the Pi 4 that means the card interrupt
# is on); all three at 0 is the control.  The script reads the kenv value
# of the three and of debug, stop_after and unload_reset (set or unset)
# before its first load and puts exactly that back before it restores the
# boot module, also when a cycle fails or the script is interrupted; the
# values of the operator's loader.conf are there again when it ends.  The
# reading and restoring code is tools/kenv-keep.sh, which must sit next to
# this script (exit 2 if it does not).  On INT, TERM or HUP the script does
# what it does at a failed cycle: summary, kenv values, and with
# CYWFM_NET=1 the module and the network of rc.conf, then exit 1, so an
# interrupted run over the Wi-Fi does not leave the board offline.  The temporary files of the run (TCP rates,
# ping output) are in a private directory made by mktemp(1) under
# $TMPDIR (default /tmp), removed when the script exits.  CYWFM_TCP=<host> runs iperf3 against that host both ways in
# every cycle (CYWFM_TCP_SECS seconds each, default 10; needs CYWFM_NET=1
# and stage net80211).  CYWFM_GATE=1 is the board gate: it needs
# CYWFM_TCP and iperf3, implies CYWFM_NET=1 and stage net80211, and
# refuses to start otherwise (exit 2, before the first load).  When any
# of these is given, each cycle logs one "state:" line (the tunables read
# back, card interrupt, block mode, bus speed, flow control stops and bus
# error counters) and the run ends with a "summary:" block: loads passed
# of loads run, and the TCP rate per direction (tx: the board sends, rx:
# it receives) as median, lowest and highest in Mbit/s.  A run without
# them logs what it logged before.  A load counts as passed when it
# reached the stage and, with CYWFM_TCP, gave a rate both ways: the error
# counters of the state lines are not judged here, the reader checks them.
#
# usage: [CYWFM_SYNC=0] [CYWFM_DEBUG=0] [CYWFM_RESTORE_BOOT=1] [CYWFM_STAGE=s] [CYWFM_STOP_AFTER=s]
#        [CYWFM_SCAN=1 [CYWFM_COUNTRY=XX]]
#        [CYWFM_NET=1 [CYWFM_NET_WAIT=s] [CYWFM_NET_REBOOT=1] [CYWFM_HOLD=s] [CYWFM_PINGS=n [CYWFM_PRELOAD=n]]
#        [CYWFM_UNLOAD_RESET=n] [CYWFM_FW_VARS="a b"]]
#        [CYWFM_CARD_INTR=n] [CYWFM_F2_BLOCK=n] [CYWFM_BUS_HS=n]
#        [CYWFM_TCP=host [CYWFM_TCP_SECS=s]] [CYWFM_GATE=1]
#        reload-test.sh [cycles] [module] [log]

cycles=${1:-10}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-/root/cywfm-reload.log}
want=${CYWFM_STAGE:-chipid}
fwVars=${CYWFM_FW_VARS:-isup mpc pm chanspec bcmerror counters/x}
gate=${CYWFM_GATE:-0}
restoreBoot=${CYWFM_RESTORE_BOOT:-0}
netWait=${CYWFM_NET_WAIT:-120}
netReboot=${CYWFM_NET_REBOOT:-0}
bootModule=/boot/modules/cywfm.ko
tcpHost=${CYWFM_TCP:-}
if [ "$gate" = 1 ]; then
	CYWFM_NET=1
	want=${CYWFM_STAGE:-net80211}
fi
measure=0
[ "$gate" != 1 ] || measure=1
[ -z "$tcpHost" ] || measure=1
for tunV in CARD_INTR F2_BLOCK BUS_HS; do
	eval "tunVal=\${CYWFM_$tunV:-}"
	[ -z "$tunVal" ] || measure=1
done
loadsRun=0
loadsPassed=0
tcpBad=0

# Refusals come before the log is touched and before the first load.
case $netWait in
''|*[!0-9]*)
	echo "reload-test: CYWFM_NET_WAIT must be a number of seconds, got '$netWait'" >&2
	exit 2 ;;
esac
if [ "$gate" = 1 ] && [ -z "$tcpHost" ]; then
	echo "reload-test: CYWFM_GATE=1 needs CYWFM_TCP=<iperf3 server>" >&2
	exit 2
fi
if [ -n "$tcpHost" ]; then
	if ! command -v iperf3 >/dev/null 2>&1; then
		echo "reload-test: CYWFM_TCP needs iperf3 (not found)" >&2
		exit 2
	fi
	if [ "${CYWFM_NET:-0}" != 1 ]; then
		echo "reload-test: CYWFM_TCP needs CYWFM_NET=1" >&2
		exit 2
	fi
fi

# The kenv helpers sit next to this script (copy both to the board).
kenvKeepFile=$(dirname "$0")/kenv-keep.sh
if [ ! -r "$kenvKeepFile" ]; then
	echo "reload-test: $kenvKeepFile missing (copy tools/kenv-keep.sh next to the script)" >&2
	exit 2
fi
. "$kenvKeepFile"

# The variables this script sets; kenvSaveAll also keeps every other
# hw.cywfm.* variable the kernel environment holds.
kenvVars="card_intr f2_block bus_hs debug stop_after unload_reset"

# Private work directory (mktemp, not a name that can be guessed), removed
# on exit; the kenv values go back first if the script stops before
# netRestore ran.
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-reload.XXXXXX") || exit 1
tcpFile=$work/tcp
tunSaved=0
tunRestored=0
netDone=0
pingPid=

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$tunRestored" = 1 ] || restoreTunables
	rm -rf "$work"
}

# INT, TERM and HUP: the Pi 4 is reachable over the Wi-Fi this script takes
# down, so an interrupted run puts the kenv values, the module and the
# network back (netRestore) before it ends.
onSignal() {
	trap '' INT TERM HUP
	[ -z "$pingPid" ] || kill "$pingPid" 2>/dev/null
	step "interrupted"
	summary
	netRestore
	exit 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

# One "join-summary:" line per cycle from the syslog (tools/join-summary.sh).
if [ -r "$(dirname "$0")/join-summary.sh" ]; then
	joinToolsDir=$(dirname "$0")
	. "$(dirname "$0")/join-summary.sh"
else
	joinSyslog=${CYWFM_SYSLOG:-/var/log/messages}
	joinSyslogMark() { wc -l < "$joinSyslog"; }
	joinSince() { tail -n +$(($1 + 1)) "$joinSyslog"; }
	joinRotated() { :; }
	joinSummary() { echo "join-summary: not available (tools/join-summary.sh missing)"; }
fi

step() {
	echo "$(date +%H:%M:%S) $*" | tee -a "$log"
	[ "${CYWFM_SYNC:-1}" = 0 ] || sync
}

maskMac() {
	sed -E 's/([0-9a-f]{2}:){5}[0-9a-f]{2}/xx:xx:xx:xx:xx:xx/g'
}

hasAddress() {
	ifconfig wlan0 2>/dev/null | grep -q "inet "
}

# The three performance tunables: set when given, else removed.
setTunables() {
	for tunV in CARD_INTR F2_BLOCK BUS_HS; do
		eval "tunVal=\${CYWFM_$tunV:-}"
		tunName=$(echo "$tunV" | tr 'A-Z' 'a-z')
		if [ -n "$tunVal" ]; then
			kenv "hw.cywfm.$tunName=$tunVal" >/dev/null
		else
			kenv -u "hw.cywfm.$tunName" 2>/dev/null
		fi
	done
}

# The kenv values as the operator left them (or unset), and exactly that
# put back (tools/kenv-keep.sh).
saveTunables() {
	kenvSaveAll $kenvVars
	tunSaved=1
}

restoreTunables() {
	kenvRestore
	tunRestored=1
}

# One line per cycle: the tunables read back and the counters of the gate.
stateLine() {
	stateOut=
	for n in card_intr f2_block bus_hs card_intr_active card_intrs \
	    card_intr_wakes f2_block_max f2_block_cmds bus_hs_set bus_hs_why \
	    bus_clock_set bus_hs_fallbacks flow_stops rx_errors ctl_timeouts \
	    tx_drop.bus; do
		stateVal=$(sysctl -n "hw.cywfm.$n" 2>/dev/null | tr ' ' _)
		stateOut="$stateOut $n=${stateVal:--}"
	done
	step "cycle $i: state:$stateOut"
}

# iperf3 one way ($1: tx, the board sends, or rx, it receives; $2: flag).
tcpRun() {
	tcpOut=$(iperf3 -c "$tcpHost" -t "${CYWFM_TCP_SECS:-10}" -f m $2 2>&1)
	tcpRate=$(echo "$tcpOut" | awk '/receiver/ { for (k = 1; k <= NF; k++) if ($k == "Mbits/sec") r = $(k - 1) } END { print r }')
	if [ -n "$tcpRate" ]; then
		step "cycle $i: tcp $1 $tcpRate Mbit/s"
		echo "$tcpRate" >> "$tcpFile.$1"
	else
		step "cycle $i: tcp $1: no rate"
		tcpBad=1
	fi
}

# Loads passed of loads run and the TCP rate per direction; removes the files.
summary() {
	[ "$measure" = 1 ] || return 0
	step "summary: loads passed $loadsPassed of $loadsRun"
	for d in tx rx; do
		step "summary: tcp $d Mbit/s: $(sort -n "$tcpFile.$d" | awk '{ a[NR] = $1 } END { if (NR == 0) { print "no runs"; exit } m = (NR % 2) ? a[(NR + 1) / 2] : (a[NR / 2] + a[NR / 2 + 1]) / 2; printf "runs %d median %.2f lowest %.2f highest %.2f\n", NR, m, a[1], a[NR] }')"
	done
	rm -f "$tcpFile.tx" "$tcpFile.rx"
}

# Chip state and firmware variables of a silent cycle ($1: when).
silentDiag() {
	step "cycle $i: $1: chip_state$(sysctl -n hw.cywfm.chip_state)"
	for v in $fwVars; do
		sysctl hw.cywfm.fw_get="$v" >/dev/null 2>&1
		step "cycle $i: $1: fw_get $(sysctl -n hw.cywfm.fw_get)"
	done
}

# Network of rc.conf, traffic and samples for one cycle.
netCycle() {
	service netif start wlan0 >/dev/null 2>&1
	t=0
	while [ $t -lt "$netWait" ] && ! hasAddress; do
		sleep 2
		t=$((t + 2))
	done
	pingPid=
	gw=$(route -n get default 2>/dev/null | awk '/gateway:/ {print $2}')
	step "cycle $i: address after $t s: $(ifconfig wlan0 2>/dev/null | grep -c 'inet '), router ${gw:-none}, $(ifconfig wlan0 2>/dev/null | sed -n 's/.*\(channel [0-9]*\).*/\1/p; s/.*\(status: [a-z]*\).*/\1/p' | tr '\n' ' ')"
	hold=${CYWFM_HOLD:-30}
	pings=$work/ping
	flood=$work/flood
	: > "$pings"
	: > "$flood"
	if [ -n "$gw" ]; then
		ping -i 0.2 -c $((hold * 5)) -t $((hold + 10)) "$gw" > "$pings" 2>&1 &
		pingPid=$!
		[ -z "${CYWFM_PINGS:-}" ] || ping -q -f -l "${CYWFM_PRELOAD:-8}" \
		    -c "$CYWFM_PINGS" "$gw" > "$flood" 2>&1 &
	fi
	silent=0
	still=0
	prevRx=-1
	t=0
	while [ $t -lt "$hold" ]; do
		sleep 2
		t=$((t + 2))
		fc=$(sysctl -n hw.cywfm.fc_mask 2>/dev/null)
		rx=$(sysctl -n hw.cywfm.rx_packets 2>/dev/null)
		if [ "$rx" = "$prevRx" ]; then
			still=$((still + 2))
		else
			still=0
		fi
		prevRx=$rx
		if [ "$silent" = 0 ] && [ "${fc:-0}" != 0 ] && [ $still -ge 6 ]; then
			silent=1
			step "cycle $i: SILENT at $t s: fc_mask $fc rx_packets $rx"
			silentDiag "silent"
			sleep 4
			t=$((t + 4))
			silentDiag "silent +4 s"
		fi
	done
	[ -z "$gw" ] || wait "$pingPid"
	pingPid=
	step "cycle $i: silent $silent; pings: $(grep 'packets transmitted' "$pings"); flood: $(grep 'packets transmitted' "$flood")"
	step "cycle $i: counters: $(sysctl hw.cywfm | grep -E '\.(fc_mask|flow_stops|flow_starts|rx_packets|tx_packets|tx_queued|rx_errors|ctl_timeouts|mailbox|queue_full|scan_busy|scan_join_cancels|scan_noise_odd|sae_[a-z_]+): ' | sed 's/hw.cywfm.//' | tr '\n' ' ')"
	if [ -n "$tcpHost" ]; then
		tcpRun tx ""
		tcpRun rx -R
	fi
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	rm -f "$pings" "$flood"
}

# The operator's kenv values back (every hw.cywfm variable of the kernel
# environment), then the board on the network again (CYWFM_NET=1 or
# CYWFM_RESTORE_BOOT=1), else a restart.  Runs once.  With
# CYWFM_RESTORE_BOOT=1 the test module goes first and the module of
# /boot/modules is loaded after the kenv values are back; with
# CYWFM_NET=1 alone the module under test is loaded when none is.  When no
# address comes within CYWFM_NET_WAIT seconds it returns 1, and restarts
# the board only with CYWFM_NET_REBOOT=1.
netRestore() {
	[ "$netDone" = 0 ] || return 0
	netDone=1
	again=$module
	if [ "$restoreBoot" = 1 ]; then
		again=$bootModule
		pkill -f "ping -q -f" 2>/dev/null
		service netif stop wlan0 >/dev/null 2>&1
		ifconfig wlan0 destroy 2>/dev/null
		if kldstat -q -m cywfm && ! kldunload cywfm; then
			step "restore: kldunload failed"
		fi
	fi
	restoreTunables
	[ "${CYWFM_NET:-0}" = 1 ] || [ "$restoreBoot" = 1 ] || return 0
	pkill -f "ping -q -f" 2>/dev/null
	if ! kldstat -q -m cywfm; then
		step "restore: kldload $again"
		kldload "$again" || step "restore: kldload failed"
	fi
	hasAddress || service netif start wlan0 >/dev/null 2>&1
	t=0
	while [ $t -lt "$netWait" ] && ! hasAddress; do
		sleep 2
		t=$((t + 2))
	done
	if hasAddress; then
		step "network again after $t s, stage $(sysctl -n hw.cywfm.stage)"
	else
		stageNow=$(sysctl -n hw.cywfm.stage)
		if [ "$netReboot" = 1 ]; then
			step "no address on wlan0 after $t s (CYWFM_NET_WAIT=$netWait), stage $stageNow: restart (CYWFM_NET_REBOOT=1)"
			shutdown -r now
		else
			step "no address on wlan0 after $t s (CYWFM_NET_WAIT=$netWait), stage $stageNow: not restarting (CYWFM_NET_REBOOT=1 restarts the board)"
		fi
		return 1
	fi
}

fail() {
	step "$*"
	summary
	netRestore
	exit 1
}

: > "$log"
[ "${CYWFM_DEBUG:-1}" = 0 ] || step "debug logging is on (hw.cywfm.debug=1): big logs; CYWFM_DEBUG=0 turns it off"
saveTunables
[ "$measure" = 0 ] || { : > "$tcpFile.tx"; : > "$tcpFile.rx"; }
if [ "${CYWFM_NET:-0}" = 1 ] && kldstat -q -m cywfm; then
	# The module of rc.conf (or of an earlier run) goes first.
	step "start: module loaded, $(sysctl -n hw.cywfm.version), uptime $(sysctl -n kern.boottime | sed 's/.*} //')"
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || fail "start: kldunload failed"
	step "start: unloaded"
fi
i=1
while [ "$i" -le "$cycles" ]; do
	step "cycle $i: kldload"
	kenv hw.cywfm.debug="${CYWFM_DEBUG:-1}" >/dev/null
	if [ -n "${CYWFM_STOP_AFTER:-}" ]; then
		kenv hw.cywfm.stop_after="$CYWFM_STOP_AFTER" >/dev/null
	else
		kenv -u hw.cywfm.stop_after 2>/dev/null
	fi
	[ -z "${CYWFM_UNLOAD_RESET:-}" ] ||
	    kenv hw.cywfm.unload_reset="$CYWFM_UNLOAD_RESET" >/dev/null
	setTunables
	tcpBad=0
	loadsRun=$((loadsRun + 1))
	lines=$(joinSyslogMark)
	kldload "$module" || fail "cycle $i: kldload failed"
	stage=$(sysctl -n hw.cywfm.stage)
	step "cycle $i: stage $stage reset_status $(sysctl -n hw.cywfm.reset_status) vendor $(sysctl -n hw.cywfm.vendor) device $(sysctl -n hw.cywfm.device) chip $(sysctl -n hw.cywfm.chip_id) rev $(sysctl -n hw.cywfm.chip_rev)"
	if [ "${CYWFM_SCAN:-0}" = 1 ] && [ "$stage" = net80211 ]; then
		ifconfig wlan0 create wlandev cywfm0 \
		    ${CYWFM_COUNTRY:+country "$CYWFM_COUNTRY"} >/dev/null
		ifconfig wlan0 up
		ifconfig wlan0 scan >/dev/null 2>&1
		sleep 5
		step "cycle $i: scan lists $(ifconfig wlan0 list scan | sed 1d | wc -l | tr -d ' ') network(s), firmware $(sysctl -n hw.cywfm.fw_version | sed 's/.*version //; s/ .*//')"
		ifconfig wlan0 destroy
	fi
	[ "${CYWFM_NET:-0}" != 1 ] || [ "$stage" != net80211 ] || netCycle
	[ "$measure" = 0 ] || stateLine
	sleep 1
	step "cycle $i: kldunload"
	kldunload cywfm || fail "cycle $i: kldunload failed"
	pkill -f "ping -q -f" 2>/dev/null
	if [ "${CYWFM_NET:-0}" = 1 ]; then
		sleep 2
		rotated=$(joinRotated "$lines")
		[ -z "$rotated" ] ||
		    step "cycle $i: syslog rotated in the cycle, earlier lines read from $rotated"
		joinSince "$lines" | grep 'kernel: cywfm:' |
		    sed 's/^.*kernel: //' | maskMac |
		    sed "s/^/$(date +%H:%M:%S) cycle $i: /" >> "$log"
		step "cycle $i: unloaded"
	else
		step "cycle $i: unloaded, GPIO 48 $(sysctl -n dev.gpio.0.pin.48.function), GPIO 34 $(sysctl -n dev.gpio.0.pin.34.function)"
	fi
	step "cycle $i: $(joinSummary "$lines")"
	[ "$stage" = "$want" ] || fail "cycle $i: stopped, stage was $stage"
	[ "$tcpBad" = 1 ] || loadsPassed=$((loadsPassed + 1))
	sleep 1
	i=$((i + 1))
done
step "done: $cycles cycles"
summary
netRestore
restoreRc=$?
if [ "$measure" = 1 ] && [ "$loadsPassed" -ne "$loadsRun" ]; then
	exit 1
fi
exit $restoreRc
