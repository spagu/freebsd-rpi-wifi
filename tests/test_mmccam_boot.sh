#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/mmccam-boot/: every script parses, and steps-stage.sh
# runs the stages and tunables it is given, in order, through the run
# function boottest.sh defines (a stub here that only records).
#
#   sh tests/test_mmccam_boot.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
DIR=$REPO/tools/mmccam-boot
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0
out=$WORK/calls

is() {		# is "what" got expected
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1"; echo "  got:      $2"; echo "  expected: $3"
		fails=$((fails + 1)); fi
}

for f in "$DIR"/*.sh "$DIR"/rc.test "$DIR"/t29b.rc; do
	if sh -n "$f"; then echo "ok   parses: ${f##*/}"; else
		echo "FAIL parses: ${f##*/}"; fails=$((fails + 1)); fi
done

# steps-stage.sh as boottest.sh sources it: D set, run defined.
stages() {	# stages [stages-file-content] [tunables-file-content]
	D=$WORK/d
	rm -rf "$D"; mkdir -p "$D"
	[ $# -ge 1 ] && printf '%s\n' "$1" > "$D/stages"
	[ $# -ge 2 ] && printf '%s\n' "$2" > "$D/tunables"
	: > "$out"
	run() { echo "$*" >> "$out"; }
	. "$DIR/steps-stage.sh"
	tr '\n' ';' < "$out"
}

KO=$WORK/d/obj-sdiob/cywfm.ko
one() {		# the five steps of one stage
	echo "kenv hw.cywfm.stop_after=$1;kldload $KO;cw;kldunload cywfm;sh -c dmesg | tail -15;"
}

is "no stages file: identified, then chipid" "$(stages)" \
    "$(one identified)$(one chipid)"
is "stages from the file, in order" "$(stages 'cores ram')" \
    "$(one cores)$(one ram)"
is "one stage per line works too" "$(stages "$(printf 'cores\nram')")" \
    "$(one cores)$(one ram)"
is "tunables first, empty lines skipped" \
    "$(stages download "$(printf 'hw.cywfm.sdiob_block=0\n\nhw.cywfm.sdiob_bus=1')")" \
    "kenv hw.cywfm.sdiob_block=0;kenv hw.cywfm.sdiob_bus=1;$(one download)"

# rc.test as rc.conf sources it: kenv and conscontrol are stubs on PATH
# that record their calls; the stub kenv prints a value only when the
# test sets one.
rctest() {	# rctest [value of hw.usb.ucom.cons_unit]
	B=$WORK/bin
	rm -rf "$B"; mkdir -p "$B"
	printf '#!/bin/sh\n[ -n "%s" ] && echo "%s"; exit 0\n' "${1:-}" "${1:-}" > "$B/kenv"
	printf '#!/bin/sh\necho "conscontrol $*" >> %s\n' "$out" > "$B/conscontrol"
	chmod +x "$B/kenv" "$B/conscontrol"
	: > "$out"
	(PATH=$B:$PATH; . "$DIR/rc.test"; echo "dumpdev=$dumpdev" >> "$out")
	tr '\n' ';' < "$out"
}

is "rc.test without the ucom tunable: no console change" "$(rctest)" \
    "dumpdev=NO;"
is "rc.test with hw.usb.ucom.cons_unit: ucom added as a console" \
    "$(rctest 0)" "conscontrol add ucom;dumpdev=NO;"

# fallback.c: FreeBSD only (reboot(2) flags); argument checks without
# the reboot, which needs root.
if [ "$(uname -s)" = FreeBSD ] && command -v cc >/dev/null; then
	if cc -O2 -Wall -Werror -o "$WORK/fallback" "$DIR/fallback.c"; then
		"$WORK/fallback" >/dev/null 2>&1
		is "fallback without an argument: usage" "$?" 2
		"$WORK/fallback" 0 >/dev/null 2>&1
		is "fallback with 0 seconds: usage" "$?" 2
	else
		echo "FAIL fallback.c compiles"; fails=$((fails + 1))
	fi
else
	echo "skip fallback.c (needs FreeBSD)"
fi

if [ $fails -ne 0 ]; then echo "$fails failed"; exit 1; fi
echo "all passed"
