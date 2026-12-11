#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/board-lib.sh on its own: a signal that arrives while
# blRestore() runs must not cut the restore short.  The driver script below
# has the shape of the scripts that source the library (finish() calls
# blRestore, onSignal() calls finish()); the stub commands of
# tests/board_stubs.sh stand for the board, and one of them sends TERM to
# the driver in the middle of the restore.  Covered: TERM during the unload
# of the test module (before the kenv values are put back), TERM during the
# load of the boot module (after them), and three signals in a row; each
# time every restore step runs once, to the end, and the exit status is the
# one of the run.  Not covered: a signal from a terminal to the children of
# a real board command.
#
#   sh tests/test_board_lib.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
LOG=$WORK/lib.log
OUT=$WORK/lib.out
DRV=$WORK/driver.sh

# The driver: save a kenv value, change it, load the test module, then end
# the run as the real scripts do.
cat > "$DRV" <<EOS
blDir=$TOOLS
work=\$(mktemp -d "\${TMPDIR:-/tmp}/cywfm-lib.XXXXXX")
log=$LOG
. "\$blDir/board-lib.sh"
blInit
rc=0
finish() {
	blRestore
	restoreRc=\$?
	[ "\$1" = 0 ] || rc=1
	[ "\$restoreRc" = 0 ] || rc=1
	exit \$rc
}
onSignal() {
	trap '' INT TERM HUP
	blStep "interrupted"
	finish 1
}
trap 'rm -rf "\$work"' EXIT
trap onSignal INT TERM HUP
kenvSave debug
blTune "debug=7"
blLoad "$MODDIR/test-cywfm.ko" || finish 1
finish 0
EOS

drive() {	# drive: reset the board, run the driver, keep its status in $rc
	stubsReset
	: > "$LOG"
	: > "$S/env.before"
	sh "$DRV" > "$OUT" 2>&1
	rc=$?
}
restoreOnce() {	# restoreOnce "what"
	same "$1: boot module loaded once" "$(grep -c 'kldload .*boot-cywfm.ko' "$S/calls")" 1
	same "$1: test module unloaded once" "$(grep -c '^kldunload' "$S/calls")" 1
	same "$1: network started once" "$(count "$S/order" "service netif start wlan0")" 1
	same "$1: network again logged once" "$(grep -c 'restore: network again' "$LOG")" 1
	same "$1: kenv as before" "$(sort "$S/env")" "$(cat "$S/env.before")"
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module is loaded" || { echo "FAIL $1: boot module is not loaded"; fails=$((fails + 1)); }
}

# --- no signal: the baseline -------------------------------------------------------
drive
same "no signal: exit status 0" "$rc" 0
restoreOnce "no signal"

# --- TERM while the test module is being unloaded ----------------------------------------
stubsReset
: > "$LOG"
: > "$S/env.before"
cat > "$S/onunload" <<'EOS'
[ -f $S/sigdone ] || { : > $S/sigdone; kill -TERM $PPID; }
EOS
sh "$DRV" > "$OUT" 2>&1
rc=$?
[ -f "$S/sigdone" ] && echo "ok   TERM in unload: the signal was sent" || { echo "FAIL TERM in unload: no signal sent"; fails=$((fails + 1)); }
same "TERM in unload: exit status 0" "$rc" 0
restoreOnce "TERM in unload"

# --- TERM while the boot module is being loaded -----------------------------------------
stubsReset
: > "$LOG"
: > "$S/env.before"
SENDSIG=TERM SIGAT=2
export SENDSIG SIGAT
sh "$DRV" > "$OUT" 2>&1
rc=$?
unset SENDSIG SIGAT
same "TERM in boot load: exit status 0" "$rc" 0
restoreOnce "TERM in boot load"

# --- three signals in a row ---------------------------------------------------------------
stubsReset
: > "$LOG"
: > "$S/env.before"
cat > "$S/onunload" <<'EOS'
kill -TERM $PPID; kill -HUP $PPID; kill -INT $PPID
EOS
sh "$DRV" > "$OUT" 2>&1
rc=$?
same "TERM, HUP, INT in unload: exit status 0" "$rc" 0
restoreOnce "TERM, HUP, INT in unload"

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails FAILED"; exit 1; fi
