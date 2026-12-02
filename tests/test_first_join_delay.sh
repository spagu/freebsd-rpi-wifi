#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/first-join-delay.sh.  No board: the stubs of
# tests/board_stubs.sh plus wpa_supplicant, wpa_cli, dhclient, an ifconfig
# that shows an address after a number of polls, and a sleep that records
# its argument.  The stub wpa_supplicant writes the module lines of a join
# into the syslog as the plan file says ("ok", "auth-timeout" or "none" per
# load), which tools/join-summary.sh then classifies.  Covered: the order
# create, delay, join; the round through the delays; the per-delay summary
# with counts and denominators and medians; a join that never completes; no
# address; the counters; the tunables and their removal; CYWFM_UP, CYWFM_DHCP
# and the country; the refusals; the masking; a failed create; a failed
# load; a signal in the middle of a join; and the restore.  Not covered:
# the real timing of wpa_supplicant and the radio.
#
#   sh tests/test_first_join_delay.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
FJD=$TOOLS/first-join-delay.sh
LOG=$WORK/fjd.log
OUT=$WORK/fjd.out
CONF=$WORK/wpa.conf
echo 'ctrl_interface=/var/run/wpa_supplicant' > "$CONF"
CYWFM_SUMMARY_WAIT=0
export CYWFM_SUMMARY_WAIT

stub sleep 'echo "sleep $*" >> $S/order'
stub ifconfig 'echo "ifconfig $*" >> $S/calls
echo "ifconfig $*" >> $S/order
case "$*" in
"wlan0")
	if [ -f $S/wpa.running ]; then
		n=$(cat $S/ifn 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/ifn
		[ -f $S/noaddr ] || [ "$n" -le "$(cat $S/addrafter 2>/dev/null || echo 0)" ] || echo "	inet 192.0.2.2 netmask 0xffffff00"
	elif [ -f $S/addr ]; then echo "	inet 192.0.2.2 netmask 0xffffff00"; fi ;;
"wlan0 create "*) : > $S/wlan0
    [ ! -f $S/nocreate ] || { rm -f $S/wlan0; exit 1; }
    echo "Dec  1 10:00:00 generic kernel: cywfm: wlan0 created on cywfm0, address aa:bb:cc:dd:ee:ff" >> $CYWFM_SYSLOG ;;
"wlan0 destroy") rm -f $S/wlan0 $S/wpa.running $S/ifn ;;
esac
exit 0'
stub wpa_supplicant 'echo "wpa_supplicant $*" >> $S/calls
echo "wpa_supplicant" >> $S/order
while getopts BP:i:c: o; do case $o in P) pf=$OPTARG ;; esac; done
/bin/sleep 30 &
echo $! > "$pf"; echo $! > $S/wpa.spawned.pid
: > $S/wpa.running; : > $S/wpa.polls; rm -f $S/ifn
p=$(head -1 $S/plan 2>/dev/null); sed 1d $S/plan > $S/plan.n 2>/dev/null; mv $S/plan.n $S/plan 2>/dev/null
k() { echo "Dec  1 10:00:0$1 generic kernel: cywfm: $2" >> $CYWFM_SYSLOG; }
st() { k 1 "join started: WPA2-PSK, ssid HomeNet, authentication 0, channel 11"; }
ok() { k 2 "join: association status 0 after 79 ms"
       k 2 "event join result: status 0 (success), reason 0, address aa:bb:cc:dd:ee:ff"; }
case $p in
auth-timeout) st; k 1 "join failed: authentication status 2 (timeout), reason 0"; st; ok ;;
none) ;;
*) st; ok ;;
esac
w=$(cat $S/wpacalls 2>/dev/null || echo 0); w=$((w + 1)); echo $w > $S/wpacalls
[ -z "${SENDSIG:-}" ] || [ "$w" != "${SIGAT:-2}" ] || kill -$SENDSIG $PPID
exit 0'
stub wpa_cli 'echo "wpa_cli $*" >> $S/calls
c=$(cat $S/wpa.polls 2>/dev/null || echo 0); c=$((c + 1)); echo $c > $S/wpa.polls
if [ ! -f $S/never ] && [ "$c" -gt "$(cat $S/completedafter 2>/dev/null || echo 3)" ]; then
	echo "wpa_state=COMPLETED"; echo "ssid=HomeNet"
else echo "wpa_state=SCANNING"; fi'
stub dhclient 'echo "dhclient $*" >> $S/calls'

reset() {
	stubsReset
	rm -f "$S"/plan "$S"/wpacalls "$S"/never "$S"/noaddr "$S"/addrafter \
	    "$S"/completedafter "$S"/wpa.* "$S"/ifn "$S"/plan.n
	echo 0 > "$S/sysctl.hw.cywfm.scans"
	echo 4 > "$S/sysctl.hw.cywfm.scan_results"
	cat > "$S/onload" <<'HOOK'
echo "Dec  1 10:00:00 generic kernel: cywfm: version 0.1.0-a, bus mmcbr" >> $CYWFM_SYSLOG
HOOK
	: > "$LOG"
}
run() {		# run loadsPerDelay [env...]
	l=$1
	shift
	env CYWFM_WPA="$CONF" "$@" sh "$FJD" "$l" "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
	return $?
}
bootBack() {
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module loaded" || { echo "FAIL $1: boot module not loaded"; fails=$((fails + 1)); }
	has "$1: network again" "$LOG" "restore: network again"
}

# --- two rounds through 2, 8 and 30 -----------------------------------------------
reset
printf 'ok\nauth-timeout\nok\nok\nok\nauth-timeout\n' > "$S/plan"
echo 3 > "$S/completedafter"
echo 2 > "$S/addrafter"
printf 'hw.cywfm.debug=1\n' > "$S/env"
cp "$S/env" "$S/env.before"
run 2 "CYWFM_TUNE=join_seq_burst=1"
same "plain: exit status 0" "$?" 0
same "plain: six loads" "$(grep -c '^kldload '"$MODDIR"'/test-cywfm.ko' "$S/calls")" 6
has "plain: delay 2 s, first attempt joined 2 of 2" "$LOG" "summary: delay 2 s: loads 2; first attempt joined 2 of 2; reached COMPLETED 2 of 2 (median 3 s); address 2 of 2 (median 5 s)"
has "plain: delay 8 s, first attempt joined 1 of 2" "$LOG" "summary: delay 8 s: loads 2; first attempt joined 1 of 2;"
has "plain: delay 30 s, first attempt joined 1 of 2" "$LOG" "summary: delay 30 s: loads 2; first attempt joined 1 of 2;"
has "plain: loads run" "$LOG" "summary: loads run 6 of 6"
grep -B1 '^wpa_supplicant$' "$S/order" | grep '^sleep' | tr '\n' ' ' > "$WORK/delays"
same "plain: the join starts after the delay, round by round" "$(cat "$WORK/delays")" "sleep 2 sleep 8 sleep 30 sleep 2 sleep 8 sleep 30 "
has "plain: wlan0 created with country GB" "$S/calls" "ifconfig wlan0 create wlandev cywfm0 country GB"
has "plain: up at creation" "$S/calls" "ifconfig wlan0 up"
has "plain: wpa_supplicant with the file" "$S/calls" "-c $CONF"
has "plain: the per-load result" "$LOG" "load 2: COMPLETED after 3 s, address after 5 s, scans0 0, scans=0 scan_results=4 join_ie_differs=- join_ie_rejoins=- join_unsolicited=- ctl_timeouts=- ctl_fw_errors=-"
has "plain: join-summary of the load" "$LOG" "join-summary: start="
has "plain: the retry is seen" "$LOG" "first=auth-timeout"
has "plain: tunable at the first load" "$S/env.load.1" "hw.cywfm.join_seq_burst=1"
has "plain: tunable at the last load" "$S/env.load.6" "hw.cywfm.join_seq_burst=1"
same "plain: kenv as before, the tunable removed" "$(sort "$S/env")" "$(sort "$S/env.before")"
has "plain: the tunable is removed with kenv -u" "$S/kenv" "-u hw.cywfm.join_seq_burst"
bootBack "plain"
hasNot "plain: no dhclient" "$S/calls" "dhclient"
hasNot "plain: no pio_mode" "$S/kenv" "pio_mode"
hasNot "plain: no SSID in the log" "$LOG" "HomeNet"
hasNot "plain: no SSID on the screen" "$OUT" "HomeNet"
hasNot "plain: no MAC in the log" "$LOG" "aa:bb:cc:dd:ee:ff"
same "plain: wpa_supplicant of the last load is stopped" "$(kill -0 "$(cat "$S/wpa.spawned.pid")" 2>/dev/null; echo $?)" 1

# --- never joined, no address ------------------------------------------------------
reset
touch "$S/never"
run 1 CYWFM_DELAYS=2 CYWFM_WPA_WAIT=5
same "never completes: exit status 0" "$?" 0
has "never completes: 0 of 1" "$LOG" "summary: delay 2 s: loads 1; first attempt joined 1 of 1; reached COMPLETED 0 of 1 (median - s); address 0 of 1 (median - s)"
has "never completes: the load is logged" "$LOG" "load 1: COMPLETED after - s, address after - s"
reset
touch "$S/noaddr"
run 1 CYWFM_DELAYS=8 CYWFM_ADDR_WAIT=4
has "no address: COMPLETED counted, address 0" "$LOG" "reached COMPLETED 1 of 1 (median 3 s); address 0 of 1 (median - s)"

# --- an even number of results: the median is the mean of the middle two -------------------
reset
echo 2 > "$S/addrafter"
run 2 CYWFM_DELAYS=2
has "even count: loads 2, median of 3 and 3" "$LOG" "reached COMPLETED 2 of 2 (median 3 s)"

# --- switches ---------------------------------------------------------------------------
reset
run 1 CYWFM_DELAYS=2 CYWFM_UP=0 CYWFM_DHCP=1 CYWFM_COUNTRY=DE CYWFM_JOIN_VARS="scans ctl_timeouts"
same "up 0, dhcp 1: exit status 0" "$?" 0
hasNot "up 0: wlan0 not brought up before the join" "$S/calls" "ifconfig wlan0 up"
has "dhcp 1: dhclient on wlan0" "$S/calls" "dhclient wlan0"
has "country DE" "$S/calls" "country DE"
has "counters named by CYWFM_JOIN_VARS" "$LOG" "scans0 0, scans=0 ctl_timeouts=-"
reset
touch "$S/nocreate"
run 2 CYWFM_DELAYS="2 8"
same "create fails: the run goes on, exit status 0" "$?" 0
has "create fails: logged" "$LOG" "ifconfig wlan0 create failed"
has "create fails: 0 of 2" "$LOG" "summary: delay 2 s: loads 2; first attempt joined 0 of 2; reached COMPLETED 0 of 2"
hasNot "create fails: no join started" "$S/calls" "wpa_supplicant"
reset
echo chipid > "$S/stage"
run 1 CYWFM_DELAYS=2
has "wrong stage: logged" "$LOG" "stage is chipid, not net80211"
reset
echo 3 > "$S/failat"
run 2 CYWFM_DELAYS="2 8"
same "kldload fails at load 3 (the restore is load 4): exit status 1" "$?" 1
has "kldload fails: logged" "$LOG" "kldload failed"
has "kldload fails: summary of the loads so far" "$LOG" "summary: loads run 2 of 4"
bootBack "kldload fails"

# --- guard and refusals -----------------------------------------------------------------
reset
run 1 CYWFM_DELAYS=2 "CYWFM_TUNE=card_guard=0 irq_fix=0"
same "card_guard=0 irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 irq_fix=0: no test module loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0
refuse() {	# refuse "what" env...
	what=$1
	shift
	reset
	run 1 "$@"
	same "$what: exit status 2" "$?" 2
	same "$what: nothing done" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
}
refuse "bad delay" "CYWFM_DELAYS=2 x"
refuse "negative delay" CYWFM_DELAYS=-2
refuse "no delays" "CYWFM_DELAYS= "
refuse "country in lower case" CYWFM_COUNTRY=gb
refuse "up 2" CYWFM_UP=2
refuse "dhcp 2" CYWFM_DHCP=2
refuse "wait text" CYWFM_WPA_WAIT=soon
refuse "bad counter name" "CYWFM_JOIN_VARS=scans;id"
refuse "bad tunable" CYWFM_TUNE=join_seq_burst
reset
sh "$FJD" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "no CYWFM_WPA: exit status 2" "$?" 2
has "no CYWFM_WPA: says so" "$OUT" "CYWFM_WPA must name a readable"
CYWFM_WPA=/nonexistent sh "$FJD" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "unreadable CYWFM_WPA: exit status 2" "$?" 2
env CYWFM_WPA="$CONF" sh "$FJD" 0 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "zero loads: exit status 2" "$?" 2
mkdir "$WORK/alone"
cp "$FJD" "$TOOLS/board-lib.sh" "$TOOLS/kenv-keep.sh" "$WORK/alone/"
env CYWFM_WPA="$CONF" sh "$WORK/alone/first-join-delay.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "join-summary.sh missing: exit status 2" "$?" 2
has "join-summary.sh missing: says what to copy" "$OUT" "join-summary.sh missing"
same "helpers missing: nothing done" "$(cat "$S/calls" | wc -l | tr -d ' ')" 0

# --- signal in the middle of a join -----------------------------------------------------
reset
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
SENDSIG=TERM SIGAT=2
export SENDSIG SIGAT
run 3 CYWFM_DELAYS=2 CYWFM_TUNE=join_seq_burst=1
rc=$?
unset SENDSIG SIGAT
same "TERM: exit status 1" "$rc" 1
has "TERM: logged" "$LOG" "interrupted"
has "TERM: summary of the loads so far" "$LOG" "summary: delay 2 s: loads 1;"
same "TERM: wpa_supplicant stopped" "$(kill -0 "$(cat "$S/wpa.spawned.pid")" 2>/dev/null; echo $?)" 1
same "TERM: kenv as before" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "TERM"

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
