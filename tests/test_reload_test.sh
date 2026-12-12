#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the board-defaults part of tools/reload-test.sh (the tunables
# CYWFM_CARD_INTR, CYWFM_F2_BLOCK and CYWFM_BUS_HS, CYWFM_TCP, CYWFM_GATE,
# the "state:" line and the "summary:" block) and of the same three
# tunables in tools/irqfix-test.sh.  Both scripts must leave every
# hw.cywfm kenv variable they set as the operator had it (set to the same
# value, or still unset), also after a failed load; both keep their
# temporary files in a mktemp directory that is gone when they end.  An
# interrupted CYWFM_NET=1 run of reload-test.sh must bring the board back
# on the network; CYWFM_RESTORE_BOOT=1 does the same for any run and ends
# with the module of /boot/modules loaded.  The kenv helper keeps every
# hw.cywfm.* variable that exists at the start, not a fixed list.  The two share tools/kenv-keep.sh, which must be found
# next to the script, whatever the directory the run starts in.  No
# board: kenv, kldload, kldunload, sysctl and iperf3 are stubs; kenv keeps
# a small environment in a file (env), so a value read before the run can
# be compared with the value after it.
#
#   sh tests/test_reload_test.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
TOOLS=$REPO/tools
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0
S=$WORK/state
bin=$WORK/bin
bare=$WORK/bare
mkdir "$S" "$bin" "$bare"
SHELL_BIN=$(command -v sh)
realSleep=$(command -v sleep)
CYWFM_SYSLOG=$WORK/syslog
export CYWFM_SYSLOG
: > "$CYWFM_SYSLOG"

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasNot() {	# hasNot "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then echo "FAIL $1"; fails=$((fails + 1))
	else echo "ok   $1"; fi
}
same() {	# same "what" got want
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 (got $2, expected $3)"; fails=$((fails + 1)); fi
}

stub() {	# stub name body
	printf '#!/bin/sh\nS=%s\n%s\n' "$S" "$2" > "$bin/$1"
	chmod +x "$bin/$1"
}
stub kenv '[ "$#" -gt 0 ] || { sed "s/=\(.*\)/=\"\1\"/" $S/env; exit 0; }
case $1 in
-u) echo "$*" >> $S/kenv; echo "kenv $*" >> $S/order
    grep -v "^$2=" $S/env > $S/env.n; mv $S/env.n $S/env ;;
*=*) echo "$*" >> $S/kenv; echo "kenv $*" >> $S/order
    grep -v "^${1%%=*}=" $S/env > $S/env.n; mv $S/env.n $S/env
    echo "$1" >> $S/env ;;
*) l=$(grep "^$1=" $S/env) || exit 1; echo "${l#*=}" ;;
esac
exit 0'
stub kldload 'echo kldload >> $S/order
[ -z "${TMPDIR:-}" ] || ls "$TMPDIR" >> $S/tmpnames
n=$(cat $S/loads 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/loads
echo "kldload $*" >> $S/calls
[ "$n" = "$(cat $S/failat 2>/dev/null)" ] && exit 1; exit 0'
stub kldunload 'echo kldunload >> $S/calls; exit 0'
stub kldstat 'exit 1'
stub sysctl 'for a in "$@"; do last=$a; done
case $last in
hw.cywfm.stage) echo "${STUBSTAGE:-net80211}" ;;
hw.cywfm.version) echo 0.1.0-a ;;
hw.cywfm.card_intr|hw.cywfm.f2_block|hw.cywfm.bus_hs) echo -1 ;;
hw.cywfm.bus_hs_why) echo "default speed" ;;
hw.cywfm.tx_drop.bus) echo 0 ;;
hw.cywfm) printf "hw.cywfm.flow_stops: 3\nhw.cywfm.scan_busy: 1\nhw.cywfm.scan_join_cancels: 2\nhw.cywfm.scan_noise_odd: 4\nhw.cywfm.scans: 9\n" ;;
*) echo 7 ;;
esac'
stub iperf3 'ls "$TMPDIR" >> $S/tmpnames; f=$S/tx; for a in "$@"; do [ "$a" = -R ] && f=$S/rx; done
echo "$*" >> $S/iperf
l=$(head -1 $f 2>/dev/null)
if [ -z "$l" ]; then echo "iperf3: error - unable to connect to server" >&2; exit 1; fi
sed 1d $f > $f.n; mv $f.n $f
set -- $l
echo "[  5]   0.00-10.00  sec  50 MBytes  $1 Mbits/sec    0   sender"
echo "[  5]   0.00-10.04  sec  50 MBytes  $2 Mbits/sec        receiver"'
# After the boot module is loaded (the restore at the end of a run) the
# address shows only from the call number ADDRAT on: 0 or unset is at once,
# a large number is never.
stub ifconfig 'case "$*" in
"wlan0")
	if [ -e $S/armed ]; then
		n=$(cat $S/ifn 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/ifn
		[ "$n" -gt "${ADDRAT:-0}" ] || exit 0
	fi
	echo "	inet 192.0.2.2 netmask 0xffffff00" ;;
esac
exit 0'
stub route 'echo "   gateway: 192.0.2.1"'
stub ping 'echo "5 packets transmitted, 5 packets received, 0.0% packet loss"'
stub service 'echo "service $*" >> $S/order
# SENDSIG=TERM: the first "netif start" signals the script that runs it.
if [ -n "${SENDSIG:-}" ] && [ "$1 $2" = "netif start" ] && [ ! -e $S/sigsent ]; then
	: > $S/sigsent; kill -$SENDSIG $PPID
fi
# $S/rotate: newsyslog turns the syslog over at the first "netif start";
# the new file gets $S/sys.after.
if [ -e $S/rotate ] && [ "$1 $2" = "netif start" ]; then
	rm -f $S/rotate
	mv "$CYWFM_SYSLOG" "$CYWFM_SYSLOG.0" && bzip2 "$CYWFM_SYSLOG.0"
	cat $S/sys.after > "$CYWFM_SYSLOG"
fi
exit 0'
# irqfix-test.sh empties writer.txt, starts a writer that calls fsync on
# it once per line, and fails (exit 2) unless the line count moves across
# one sleep in check_writer.  So, once writer.txt exists (reset removes it),
# sleep waits (10 s at most) for two more writer lines: the second fsync
# comes after the count of the first is written.  Otherwise sleep returns
# at once.
stub sleep "[ -e $WORK/writer.txt ] || exit 0
n=\$(cat \$S/fsyncs 2>/dev/null | wc -c); i=0
while [ \$i -lt 1000 ] && [ \$(cat \$S/fsyncs 2>/dev/null | wc -c) -lt \$((n + 2)) ]; do
	$realSleep 0.01; i=\$((i + 1))
done
exit 0"
stub sync 'exit 0'
stub pkill 'exit 0'
stub fsync 'case $1 in *writer.txt) echo . >> $S/fsyncs ;; esac; exit 0'
stub dmesg 'exit 0'
stub vmstat 'exit 0'
stub shutdown 'echo shutdown >> $S/calls'

# A PATH with the tools the script needs and no iperf3.
for t in awk sed grep tr sort tee date dirname cat wc head tail rm mv cp \
    mkdir sleep basename mktemp; do
	p=$(command -v "$t") && ln -s "$p" "$bare/$t"
done
for t in kenv kldload kldunload kldstat sysctl ifconfig route ping service \
    sleep sync pkill fsync dmesg vmstat shutdown; do
	ln -sf "$bin/$t" "$bare/$t"
done

reset() {
	rm -f "$S"/kenv "$S"/calls "$S"/loads "$S"/failat "$S"/iperf "$S"/tx "$S"/rx \
	    "$S"/order "$S"/tmpnames "$S"/sigsent "$S"/armed "$S"/ifn \
	    "$S"/rotate "$S"/sys.before "$S"/sys.after "$S"/fsyncs "$WORK/writer.txt" "$CYWFM_SYSLOG".0*
	: > "$S/kenv"; : > "$S/calls"; : > "$S/tx"; : > "$S/rx"; : > "$S/env"
	: > "$S/order"; : > "$S/tmpnames"
}
queue() {	# queue tx|rx "sender receiver" ...  (one line per iperf3 run)
	q=$1; shift
	for pair in "$@"; do echo "$pair" >> "$S/$q"; done
}
count() {	# count file fixed-line
	grep -cxF -- "$2" "$1"
}

PATHSAVE=$PATH
PATH=$bin:$PATH
RT=$TOOLS/reload-test.sh
LOG=$WORK/reload.log
OUT=$WORK/reload.out

# --- no variable set: the three tunables are removed, nothing else new ---
reset
CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
rc=$?
same "plain run: exit status 0" "$rc" 0
same "plain run: kenv -u card_intr every cycle and at the end" "$(count "$S/kenv" '-u hw.cywfm.card_intr')" 3
same "plain run: kenv -u f2_block every cycle and at the end" "$(count "$S/kenv" '-u hw.cywfm.f2_block')" 3
same "plain run: kenv -u bus_hs every cycle and at the end" "$(count "$S/kenv" '-u hw.cywfm.bus_hs')" 3
hasNot "plain run: no tunable set" "$S/kenv" 'hw.cywfm.card_intr='
hasNot "plain run: no f2_block value" "$S/kenv" 'hw.cywfm.f2_block='
hasNot "plain run: no bus_hs value" "$S/kenv" 'hw.cywfm.bus_hs='
hasNot "plain run: no state line" "$LOG" 'state:'
hasNot "plain run: no summary" "$LOG" 'summary: loads'
has "plain run: end line as before" "$LOG" 'done: 2 cycles'
has "plain run: stage line as before" "$LOG" 'cycle 1: stage net80211 reset_status 7 vendor 7 device 7 chip 7 rev 7'
same "plain run: no iperf3 call" "$(wc -l < "$S/calls" | tr -d ' ')" 4

# --- each variable set -------------------------------------------------
reset
CYWFM_CARD_INTR=0 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "CARD_INTR=0: tunable set to 0" "$S/kenv" 'hw.cywfm.card_intr=0'
has "CARD_INTR=0: f2_block removed" "$S/kenv" '-u hw.cywfm.f2_block'
has "CARD_INTR=0: bus_hs removed" "$S/kenv" '-u hw.cywfm.bus_hs'
same "CARD_INTR=0: card_intr removed only by the restore" "$(count "$S/kenv" '-u hw.cywfm.card_intr')" 1
has "CARD_INTR=0: state line" "$LOG" 'cycle 1: state:'
has "CARD_INTR=0: summary" "$LOG" 'summary: loads passed 1 of 1'
reset
CYWFM_F2_BLOCK=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "F2_BLOCK=1: tunable set to 1" "$S/kenv" 'hw.cywfm.f2_block=1'
has "F2_BLOCK=1: card_intr removed" "$S/kenv" '-u hw.cywfm.card_intr'
same "F2_BLOCK=1: f2_block removed only by the restore" "$(count "$S/kenv" '-u hw.cywfm.f2_block')" 1
reset
CYWFM_BUS_HS=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "BUS_HS=2: tunable set to 2" "$S/kenv" 'hw.cywfm.bus_hs=2'
same "BUS_HS=2: bus_hs removed only by the restore" "$(count "$S/kenv" '-u hw.cywfm.bus_hs')" 1
reset
CYWFM_CARD_INTR=0 CYWFM_F2_BLOCK=0 CYWFM_BUS_HS=0 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
    sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "control: card_intr 0" "$S/kenv" 'hw.cywfm.card_intr=0'
has "control: f2_block 0" "$S/kenv" 'hw.cywfm.f2_block=0'
has "control: bus_hs 0" "$S/kenv" 'hw.cywfm.bus_hs=0'
same "control: removed only by the restore" "$(count "$S/kenv" '-u hw.cywfm.card_intr')" 1

# --- the state line holds every name --------------------------------------
for n in card_intr f2_block bus_hs card_intr_active card_intrs card_intr_wakes \
    f2_block_max f2_block_cmds bus_hs_set bus_hs_why bus_clock_set \
    bus_hs_fallbacks flow_stops rx_errors ctl_timeouts tx_drop.bus; do
	has "state line has $n" "$LOG" " $n="
done
has "state line: tunable read back" "$LOG" ' card_intr=-1 f2_block=-1 bus_hs=-1 '
has "state line: a value with a space is joined" "$LOG" ' bus_hs_why=default_speed '
same "state line: one per cycle" "$(grep -c 'state:' "$LOG")" 1

# --- gate mode refused ---------------------------------------------------
reset
PATH=$bin:$PATHSAVE
rm -f "$WORK/refused.log"
CYWFM_GATE=1 CYWFM_SYNC=0 sh "$RT" 1 /nonexistent.ko "$WORK/refused.log" > "$OUT" 2>&1
same "gate without CYWFM_TCP: exit 2" "$?" 2
has "gate without CYWFM_TCP: says why" "$OUT" 'CYWFM_GATE=1 needs CYWFM_TCP'
same "gate without CYWFM_TCP: nothing loaded" "$(wc -c < "$S/calls" | tr -d ' ')" 0
same "gate without CYWFM_TCP: no kenv call" "$(wc -c < "$S/kenv" | tr -d ' ')" 0
same "gate without CYWFM_TCP: no log" "$(test -e "$WORK/refused.log" && echo yes || echo no)" no
PATH=$bare
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_SYNC=0 "$SHELL_BIN" "$RT" 1 /nonexistent.ko "$WORK/refused.log" > "$OUT" 2>&1
same "gate without iperf3: exit 2" "$?" 2
has "gate without iperf3: says why" "$OUT" 'needs iperf3'
same "gate without iperf3: nothing loaded" "$(wc -c < "$S/calls" | tr -d ' ')" 0
PATH=$bin:$PATHSAVE
CYWFM_TCP=192.0.2.9 CYWFM_SYNC=0 sh "$RT" 1 /nonexistent.ko "$WORK/refused.log" > "$OUT" 2>&1
same "CYWFM_TCP without CYWFM_NET=1: exit 2" "$?" 2
has "CYWFM_TCP without CYWFM_NET=1: says why" "$OUT" 'needs CYWFM_NET=1'
same "CYWFM_TCP without CYWFM_NET=1: nothing loaded" "$(wc -c < "$S/calls" | tr -d ' ')" 0

# --- gate run, odd count: median of three ---------------------------------
reset
queue tx "99.9 60.0" "99.9 40.0" "99.9 50.0"
queue rx "99.9 33.3" "99.9 31.1" "99.9 32.2"
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "gate run, 3 cycles: exit status 0" "$?" 0
has "gate run: loads passed" "$LOG" 'summary: loads passed 3 of 3'
has "gate run: tx median of an odd count, receiver line used" "$LOG" 'summary: tcp tx Mbit/s: runs 3 median 50.00 lowest 40.00 highest 60.00'
has "gate run: rx median" "$LOG" 'summary: tcp rx Mbit/s: runs 3 median 32.20 lowest 31.10 highest 33.30'
has "gate run: rate per cycle" "$LOG" 'cycle 2: tcp tx 40.0 Mbit/s'
same "gate run: iperf3 both ways each cycle" "$(wc -l < "$S/iperf" | tr -d ' ')" 6
same "gate run: reverse runs" "$(grep -c -- ' -R' "$S/iperf")" 3
has "gate run: iperf3 asked for Mbit/s" "$S/iperf" '-f m'
has "gate run: stage net80211 wanted by default" "$LOG" 'cycle 3: stage net80211'
hasNot "gate run: server not in the log" "$LOG" '192.0.2.9'
same "gate run: state line every cycle" "$(grep -c 'state:' "$LOG")" 3
has "gate run: three tunables removed (the defaults)" "$S/kenv" '-u hw.cywfm.bus_hs'
same "gate run: no rate file under a name of the old form" "$(ls /tmp/cywfm-reload-tcp.* 2>/dev/null | wc -l | tr -d ' ')" 0

# --- even count: median of the middle two ---------------------------------
reset
queue tx "0 10" "0 40" "0 20" "0 30"
queue rx "0 5" "0 15" "0 25" "0 35"
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 4 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "even count: tx median 25" "$LOG" 'summary: tcp tx Mbit/s: runs 4 median 25.00 lowest 10.00 highest 40.00'
has "even count: rx median 20" "$LOG" 'summary: tcp rx Mbit/s: runs 4 median 20.00 lowest 5.00 highest 35.00'
reset
queue tx "0 7.5"
queue rx "0 8.25"
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "one run: median is the run" "$LOG" 'summary: tcp tx Mbit/s: runs 1 median 7.50 lowest 7.50 highest 7.50'

# --- a failing cycle is counted --------------------------------------------
reset
queue tx "0 10" "0 20" "0 30"
queue rx "0 5" "0 15"
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "no TCP rate in a cycle: exit status 1" "$?" 1
has "no TCP rate: named" "$LOG" 'cycle 3: tcp rx: no rate'
has "no TCP rate: the run goes on to the end" "$LOG" 'done: 3 cycles'
has "no TCP rate: loads passed" "$LOG" 'summary: loads passed 2 of 3'
has "no TCP rate: rx runs counted" "$LOG" 'summary: tcp rx Mbit/s: runs 2 median 10.00 lowest 5.00 highest 15.00'
has "no TCP rate: tx runs counted" "$LOG" 'summary: tcp tx Mbit/s: runs 3 median 20.00'
reset
queue tx "0 10" "0 20"
queue rx "0 5" "0 15"
echo 2 > "$S/failat"
CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "kldload failure: exit status 1" "$?" 1
has "kldload failure: named" "$LOG" 'cycle 2: kldload failed'
has "kldload failure: loads passed of loads run" "$LOG" 'summary: loads passed 1 of 2'
has "kldload failure: rates of the first cycle kept" "$LOG" 'summary: tcp tx Mbit/s: runs 1 median 10.00'
reset
queue tx "0 10"
queue rx "0 5"
STUBSTAGE=ram CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "wrong stage: exit status 1" "$?" 1
has "wrong stage: loads passed of loads run" "$LOG" 'summary: loads passed 0 of 1'
reset
STUBSTAGE=ram CYWFM_BUS_HS=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "tunables only, wrong stage: no TCP, counted" "$LOG" 'summary: loads passed 0 of 1'
has "tunables only: no TCP rates" "$LOG" 'summary: tcp tx Mbit/s: no runs'

# --- the network of rc.conf comes back with the profile defaults -----------
reset
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_BUS_HS=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore: kenv is the last thing before the boot module" "$(tail -n 2 "$S/order" | sed -n 1p | cut -c1-4)" kenv
same "restore: the boot module is loaded last" "$(tail -n 1 "$S/order")" kldload
has "restore: card_intr removed" "$S/kenv" '-u hw.cywfm.card_intr'
has "counters line: flow_stops" "$LOG" 'counters: flow_stops: 3 '
has "counters line: scan_busy and scan_join_cancels" "$LOG" 'scan_busy: 1 scan_join_cancels: 2 '
has "counters line: scan_noise_odd" "$LOG" 'scan_join_cancels: 2 scan_noise_odd: 4 '
hasNot "counters line: other counters left out" "$LOG" ' scans: 9'

# --- the operator's kenv values are back after the run ---------------------
lastOf() {	# lastOf file fixed-text: line number of the last match
	grep -nF -- "$2" "$1" | tail -n 1 | cut -d: -f1
}
before() {	# before "what" a b: a < b (both non-empty)
	if [ -n "$2" ] && [ -n "$3" ] && [ "$2" -lt "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 ($2 / $3)"; fails=$((fails + 1)); fi
}
presetEnv() {
	printf '%s\n' 'hw.cywfm.card_intr=1' 'hw.cywfm.f2_block=0' 'hw.cywfm.other=keep' > "$S/env"
}
reset
presetEnv
CYWFM_CARD_INTR=0 CYWFM_BUS_HS=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "kenv kept: card_intr is 1 again" "$S/env" 'hw.cywfm.card_intr=1'
hasNot "kenv kept: card_intr 0 of the run is gone" "$S/env" 'hw.cywfm.card_intr=0'
has "kenv kept: f2_block (removed during the loads) is 0 again" "$S/env" 'hw.cywfm.f2_block=0'
hasNot "kenv kept: bus_hs of the run is gone" "$S/env" 'hw.cywfm.bus_hs'
has "kenv kept: other variables untouched" "$S/env" 'hw.cywfm.other=keep'
has "kenv kept: the loads did use the run's value" "$S/kenv" 'hw.cywfm.card_intr=0'
has "kenv kept: the loads had f2_block removed" "$S/kenv" '-u hw.cywfm.f2_block'
reset
presetEnv
CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "plain run: preset card_intr back" "$S/env" 'hw.cywfm.card_intr=1'
has "plain run: preset f2_block back" "$S/env" 'hw.cywfm.f2_block=0'
hasNot "plain run: bus_hs, unset before, stays unset" "$S/env" 'hw.cywfm.bus_hs'
reset
CYWFM_CARD_INTR=0 CYWFM_F2_BLOCK=1 CYWFM_BUS_HS=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "unset before, set by the run: nothing left in kenv" "$(grep -c 'hw.cywfm.\(card_intr\|f2_block\|bus_hs\)' "$S/env")" 0
reset
presetEnv
echo 1 > "$S/failat"
CYWFM_CARD_INTR=0 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "kldload failure: exit status 1" "$?" 1
has "kldload failure: card_intr back" "$S/env" 'hw.cywfm.card_intr=1'
has "kldload failure: f2_block back" "$S/env" 'hw.cywfm.f2_block=0'
hasNot "kldload failure: bus_hs stays unset" "$S/env" 'hw.cywfm.bus_hs'
reset
presetEnv
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "network run: card_intr back" "$S/env" 'hw.cywfm.card_intr=1'
before "network run: kenv restored before the boot module is loaded" \
    "$(lastOf "$S/order" 'kenv hw.cywfm.card_intr=1')" "$(lastOf "$S/order" kldload)"
before "network run: bus_hs unset again before the boot module is loaded" \
    "$(lastOf "$S/order" 'kenv -u hw.cywfm.bus_hs')" "$(lastOf "$S/order" kldload)"

# --- temporary files: a private mktemp directory, gone after the run -------
tmpd=$WORK/tmp
mkdir "$tmpd"
reset
queue tx "0 10"
queue rx "0 5"
TMPDIR=$tmpd CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
name1=$(head -n 1 "$S/tmpnames")
case $name1 in
cywfm-reload.??????) echo "ok   temp: a mktemp name in TMPDIR ($name1 has six random characters)" ;;
*) echo "FAIL temp: name $name1"; fails=$((fails + 1)) ;;
esac
same "temp: directory gone after the run" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0
reset
queue tx "0 10"
queue rx "0 5"
TMPDIR=$tmpd CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
name2=$(head -n 1 "$S/tmpnames")
if [ -n "$name1" ] && [ "$name1" != "$name2" ]; then echo "ok   temp: the name differs from run to run"; else
	echo "FAIL temp: names $name1 / $name2"; fails=$((fails + 1)); fi
reset
queue tx "0 10"
echo 1 > "$S/failat"
TMPDIR=$tmpd CYWFM_GATE=1 CYWFM_TCP=192.0.2.9 CYWFM_HOLD=2 CYWFM_SYNC=0 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "temp: directory gone after a failed run" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0
reset
queue tx "0 10"
queue rx "0 5"
TMPDIR=$tmpd CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "temp: directory gone after a network run (ping files)" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0
hasNot "temp: the script builds no name from the process id" "$RT" '$$'
hasNot "temp: no fixed /tmp name for the TCP rates" "$RT" '/tmp/cywfm-reload-tcp'

# --- every hw.cywfm kenv variable the script sets goes back ---------------
envCywfm() {	# the hw.cywfm lines of the stub kenv, sorted
	grep '^hw.cywfm\.' "$S/env" | sort
}
presetAll() {
	printf '%s\n' 'hw.cywfm.card_intr=1' 'hw.cywfm.debug=5' 'hw.cywfm.stop_after=ram' \
	    'hw.cywfm.card_guard=0' 'hw.cywfm.irq_fix=0' 'hw.cywfm.pm=2' \
	    'hw.cywfm.empty=' 'hw.cywfm.other=keep' > "$S/env"
}
reset
presetAll
envCywfm > "$WORK/env.before"
CYWFM_DEBUG=0 CYWFM_STOP_AFTER=identified CYWFM_UNLOAD_RESET=1 CYWFM_BUS_HS=1 CYWFM_SYNC=0 \
    CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "all kenv: the run did set debug" "$S/kenv" 'hw.cywfm.debug=0'
has "all kenv: the run did set unload_reset" "$S/kenv" 'hw.cywfm.unload_reset=1'
envCywfm > "$WORK/env.after"
same "all kenv (reload-test): hw.cywfm variables as before the run" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset
presetAll
echo 1 > "$S/failat"
CYWFM_DEBUG=0 CYWFM_UNLOAD_RESET=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "all kenv (reload-test, failed load): as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset
: > "$S/env"
CYWFM_DEBUG=0 CYWFM_STOP_AFTER=identified CYWFM_UNLOAD_RESET=1 CYWFM_BUS_HS=1 CYWFM_SYNC=0 \
    CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "all kenv (reload-test, none before): none left" "$(envCywfm | wc -l | tr -d ' ')" 0
reset
presetAll
envCywfm > "$WORK/env.before"
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_DEBUG=0 CYWFM_UNLOAD_RESET=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
    sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "all kenv (reload-test, network run): as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"

# --- an interrupted network run brings the board back ---------------------
for sig in TERM INT HUP; do
	reset
	presetEnv
	SENDSIG=$sig CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_CARD_INTR=0 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
	    sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
	same "SIG$sig in a network run: exit status 1" "$?" 1
	same "SIG$sig: the signal was sent" "$(test -e "$S/sigsent" && echo yes || echo no)" yes
	same "SIG$sig: one load of the cycle and one of the restore" "$(count "$S/calls" 'kldload /nonexistent.ko')" 2
	same "SIG$sig: the boot module is loaded again" "$(tail -n 1 "$S/order")" kldload
	has "SIG$sig: network again, in the log" "$LOG" 'network again after'
	hasNot "SIG$sig: no third cycle" "$LOG" 'cycle 2: kldload'
	has "SIG$sig: card_intr back" "$S/env" 'hw.cywfm.card_intr=1'
	before "SIG$sig: kenv restored before the boot module" \
	    "$(lastOf "$S/order" 'kenv hw.cywfm.card_intr=1')" "$(lastOf "$S/order" kldload)"
	same "SIG$sig: netRestore ran once" "$(grep -c 'network again after' "$LOG")" 1
done
reset
presetEnv
SENDSIG=TERM CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "SIGTERM without CYWFM_NET: no signal, plain run ends 0" "$?" 0
reset
presetEnv
SENDSIG=TERM CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 TMPDIR=$tmpd \
    sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "SIGTERM: work directory gone" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0

# --- the shared kenv file next to the scripts -------------------------------
hasNot "shared: reload-test.sh keeps no saved values itself" "$RT" 'tunKeep_'
hasNot "shared: irqfix-test.sh keeps no saved values itself" "$TOOLS/irqfix-test.sh" 'tunKeep_'
has "shared: the file defines the save" "$TOOLS/kenv-keep.sh" 'kenvSave() {'
has "shared: the file defines the restore" "$TOOLS/kenv-keep.sh" 'kenvRestore() {'
copy=$WORK/copy
mkdir "$copy" "$WORK/elsewhere"
cp "$TOOLS/reload-test.sh" "$TOOLS/irqfix-test.sh" "$TOOLS/kenv-keep.sh" "$copy/"
reset
presetAll
envCywfm > "$WORK/env.before"
(cd "$WORK/elsewhere" && CYWFM_SYNC=0 CYWFM_STAGE=net80211 CYWFM_DEBUG=0 sh "$copy/reload-test.sh" 1 /nonexistent.ko "$LOG") > "$OUT" 2>&1
same "copy, started by full path from another directory: exit 0" "$?" 0
envCywfm > "$WORK/env.after"
same "copy, full path: kenv as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset
(cd "$copy" && CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh ./reload-test.sh 1 /nonexistent.ko "$LOG") > "$OUT" 2>&1
same "copy, started as ./reload-test.sh: exit 0" "$?" 0
reset
(cd "$copy" && CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh reload-test.sh 1 /nonexistent.ko "$LOG") > "$OUT" 2>&1
same "copy, started as reload-test.sh: exit 0" "$?" 0
alone=$WORK/alone
mkdir "$alone"
cp "$TOOLS/reload-test.sh" "$TOOLS/irqfix-test.sh" "$alone/"
for f in reload-test.sh irqfix-test.sh; do
	reset
	CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$alone/$f" 1 /nonexistent.ko "$WORK/alone.log" > "$OUT" 2>&1
	same "$f without kenv-keep.sh: exit 2" "$?" 2
	has "$f without kenv-keep.sh: says which file" "$OUT" 'kenv-keep.sh'
	same "$f without kenv-keep.sh: no kenv call" "$(wc -c < "$S/kenv" | tr -d ' ')" 0
	same "$f without kenv-keep.sh: nothing loaded" "$(wc -c < "$S/calls" | tr -d ' ')" 0
done

# --- irqfix-test.sh: the same three tunables ------------------------------
IQ=$TOOLS/irqfix-test.sh
CYWFM_LOG=$WORK/irqfix.log
export CYWFM_LOG
reset
CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
same "irqfix: exit status 0 (the writer moves across each check)" "$?" 0
hasNot "irqfix: no writer stall" "$OUT" 'WRITER STALLED'
has "irqfix: card_intr removed when not given" "$S/kenv" '-u hw.cywfm.card_intr'
has "irqfix: f2_block removed when not given" "$S/kenv" '-u hw.cywfm.f2_block'
has "irqfix: bus_hs removed when not given" "$S/kenv" '-u hw.cywfm.bus_hs'
hasNot "irqfix: none set when not given" "$S/kenv" 'hw.cywfm.f2_block='
reset
CYWFM_F2_BLOCK=1 CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
has "irqfix: f2_block alone" "$S/kenv" 'hw.cywfm.f2_block=1'
has "irqfix: bus_hs still removed" "$S/kenv" '-u hw.cywfm.bus_hs'
reset
CYWFM_F2_BLOCK=1 CYWFM_BUS_HS=1 CYWFM_CARD_INTR=0 CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
has "irqfix: f2_block with bus_hs" "$S/kenv" 'hw.cywfm.bus_hs=1'
has "irqfix: card_intr 0" "$S/kenv" 'hw.cywfm.card_intr=0'
has "irqfix: f2_block 1" "$S/kenv" 'hw.cywfm.f2_block=1'
reset
presetEnv
CYWFM_BUS_HS=1 CYWFM_CARD_INTR=0 CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
has "irqfix kept: card_intr is 1 again" "$S/env" 'hw.cywfm.card_intr=1'
hasNot "irqfix kept: card_intr 0 of the run is gone" "$S/env" 'hw.cywfm.card_intr=0'
has "irqfix kept: f2_block is 0 again" "$S/env" 'hw.cywfm.f2_block=0'
hasNot "irqfix kept: bus_hs, unset before, stays unset" "$S/env" 'hw.cywfm.bus_hs'
has "irqfix kept: other variables untouched" "$S/env" 'hw.cywfm.other=keep'
reset
CYWFM_BUS_HS=1 CYWFM_CARD_INTR=0 CYWFM_F2_BLOCK=1 CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
same "irqfix: tunables set by the run, none before: none left" "$(grep -c 'hw.cywfm.\(card_intr\|f2_block\|bus_hs\)' "$S/env")" 0
reset
presetEnv
echo 1 > "$S/failat"
CYWFM_CARD_INTR=0 CYWFM_DWELL=0 sh "$IQ" 2 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
same "irqfix kldload failure: exit status 1" "$?" 1
has "irqfix kldload failure: card_intr back" "$S/env" 'hw.cywfm.card_intr=1'
hasNot "irqfix kldload failure: bus_hs stays unset" "$S/env" 'hw.cywfm.bus_hs'

# every variable irqfix-test.sh sets goes back, set before or not
reset
presetAll
envCywfm > "$WORK/env.before"
CYWFM_GUARD=1 CYWFM_IRQ_FIX=1 CYWFM_DEBUG=1 CYWFM_PM=1 CYWFM_STOP_AFTER=chipid CYWFM_COUNTRY=GB \
    CYWFM_JOIN_COUNTERS=1 CYWFM_INIT_SET=3 CYWFM_BUS_HS=1 CYWFM_DWELL=0 \
    sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
has "irqfix all kenv: card_guard was set by the run" "$S/kenv" 'hw.cywfm.card_guard=1'
has "irqfix all kenv: country was set by the run" "$S/kenv" 'hw.cywfm.country=GB'
envCywfm > "$WORK/env.after"
same "irqfix all kenv: hw.cywfm variables as before the run" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset
presetAll
echo 1 > "$S/failat"
CYWFM_GUARD=1 CYWFM_COUNTRY=GB CYWFM_DWELL=0 sh "$IQ" 2 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "irqfix all kenv (failed load): as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset
: > "$S/env"
CYWFM_COUNTRY=GB CYWFM_STOP_AFTER=chipid CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
same "irqfix all kenv (none before): none left" "$(envCywfm | wc -l | tr -d ' ')" 0
reset
presetAll
envCywfm > "$WORK/env.before"
(cd "$copy" && CYWFM_DWELL=0 sh ./irqfix-test.sh 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt") > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "irqfix copy with kenv-keep.sh: kenv as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"

# temporary files: a mktemp directory in TMPDIR, gone after the run
reset
TMPDIR=$tmpd CYWFM_DWELL=0 sh "$IQ" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
case $(head -n 1 "$S/tmpnames") in
cywfm-irqfix.??????) echo "ok   irqfix temp: a mktemp name in TMPDIR" ;;
*) echo "FAIL irqfix temp: name $(head -n 1 "$S/tmpnames")"; fails=$((fails + 1)) ;;
esac
same "irqfix temp: directory gone after the run" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0
reset
echo 1 > "$S/failat"
TMPDIR=$tmpd CYWFM_DWELL=0 sh "$IQ" 2 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
same "irqfix temp: directory gone after a failed load" "$(ls -A "$tmpd" | wc -l | tr -d ' ')" 0
same "irqfix temp: the log is where CYWFM_LOG says" "$(test -s "$CYWFM_LOG" && echo yes || echo no)" yes
fixed=$(grep -v '^[[:space:]]*#' "$IQ" | grep '/tmp/cywfm-' | grep -v 'CYWFM_LOG\|CYWFM_WPA_LOG' | wc -l | tr -d ' ')
same "irqfix temp: no fixed /tmp/cywfm- name but the two logs" "$fixed" 0

# --- kenv-keep.sh keeps every hw.cywfm variable, not a fixed list -----------
reset
printf '%s\n' 'hw.cywfm.debug=5' 'hw.cywfm.irq_fix=0' 'hw.cywfm.futurevar=7' \
    'hw.cywfm.a.b=dotted' 'hw.cywfm.empty=' 'hw.cywfm.spaced=two words' \
    'hw.vendor.other=untouched' > "$S/env"
envCywfm > "$WORK/env.before"
PATH=$bin:$PATHSAVE sh -c '. "$1/kenv-keep.sh"; kenvSaveAll debug neverset
    kenv hw.cywfm.irq_fix=1; kenv hw.cywfm.futurevar=8; kenv -u hw.cywfm.a.b
    kenv -u hw.cywfm.empty; kenv hw.cywfm.spaced=changed; kenv hw.cywfm.neverset=1
    kenvRestore' sh "$TOOLS"
envCywfm | grep -v '^hw.cywfm.neverset=' > "$WORK/env.after"
same "kenvSaveAll: every variable of the start is back (also ones no list names)" \
    "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
hasNot "kenvSaveAll: a name given and unset at the start is removed again" "$S/env" 'hw.cywfm.neverset='
has "kenvSaveAll: a variable outside hw.cywfm is left alone" "$S/env" 'hw.vendor.other=untouched'
has "kenvSaveAll: irq_fix=0 back" "$S/env" 'hw.cywfm.irq_fix=0'
has "kenvSaveAll: a dotted name back" "$S/env" 'hw.cywfm.a.b=dotted'
has "kenvSaveAll: a value with a space back" "$S/env" 'hw.cywfm.spaced=two words'
reset
printf '%s\n' 'hw.cywfm.debug=5' > "$S/env"
PATH=$bin:$PATHSAVE sh -c '. "$1/kenv-keep.sh"; kenvSave debug; kenv hw.cywfm.debug=6
    kenvSave debug; kenvRestore' sh "$TOOLS"
has "kenvSave: a name saved twice keeps the first value" "$S/env" 'hw.cywfm.debug=5'

# A variable that no list of the script names, left changed by something
# else during the run (a wrapper, a module), is put back by the script.
PATH=$bin:$PATHSAVE
stub kldload 'echo kldload >> $S/order
[ -z "${TMPDIR:-}" ] || ls "$TMPDIR" >> $S/tmpnames
n=$(cat $S/loads 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/loads
echo "kldload $*" >> $S/calls
[ "$n" = "$(cat $S/failat 2>/dev/null)" ] && exit 1
# $S/sys.before: module lines this load writes to the syslog.
[ ! -r $S/sys.before ] || cat $S/sys.before >> "$CYWFM_SYSLOG"
[ "$1" = /boot/modules/cywfm.ko ] && : > $S/armed
: > $S/modloaded
[ -z "${MUTATE:-}" ] || { grep -v "^hw.cywfm.irq_fix=" $S/env > $S/env.n; mv $S/env.n $S/env
    echo hw.cywfm.irq_fix=1 >> $S/env; echo hw.cywfm.futurevar=gone >> $S/env; }
if [ -n "${SIGLOAD:-}" ] && [ "$1" = /nonexistent.ko ] && [ ! -e $S/sigsent ]; then
	: > $S/sigsent; kill -$SIGLOAD $PPID
fi
exit 0'
stub kldunload 'echo kldunload >> $S/order; echo kldunload >> $S/calls; rm -f $S/modloaded; exit 0'
stub kldstat '[ -e $S/modloaded ]'
reset2() { reset; rm -f "$S/modloaded"; }
reset2
printf '%s\n' 'hw.cywfm.irq_fix=0' 'hw.cywfm.futurevar=7' > "$S/env"
envCywfm > "$WORK/env.before"
MUTATE=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "reload-test: irq_fix and an unlisted variable changed during the run are back" \
    "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
same "reload-test: that run did not touch them itself" "$(grep -c 'irq_fix\|futurevar' "$S/kenv")" 2
irq=$TOOLS/irqfix-test.sh
reset2
printf '%s\n' 'hw.cywfm.irq_fix=0' 'hw.cywfm.futurevar=7' 'hw.cywfm.pm=3' > "$S/env"
envCywfm > "$WORK/env.before"
MUTATE=1 CYWFM_COUNTRY=GB CYWFM_STOP_AFTER=chipid CYWFM_DWELL=0 sh "$irq" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$OUT" 2>&1
envCywfm > "$WORK/env.after"
same "irqfix-test: an unlisted variable changed during the run is back" \
    "$(grep futurevar "$WORK/env.after")" "$(grep futurevar "$WORK/env.before")"
same "irqfix-test: irq_fix back to its start value" "$(grep irq_fix "$WORK/env.after")" 'hw.cywfm.irq_fix=0'

# --- CYWFM_RESTORE_BOOT: the boot module is loaded at the end --------------
BOOT='kldload /boot/modules/cywfm.ko'
reset2
presetAll
CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore boot off (default): the boot module is not loaded" "$(count "$S/calls" "$BOOT")" 0
same "restore boot off (default): exit 0" "$?" 0
reset2
presetAll
envCywfm > "$WORK/env.before"
CYWFM_RESTORE_BOOT=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 2 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore boot: exit status 0" "$?" 0
same "restore boot: the boot module is loaded once" "$(count "$S/calls" "$BOOT")" 1
same "restore boot: the test module was loaded in the two cycles only" "$(count "$S/calls" 'kldload /nonexistent.ko')" 2
same "restore boot: the boot module load is the last call" "$(tail -n 1 "$S/calls")" "$BOOT"
before "restore boot: kenv put back before the boot module" \
    "$(lastOf "$S/order" 'kenv hw.cywfm.card_intr=1')" "$(lastOf "$S/order" kldload)"
has "restore boot: network again, in the log" "$LOG" 'network again after'
has "restore boot: the log names the module" "$LOG" 'restore: kldload /boot/modules/cywfm.ko'
envCywfm > "$WORK/env.after"
same "restore boot: kenv as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
reset2
presetAll
echo 1 > "$S/failat"
CYWFM_RESTORE_BOOT=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore boot, failed load: exit status 1" "$?" 1
same "restore boot, failed load: the boot module is loaded" "$(count "$S/calls" "$BOOT")" 1
reset2
presetAll
CYWFM_RESTORE_BOOT=1 CYWFM_SYNC=0 CYWFM_STAGE=ram sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore boot, stage not reached: exit status 1" "$?" 1
same "restore boot, stage not reached: the boot module is loaded" "$(count "$S/calls" "$BOOT")" 1
for sig in TERM INT HUP; do
	reset2
	presetAll
	envCywfm > "$WORK/env.before"
	SIGLOAD=$sig CYWFM_RESTORE_BOOT=1 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
	    sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
	same "restore boot, SIG$sig: exit status 1" "$?" 1
	same "restore boot, SIG$sig: the signal was sent" "$(test -e "$S/sigsent" && echo yes || echo no)" yes
	hasNot "restore boot, SIG$sig: no second cycle" "$LOG" 'cycle 2: kldload'
	same "restore boot, SIG$sig: test module, unload, boot module" \
	    "$(grep -v '^kldunload$' "$S/calls" | tr '\n' ' ')|$(grep -c '^kldunload$' "$S/calls")" \
	    "kldload /nonexistent.ko kldload /boot/modules/cywfm.ko |1"
	same "restore boot, SIG$sig: the test module is unloaded before the boot module" \
	    "$(grep -E 'kldload|kldunload' "$S/order" | tr '\n' ' ')" "kldload kldunload kldload "
	before "restore boot, SIG$sig: kenv back after the unload, before the boot module" \
	    "$(lastOf "$S/order" kldunload)" "$(lastOf "$S/order" 'kenv hw.cywfm.card_intr=1')"
	before "restore boot, SIG$sig: kenv back before the boot module" \
	    "$(lastOf "$S/order" 'kenv hw.cywfm.card_intr=1')" "$(lastOf "$S/order" kldload)"
	envCywfm > "$WORK/env.after"
	same "restore boot, SIG$sig: kenv as before" "$(cat "$WORK/env.after")" "$(cat "$WORK/env.before")"
	same "restore boot, SIG$sig: restore ran once" "$(grep -c 'network again after' "$LOG")" 1
done
reset2
presetAll
SIGLOAD=TERM CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 3 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "no restore boot, SIGTERM: exit status 1" "$?" 1
same "no restore boot, SIGTERM: the boot module is not loaded" "$(count "$S/calls" "$BOOT")" 0
has "no restore boot, SIGTERM: kenv put back" "$S/env" 'hw.cywfm.card_intr=1'
reset2
presetAll
CYWFM_RESTORE_BOOT=1 CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
    sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "restore boot with CYWFM_NET=1: boot module, not the test module, at the end" \
    "$(tail -n 1 "$S/calls")" "$BOOT"
same "restore boot with CYWFM_NET=1: one boot module load" "$(count "$S/calls" "$BOOT")" 1
reset2
presetAll
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
same "CYWFM_NET=1 alone: ends as before, no boot module load" "$(count "$S/calls" "$BOOT")" 0

# --- no address after the restore: wait, then error, reboot only on request ---
# The sleep stub returns at once, so a wait of 120 s is 60 loops of the script.
netRun() {	# netRun [VAR=value ...]: a one-cycle CYWFM_NET=1 run, boot module restore
	env CYWFM_RESTORE_BOOT=1 CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 \
	    "$@" sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
}
reset2
presetAll
netRun ADDRAT=100000
same "no address, reboot option off: exit status 1" "$?" 1
same "no address, reboot option off: shutdown not called" "$(count "$S/calls" shutdown)" 0
has "no address, reboot option off: the log says what was waited for" "$LOG" 'no address on wlan0 after 120 s (CYWFM_NET_WAIT=120)'
has "no address, reboot option off: the log says it did not restart" "$LOG" 'not restarting'
reset2
presetAll
netRun ADDRAT=100000 CYWFM_NET_REBOOT=0
same "no address, CYWFM_NET_REBOOT=0: shutdown not called" "$(count "$S/calls" shutdown)" 0
reset2
presetAll
netRun ADDRAT=100000 CYWFM_NET_WAIT=10
has "no address, CYWFM_NET_WAIT=10: waited 10 s" "$LOG" 'no address on wlan0 after 10 s (CYWFM_NET_WAIT=10)'
reset2
presetAll
netRun ADDRAT=100000 CYWFM_NET_REBOOT=1
same "no address, CYWFM_NET_REBOOT=1: shutdown called once" "$(count "$S/calls" shutdown)" 1
has "no address, CYWFM_NET_REBOOT=1: the log says it restarts" "$LOG" 'restart (CYWFM_NET_REBOOT=1)'
reset2
presetAll
netRun ADDRAT=70
same "address only after the wait is over: exit status 1" "$?" 1
reset2
presetAll
netRun ADDRAT=30
same "address late but within the wait: exit status 0" "$?" 0
same "address late but within the wait: shutdown not called" "$(count "$S/calls" shutdown)" 0
has "address late but within the wait: network again" "$LOG" 'network again after'
reset2
presetAll
netRun ADDRAT=30 CYWFM_NET_WAIT=20
same "address later than a short wait: exit status 1" "$?" 1
reset2
presetAll
netRun CYWFM_NET_WAIT=abc
same "CYWFM_NET_WAIT not a number: exit 2" "$?" 2
has "CYWFM_NET_WAIT not a number: says why" "$OUT" 'CYWFM_NET_WAIT must be a number'
same "CYWFM_NET_WAIT not a number: nothing loaded" "$(wc -c < "$S/calls" | tr -d ' ')" 0
has "header documents CYWFM_NET_REBOOT" "$RT" 'CYWFM_NET_REBOOT=1'
has "header documents CYWFM_NET_WAIT" "$RT" 'CYWFM_NET_WAIT seconds (default 120'

# --- the debug line ----------------------------------------------------------
reset2
CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "debug default: the first output line says debug logging is on" "$OUT" 'debug logging is on (hw.cywfm.debug=1)'
has "debug default: the line says how to turn it off" "$OUT" 'CYWFM_DEBUG=0'
has "debug default: still set to 1" "$S/kenv" 'hw.cywfm.debug=1'
same "debug default: one such line" "$(grep -c 'debug logging is on' "$LOG")" 1
reset2
CYWFM_DEBUG=0 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
hasNot "CYWFM_DEBUG=0: no debug line" "$OUT" 'debug logging is on'
has "CYWFM_DEBUG=0: set to 0" "$S/kenv" 'hw.cywfm.debug=0'
has "header documents CYWFM_DEBUG=0" "$RT" 'CYWFM_DEBUG=0 for a few lines per load'
has "header documents CYWFM_RESTORE_BOOT" "$RT" 'CYWFM_RESTORE_BOOT=1 (default off)'

# --- the syslog rotated in a cycle (newsyslog at the full hour) ------------
# The module lines from before the rotation are in syslog.0.bz2: the cycle
# still has them, and its join-summary line has the join.
reset2
presetEnv
k() { echo "Dec  5 $1 generic kernel: cywfm: $2"; }
{ echo "Dec  5 14:58:00 generic syslogd: older line"; } > "$CYWFM_SYSLOG"
{ k 14:59:06 "version 0.22.14-t91, bus mmcbr"; k 14:59:06 "stage net80211"
  k 14:59:12 "wlan0 created on cywfm0"
  k 14:59:19 "join started: WPA2-PSK, authentication 0, channel 1"
  k 14:59:19 "event join result: status 0 (success), reason 0, address 34:e1:a9:00:00:01"
} > "$S/sys.before"
{ echo "Dec  5 15:00:00 generic newsyslog[1]: logfile turned over due to size>1000K"
  k 15:00:14 "leave: disassociation at 1 ms: firmware status 0, errno 0, wait 0 ms"
} > "$S/sys.after"
: > "$S/rotate"
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
has "rotated syslog: the cycle says so" "$LOG" "cycle 1: syslog rotated in the cycle, earlier lines read from $CYWFM_SYSLOG.0.bz2"
has "rotated syslog: lines from before the rotation" "$LOG" "cycle 1: cywfm: join started: WPA2-PSK"
has "rotated syslog: lines from after the rotation" "$LOG" "cycle 1: cywfm: leave: disassociation"
hasNot "rotated syslog: no older line" "$LOG" "older line"
hasNot "rotated syslog: MAC address masked" "$LOG" "34:e1:a9:00:00:01"
has "rotated syslog: the join is in the summary" "$LOG" "cycle 1: join-summary: start=Dec_5_14:59:06 version=0.22.14-t91 first=ok attempts=1 ok_attempt=1"
reset2
presetEnv
: > "$CYWFM_SYSLOG"
CYWFM_NET=1 CYWFM_HOLD=2 CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RT" 1 /nonexistent.ko "$LOG" > "$OUT" 2>&1
hasNot "syslog not rotated: no rotation line" "$LOG" "syslog rotated"
: > "$CYWFM_SYSLOG"

# --- syntax of the scripts --------------------------------------------------
PATH=$PATHSAVE

for f in reload-test.sh irqfix-test.sh kenv-keep.sh; do
	if sh -n "$TOOLS/$f"; then echo "ok   sh -n $f"; else
		echo "FAIL sh -n $f"; fails=$((fails + 1)); fi
done

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
