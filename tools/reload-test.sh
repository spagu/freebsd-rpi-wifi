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
# when it wraps) go into the log, MAC addresses masked.  The run ends, also when a cycle fails,
# with the module loaded and the network of rc.conf started, and the
# board restarts when that gets no address: a run over the Wi-Fi it
# tests can go detached (daemon -f) and the board comes back.
#
# Every cycle also logs one "join-summary:" line: start, module version,
# result of the first join, attempts, attempt and time of the first
# success, from the syslog (tools/join-summary.sh; format in
# docs/development.md; tools/join-count.sh -l counts them).  Written,
# host-tested, not run on a board.
#
# usage: [CYWFM_SYNC=0] [CYWFM_DEBUG=0] [CYWFM_STAGE=s] [CYWFM_STOP_AFTER=s]
#        [CYWFM_SCAN=1 [CYWFM_COUNTRY=XX]]
#        [CYWFM_NET=1 [CYWFM_HOLD=s] [CYWFM_PINGS=n [CYWFM_PRELOAD=n]]
#        [CYWFM_UNLOAD_RESET=n] [CYWFM_FW_VARS="a b"]]
#        reload-test.sh [cycles] [module] [log]

cycles=${1:-10}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-/root/cywfm-reload.log}
want=${CYWFM_STAGE:-chipid}
fwVars=${CYWFM_FW_VARS:-isup mpc pm chanspec bcmerror counters/x}

# One "join-summary:" line per cycle from the syslog (tools/join-summary.sh).
if [ -r "$(dirname "$0")/join-summary.sh" ]; then
	. "$(dirname "$0")/join-summary.sh"
else
	joinSyslog=${CYWFM_SYSLOG:-/var/log/messages}
	joinSyslogMark() { wc -l < "$joinSyslog"; }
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
	while [ $t -lt 60 ] && ! hasAddress; do
		sleep 2
		t=$((t + 2))
	done
	pingPid=
	gw=$(route -n get default 2>/dev/null | awk '/gateway:/ {print $2}')
	step "cycle $i: address after $t s: $(ifconfig wlan0 2>/dev/null | grep -c 'inet '), router ${gw:-none}, $(ifconfig wlan0 2>/dev/null | sed -n 's/.*\(channel [0-9]*\).*/\1/p; s/.*\(status: [a-z]*\).*/\1/p' | tr '\n' ' ')"
	hold=${CYWFM_HOLD:-30}
	pings=/tmp/cywfm-reload-ping.$$
	flood=/tmp/cywfm-reload-flood.$$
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
	step "cycle $i: silent $silent; pings: $(grep 'packets transmitted' "$pings"); flood: $(grep 'packets transmitted' "$flood")"
	step "cycle $i: counters: $(sysctl hw.cywfm | grep -E '\.(fc_mask|flow_stops|flow_starts|rx_packets|tx_packets|tx_queued|rx_errors|ctl_timeouts|mailbox|queue_full): ' | sed 's/hw.cywfm.//' | tr '\n' ' ')"
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	rm -f "$pings" "$flood"
}

# The board on the network again (CYWFM_NET=1), else a restart.
netRestore() {
	[ "${CYWFM_NET:-0}" = 1 ] || return 0
	pkill -f "ping -q -f" 2>/dev/null
	kenv -u hw.cywfm.unload_reset 2>/dev/null
	kenv -u hw.cywfm.debug 2>/dev/null
	kldstat -q -m cywfm || kldload "$module"
	hasAddress || service netif start wlan0 >/dev/null 2>&1
	t=0
	while [ $t -lt 60 ] && ! hasAddress; do
		sleep 2
		t=$((t + 2))
	done
	if hasAddress; then
		step "network again after $t s, stage $(sysctl -n hw.cywfm.stage)"
	else
		step "no address after $t s, stage $(sysctl -n hw.cywfm.stage): restart"
		shutdown -r now
	fi
}

fail() {
	step "$*"
	netRestore
	exit 1
}

: > "$log"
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
	sleep 1
	step "cycle $i: kldunload"
	kldunload cywfm || fail "cycle $i: kldunload failed"
	pkill -f "ping -q -f" 2>/dev/null
	if [ "${CYWFM_NET:-0}" = 1 ]; then
		sleep 2
		tail -n +$((lines + 1)) "$joinSyslog" | grep 'kernel: cywfm:' |
		    sed 's/^.*kernel: //' | maskMac |
		    sed "s/^/$(date +%H:%M:%S) cycle $i: /" >> "$log"
		step "cycle $i: unloaded"
	else
		step "cycle $i: unloaded, GPIO 48 $(sysctl -n dev.gpio.0.pin.48.function), GPIO 34 $(sysctl -n dev.gpio.0.pin.34.function)"
	fi
	step "cycle $i: $(joinSummary "$lines")"
	[ "$stage" = "$want" ] || fail "cycle $i: stopped, stage was $stage"
	sleep 1
	i=$((i + 1))
done
step "done: $cycles cycles"
netRestore
