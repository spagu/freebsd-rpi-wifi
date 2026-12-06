#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/sae-test.sh.  No board: the stubs of tests/board_stubs.sh,
# a model of the module (tests/fixtures/sae-model.sh: sae_cap and the log
# lines of a load for a given sae, mfp and firmware route), a fake
# reload-test.sh that writes the cycle lines of tools/reload-test.sh from the
# model, a fake sae-probe, and a fw_get that answers from files.  Covered:
# the refusals (board, numbers, B3 to B5 without CYWFM_SAE_AP=1, zero2w with
# an access point, missing helpers and probe, tunables sae and mfp,
# card_guard and irq_fix both 0); P1 to P3 passing and failing; P2 partial
# without the write, with the write, with a refused read, a short answer, a
# halt; B1 and B2 on each board passing and every check failing; B3 to B5 with
# a stub probe; the counts with denominators in the summary and the exit
# status; kenv, boot module and network after the run, a signal, a failed
# load; the masking, the dump file and that no boot file or pio_mode is
# touched.  Not covered: what the firmware, sae-probe and the real
# reload-test.sh print.
#
#   sh tests/test_sae_test.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
SAE=$WORK/tools/sae-test.sh
LOG=$WORK/sae.log
OUT=$WORK/sae.out
mkdir "$WORK/tools"
for f in board-lib.sh kenv-keep.sh sae-test.sh; do cp "$TOOLS/$f" "$WORK/tools/$f"; done
: > "$WORK/tools/join-summary.sh"
: > "$WORK/tools/join-count.awk"
CYWFM_SAE_SYSLOG_WAIT=0
SSID="Secret Net"
BSSID=aa:bb:cc:dd:ee:ff
CYWFM_SAE_PROBE=$bin/sae-probe
STUB_ROUTE=1
export CYWFM_SAE_SYSLOG_WAIT CYWFM_SAE_PROBE STUB_ROUTE
# A short real sleep: the probe of B5 runs in the background.
stub sleep '/bin/sleep 0.02'

# The model: files in $S say what the "board" does.
cp "$REPO/tests/fixtures/sae-model.sh" "$S/model.sh"
cat > "$WORK/tools/reload-test.sh" <<'FAKE'
#!/bin/sh
# Fake of tools/reload-test.sh: the cycle lines it would log.
S=@S@
. $S/model.sh
cycles=$1
log=$3
echo "$*" >> $S/reload.calls
env | grep '^CYWFM_' | sort >> $S/reload.env
cp $S/env $S/reload.kenv
: > "$log"
i=1
while [ "$i" -le "$cycles" ]; do
	echo "10:00:00 cycle $i: kldload" >> "$log"
	modelLines | sed "s/^/10:00:01 cycle $i: /" >> "$log"
	cap=$(modelCap)
	nz=0; for n in $(cat $S/rl.nonzero 2>/dev/null); do [ "$n" != "$i" ] || nz=1; done
	echo "10:00:02 cycle $i: counters: fc_mask: 0 sae_cap: $cap sae_requests: $nz sae_aborts: 0 sae_rx: 0 sae_rx_dropped: 0 sae_tx: 0 sae_tx_refused: 0 sae_status: 0 sae_tx_status: 0 scan_busy: 0 " >> "$log"
	sc=3; for n in $(cat $S/rl.noscan 2>/dev/null); do [ "$n" != "$i" ] || sc=0; done
	[ "${CYWFM_SCAN:-0}" != 1 ] || echo "10:00:03 cycle $i: scan lists $sc network(s), firmware 7.45.286" >> "$log"
	ok=1; for n in $(cat $S/rl.nojoin 2>/dev/null); do [ "$n" != "$i" ] || ok=0; done
	if [ $ok = 1 ]; then echo "10:00:03 cycle $i: address after 0 s: 1, router 192.0.2.1, channel 1 status: associated " >> "$log"
	else echo "10:00:03 cycle $i: address after 120 s: 0, router none, channel 1 status: no " >> "$log"; fi
	# rl.nolines: the module lines of the cycle did not reach the log.
	for n in $(cat $S/rl.nolines 2>/dev/null); do [ "$n" != "$i" ] || ok=none; done
	if [ $ok = none ]; then echo "10:00:04 cycle $i: join-summary: start=- version=- first=none attempts=0 ok_attempt=- ok_secs=- busy=0" >> "$log"
	elif [ $ok = 1 ]; then echo "10:00:04 cycle $i: join-summary: start=Dec_1_10:00:00 version=0.22.14-t91 first=ok attempts=1 ok_attempt=1 ok_secs=5" >> "$log"
	else echo "10:00:04 cycle $i: join-summary: start=Dec_1_10:00:00 version=0.22.14-t91 first=auth-timeout attempts=3 ok_attempt=- ok_secs=-" >> "$log"; fi
	for n in $(cat $S/rl.saeline 2>/dev/null); do [ "$n" != "$i" ] || echo "10:00:05 cycle $i: cywfm: sae: unexpected line" >> "$log"; done
	echo "10:00:06 cycle $i: unloaded" >> "$log"
	i=$((i + 1))
done
: > $S/loaded
: > $S/addr
exit $(cat $S/rl.rc 2>/dev/null || echo 0)
FAKE
sed "s|@S@|$S|" "$WORK/tools/reload-test.sh" > "$WORK/tools/reload-test.sh.n"
mv "$WORK/tools/reload-test.sh.n" "$WORK/tools/reload-test.sh"

stub sae-probe 'echo "sae-probe $*" >> $S/probe.calls
. $S/model.sh
inc() { v=$(cat $S/sysctl.hw.cywfm.$1 2>/dev/null || echo 0); echo $((v + 1)) > $S/sysctl.hw.cywfm.$1; }
case $1 in
caps) if [ "$(modelCap)" = 1 ]; then echo "caps: SAE, largest body 1024"; else echo "caps: EINVAL"; fi ;;
tx) if [ "$(modelCap)" = 1 ]; then echo "tx: ENOTCONN"; inc sae_tx_refused; else echo "tx: EINVAL"; fi ;;
join)
	[ "$(cat $S/probe.badtx 2>/dev/null)" != nostart ] || { echo "join: no start record"; exit 1; }
	inc sae_requests
	echo "recv start action 1 ssid-len 10 bssid xx:xx:xx:xx:ee:ff"
	echo "join to $2 $3 $4 $5 as aa:bb:cc:dd:ee:ff"
	case $5 in
	fail) inc sae_status ;;
	badcommit) inc sae_tx; [ -f $S/probe.norecv ] || echo "recv frame kind 2 len 6 body 03 00 01 00 4d 00 00 00"; inc sae_status ;;
	esac
	echo "cywfm: fw_get ev +000: 03 00 01 00 aa bb cc dd ee ff" >> $CYWFM_SYSLOG
	exit $(cat $S/probe.rc 2>/dev/null || echo 0) ;;
esac
exit 0'

stub ifconfig 'echo "ifconfig $*" >> $S/calls
case "$*" in
"wlan0") [ -f $S/addr ] && echo "	inet 192.0.2.2 netmask 0xffffff00"; [ ! -f $S/wlan0 ] || echo "	status: no carrier" ;;
"wlan0 create "*) [ ! -f $S/nocreate ] || exit 1; : > $S/wlan0 ;;
"wlan0 list scan") echo "SSID/MESH ID BSSID CHAN RATE S:N INT CAPS"
	i=0; while [ $i -lt "$(cat $S/scan.n 2>/dev/null || echo 2)" ]; do i=$((i + 1)); echo "Net$i aa:bb:cc:dd:ee:0$i 1 54M -80:-95 100 EP"; done ;;
"wlan0 destroy") rm -f $S/wlan0; [ ! -f $S/onunload ] || . $S/onunload ;;
esac
exit 0'

# fw_get: reads answer from the model, writes change it.
cat > "$S/onset.fw" <<'HOOK'
. $S/model.sh
w=$(tail -1 $S/sysctl.set)
case $w in hw.cywfm.fw_get=*) q=${w#*=} ;; *) exit 0 ;; esac
fwAnswer "$q"
HOOK

reset() {
	stubsReset
	rm -f "$S"/probe.* "$S"/rl.* "$S"/reload.* "$S"/fw.* "$S"/fwset.* "$S"/scan.n "$S"/model.state.* "$S"/*.tmp
	cp "$REPO/tests/fixtures/sae-model.sh" "$S/model.sh"
	echo net80211 > "$S/stage"
	: > "$LOG"
	: > "$LOG.reload"
	rm -f "$LOG.dump"
	STUB_ROUTE=1
	STUB_CAPWORDS="ap6 sae_ext extsae wpa3"
	export STUB_CAPWORDS
	cat > "$S/onload" <<'HOOK'
. $S/model.sh
modelOnLoad
HOOK
	cp "$S/onset.fw" "$S/onset"
	cat > "$S/onunload" <<'HOOK'
. $S/model.sh
modelAuthStatus
HOOK
	echo none > "$S/sysctl.hw.cywfm.fault"
	echo 0 > "$S/sysctl.hw.cywfm.ctl_fw_errors"
	for n in sae_requests sae_aborts sae_rx sae_rx_dropped sae_tx sae_tx_refused sae_status sae_tx_status; do
		echo 0 > "$S/sysctl.hw.cywfm.$n"
	done
	echo 24 > "$S/model.state.maskbytes"
}
run() {		# run cycles [env...]
	cyc=$1
	shift
	env "$@" sh "$SAE" "$cyc" "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
	return $?
}
pi4() {		# pi4 cycles [env...]
	cyc=$1
	shift
	run "$cyc" CYWFM_SAE_BOARD=pi4 "$@"
}
bootBack() {
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module loaded" || { echo "FAIL $1: boot module not loaded"; fails=$((fails + 1)); }
	has "$1: network again" "$LOG" "restore: network again"
}

# --- refusals -------------------------------------------------------------------
refuse() {	# refuse "what" env...
	what=$1
	shift
	reset
	run 3 "$@"
	same "$what: exit status 2" "$?" 2
	same "$what: nothing done" "$(cat "$S/calls" "$S/kenv" | wc -l | tr -d ' ')" 0
}
refuse "no board"
refuse "unknown board" CYWFM_SAE_BOARD=pi3
refuse "cycles text" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_LOADS=many
refuse "limit zero" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_LIMIT=0
refuse "country in lower case" CYWFM_SAE_BOARD=pi4 CYWFM_COUNTRY=gb
refuse "unknown step" CYWFM_SAE_BOARD=pi4 "CYWFM_SAE_STEPS=B1 B9"
refuse "AP flag text" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_AP=yes
refuse "sae in the tunables" CYWFM_SAE_BOARD=pi4 CYWFM_TUNE=sae=1
refuse "mfp in the tunables" CYWFM_SAE_BOARD=pi4 CYWFM_TUNE=mfp=1
refuse "bad tunable" CYWFM_SAE_BOARD=pi4 CYWFM_TUNE=novalue
refuse "B3 without an access point" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=B3
has "B3 without an access point: says so" "$OUT" "need a WPA3 access point: CYWFM_SAE_AP=1"
refuse "B5 without an access point" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=B5
refuse "B3 on zero2w" CYWFM_SAE_BOARD=zero2w CYWFM_SAE_AP=1 CYWFM_SAE_STEPS=B3 CYWFM_SAE_SSID=x CYWFM_SAE_BSSID=$BSSID
has "B3 on zero2w: says why" "$OUT" "no route for external SAE"
refuse "AP without SSID" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_AP=1 CYWFM_SAE_STEPS=B3 CYWFM_SAE_BSSID=$BSSID
refuse "AP with a bad BSSID" CYWFM_SAE_BOARD=pi4 CYWFM_SAE_AP=1 CYWFM_SAE_STEPS=B3 "CYWFM_SAE_SSID=$SSID" CYWFM_SAE_BSSID=aa:bb
reset
run 3 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1 CYWFM_SAE_AP=0
same "P1 alone needs no probe and runs" "$?" 0
reset
run 0 CYWFM_SAE_BOARD=pi4
same "zero cycles: exit status 2" "$?" 2
reset
run 3 CYWFM_SAE_BOARD=pi4 CYWFM_TUNE="card_guard=0 irq_fix=0"
same "card_guard=0 and irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 and irq_fix=0: no test module loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0
reset
run 3 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_PROBE=$WORK/none
same "probe missing: exit status 2" "$?" 2
has "probe missing: says so" "$OUT" "sae-probe not found"
reset
rm -f "$WORK/tools/join-count.awk"
run 3 CYWFM_SAE_BOARD=pi4
same "join-count.awk missing: exit status 2" "$?" 2
: > "$WORK/tools/join-count.awk"
mkdir "$WORK/alone"
cp "$SAE" "$WORK/alone/"
env CYWFM_SAE_BOARD=pi4 sh "$WORK/alone/sae-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "board-lib.sh missing: exit status 2" "$?" 2
mkdir "$WORK/withc"
cp "$WORK/tools"/* "$WORK/withc/"
rm -f "$WORK/withc/sae-probe"
cat > "$WORK/withc/sae-probe.c" <<'EOF'
int main(void) { return 0; }
EOF
stub cc 'echo "cc $*" >> $S/aux.calls; for a in "$@"; do last=$a; done; o=; while [ $# -gt 0 ]; do [ "$1" != -o ] || o=$2; shift; done; printf "#!/bin/sh\necho caps: EINVAL\n" > $o; chmod +x $o; exit 0'
reset
env CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=B1 CYWFM_SAE_PROBE= sh "$WORK/withc/sae-test.sh" 1 "$MODDIR/test-cywfm.ko" "$LOG" > "$OUT" 2>&1
same "probe built from source: exit status 0" "$?" 0
has "probe built from source: cc with the include path" "$S/aux.calls" "-I $WORK/withc/../driver"
has "probe built from source: caps ran" "$LOG" "B1 sae-probe caps wlan0 is EINVAL: passed 1 of 1"

# --- pi4, every step passes ----------------------------------------------------
reset
printf 'hw.cywfm.debug=1\nhw.cywfm.mfp=0\n' > "$S/env"
cp "$S/env" "$S/env.before"
pi4 3
same "pi4 default steps: exit status 0" "$?" 0
for s in P1 B1 B2; do
	has "pi4 default: $s PASS" "$LOG" "summary: $s: PASS"
done
has "pi4 default: P2 partial without the write" "$LOG" "summary: P2: PARTIAL"
has "pi4 default: P3 PASS" "$LOG" "summary: P3: PASS"
has "pi4 default: steps counted" "$LOG" "summary: steps 5 run: 4 PASS, 1 PARTIAL, 0 FAIL"
has "pi4 default: exit status line" "$LOG" "exit status 0"
has "P1: cap lists sae_ext" "$LOG" "P1 cap lists sae_ext: passed 1 of 1"
has "P1: three variables" "$LOG" "P1 variables that answer: passed 3 of 3"
has "P1: fault none" "$LOG" "P1 fault none: passed 1 of 1"
has "P2: read form" "$LOG" "P2 event_msgs_ext read answers: passed 1 of 1 (form +01001818)"
has "P2: write not run" "$LOG" "P2 write, read back and scan: not run (CYWFM_SAE_P2_WRITE=1 runs it"
hasNot "P2: no event_msgs_ext write without the option" "$S/sysctl.set" "event_msgs_ext:"
has "P3: write accepted" "$LOG" "P3 wpa_auth 0x40000 write accepted: passed 1 of 1"
has "P3: read back" "$LOG" "P3 wpa_auth reads back 0x40000: passed 1 of 1"
has "P3: reset written" "$S/sysctl.set" "hw.cywfm.fw_get=wpa_auth:00000000"
has "P3: word after the reset" "$LOG" "P3 wpa_auth after the reset write: word 0x0"
has "B1: reload-test cycles" "$LOG" "B1 cycles run: passed 3 of 3"
has "B1: joined" "$LOG" "B1 cycles joined: passed 3 of 3"
has "B1: no sae line" "$LOG" "B1 cycles without a cywfm: sae line: passed 3 of 3"
has "B1: sae_cap 0 in the counters line" "$LOG" "B1 counters line with sae_cap 0: passed 3 of 3"
has "B1: other counters 0" "$LOG" "B1 counters line with all other sae_* at 0: passed 3 of 3"
has "B1: caps EINVAL" "$LOG" "B1 sae-probe caps wlan0 is EINVAL: passed 1 of 1"
has "B1: sae_cap reads 0" "$LOG" "B1 sae_cap reads 0: passed 1 of 1"
has "B1: summary count" "$LOG" "summary: B1 cycles joined: 3 of 3"
has "B1: reload-test called with the cycles and the module" "$S/reload.calls" "3 $MODDIR/test-cywfm.ko"
has "B1: reload-test with the network" "$S/reload.env" "CYWFM_NET=1"
has "B1: reload-test to net80211" "$S/reload.env" "CYWFM_STAGE=net80211"
has "B1: no scan in B1" "$S/reload.env" "CYWFM_SCAN=0"
has "B1: country GB" "$S/reload.env" "CYWFM_COUNTRY=GB"
has "B1: debug off for the cycles" "$S/reload.env" "CYWFM_DEBUG=0"
has "B1: sae=0 for the cycles" "$S/kenv" "hw.cywfm.sae=0"
has "B2: cycles joined" "$LOG" "B2 cycles joined: passed 3 of 3"
has "B2: sae_cap 1 in the counters line" "$LOG" "B2 counters line with sae_cap 1: passed 3 of 3"
has "B2: scans" "$LOG" "B2 cycles whose scan listed networks: passed 3 of 3"
has "B2: sae_cap reads 1" "$LOG" "B2 sae_cap reads 1: passed 1 of 1"
has "B2: mask lines in order" "$LOG" "B2 event mask line, then an event_msgs_ext line: passed 1 of 1"
has "B2: caps shows SAE" "$LOG" "B2 sae-probe caps shows SAE: passed 1 of 1"
has "B2: tx ENOTCONN" "$LOG" "B2 sae-probe tx wlan0 is ENOTCONN: passed 1 of 1"
has "B2: refused counted" "$LOG" "B2 sae_tx_refused 1: passed 1 of 1"
has "B2: nothing written" "$LOG" "B2 sae_tx 0, nothing written to the firmware: passed 1 of 1"
has "B2: ctl_fw_errors" "$LOG" "B2 ctl_fw_errors unchanged: passed 1 of 1"
has "B2: mfp=0" "$LOG" "B2 sae=1 mfp=0: sae_cap reads 0: passed 1 of 1"
has "B2: mfp=0 line" "$LOG" "B2 sae=1 mfp=0: one line that names mfp: passed 1 of 1"
has "B2: reload env with scan" "$S/reload.env" "CYWFM_SCAN=1"
hasNot "no pio_mode set" "$S/sysctl.set" "pio_mode"
hasNot "no pio_mode in kenv" "$S/kenv" "pio_mode"
same "kenv as before (sae and mfp back)" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "pi4 default"
same "P loads have no sae tunable" "$(grep -c '^hw.cywfm.sae=' "$S/env.load.1")" 0
has "the probe never joins without the access point" "$S/probe.calls" "sae-probe tx wlan0"
hasNot "no join without the access point" "$S/probe.calls" "sae-probe join"
same "the log copy of the cycles" "$(grep -c 'cycle 1: kldload' "$LOG.reload")" 2

# --- pi5 and zero2w ----------------------------------------------------------
reset
run 2 CYWFM_SAE_BOARD=pi5
same "pi5: exit status 0" "$?" 0
has "pi5: default steps are B1 and B2" "$LOG" "summary: steps 2 run: 2 PASS, 0 PARTIAL, 0 FAIL"
has "pi5: tx refused" "$LOG" "B2 sae-probe tx wlan0 is ENOTCONN: passed 1 of 1"
hasNot "pi5: no mfp=0 load" "$LOG" "sae=1 mfp=0"
hasNot "pi5: no P1" "$LOG" "P1 "
bootBack "pi5"

reset
STUB_ROUTE=0
export STUB_ROUTE
run 2 CYWFM_SAE_BOARD=zero2w
rc=$?
same "zero2w: exit status 0" "$rc" 0
has "zero2w: B2 PASS" "$LOG" "summary: B2: PASS"
has "zero2w: sae_cap 0" "$LOG" "B2 sae_cap reads 0 (no firmware route): passed 1 of 1"
has "zero2w: one line" "$LOG" "B2 one line \"no firmware route\": passed 1 of 1"
has "zero2w: caps no SAE" "$LOG" "B2 sae-probe caps shows no SAE: passed 1 of 1"
has "zero2w: lines in the cycles" "$LOG" "B2 cycles with the no firmware route line: passed 2 of 2"
has "zero2w: said to be expected" "$LOG" "no firmware route on zero2w is the expected result"
hasNot "zero2w: no tx check" "$S/probe.calls" "sae-probe tx"
bootBack "zero2w"
reset
STUB_ROUTE=1
export STUB_ROUTE
run 2 CYWFM_SAE_BOARD=zero2w
same "zero2w with a route that should not be there: exit status 1" "$?" 1
has "zero2w with a route: B2 FAIL" "$LOG" "summary: B2: FAIL"

# --- B1 and B2 failures -------------------------------------------------------------
fail() {	# fail "what" "log text" env... ; board pi4, steps B1 B2
	what=$1
	text=$2
	shift 2
	run 3 CYWFM_SAE_BOARD=pi4 "CYWFM_SAE_STEPS=B1 B2" "$@"
	same "$what: exit status 1" "$?" 1
	has "$what: logged" "$LOG" "$text"
	bootBack "$what"
}
reset
echo 2 > "$S/rl.nojoin"
fail "a cycle does not join" "B1 cycles joined: passed 2 of 3"
has "a cycle does not join: summary count" "$LOG" "summary: B1 cycles joined: 2 of 3"
has "a cycle does not join: B1 FAIL" "$LOG" "summary: B1: FAIL"
has "a cycle does not join: B2 still runs" "$LOG" "B2 cycles joined: passed 2 of 3"
reset
echo 2 > "$S/rl.nolines"
run 3 CYWFM_SAE_BOARD=pi4 "CYWFM_SAE_STEPS=B1"
same "module lines lost in a cycle: exit status 0" "$?" 0
has "module lines lost in a cycle: joined by the address" "$LOG" "B1 cycles joined: passed 3 of 3"
has "module lines lost in a cycle: said so" "$LOG" "B1: 1 cycle(s) joined by the address only"
bootBack "module lines lost in a cycle"
reset
run 3 CYWFM_SAE_BOARD=pi4 "CYWFM_SAE_STEPS=B1"
hasNot "every cycle has its lines: no address-only line" "$LOG" "joined by the address only"
reset
echo 1 > "$S/rl.saeline"
fail "a sae line in B1" "B1 cycles without a cywfm: sae line: passed 2 of 3"
reset
echo 3 > "$S/rl.nonzero"
fail "a sae counter at 1" "B1 counters line with all other sae_* at 0: passed 2 of 3"
reset
echo 3 > "$S/rl.rc"
fail "reload-test fails" "B1 reload-test exit status 0: passed 0 of 1 (status 3"
reset
STUB_ROUTE=0
export STUB_ROUTE
fail "pi4 without the route in B2" "B2 sae_cap reads 1: passed 0 of 1"
STUB_ROUTE=1
export STUB_ROUTE
reset
cat > "$S/onload" <<'HOOK'
. $S/model.sh
modelOnLoad
echo 1 > $S/sysctl.hw.cywfm.sae_cap
HOOK
fail "sae_cap 1 with sae=0" "B1 sae_cap reads 0: passed 0 of 1 (read 1)"
reset
cat > "$S/onload" <<'HOOK'
. $S/model.sh
modelOnLoad
echo 0 > $S/sysctl.hw.cywfm.sae_tx_refused
echo 5 > $S/sysctl.hw.cywfm.ctl_fw_errors
echo halted > $S/sysctl.hw.cywfm.fault
HOOK
fail "fault and counters after a halt" "B2 fault none: passed 0 of 1 (halted)"
reset
cat > "$S/onload" <<'HOOK'
. $S/model.sh
modelOnLoad
echo 7 > $S/sysctl.hw.cywfm.sae_tx
HOOK
fail "sae_tx not 0 after a refused tx" "B2 sae_tx 0, nothing written to the firmware: passed 0 of 1 (read 7)"
reset
echo 1 > "$S/rl.noscan"
fail "a scan lists nothing" "B2 cycles whose scan listed networks: passed 2 of 3"
reset
cat > "$S/onload" <<'HOOK'
. $S/model.sh
modelOnLoad
sed -i.bak 's/event mask/mask/' $CYWFM_SYSLOG
HOOK
fail "no event mask line" "B2 event mask line, then an event_msgs_ext line: passed 0 of 1"

reset
touch "$S/nocreate"
fail "wlan0 create fails" "B1 load for caps: passed 0 of 1"

# --- P1, P2, P3 -------------------------------------------------------------------
reset
STUB_CAPWORDS="ap6 extsae no_sae_ext"
export STUB_CAPWORDS
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1
same "extsae only: exit status 1" "$?" 1
has "extsae only: sae_ext not listed" "$LOG" "P1 cap lists sae_ext: passed 0 of 1"
reset
echo "extsae_transition_mode: errno 45" > "$S/fw.extsae_transition_mode"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1
same "a variable refused: exit status 1" "$?" 1
has "a variable refused: 2 of 3" "$LOG" "P1 variables that answer: passed 2 of 3"
reset
echo halted > "$S/sysctl.hw.cywfm.fault"
cat > "$S/onload" <<'HOOK'
echo halted > $S/sysctl.hw.cywfm.fault
echo net80211 > $S/stage
HOOK
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1
same "P1 with a halt: exit status 1" "$?" 1

reset
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1
same "P2 with the write: exit status 0" "$?" 0
has "P2 write: PASS" "$LOG" "summary: P2: PASS"
has "P2 write: accepted" "$LOG" "P2 event_msgs_ext write accepted: passed 1 of 1 (byte 23 00 to 38)"
has "P2 write: the form sent" "$S/sysctl.set" "hw.cywfm.fw_get=event_msgs_ext:01031800$(printf '%046d' 0)38"
has "P2 write: read back" "$LOG" "P2 read back has events 187 to 189: passed 1 of 1 (byte 23 38)"
has "P2 write: scan" "$LOG" "P2 scan lists networks after the write: passed 1 of 1 (2 networks)"
reset
echo 1 > "$S/model.state.evoff"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1 CYWFM_SAE_MASK_OFFSET=4
same "P2 with a 4-byte header and the offset: exit status 0" "$?" 0
has "P2 header: byte 23 ORed" "$LOG" "(byte 23 00 to 38)"
reset
echo "event_msgs_ext: errno 5" > "$S/fw.event_msgs_ext"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1
same "P2 read refused in both forms: exit status 1" "$?" 1
has "P2 read refused: named" "$LOG" "P2 event_msgs_ext read answers: passed 0 of 1 (refused in both forms)"
hasNot "P2 read refused: no write tried" "$S/sysctl.set" "event_msgs_ext:01031800"
has "P2 read refused: both forms tried" "$S/sysctl.set" "hw.cywfm.fw_get=event_msgs_ext+01000000"
reset
echo 1 > "$S/model.state.second"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2
has "P2 second form" "$LOG" "(form +01000000)"
reset
echo 10 > "$S/model.state.maskbytes"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1
same "P2 short answer: exit status 1" "$?" 1
has "P2 short answer: named" "$LOG" "P2 mask of 24 bytes in the answer: passed 0 of 1 (answer has 10 bytes after offset 0)"
reset
echo "event_msgs_ext: set 28 bytes, errno 5" > "$S/fwset.event_msgs_ext"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1
same "P2 write refused: exit status 1" "$?" 1
has "P2 write refused: named" "$LOG" "P2 event_msgs_ext write accepted: passed 0 of 1 (set 28 bytes, errno 5)"
reset
touch "$S/nocreate"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P2 CYWFM_SAE_P2_WRITE=1
has "P2 scan without wlan0" "$LOG" "P2 scan lists networks after the write: passed 0 of 1 (wlan0 create failed)"

reset
echo "wpa_auth: set 4 bytes, errno 22" > "$S/fwset.wpa_auth"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P3
same "P3 refused: exit status 1" "$?" 1
has "P3 refused: write" "$LOG" "P3 wpa_auth 0x40000 write accepted: passed 0 of 1 (set 4 bytes, errno 22)"
has "P3 refused: read back" "$LOG" "P3 wpa_auth reads back 0x40000: passed 0 of 1 (word 0x0)"
has "P3 refused: still reset" "$S/sysctl.set" "hw.cywfm.fw_get=wpa_auth:00000000"

# --- B3 to B5 with an access point -----------------------------------------------
ap() {		# ap steps env...
	apSteps=$1
	shift
	run 2 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_AP=1 "CYWFM_SAE_STEPS=$apSteps" "CYWFM_SAE_SSID=$SSID" CYWFM_SAE_BSSID=$BSSID CYWFM_SAE_LOADS=2 "$@"
}
reset
ap "B3 B4 B5"
same "B3 to B5: exit status 0" "$?" 0
for s in B3 B4 B5; do has "B3 to B5: $s PASS" "$LOG" "summary: $s: PASS"; done
has "B3: probe args" "$S/probe.calls" "sae-probe join wlan0 $SSID $BSSID fail 30"
has "B3: sae_requests" "$LOG" "B3 sae_requests 1: passed 1 of 1"
has "B3: sae_status" "$LOG" "B3 sae_status 1: passed 1 of 1"
has "B3: debug on" "$S/sysctl.set" "hw.cywfm.debug=1"
has "B3: ev_dump" "$S/sysctl.set" "hw.cywfm.ev_dump=8"
has "B3: roaming manual" "$S/calls" "ifconfig wlan0 roaming manual"
has "B3: status line asked to be read" "$LOG" "(read it: the join should end in SCAN)"
has "B4: probe args" "$S/probe.calls" "badcommit 30"
has "B4: loads" "$LOG" "B4 load 2: exit 0, sae_tx 1, no halt, a record received: passed 1 of 1"
has "B4: summary" "$LOG" "summary: B4 load 2: exit 0, sae_tx 1, no halt, a record received: 1 of 1"
has "B5: destroy" "$LOG" "B5 destroy during a held authentication: status 0, auth_status line, no panic: passed 2 of 2"
has "B5: unload" "$LOG" "B5 unload during a held authentication: status 0, auth_status line, no panic: passed 2 of 2"
has "B5: hold" "$S/probe.calls" "hold 30"
has "B5: debug on" "$S/sysctl.set" "hw.cywfm.debug=1"
has "B5: debug back off" "$S/sysctl.set" "hw.cywfm.debug=0"
has "B3: join_ie before" "$LOG" "B3 before: join_ie_differs"
has "B4: join_ie after" "$LOG" "B4 load 2 after: join_ie_differs"
has "dump: the dump file holds the hex lines" "$LOG.dump" "03 00 01 00 aa bb cc dd ee ff"
hasNot "dump: the log has no hex dump" "$LOG" "03 00 01 00 aa bb"
for f in "$LOG" "$OUT" "$LOG.reload"; do
	hasNot "masking: no network name in $(basename "$f")" "$f" "Secret Net"
	hasNot "masking: no BSSID in $(basename "$f")" "$f" "aa:bb:cc:dd:ee:ff"
done
bootBack "B3 to B5"
reset
echo 1 > "$S/probe.rc"
ap "B3"
same "B3 probe exit 1: exit status 1" "$?" 1
has "B3 probe exit 1: named" "$LOG" "B3 probe join fail ran through (exit 0): passed 0 of 1 (status 1"
reset
echo nostart > "$S/probe.badtx"
ap "B4"
same "B4 no start record: exit status 1" "$?" 1
has "B4 no start record: named" "$LOG" "B4 load 2: exit 0, sae_tx 1, no halt, a record received: passed 0 of 1"
reset
touch "$S/probe.norecv"
ap "B4"
same "B4 no record received: exit status 1" "$?" 1
reset
echo nostart > "$S/probe.badtx"
ap "B5"
same "B5 no start: exit status 1" "$?" 1
has "B5 no start: 0 of 2" "$LOG" "B5 destroy during a held authentication: status 0, auth_status line, no panic: passed 0 of 2"
reset
rm -f "$S/onunload"
ap "B5"
same "B5 without an auth_status line: exit status 1" "$?" 1
has "B5 without an auth_status line: 0 of 2" "$LOG" "B5 destroy during a held authentication: status 0, auth_status line, no panic: passed 0 of 2"
reset
touch "$S/debugignored"
ap "B5"
same "B5 without debug: exit status 1" "$?" 1
has "B5 without debug: 0 of 2" "$LOG" "B5 destroy during a held authentication: status 0, auth_status line, no panic: passed 0 of 2"
reset
touch "$S/debugignored"
echo 5 > "$S/authfail"
ap "B5"
same "B5 without debug, a failed write: exit status 0" "$?" 0
has "B5 without debug, a failed write: 2 of 2" "$LOG" "B5 destroy during a held authentication: status 0, auth_status line, no panic: passed 2 of 2"
reset
cat >> "$S/onunload" <<'HOOK'
echo "Dec  1 10:00:09 generic kernel: panic: page fault" >> $CYWFM_SYSLOG
HOOK
ap "B5"
same "B5 with a panic line: exit status 1" "$?" 1
reset
echo 5 > "$S/unloadrc"
ap "B3"
same "B3 with kldunload failing: exit status 1" "$?" 1

# --- failures of the board ------------------------------------------------------------
reset
echo 2 > "$S/failat"
pi4 2 "CYWFM_SAE_STEPS=P1 P3"
same "a load fails: exit status 1" "$?" 1
has "a load fails: logged" "$LOG" "kldload failed"
bootBack "a load fails"
reset
SENDSIG=TERM SIGAT=2
export SENDSIG SIGAT
printf 'hw.cywfm.debug=1\n' > "$S/env"
cp "$S/env" "$S/env.before"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS="P1 P3"
rc=$?
unset SENDSIG SIGAT
same "TERM: exit status 1" "$rc" 1
has "TERM: logged" "$LOG" "interrupted"
has "TERM: summary of the steps so far" "$LOG" "summary: P1: PASS"
has "TERM: the step in progress is counted" "$LOG" "summary: P3"
same "TERM: kenv as before" "$(sort "$S/env")" "$(sort "$S/env.before")"
bootBack "TERM"
reset
STUB_NOADDR=1
export STUB_NOADDR
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1
rc=$?
unset STUB_NOADDR
same "no address after the restore: exit status 1" "$rc" 1
has "no address: logged" "$LOG" "the board is not restarted by this script"
reset
echo 5 > "$S/unloadrc"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P1
same "kldunload fails: exit status 1" "$?" 1

# --- masking --------------------------------------------------------------------------------
reset
echo 'MAC aa:bb:cc:dd:ee:ff ssid "HomeNet" passphrase=hunter2' > "$S/sysctl.hw.cywfm.version"
run 1 CYWFM_SAE_BOARD=pi4 CYWFM_SAE_STEPS=P3
same "masking: exit status 0" "$?" 0
for f in "$LOG" "$OUT"; do
	hasNot "masking: no MAC address in $(basename "$f")" "$f" "aa:bb:cc:dd:ee:ff"
	hasNot "masking: no network name in $(basename "$f")" "$f" "HomeNet"
	hasNot "masking: no key in $(basename "$f")" "$f" "hunter2"
done
for f in "$S/calls" "$S/kenv" "$S/sysctl.set" "$S/order"; do
	hasNot "no /etc/rc.conf, loader.conf or /boot/modules in $(basename "$f")" "$f" "rc.conf"
done

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
