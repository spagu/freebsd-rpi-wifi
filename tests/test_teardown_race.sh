#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/teardown-race-test.sh and of blSync, blPanicCheck and
# blJoinStop of tools/board-lib.sh.  No board: the stubs of
# tests/board_stubs.sh plus wpa_supplicant, wpa_cli, dhclient and an ifconfig
# that records down and destroy, answers `wlan0` readers during a slow
# destroy, bumps the module counters when a down came with the destroy (as
# the race does), writes a Fatal line, exits non-zero or never returns, as
# files in the state directory say.  Covered: the order of each mode (R: no
# wait; W: wait, then the destroy alone; S: readers while wpa_supplicant
# lives), the per-mode summary with denominators, the race hit, not hit and
# not measured lines, a destroy and a down that do not return in
# CYWFM_DESTROY_LIMIT (no restore), Fatal and panic lines (masked), a
# restart, a destroy that fails, a join that does not complete, a failed
# load, create and stage, CYWFM_REQUIRE_DUMP with and without a device, the
# dump check (device, "/dev/null", failing dumpon, newest info.N, kern.panic_
# reboot_wait_time), fsync after each step and the fallback to sync, the old
# log kept as .prev, -p after a stop, a finished run, a hang and no log, the
# refusals, the guard, the masking, and a signal in the middle of a load.  Not
# covered: the real timing of the kernel, the race itself.
#
#   sh tests/test_teardown_race.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
TRT=$TOOLS/teardown-race-test.sh
LOG=$WORK/race.log
OUT=$WORK/race.out
CONF=$WORK/wpa.conf
CRASH=$WORK/crash
echo 'ctrl_interface=/var/run/wpa_supplicant' > "$CONF"
CYWFM_SUMMARY_WAIT=0
CYWFM_CRASH_DIR=$CRASH
export CYWFM_SUMMARY_WAIT CYWFM_CRASH_DIR

# sleep 1 is a twentieth of a second, sleep 0.01 is real, the rest do not wait.
stub sleep 'echo "sleep $*" >> $S/order
case $1 in 0.01) exec /bin/sleep 0.01 ;; 1) exec /bin/sleep 0.05 ;; esac
exit 0'
# ifconfig: files in $S steer it: hang (destroy never returns), hangdown (down
# never returns), destroyrc (exit status of destroy), destroydelay (destroy
# takes 0.3 s and `wlan0` is logged to readerlog meanwhile), raise (a destroy
# after a down bumps vap_delete_waits, vap_delete_wait_ms and ioctl_refused),
# restartsbump, fatal (a Fatal line with a MAC, a network name and a key).
stub ifconfig 'echo "ifconfig $*" >> $S/calls
echo "ifconfig $*" >> $S/order
case "$*" in
"wlan0")
	[ ! -f $S/destroying ] || echo "wlan0" >> $S/readerlog
	if [ -f $S/wpa.running ]; then
		n=$(cat $S/ifn 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/ifn
		[ -f $S/noaddr ] || [ "$n" -le "$(cat $S/addrafter 2>/dev/null || echo 0)" ] || echo "	inet 192.0.2.2 netmask 0xffffff00"
	elif [ -f $S/addr ]; then echo "	inet 192.0.2.2 netmask 0xffffff00"; fi ;;
"wlan0 create "*) : > $S/wlan0; rm -f $S/downseen
    [ ! -f $S/nocreate ] || { rm -f $S/wlan0; exit 1; }
    echo "Dec  1 10:00:00 generic kernel: cywfm: wlan0 created on cywfm0, address aa:bb:cc:dd:ee:ff" >> $CYWFM_SYSLOG ;;
"wlan0 down") : > $S/downseen
    [ ! -f $S/hangdown ] || { echo $$ > $S/hang.pid; exec /bin/sleep 30; } ;;
"wlan0 destroy")
    if [ -f $S/hang ] && [ -f $S/wpa.running ]; then echo $$ > $S/hang.pid; exec /bin/sleep 30; fi
    if [ -f $S/destroydelay ]; then : > $S/destroying; /bin/sleep 0.3; rm -f $S/destroying; fi
    if [ -f $S/wpa.running ]; then
        if kill -0 $(cat $S/wpa.spawned.pid) 2>/dev/null; then echo alive >> $S/wpastate; else echo gone >> $S/wpastate; fi
        if [ -f $S/raise ] && [ -f $S/downseen ]; then
            echo 1 > $S/sysctl.hw.cywfm.vap_delete_waits; echo 12 > $S/sysctl.hw.cywfm.vap_delete_wait_ms
            echo 2 > $S/sysctl.hw.cywfm.ioctl_refused
        fi
        [ ! -f $S/restartsbump ] || echo 1 > $S/sysctl.hw.cywfm.restarts
        [ ! -f $S/fatal ] || echo "Dec  1 10:00:01 generic kernel: Fatal data abort on aa:bb:cc:dd:ee:ff ssid \"HomeNet\" passphrase=hunter2" >> $CYWFM_SYSLOG
    fi
    rm -f $S/wlan0 $S/wpa.running $S/ifn
    exit $(cat $S/destroyrc 2>/dev/null || echo 0) ;;
esac
exit 0'
stub wpa_supplicant 'echo "wpa_supplicant $*" >> $S/calls
echo "wpa_supplicant" >> $S/order
while getopts BP:i:c: o; do case $o in P) pf=$OPTARG ;; esac; done
/bin/sleep 30 &
echo $! > "$pf"; echo $! > $S/wpa.spawned.pid
: > $S/wpa.running; : > $S/wpa.polls; rm -f $S/ifn
exit 0'
stub wpa_cli 'echo "wpa_cli $*" >> $S/calls
[ ! -f $S/destroying ] || echo "wpa_cli" >> $S/readerlog
c=$(cat $S/wpa.polls 2>/dev/null || echo 0); c=$((c + 1)); echo $c > $S/wpa.polls
if [ ! -f $S/never ] && [ "$c" -gt "$(cat $S/completedafter 2>/dev/null || echo 2)" ]; then
	echo "wpa_state=COMPLETED"; echo "ssid=HomeNet"
else echo "wpa_state=SCANNING"; fi'
stub dhclient 'echo "dhclient $*" >> $S/calls'

reset() {
	stubsReset
	rm -f "$S"/never "$S"/noaddr "$S"/addrafter "$S"/completedafter "$S"/wpa.* "$S"/ifn \
	    "$S"/hang "$S"/hangdown "$S"/hang.pid "$S"/destroyrc "$S"/destroydelay \
	    "$S"/destroying "$S"/readerlog "$S"/raise "$S"/restartsbump "$S"/fatal \
	    "$S"/downseen "$S"/wpastate "$S"/havecounters
	rm -rf "$CRASH"
	echo 0 > "$S/addrafter"
	cat > "$S/onload" <<'HOOK'
[ ! -f $S/havecounters ] || for c in vap_delete_waits vap_delete_wait_ms ioctl_refused restarts; do
	echo 0 > $S/sysctl.hw.cywfm.$c
done
HOOK
	rm -f "$LOG" "$LOG.prev"
}
counters() { : > "$S/havecounters"; }
killHung() {	# the stub that never returns, and the wpa_supplicant stand-ins
	[ ! -f "$S/hang.pid" ] || kill "$(cat "$S/hang.pid")" 2>/dev/null
	[ ! -f "$S/wpa.spawned.pid" ] || kill "$(cat "$S/wpa.spawned.pid")" 2>/dev/null
	return 0
}
run() {		# run loadsPerMode [env...]
	l=$1
	shift
	env CYWFM_WPA="$CONF" "$@" sh "$TRT" "$l" "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
	return $?
}
bootBack() {
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module loaded" || { echo "FAIL $1: boot module not loaded"; fails=$((fails + 1)); }
	has "$1: network again" "$LOG" "restore: network again"
}
nCalls() {	# nCalls file fixed-line: lines equal to it
	grep -cxF -- "$2" "$1"
}

# --- modes R and W, two rounds, counters that the race raises ----------------------
reset
counters
touch "$S/raise"
printf 'hw.cywfm.debug=1\n' > "$S/env"
cp "$S/env" "$S/env.before"
echo 15 > "$S/sysctl.kern.panic_reboot_wait_time"
echo /dev/ada0p3 > "$S/dumpdev"
run 2 "CYWFM_TUNE=join_seq_burst=1"
same "plain: exit status 0" "$?" 0
same "plain: four loads" "$(grep -c '^kldload '"$MODDIR"'/test-cywfm.ko' "$S/calls")" 4
has "plain: mode R summary" "$LOG" "summary: mode R: loads run 2 of 2; joined 2 of 2; destroy returned 0 in 2 of 2; hangs 0 of 2; Fatal/panic lines 0; restarts in 0 of 2; vap_delete_waits raised in 2 of 2 (unknown in 0); ioctl_refused 4 in total"
has "plain: mode W summary" "$LOG" "summary: mode W: loads run 2 of 2; joined 2 of 2; destroy returned 0 in 2 of 2; hangs 0 of 2; Fatal/panic lines 0; restarts in 0 of 2; vap_delete_waits raised in 0 of 2 (unknown in 0); ioctl_refused 0 in total"
has "plain: race hit" "$LOG" "summary: race hit: vap_delete_waits raised in 2 of 2 R and S loads"
has "plain: loads run" "$LOG" "summary: loads run 4 of 4"
# Whole seconds from date(1): a destroy of a few ms may cross a second.
hasRe "plain: the load line has the counters" "$LOG" "load 1: R: joined 1, destroy exit 0 in [01] s, vap_delete_waits 0 to 1, vap_delete_wait_ms 0 to 12, ioctl_refused 0 to 2, restarts 0 to 0, new Fatal/panic lines 0"
hasRe "plain: the W load line" "$LOG" "load 2: W: joined 1, destroy exit 0 in [01] s, vap_delete_waits 0 to 0"
same "plain: down only with the destroy of R" "$(nCalls "$S/calls" "ifconfig wlan0 down")" 2
same "plain: pwait only before the destroy of W" "$(grep -c '^pwait ' "$S/order")" 2
same "plain: R loads wait for nothing and run a down, W loads wait and run none" "$(awk '/^wpa_supplicant$/ { if (seg) print p, d; seg = 1; p = d = 0; next }
    /^pwait / { p++ } /^ifconfig wlan0 down$/ { d++ } END { if (seg) print p, d }' "$S/order" | tr '\n' ',')" "0 1,1 0,0 1,1 0,"
same "plain: wpa_supplicant gone at the destroy of every W load" "$(sed -n '2p;4p' "$S/wpastate" | tr '\n' ' ')" "gone gone "
has "plain: join before the teardown" "$S/order" "wpa_supplicant"
has "plain: wlan0 created with country GB" "$S/calls" "ifconfig wlan0 create wlandev cywfm0 country GB"
has "plain: dhclient started" "$S/calls" "dhclient wlan0"
has "plain: pkill of dhclient" "$S/calls" "pkill -f dhclient: wlan0"
has "plain: panic check, device" "$LOG" "panic-check: dump device /dev/ada0p3"
has "plain: panic check, savecore" "$LOG" "panic-check: savecore -C exit status 1 (0 = dump present, 1 = none; [U])"
has "plain: panic check, wait time" "$LOG" "panic-check: kern.panic_reboot_wait_time 15"
has "plain: panic check, no info.N" "$LOG" "panic-check: no info.N in $CRASH"
has "plain: auto_linklocal logged" "$LOG" "net.inet6.ip6.auto_linklocal unknown (logged, not changed)"
[ ! -f "$S/sysctl.set" ] && echo "ok   plain: no sysctl written" || { echo "FAIL plain: sysctl written"; fails=$((fails + 1)); }
has "plain: tunable at the first load" "$S/env.load.1" "hw.cywfm.join_seq_burst=1"
same "plain: kenv as before" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "plain"
hasNot "plain: no pio_mode" "$S/kenv" "pio_mode"
if [ "$(grep -c '^fsync ' "$S/aux.calls")" -ge 12 ] && grep -q "^fsync $LOG\$" "$S/aux.calls"; then
	echo "ok   plain: fsync on the log after the steps"
else echo "FAIL plain: fsync on the log"; fails=$((fails + 1)); fi
same "plain: wpa_supplicant of the last load is stopped" "$(kill -0 "$(cat "$S/wpa.spawned.pid")" 2>/dev/null; echo $?)" 1

# --- not measured, not hit ---------------------------------------------------------------
reset
run 1
same "no counters: exit status 0" "$?" 0
has "no counters: race not measured" "$LOG" "summary: race not measured: the module has no vap_delete_waits counter"
has "no counters: unknown in the mode line" "$LOG" "vap_delete_waits raised in 0 of 1 (unknown in 1)"
has "no counters: the load line" "$LOG" "vap_delete_waits - to -"
reset
counters
run 1 CYWFM_DHCP=0
same "counters, no raise: exit status 0" "$?" 0
has "no raise: race not hit" "$LOG" "summary: race not hit: vap_delete_waits stayed 0 in 1 R and S loads"
hasNot "dhcp 0: no dhclient" "$S/calls" "dhclient"
hasNot "dhcp 0: no pkill" "$S/calls" "pkill"
reset
run 1 CYWFM_RACE_MODES=W
hasNot "W only: no race line" "$LOG" "summary: race"

# --- mode S: readers while the destroy runs ---------------------------------------------
reset
counters
touch "$S/raise" "$S/destroydelay"
run 1 CYWFM_RACE_MODES=S CYWFM_RACE_READERS=3
same "S: exit status 0" "$?" 0
has "S: summary" "$LOG" "summary: mode S: loads run 1 of 1; joined 1 of 1; destroy returned 0 in 1 of 1"
has "S: race hit" "$LOG" "summary: race hit: vap_delete_waits raised in 1 of 1 R and S loads"
if [ "$(grep -c '^wlan0$' "$S/readerlog")" -ge 3 ] && [ "$(grep -c '^wpa_cli$' "$S/readerlog")" -ge 3 ]; then
	echo "ok   S: readers ran during the destroy ($(grep -c '^wlan0$' "$S/readerlog") ifconfig, $(grep -c '^wpa_cli$' "$S/readerlog") wpa_cli)"
else echo "FAIL S: readers did not run during the destroy"; fails=$((fails + 1)); fi
same "S: wpa_supplicant alive at the destroy" "$(head -1 "$S/wpastate")" alive
same "S: down and destroy together" "$(nCalls "$S/calls" "ifconfig wlan0 down")" 1
same "S: no pwait" "$(grep -c '^pwait ' "$S/order")" 0
bootBack "S"

# --- a destroy and a down that do not return ----------------------------------------
reset
touch "$S/hang"
run 2 CYWFM_DESTROY_LIMIT=2
same "hung destroy: exit status 1" "$?" 1
killHung
has "hung destroy: logged with the limit" "$LOG" "HANG: ifconfig wlan0 destroy has not returned after 2 s (load 1, mode R)"
has "hung destroy: says there is no restore" "$LOG" "does not restore, the board needs a reboot"
has "hung destroy: summary" "$LOG" "summary: mode R: loads run 1 of 2; joined 1 of 1; destroy returned 0 in 0 of 1; hangs 1 of 1"
has "hung destroy: loads run" "$LOG" "summary: loads run 1 of 4"
hasNot "hung destroy: no restore" "$S/calls" "boot-cywfm.ko"
same "hung destroy: no unload after the one at the start" "$(grep -c '^kldunload' "$S/calls")" 1
hasNot "hung destroy: the second load is not started" "$LOG" "load 2 of 4"
reset
touch "$S/hangdown"
run 1 CYWFM_DESTROY_LIMIT=2 CYWFM_RACE_MODES=R
same "hung down: exit status 1" "$?" 1
killHung
has "hung down: logged" "$LOG" "HANG: ifconfig wlan0 down has not returned after 2 s (load 1, mode R)"

# --- Fatal and panic lines, a restart, a failed destroy ---------------------------------
reset
touch "$S/fatal"
run 1
same "Fatal line: exit status 1" "$?" 1
has "Fatal line: counted per mode" "$LOG" "summary: mode R: loads run 1 of 1; joined 1 of 1; destroy returned 0 in 1 of 1; hangs 0 of 1; Fatal/panic lines 1;"
has "Fatal line: the line is in the log" "$LOG" "kernel: Dec  1 10:00:01 generic kernel: Fatal data abort"
has "Fatal line: the load line" "$LOG" "new Fatal/panic lines 1"
for f in "$LOG" "$OUT"; do
	hasNot "Fatal line: no MAC address in $(basename "$f")" "$f" "aa:bb:cc:dd:ee:ff"
	hasNot "Fatal line: no network name in $(basename "$f")" "$f" "HomeNet"
	hasNot "Fatal line: no key in $(basename "$f")" "$f" "hunter2"
done
bootBack "Fatal line"
reset
echo "Dec  1 09:00:00 generic kernel: panic: before the run" > "$CYWFM_SYSLOG"
run 1
same "a panic line from before the run is not counted: exit status 0" "$?" 0
reset
counters
touch "$S/restartsbump"
run 1
same "restart: exit status 1" "$?" 1
has "restart: counted" "$LOG" "restarts in 1 of 1"
reset
echo 1 > "$S/destroyrc"
run 1
same "destroy fails: exit status 1" "$?" 1
has "destroy fails: exit status in the line" "$LOG" "destroy exit 1 in"
has "destroy fails: counted" "$LOG" "destroy returned 0 in 0 of 1"

# --- loads that do not get to the teardown --------------------------------------------------
reset
touch "$S/never"
run 1 CYWFM_WPA_WAIT=3 CYWFM_RACE_MODES=R
same "no COMPLETED: exit status 1" "$?" 1
has "no COMPLETED: logged, the teardown runs anyway" "$LOG" "no COMPLETED within 3 s; the teardown runs anyway"
has "no COMPLETED: joined 0" "$LOG" "joined 0 of 1; destroy returned 0 in 1 of 1"
reset
touch "$S/nocreate"
run 1 CYWFM_RACE_MODES=R
same "create fails: exit status 1" "$?" 1
has "create fails: logged" "$LOG" "ifconfig wlan0 create failed"
hasNot "create fails: no join" "$S/calls" "wpa_supplicant"
reset
echo chipid > "$S/stage"
run 1 CYWFM_RACE_MODES=R
same "wrong stage: exit status 1" "$?" 1
has "wrong stage: logged" "$LOG" "stage is chipid, not net80211"
reset
echo 1 > "$S/failat"
run 1 CYWFM_RACE_MODES=R
same "kldload fails: exit status 1" "$?" 1
has "kldload fails: logged" "$LOG" "kldload failed"
bootBack "kldload fails"
reset
echo 5 > "$S/unloadrc"
run 1 CYWFM_RACE_MODES=R
same "kldunload fails: exit status 1" "$?" 1
has "kldunload fails: logged" "$LOG" "kldunload failed"

# --- the dump device ----------------------------------------------------------------------------
reset
run 1 CYWFM_RACE_MODES=W
same "no dump device, not required: exit status 0" "$?" 0
has "no dump device: logged" "$LOG" "panic-check: no dump device (dumpon -l shows none)"
hasNot "no dump device: savecore not run" "$S/aux.calls" "savecore"
reset
echo "/dev/null" > "$S/dumpdev"
run 1 CYWFM_RACE_MODES=W
has "dumpon -l shows /dev/null: no device" "$LOG" "panic-check: no dump device"
reset
echo "/dev/ada0p3" > "$S/dumpdev"; echo 1 > "$S/dumponrc"
run 1 CYWFM_RACE_MODES=W
has "dumpon -l fails: no device" "$LOG" "panic-check: no dump device"
reset
echo "old log" > "$LOG"
run 1 CYWFM_REQUIRE_DUMP=1
same "dump required, none: exit status 2" "$?" 2
has "dump required, none: says so" "$OUT" "CYWFM_REQUIRE_DUMP=1 and no dump device; nothing was loaded"
same "dump required, none: nothing loaded, nothing in kenv" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
same "dump required, none: the old log is untouched" "$(cat "$LOG")" "old log"
reset
echo "/dev/ada0p3" > "$S/dumpdev"; echo 0 > "$S/savecorerc"
mkdir "$CRASH"
printf 'Dump header\n  Panic String: Fatal data abort\n' > "$CRASH/info.0"
printf 'Dump header\n  Panic String: older panic\n' > "$CRASH/info.1"
touch -t 202001010000 "$CRASH/info.1"
run 1 CYWFM_REQUIRE_DUMP=1 CYWFM_RACE_MODES=W
same "dump required, one set: exit status 0" "$?" 0
has "dump required: savecore status 0" "$LOG" "panic-check: savecore -C exit status 0 (0 = dump present, 1 = none; [U])"
has "dump required: the newest info.N and its panic string" "$LOG" "panic-check: newest info.0: Fatal data abort"
has "savecore -C runs without arguments" "$S/aux.calls" "savecore -C"
hasNot "savecore -C is not given the crash directory" "$S/aux.calls" "savecore -C $CRASH"

# --- the old log, fsync and sync ---------------------------------------------------------------
reset
echo "log of the run before" > "$LOG"
run 1 CYWFM_RACE_MODES=W
same "old log kept as .prev" "$(cat "$LOG.prev")" "log of the run before"
hasNot "old log not in the new one" "$LOG" "log of the run before"
reset
rm -f "$bin/fsync"
run 1 CYWFM_RACE_MODES=W
same "no fsync(1): exit status 0" "$?" 0
same "no fsync(1): said once" "$(grep -c 'no fsync(1) on this system' "$LOG")" 1
stub fsync 'echo "fsync $*" >> $S/aux.calls; exit 0'

# --- refusals and the guard --------------------------------------------------------------------
refuse() {	# refuse "what" env...
	what=$1
	shift
	reset
	run 1 "$@"
	same "$what: exit status 2" "$?" 2
	same "$what: nothing done" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
}
refuse "bad mode" "CYWFM_RACE_MODES=R X"
refuse "no modes" "CYWFM_RACE_MODES= "
refuse "readers 0" CYWFM_RACE_READERS=0
refuse "limit text" CYWFM_DESTROY_LIMIT=soon
refuse "wpa wait text" CYWFM_WPA_WAIT=soon
refuse "addr wait 0" CYWFM_ADDR_WAIT=0
refuse "country in lower case" CYWFM_COUNTRY=gb
refuse "dhcp 2" CYWFM_DHCP=2
refuse "require dump 2" CYWFM_REQUIRE_DUMP=2
refuse "bad tunable" CYWFM_TUNE=join_seq_burst
refuse "stop wait text" CYWFM_STOP_WAIT=soon
reset
env CYWFM_WPA="$CONF" sh "$TRT" 0 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "zero loads: exit status 2" "$?" 2
sh "$TRT" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "no CYWFM_WPA: exit status 2" "$?" 2
has "no CYWFM_WPA: says so" "$OUT" "CYWFM_WPA must name a readable"
CYWFM_WPA=/nonexistent sh "$TRT" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "unreadable CYWFM_WPA: exit status 2" "$?" 2
mkdir "$WORK/alone"
cp "$TRT" "$WORK/alone/"
env CYWFM_WPA="$CONF" sh "$WORK/alone/teardown-race-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "board-lib.sh missing: exit status 2" "$?" 2
has "board-lib.sh missing: says what to copy" "$OUT" "board-lib.sh missing"
reset
run 1 "CYWFM_TUNE=card_guard=0 irq_fix=0"
same "card_guard=0 irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 irq_fix=0: no test module loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0

# --- a signal in the middle of a load -------------------------------------------------------
reset
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
SENDSIG=TERM SIGAT=2
export SENDSIG SIGAT
run 3 CYWFM_RACE_MODES=W CYWFM_TUNE=join_seq_burst=1
rc=$?
unset SENDSIG SIGAT
same "TERM: exit status 1" "$rc" 1
has "TERM: logged" "$LOG" "interrupted"
has "TERM: summary of the loads so far" "$LOG" "summary: mode W: loads run 1 of 3"
same "TERM: kenv as before" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "TERM"

# --- -p: what the previous run left ------------------------------------------------------------
reset
mkdir "$CRASH"
{ echo "10:00:00 teardown-race-test: 2 loads per mode of: R W"
  echo "10:00:05 load 3 of 4: mode R"
  echo "10:00:09 load 3: teardown R on aa:bb:cc:dd:ee:ff"; } > "$LOG"
touch -t 202001010000 "$LOG"
printf 'Dump header\n  Panic String: Fatal data abort\n' > "$CRASH/info.2"
cp "$LOG" "$WORK/log.before"
sh "$TRT" -p "$LOG" > "$OUT" 2>&1
same "-p after a stop: exit status 1" "$?" 1
has "-p: the last line, masked" "$OUT" "last line: 10:00:09 load 3: teardown R on xx:xx:xx:xx:xx:xx"
has "-p: the last load" "$OUT" "last load: 10:00:05 load 3 of 4: mode R"
has "-p: no summary" "$OUT" "the run has no summary: it stopped at the last line above"
has "-p: the panic string of the new info.N" "$OUT" "new info.2: Fatal data abort"
hasNot "-p: no MAC address" "$OUT" "aa:bb:cc:dd:ee:ff"
same "-p: nothing loaded, nothing in kenv" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
same "-p: the log is not written" "$(cat "$LOG")" "$(cat "$WORK/log.before")"
same "-p: no .prev made" "$(ls "$LOG.prev" 2>/dev/null | wc -l | tr -d ' ')" 0
touch -t 203001010000 "$LOG"
sh "$TRT" -p "$LOG" > "$OUT" 2>&1
same "-p: an info.N older than the log is not new, but no summary: exit status 1" "$?" 1
has "-p: no new info.N" "$OUT" "no info.N in $CRASH newer than the log"
{ echo "10:00:05 load 1 of 1: mode W"; echo "10:00:30 summary: loads run 1 of 1"; echo "10:00:31 done: 1 loads"; } > "$LOG"
touch -t 203001010000 "$LOG"
sh "$TRT" -p "$LOG" > "$OUT" 2>&1
same "-p after a finished run: exit status 0" "$?" 0
has "-p: the run reached its summary" "$OUT" "the run reached its summary"
{ echo "10:00:05 load 2 of 4: mode S"; echo "10:00:70 HANG: ifconfig wlan0 destroy has not returned after 60 s (load 2, mode S)"; } > "$LOG"
sh "$TRT" -p "$LOG" > "$OUT" 2>&1
same "-p after a hang: exit status 1" "$?" 1
has "-p: the hang is shown" "$OUT" "HANG: ifconfig wlan0 destroy has not returned"
sh "$TRT" -p "$WORK/nolog" > "$OUT" 2>&1
same "-p without a log: exit status 2" "$?" 2
has "-p without a log: says so" "$OUT" "no log at $WORK/nolog"
env CYWFM_LOG="$LOG" sh "$TRT" -p > "$OUT" 2>&1
has "-p with CYWFM_LOG: reads that log" "$OUT" "previous run: $LOG"
sh "$WORK/alone/teardown-race-test.sh" -p "$LOG" > "$OUT" 2>&1
same "-p without board-lib.sh: exit status 2" "$?" 2

# --- blJoinStop: the processes that stay ----------------------------------------------------------
reset
/bin/sleep 30 &
dhp=$!
echo "$dhp" > "$S/dhpids"
stub pkill 'echo "pkill $*" >> $S/calls; exit 0'
run 1 CYWFM_RACE_MODES=W CYWFM_STOP_WAIT=1
same "dhclient stays: the run goes on, exit status 0" "$?" 0
has "dhclient stays: said so" "$LOG" "stop: wpa_supplicant or dhclient still running after 1 s"
kill "$dhp" 2>/dev/null
stub pkill 'echo "pkill $*" >> $S/calls; exit 0'

killHung
echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
