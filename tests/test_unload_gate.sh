#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/unload-gate-test.sh and, through it, of tools/board-lib.sh
# (restore, tunables, guard, masking).  No board: kldload, kldunload, kenv,
# sysctl, ifconfig, service and the reader are stubs (tests/board_stubs.sh).
# The fake reader prints canned outcome lines when it gets SIGTERM, as
# tools/sysctl-read does; the fake time prints the duration.  Covered:
# argument refusals before anything changes, the per-cycle report (return
# code, duration, outcomes by phase), a failed unload, a result that is not
# allowed, the buffer size and the fw_get write passed to the reader, the
# tunables and their restore, the refusal of card_guard=0 with irq_fix=0, a
# new panic line, the masking of MAC address, network name and key, the
# restore (boot module, kenv, network) after a normal end, a failed cycle, a
# signal during the unload and no address, and that no file of the board
# configuration is written.  Not covered: the real errno values, the real
# duration, what a board does while the module is gone.
#
#   sh tests/test_unload_gate.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
GATE=$TOOLS/unload-gate-test.sh
LOG=$WORK/gate.log
OUT=$WORK/gate.out

# Fake sysctl-read: records its arguments, runs until TERM, then prints the
# lines of $S/reader.out.<load number> (else $S/reader.out).
stub sysctl-read 'echo "$*" >> $S/reader.args
trap '"'"'n=$(cat $S/loads); f=$S/reader.out.$n; [ -f $f ] || f=$S/reader.out; cat $f 2>/dev/null; exit 0'"'"' TERM
while :; do /bin/sleep 0.05; done'
stub time 'shift
"$@"; rc=$?
echo "real $(cat $S/unloadsecs 2>/dev/null || echo 0.50)" >&2
echo "user 0.00" >&2
[ -z "${SENDSIG:-}" ] || kill -$SENDSIG $PPID
exit $rc'
CYWFM_SYSCTL_READ=$bin/sysctl-read
CYWFM_TIME=$bin/time
CYWFM_AFTER=0
CYWFM_DWELL=0
export CYWFM_SYSCTL_READ CYWFM_TIME CYWFM_AFTER CYWFM_DWELL

canned() {	# the readers' report of every cycle
	cat > "$S/reader.out" <<'EOF'
phase=out result=ok len=4 value=1 count=1200
phase=in result=ENXIO count=306
phase=in result=ok len=4 value=1 count=3
phase=out result=ENOENT count=800
EOF
}
run() {		# run cycles [env assignments...]: the script, as root would
	cyc=$1
	shift
	env "$@" sh "$GATE" "$cyc" "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
	return $?
}
reset() {
	stubsReset
	rm -f "$S"/reader.args "$S"/reader.out* "$S"/unloadsecs
	canned
	: > "$LOG"
}
envAfterEqualsBefore() {	# the kenv environment is as it was
	same "$1" "$(sort "$S/env")" "$(sort "$S/env.before")"
}

# --- plain run: 2 cycles --------------------------------------------------------
reset
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
run 2 X=1
same "plain: exit status 0" "$?" 0
has "plain: kldunload return code and duration" "$LOG" "cycle 1: kldunload returned 0 after 0.50 s"
has "plain: outcomes inside the window" "$LOG" "in: "
has "plain: ENXIO count inside" "$LOG" "ENXIO=1224"
has "plain: ok with its length and value inside" "$LOG" "ok/len4/value1=12"
has "plain: ok outside" "$LOG" "ok/len4/value1=4800"
has "plain: ENOENT outside" "$LOG" "ENOENT=3200"
has "plain: ENXIO count named" "$LOG" "ENXIO inside the window 1224"
has "plain: no panic" "$LOG" "new panic lines 0"
has "plain: every result allowed" "$LOG" "results not allowed: none"
has "plain: summary with denominators" "$LOG" "summary: cycles passed 2 of 2 (of 2 asked); ENXIO inside the unload window in 2 of 2; longest kldunload 0.50 s"
has "plain: restore, boot module loaded" "$S/calls" "kldload $MODDIR/boot-cywfm.ko"
has "plain: restore, network started" "$S/order" "service netif start wlan0"
has "plain: network again" "$LOG" "restore: network again"
[ -f "$S/bootloaded" ] && echo "ok   plain: boot module is loaded at the end" || { echo "FAIL plain: boot module is not loaded"; fails=$((fails + 1)); }
envAfterEqualsBefore "plain: kenv as before"
same "plain: 4 readers per cycle by default, 2 cycles" "$(wc -l < "$S/reader.args" | tr -d ' ')" 8
has "plain: reader reads chip_state with 4096 bytes and the marker" "$S/reader.args" "-n 0 -b 4096 -i 1000 -m "
has "plain: reader OID" "$S/reader.args" " hw.cywfm.chip_state"
same "plain: the test module was loaded twice" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 2
same "plain: unloaded each cycle and once more at the restore only if loaded" "$(grep -c '^kldunload' "$S/calls")" 3
hasNot "plain: debug tunable not set" "$S/kenv" "hw.cywfm.debug=0"
hasNot "plain: no pio_mode" "$S/kenv" "pio_mode"

# --- readers, OID, buffer, write ------------------------------------------------
reset
run 1 CYWFM_READ=btc_mode CYWFM_READERS=2 CYWFM_BUFSIZE=100 CYWFM_ALLOW="ENOMEM ENXIO ENOENT ok"
same "btc_mode: exit status 0" "$?" 0
same "btc_mode: 2 readers" "$(wc -l < "$S/reader.args" | tr -d ' ')" 2
has "btc_mode: OID" "$S/reader.args" " hw.cywfm.btc_mode"
has "btc_mode: buffer of 100 bytes" "$S/reader.args" "-b 100 "
reset
run 1 CYWFM_READ=fw_get CYWFM_FW_VAR=counters/x
same "fw_get: exit status 0" "$?" 0
has "fw_get: the write of the slow variable" "$S/reader.args" "-w counters/x hw.cywfm.fw_get"
hasNot "fw_get: not a read with -w missing" "$S/reader.args" " hw.cywfm.chip_state"

# a 100 byte buffer on chip_state must give ENOMEM and nothing else
reset
cat > "$S/reader.out" <<'EOF'
phase=out result=ENOMEM count=900
phase=in result=ENXIO count=40
phase=out result=ENOENT count=500
EOF
run 1 CYWFM_BUFSIZE=100 CYWFM_ALLOW="ENOMEM ENXIO ENOENT"
same "ENOMEM allowed: exit status 0" "$?" 0
has "ENOMEM allowed: reported" "$LOG" "ENOMEM=3600"
run 1 CYWFM_BUFSIZE=100
same "ENOMEM with the default allow list: exit status 1" "$?" 1
has "ENOMEM not allowed: named" "$LOG" "results not allowed: ENOMEM"
has "ENOMEM not allowed: cycle failed" "$LOG" "cycle 1: FAILED"
has "ENOMEM not allowed: the board is restored" "$LOG" "restore: network again"

# --- results that fail a cycle --------------------------------------------------
reset
printf 'phase=in result=other errno=13 count=2\nphase=in result=ENXIO count=5\n' > "$S/reader.out.2"
run 2
same "other errno in cycle 2: exit status 1" "$?" 1
has "other errno: summary 1 of 2" "$LOG" "summary: cycles passed 1 of 2"
has "other errno: named" "$LOG" "results not allowed: other"
reset
echo 3 > "$S/unloadrc"
echo 2 > "$S/unloadat"
run 3
same "kldunload fails: exit status 1" "$?" 1
has "kldunload fails: return code logged" "$LOG" "kldunload returned 3"
has "kldunload fails: the run stops after cycle 1" "$LOG" "summary: cycles passed 0 of 1 (of 3 asked)"
same "kldunload fails: the test module loaded once" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 1
reset
echo 1 > "$S/failat"
run 2
same "kldload fails: exit status 1" "$?" 1
has "kldload fails: logged" "$LOG" "cycle 1: kldload failed"
[ -f "$S/bootloaded" ] && echo "ok   kldload fails: boot module loaded again" || { echo "FAIL kldload fails: boot module not loaded"; fails=$((fails + 1)); }
reset
echo 2 > "$S/failat"
run 1
same "boot module does not load at the restore: exit status 1" "$?" 1
has "boot module does not load: logged" "$LOG" "restore: kldload of the boot module failed"
reset
cat > "$S/onunload" <<'EOF'
echo "[  12.3] panic: something" >> $S/dmesg
EOF
run 1
same "a new panic line: exit status 1" "$?" 1
has "a new panic line: counted" "$LOG" "new panic lines 1"
reset
echo "old panic: seen before the run" > "$S/dmesg"
run 1
same "an old panic line is not new: exit status 0" "$?" 0

# --- duration without /usr/bin/time ---------------------------------------------
reset
run 1 CYWFM_TIME=/nonexistent/time
same "no time(1): exit status 0" "$?" 0
has "no time(1): whole seconds from date" "$LOG" "kldunload returned 0 after 0 s"

# --- tunables ---------------------------------------------------------------------
reset
printf 'hw.cywfm.debug=1\nhw.cywfm.join_seq_burst=0\n' > "$S/env"
cp "$S/env" "$S/env.before"
run 2 CYWFM_TUNE="debug=0 join_seq_burst=1 card_guard=1"
same "tunables: exit status 0" "$?" 0
has "tunables: set for the first load" "$S/env.load.1" "hw.cywfm.join_seq_burst=1"
has "tunables: debug 0 at the load" "$S/env.load.1" "hw.cywfm.debug=0"
has "tunables: set for the second load" "$S/env.load.2" "hw.cywfm.debug=0"
envAfterEqualsBefore "tunables: operator's values back, a new one removed again"
has "tunables: the one that was unset is removed" "$S/kenv" "-u hw.cywfm.card_guard"
reset
run 1 CYWFM_TUNE="card_guard=0 irq_fix=0"
same "card_guard=0 and irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 and irq_fix=0: the module is not loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0
has "card_guard=0 and irq_fix=0: said so" "$LOG" "refused: hw.cywfm.card_guard and hw.cywfm.irq_fix are both 0"
[ -f "$S/bootloaded" ] || [ -f "$S/loaded" ] && echo "ok   card_guard=0 and irq_fix=0: board restored" || { echo "FAIL board not restored"; fails=$((fails + 1)); }
same "card_guard=0 and irq_fix=0: kenv restored to empty" "$(grep -c . "$S/env")" 0
reset
echo "hw.cywfm.irq_fix=0" > "$S/env"
run 1 CYWFM_TUNE="card_guard=0"
same "irq_fix 0 from loader.conf with card_guard=0: exit status 2" "$?" 2
reset
run 1 CYWFM_TUNE="card_guard=0"
same "card_guard=0 alone: exit status 0" "$?" 0

# --- refusals before anything changes -----------------------------------------------
refuse() {	# refuse "what" env...
	what=$1
	shift
	reset
	run 1 "$@"
	same "$what: exit status 2" "$?" 2
	same "$what: no module call, no kenv change" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
}
refuse "unknown OID" CYWFM_READ=bogus
refuse "no readers" CYWFM_READERS=0
refuse "readers not a number" CYWFM_READERS=x
refuse "buffer not a number" CYWFM_BUFSIZE=-3
refuse "bad variable name" CYWFM_READ=fw_get "CYWFM_FW_VAR=a b;c"
refuse "tunable without a value" CYWFM_TUNE=join_seq_burst
refuse "tunable with a path" CYWFM_TUNE=../x=1
refuse "tunable with a shell character" 'CYWFM_TUNE=a=1;rm'
reset
env CYWFM_SYSCTL_READ="" sh "$GATE" 0 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "zero cycles: exit status 2" "$?" 2
# helpers missing next to the script: nothing is done
mkdir "$WORK/alone"
cp "$GATE" "$WORK/alone/"
reset
sh "$WORK/alone/unload-gate-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "board-lib.sh missing: exit status 2" "$?" 2
has "board-lib.sh missing: says what to copy" "$OUT" "board-lib.sh missing"
cp "$TOOLS/board-lib.sh" "$WORK/alone/"
sh "$WORK/alone/unload-gate-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "kenv-keep.sh missing: exit status 2" "$?" 2
has "kenv-keep.sh missing: says what to copy" "$OUT" "kenv-keep.sh missing"
cp "$TOOLS/kenv-keep.sh" "$WORK/alone/"
env CYWFM_SYSCTL_READ="" sh "$WORK/alone/unload-gate-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "no sysctl-read: exit status 2" "$?" 2
has "no sysctl-read: says how to build it" "$OUT" "cc -O2 -o sysctl-read"
same "helpers missing: no module call" "$(cat "$S/calls" | wc -l | tr -d ' ')" 0

# --- masking -------------------------------------------------------------------------
reset
echo 'MAC aa:bb:cc:dd:ee:ff ssid "HomeNet" psk=hunter2' > "$S/sysctl.hw.cywfm.version"
run 1
same "masking: exit status 0" "$?" 0
for f in "$LOG" "$OUT"; do
	hasNot "masking: no MAC address in $(basename "$f")" "$f" "aa:bb:cc:dd:ee:ff"
	hasNot "masking: no network name in $(basename "$f")" "$f" "HomeNet"
	hasNot "masking: no key in $(basename "$f")" "$f" "hunter2"
done
has "masking: the MAC address is replaced" "$LOG" "xx:xx:xx:xx:xx:xx"

# --- signal in the middle of the unload ------------------------------------------------
reset
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
SENDSIG=TERM SIGAT=1
export SENDSIG SIGAT
run 3
rc=$?
unset SENDSIG SIGAT
same "TERM: exit status 1" "$rc" 1
has "TERM: logged" "$LOG" "interrupted"
has "TERM: summary written" "$LOG" "summary: cycles passed"
has "TERM: network again" "$LOG" "restore: network again"
[ -f "$S/bootloaded" ] && echo "ok   TERM: boot module loaded" || { echo "FAIL TERM: boot module not loaded"; fails=$((fails + 1)); }
envAfterEqualsBefore "TERM: kenv as before"
same "TERM: no reader left running" "$(pgrep -f "$bin/sysctl-read" | wc -l | tr -d ' ')" 0

# --- signal while the boot module is loaded at the restore (load 2) -------------------
reset
canned
echo 'hw.cywfm.debug=1' > "$S/env"
cp "$S/env" "$S/env.before"
cat > "$S/onload" <<'EOS'
[ "$n" != 2 ] || kill -TERM $PPID
EOS
run 1
rc=$?
same "TERM in the restore: exit status 0 (the run itself was good)" "$rc" 0
same "TERM in the restore: boot module loaded once" "$(grep -c 'kldload .*boot-cywfm.ko' "$S/calls")" 1
same "TERM in the restore: network started once" "$(grep -c 'netif start wlan0' "$S/order")" 1
has "TERM in the restore: network again" "$LOG" "restore: network again"
envAfterEqualsBefore "TERM in the restore: kenv as before"

# --- no address after the restore ------------------------------------------------------
reset
STUB_NOADDR=1
export STUB_NOADDR
run 1
rc=$?
unset STUB_NOADDR
same "no address: exit status 1" "$rc" 1
has "no address: logged, the board is not restarted" "$LOG" "no address on wlan0 after 4 s (CYWFM_NET_WAIT=4); the board is not restarted by this script"
hasNot "no address: shutdown never called" "$S/calls" "shutdown"
reset
rm -f "$CYWFM_BOOT_MODULE"
run 1
same "no boot module file: exit status 0" "$?" 0
has "no boot module file: logged" "$LOG" "restore: no boot module at"
: > "$CYWFM_BOOT_MODULE"

# --- the scripts write no configuration file --------------------------------------------
for f in unload-gate-test.sh btc-mode-test.sh first-join-delay.sh board-lib.sh; do
	if grep -v '^[[:space:]]*#' "$TOOLS/$f" | grep -E '(>|tee|sed -i|cp |mv )[^|]*(rc\.conf|loader\.conf|/boot/modules)' | grep -qv 'blBootModule'; then
		echo "FAIL $f writes a boot configuration file"; fails=$((fails + 1))
	else echo "ok   $f writes no boot configuration file"; fi
	if grep -v '^[[:space:]]*#' "$TOOLS/$f" | grep -q 'pio_mode'; then
		echo "FAIL $f sets pio_mode"; fails=$((fails + 1))
	else echo "ok   $f does not touch pio_mode"; fi
	sh -n "$TOOLS/$f" && echo "ok   sh -n $f" || { echo "FAIL sh -n $f"; fails=$((fails + 1)); }
done

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
