#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/sysctl-read.c.  sysctlbyname() is not on Linux, so the tool
# is compiled against a stand-in (tests/fixtures/sysctl-stub/sys/sysctl.h and
# tests/fixtures/sysctl-stub.c) that answers from a script file: success
# with a length, or one of ENXIO, ENOENT, ENOMEM, EPERM, EINVAL.  What the
# test covers: counting per distinct outcome, the phase from the marker
# file, the buffer size (ENOMEM), the size probe, the write, -v, -n, -t,
# the end on SIGTERM with the counts printed, the table limit and the
# usage errors.  What it cannot cover: the real kernel's answers, in
# particular which errno an unload gives; that is for the board.
#
#   sh tests/test_sysctl_read.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0
SR=$WORK/sysctl-read
OUT=$WORK/out.txt
export SR_STUB=$WORK/script SR_STUB_MARK=$WORK/marker \
    SR_STUB_CALLS=$WORK/calls SR_STUB_WRITES=$WORK/writes

has() {		# has "what" "fixed text"
	if grep -qF -- "$2" "$OUT"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasNot() {
	if grep -qF -- "$2" "$OUT"; then echo "FAIL $1"; fails=$((fails + 1))
	else echo "ok   $1"; fi
}
same() {	# same "what" got expected
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 (got $2, expected $3)"; fails=$((fails + 1)); fi
}
script() {	# script line ...  (one directive per argument)
	: > "$SR_STUB"
	for l in "$@"; do echo "$l" >> "$SR_STUB"; done
	rm -f "$SR_STUB_MARK" "$SR_STUB_CALLS" "$SR_STUB_WRITES"
}

if ! cc -Wall -Wextra -Werror -I "$REPO/tests/fixtures/sysctl-stub" -o "$SR" \
    "$REPO/tools/sysctl-read.c" "$REPO/tests/fixtures/sysctl-stub.c" 2> "$WORK/cc.err"; then
	cat "$WORK/cc.err"
	echo "FAIL tools/sysctl-read.c does not compile with -Wall -Wextra -Werror"
	exit 1
fi
echo "ok   builds with -Wall -Wextra -Werror"

# --- one call, the default ---------------------------------------------------
script "ok 4 -1"
"$SR" -v hw.cywfm.btc_mode > "$OUT"
same "default: one line" "$(wc -l < "$OUT" | tr -d ' ')" 1
has "default: ok with the length and the value" "phase=all result=ok len=4 value=-1 count=1"
same "default: buffer of 4096 bytes" "$(cat "$SR_STUB_CALLS")" "hw.cywfm.btc_mode 4096"
"$SR" hw.cywfm.btc_mode > "$OUT"
hasNot "no -v: no value" "value="

# --- counts per distinct outcome -----------------------------------------------
script "ok 4 7" "err ENXIO" "err ENXIO" "err ENOENT" "err EPERM"
"$SR" -n 6 hw.cywfm.chip_state > "$OUT"
has "ok counted once" "result=ok len=4 count=1"
has "ENXIO counted twice" "result=ENXIO count=2"
has "ENOENT counted once" "result=ENOENT count=1"
has "EPERM: the last line repeats" "result=EPERM count=2"
same "four distinct outcomes, four lines" "$(wc -l < "$OUT" | tr -d ' ')" 4

script "err EINVAL"
"$SR" -n 3 hw.cywfm.chip_state > "$OUT"
has "another errno is other, with its number" "result=other errno=22 count=3"

# --- buffer size ----------------------------------------------------------------
script "ok 500"
"$SR" -b 100 -n 2 hw.cywfm.chip_state > "$OUT"
has "a buffer of 100 bytes for a reply of 500: ENOMEM" "phase=all result=ENOMEM count=2"
hasNot "no ok with the small buffer" "result=ok"
same "the call used the buffer asked for" "$(sort -u "$SR_STUB_CALLS")" "hw.cywfm.chip_state 100"
"$SR" -b 4096 hw.cywfm.chip_state > "$OUT"
has "a buffer that is big enough: ok with the length" "result=ok len=500 count=1"

# --- size probe -------------------------------------------------------------------
script "ok 500"
"$SR" -p -n 3 hw.cywfm.chip_state > "$OUT"
has "probe: the length without a buffer" "result=ok len=500 count=3"
same "probe: calls with no buffer" "$(sort -u "$SR_STUB_CALLS")" "hw.cywfm.chip_state probe"

# --- write ------------------------------------------------------------------------
script "ok 0"
"$SR" -w counters/x -n 2 hw.cywfm.fw_get > "$OUT"
has "write: ok" "result=ok len=0 count=2"
same "write: the text went to the OID" "$(sort -u "$SR_STUB_WRITES")" "counters/x"
same "write: calls are writes" "$(sort -u "$SR_STUB_CALLS")" "hw.cywfm.fw_get write"
script "err ENXIO"
"$SR" -w ver hw.cywfm.fw_get > "$OUT"
has "write refused with ENXIO is counted" "result=ENXIO count=1"

# --- phase from the marker file ---------------------------------------------------
script "err ENXIO"
: > "$SR_STUB_MARK"
"$SR" -m "$SR_STUB_MARK" -n 2 hw.cywfm.chip_state > "$OUT"
has "marker present: phase in" "phase=in result=ENXIO count=2"
rm -f "$SR_STUB_MARK"
"$SR" -m "$SR_STUB_MARK" -n 2 hw.cywfm.chip_state > "$OUT"
has "marker absent: phase out" "phase=out result=ENXIO count=2"
# The stand-in creates the marker inside call 2 and removes it inside call 4;
# the tool looks at the file before each call.
script "ok 4 1" "mark" "err ENXIO" "err ENXIO" "unmark" "err ENOENT"
"$SR" -m "$SR_STUB_MARK" -n 5 hw.cywfm.chip_state > "$OUT"
has "window: ok before it" "phase=out result=ok len=4 count=1"
has "window: the call that opened it" "phase=out result=ENXIO count=1"
has "window: ENXIO inside" "phase=in result=ENXIO count=1"
has "window: ENOENT inside, the call that closed it" "phase=in result=ENOENT count=1"
has "window: ENOENT after it" "phase=out result=ENOENT count=1"

# --- time limit ---------------------------------------------------------------------
script "ok 4 3"
"$SR" -t 1 -i 20000 -v hw.cywfm.btc_mode > "$OUT"
same "-t: exit status 0" "$?" 0
n=$(sed -n 's/.*count=\([0-9]*\)/\1/p' "$OUT" | head -1)
if [ "${n:-0}" -ge 5 ] && [ "${n:-0}" -le 60 ]; then echo "ok   -t 1 with 20 ms between calls: $n calls"
else echo "FAIL -t 1 gave $n calls"; fails=$((fails + 1)); fi

# --- end on SIGTERM -------------------------------------------------------------------
script "err ENXIO"
"$SR" -n 0 -i 1000 hw.cywfm.chip_state > "$OUT" &
pid=$!
sleep 1
kill -TERM "$pid"
wait "$pid"
same "SIGTERM: exit status 0" "$?" 0
has "SIGTERM: the counts are printed" "phase=all result=ENXIO count="
n=$(sed -n 's/.*count=\([0-9]*\)/\1/p' "$OUT" | head -1)
if [ "${n:-0}" -ge 10 ]; then echo "ok   SIGTERM: $n calls before the stop"
else echo "FAIL SIGTERM: $n calls"; fails=$((fails + 1)); fi

# --- table limit ------------------------------------------------------------------------
: > "$SR_STUB"
i=1
while [ "$i" -le 70 ]; do echo "ok 4 $i" >> "$SR_STUB"; i=$((i + 1)); done
rm -f "$SR_STUB_CALLS"
"$SR" -n 70 -v hw.cywfm.btc_mode > "$OUT"
same "70 distinct values: 64 lines and the untracked line" "$(wc -l < "$OUT" | tr -d ' ')" 65
has "the calls past the table are counted" "result=untracked count=6"

# --- usage ---------------------------------------------------------------------------------
for args in "" "-p -w x hw.cywfm.fw_get" "-b 0 hw.cywfm.btc_mode" "-z hw.cywfm.btc_mode" "a b"; do
	"$SR" $args > "$OUT" 2>&1
	same "usage error for '$args': status 2" "$?" 2
done

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
