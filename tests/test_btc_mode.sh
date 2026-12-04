#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/btc-mode-test.sh.  No board: the stubs of tests/board_stubs.sh
# plus a fake sysctl-read that answers like the driver should (a value, one
# firmware command per read in ctl_calls, none for a size probe or a refused
# read, EPERM for a user other than root) and that each check can be made to
# contradict through files in the state directory.  Covered: every check
# passing and failing (equal, calls, probe, listing, nonroot, stopped), the
# per-check summary with denominators, the stop_after load, the refusals,
# the tunables, the restore after the end and after a signal, and the
# masking.  The steps after the checks (create without a country, country, up)
# change the value through files, as the firmware does: btc.atload (default
# 1), btc.atcreate, btc.atcountry, btc.atup.  Covered there: equalcreate
# passing and failing, the btc-step lines, the first step with 1 in the
# summary, a failed create, the country.  Not covered: what the firmware or
# the kernel really answer.
#
#   sh tests/test_btc_mode.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
BTC=$TOOLS/btc-mode-test.sh
LOG=$WORK/btc.log
OUT=$WORK/btc.out

# Fake sysctl-read.  Files in $S: btc.value (what a read gives), btc.callsper
# (commands per read, default 1), btc.probecalls (commands per probe, default
# 0), btc.logonread (a read writes a kernel log line).  STUB_USER other than
# root gets EPERM unless STUB_USERPRIV is set.
stub sysctl-read 'n=1; probe=0
while getopts n:b:pvw:m:i:t: o; do
	case $o in n) n=$OPTARG ;; p) probe=1 ;; esac
done
echo "$*" >> $S/reader.args
if [ -n "${STUB_USER:-}" ] && [ -z "${STUB_USERPRIV:-}" ]; then
	echo "phase=all result=EPERM count=$n"; exit 0
fi
per=$(cat $S/btc.callsper 2>/dev/null || echo 1)
[ "$probe" = 0 ] || per=$(cat $S/btc.probecalls 2>/dev/null || echo 0)
c=$(cat $S/sysctl.hw.cywfm.ctl_calls); echo $((c + n * per)) > $S/sysctl.hw.cywfm.ctl_calls
if [ "$probe" = 1 ]; then echo "phase=all result=ok len=4 count=$n"; exit 0; fi
[ ! -f $S/btc.logonread ] || echo "Dec  1 10:00:09 generic kernel: cywfm: btc_mode read" >> $CYWFM_SYSLOG
echo "phase=all result=ok len=4 value=$(cat $S/btc.value) count=$n"'
stub su 'echo "$*" >> $S/su.args
STUB_USER=$2 sh -c "$4"'
CYWFM_SYSCTL_READ=$bin/sysctl-read
export CYWFM_SYSCTL_READ
stub ifconfig 'echo "ifconfig $*" >> $S/calls
v() { [ ! -f $S/btc.$1 ] || cp $S/btc.$1 $S/btc.value; }
case "$*" in
"wlan0") [ -f $S/addr ] && echo "	inet 192.0.2.2 netmask 0xffffff00" ;;
"wlan0 create "*) [ ! -f $S/nocreate ] || exit 1; : > $S/wlan0; v atcreate ;;
"wlan0 country "*) v atcountry ;;
"wlan0 up") v atup ;;
"wlan0 destroy") rm -f $S/wlan0 ;;
esac
exit 0'

reset() {
	stubsReset
	rm -f "$S"/reader.args "$S"/su.args "$S"/btc.* "$S"/nocreate
	echo 100 > "$S/sysctl.hw.cywfm.ctl_calls"
	: > "$S/sysctl.list"
	: > "$S/sysctl.all"
	# A load sets the value: 1 for a full start, -1 with stop_after (no poll
	# thread); fw_get btc_mode/x shows the same word unless btc.fw says otherwise.
	cat > "$S/onload" <<'HOOK'
if grep -q '^hw.cywfm.stop_after=' $S/env; then
	echo -1 > $S/btc.value; echo "${STUB_STOPSTAGE:-firmware}" > $S/stage
else
	cat $S/btc.atload 2>/dev/null > $S/btc.value || echo 1 > $S/btc.value
	echo net80211 > $S/stage
fi
HOOK
	# A write of fw_get=btc_mode/x reads the value as it is now.
	cat > "$S/onset" <<'HOOK'
w=$(cat $S/btc.fw 2>/dev/null || cat $S/btc.value)
echo "btc_mode: 4 bytes, word 0x$w, text \"\"" > $S/sysctl.hw.cywfm.fw_get
HOOK
	: > "$LOG"
}
run() {		# run loads [env...]
	l=$1
	shift
	env "$@" sh "$BTC" "$l" "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
	return $?
}
bootBack() {	# the board is as it booted
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module loaded" || { echo "FAIL $1: boot module not loaded"; fails=$((fails + 1)); }
	has "$1: network again" "$LOG" "restore: network again"
}

# --- every check passes ---------------------------------------------------------
reset
printf 'hw.cywfm.stop_after=ram\nhw.cywfm.debug=1\n' > "$S/env"
cp "$S/env" "$S/env.before"
run 2
same "plain: exit status 0" "$?" 0
for c in equal calls probe listing nonroot equalcreate stopped; do
	has "plain: $c passed 2 of 2" "$LOG" "summary: $c: passed 2 of 2"
done
has "plain: loads run" "$LOG" "summary: loads run 2 of 2"
has "plain: equal shows the values" "$LOG" "equal pass: btc_mode 1, fw_get word 1, btc_mode again 1"
has "plain: calls shows the delta" "$LOG" "calls pass: 10 reads, ctl_calls +10"
has "plain: probes raise nothing" "$LOG" "probe pass: 10 size probes, ctl_calls +0"
has "plain: not in the listings" "$LOG" "listing pass"
has "plain: non-root refused" "$LOG" "nonroot pass: nobody: EPERM, ctl_calls +0"
has "plain: stop_after reads -1 and logs nothing" "$LOG" "stopped pass: stop_after=firmware: 3 reads gave -1, 0 new cywfm log lines"
same "plain: fw_get btc_mode/x written four times per full load" "$(grep -c '^hw.cywfm.fw_get=btc_mode/x$' "$S/sysctl.set")" 8
has "plain: equalcreate shows the values" "$LOG" "equalcreate pass: after create: btc_mode 1, fw_get word 1"
has "plain: the steps, all 1" "$LOG" "load 1: btc-step: load=1 create=1 country=1 up=1"
has "plain: the steps of the firmware word" "$LOG" "load 1: btc-step fw: load=1 create=1 country=1 up=1"
has "plain: the first 1 is at load" "$LOG" "summary: btc_mode first 1 at: load 2, create 0, country 0, up 0, never 0 of 2 loads"
has "plain: create without a country" "$S/calls" "ifconfig wlan0 create wlandev cywfm0"
hasNot "plain: no country in the create" "$S/calls" "create wlandev cywfm0 country"
has "plain: country GB" "$S/calls" "ifconfig wlan0 country GB"
same "plain: create, country, up in this order" "$(grep -n '^ifconfig wlan0 \(create\|country\|up\)' "$S/calls" | head -3 | sed 's/^[0-9]*:ifconfig wlan0 \([a-z]*\).*/\1/' | tr '\n' ' ')" "create country up "
same "plain: wlan0 destroyed after each load, at the start and at the restore" "$(grep -c '^ifconfig wlan0 destroy$' "$S/calls")" 4
has "plain: reads of 4 bytes, no sysctl(8)" "$S/reader.args" "-n 1 -b 4 -v hw.cywfm.btc_mode"
has "plain: size probes" "$S/reader.args" "-p -n 10 hw.cywfm.btc_mode"
has "plain: su to the user" "$S/su.args" "-m nobody -c"
hasNot "plain: full load without stop_after" "$S/env.load.1" "stop_after"
has "plain: stop_after on the second load" "$S/env.load.2" "hw.cywfm.stop_after=firmware"
hasNot "plain: full load again without it" "$S/env.load.3" "stop_after"
has "plain: stop_after on the fourth load" "$S/env.load.4" "hw.cywfm.stop_after=firmware"
same "plain: kenv as before (stop_after back to ram, debug 1)" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "plain"

# --- each check fails when it should ---------------------------------------------
reset
echo 0 > "$S/btc.fw"
run 2
same "fw_get differs: exit status 1" "$?" 1
has "fw_get differs: equal failed 0 of 2" "$LOG" "summary: equal: passed 0 of 2"
has "fw_get differs: both values shown" "$LOG" "equal fail: btc_mode 1, fw_get word 0, btc_mode again 1"
has "fw_get differs: equalcreate failed too" "$LOG" "summary: equalcreate: passed 0 of 2"
has "fw_get differs: the other checks still passed" "$LOG" "summary: calls: passed 2 of 2"
bootBack "fw_get differs"

reset
echo 2 > "$S/btc.callsper"
run 1
same "two commands per read: exit status 1" "$?" 1
has "two commands per read: named" "$LOG" "calls fail: 10 reads, ctl_calls +20 (expected +10)"

reset
echo 1 > "$S/btc.probecalls"
run 1
same "probe sends commands: exit status 1" "$?" 1
has "probe sends commands: named" "$LOG" "probe fail: 10 size probes, ctl_calls +10 (expected +0)"

reset
echo "hw.cywfm.btc_mode: 1" > "$S/sysctl.list"
run 1
same "in the listing: exit status 1" "$?" 1
has "in the listing: named" "$LOG" "listing fail: in sysctl hw.cywfm 1 line(s), in sysctl -a 0 line(s)"
reset
echo "hw.cywfm.fw_get: btc_mode: 4 bytes, word 0x1, text \"\"" > "$S/sysctl.list"
run 1
same "fw_get line in the listing is not the OID: exit status 0" "$?" 0
has "fw_get line in the listing is not the OID: passes" "$LOG" "listing pass: not in sysctl hw.cywfm (0 lines)"
reset
echo "hw.cywfm.btc_mode: 1" > "$S/sysctl.all"
run 1
same "in sysctl -a: exit status 1" "$?" 1

reset
STUB_USERPRIV=1
export STUB_USERPRIV
run 1
rc=$?
unset STUB_USERPRIV
same "non-root read allowed: exit status 1" "$rc" 1
has "non-root read allowed: named" "$LOG" "nonroot fail: nobody:"
reset
run 1 CYWFM_USER=daemon
has "another user" "$S/su.args" "-m daemon -c"

reset
touch "$S/btc.logonread"
run 1
same "a log line from a read: exit status 1" "$?" 1
has "a log line from a read: stopped failed" "$LOG" "stopped fail: stop_after=firmware"
has "a log line from a read: counted" "$LOG" "1 new cywfm log lines"
reset
STUB_STOPSTAGE=firmware
cat > "$S/onload" <<'HOOK'
echo 1 > $S/btc.value
echo net80211 > $S/stage
echo "btc_mode: 4 bytes, word 0x1, text \"\"" > $S/sysctl.hw.cywfm.fw_get
HOOK
run 1
same "a read gives 1 without a poll thread: exit status 1" "$?" 1
has "a read gives 1 without a poll thread: stopped failed" "$LOG" "stopped fail"

reset
cat > "$S/onload" <<'HOOK'
echo chipid > $S/stage
echo 1 > $S/btc.value
HOOK
run 1
same "wrong stage: exit status 1" "$?" 1
has "wrong stage: named" "$LOG" "equal fail: stage is chipid, not net80211"
reset
run 1 CYWFM_STAGE=chipid
has "stage asked for" "$LOG" "equal fail: stage is net80211, not chipid"

# --- the steps after the load ----------------------------------------------------
reset
echo 0 > "$S/btc.atload"; echo 1 > "$S/btc.atcreate"
run 2
same "0 at load, 1 at create: exit status 0" "$?" 0
has "0 at load, 1 at create: the step line" "$LOG" "load 1: btc-step: load=0 create=1 country=1 up=1"
has "0 at load, 1 at create: first 1 at create" "$LOG" "summary: btc_mode first 1 at: load 0, create 2, country 0, up 0, never 0 of 2 loads"
has "0 at load, 1 at create: equalcreate" "$LOG" "equalcreate pass: after create: btc_mode 1, fw_get word 1"
reset
echo 0 > "$S/btc.atload"; echo 0 > "$S/btc.atcreate"; echo 1 > "$S/btc.atcountry"
run 1
has "1 at country" "$LOG" "load 1: btc-step: load=0 create=0 country=1 up=1"
has "1 at country: counted" "$LOG" "create 0, country 1, up 0, never 0 of 1 loads"
reset
echo 0 > "$S/btc.atload"; echo 0 > "$S/btc.atcreate"; echo 0 > "$S/btc.atcountry"; echo 1 > "$S/btc.atup"
run 1
has "1 at up: counted" "$LOG" "country 0, up 1, never 0 of 1 loads"
reset
echo 0 > "$S/btc.atload"
run 1
same "0 at every step: exit status 0 (a measurement, not a failure)" "$?" 0
has "0 at every step: never" "$LOG" "up 0, never 1 of 1 loads"
has "0 at every step: the step line" "$LOG" "load 1: btc-step: load=0 create=0 country=0 up=0"
reset
echo 0 > "$S/btc.atload"; echo 1 > "$S/btc.atcreate"; echo 0 > "$S/btc.fw"
run 1
same "fw_get stays 0 after create: exit status 1" "$?" 1
has "fw_get stays 0 after create: equalcreate failed" "$LOG" "equalcreate fail: after create: btc_mode 1, fw_get word 0"
has "fw_get stays 0 after create: both lines" "$LOG" "load 1: btc-step fw: load=0 create=0 country=0 up=0"
reset
touch "$S/nocreate"
run 1
same "create fails: exit status 1" "$?" 1
has "create fails: named" "$LOG" "equalcreate fail: ifconfig wlan0 create failed"
has "create fails: no step line" "$LOG" "btc-step: not run, create failed"
has "create fails: counted as never" "$LOG" "never 1 of 1 loads"
reset
run 1 CYWFM_COUNTRY=DE
has "country DE" "$S/calls" "ifconfig wlan0 country DE"
hasNot "country DE: not GB" "$S/calls" "country GB"

# --- reads and tunables -------------------------------------------------------------
reset
run 1 CYWFM_READS=3 CYWFM_STOP_AFTER=identified CYWFM_TUNE="join_seq_burst=1"
same "reads 3, stop_after identified: exit status 0" "$?" 0
has "reads 3" "$LOG" "calls pass: 3 reads, ctl_calls +3"
has "stop_after identified on the second load" "$S/env.load.2" "hw.cywfm.stop_after=identified"
has "tunable on every load" "$S/env.load.1" "hw.cywfm.join_seq_burst=1"
has "tunable on the stop load" "$S/env.load.2" "hw.cywfm.join_seq_burst=1"
same "the tunable is gone again" "$(grep -c . "$S/env")" 0
reset
run 1 CYWFM_TUNE="card_guard=0 irq_fix=0"
same "card_guard=0 and irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 and irq_fix=0: no test module loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0

# --- refusals ---------------------------------------------------------------------------
refuse() {	# refuse "what" env...
	what=$1
	shift
	reset
	run 1 "$@"
	same "$what: exit status 2" "$?" 2
	same "$what: nothing done" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
}
refuse "reads 0" CYWFM_READS=0
refuse "reads text" CYWFM_READS=ten
refuse "bad stop_after" "CYWFM_STOP_AFTER=a b"
refuse "bad user" "CYWFM_USER=root;id"
refuse "country in lower case" CYWFM_COUNTRY=gb
refuse "bad tunable" CYWFM_TUNE=novalue
reset
sh "$BTC" 0 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "zero loads: exit status 2" "$?" 2
mkdir "$WORK/alone"
cp "$BTC" "$WORK/alone/"
sh "$WORK/alone/btc-mode-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "board-lib.sh missing: exit status 2" "$?" 2
has "board-lib.sh missing: says so" "$OUT" "board-lib.sh missing"

# --- masking and signal ----------------------------------------------------------------
reset
echo 'MAC aa:bb:cc:dd:ee:ff ssid "HomeNet" passphrase=hunter2' > "$S/sysctl.hw.cywfm.version"
run 1
same "masking: exit status 0" "$?" 0
for f in "$LOG" "$OUT"; do
	hasNot "masking: no MAC address in $(basename "$f")" "$f" "aa:bb:cc:dd:ee:ff"
	hasNot "masking: no network name in $(basename "$f")" "$f" "HomeNet"
	hasNot "masking: no key in $(basename "$f")" "$f" "hunter2"
done

reset
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
SENDSIG=TERM SIGAT=3
export SENDSIG SIGAT
run 3
rc=$?
unset SENDSIG SIGAT
same "TERM: exit status 1" "$rc" 1
has "TERM: logged" "$LOG" "interrupted"
has "TERM: summary" "$LOG" "summary: loads run"
same "TERM: kenv as before" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "TERM"

reset
echo 5 > "$S/unloadrc"
run 1
same "kldunload fails: exit status 1" "$?" 1
has "kldunload fails: logged" "$LOG" "kldunload failed"

reset
STUB_NOADDR=1
export STUB_NOADDR
run 1
rc=$?
unset STUB_NOADDR
same "no address after the restore: exit status 1" "$rc" 1
has "no address after the restore: logged" "$LOG" "the board is not restarted by this script"

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
