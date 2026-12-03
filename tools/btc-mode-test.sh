#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Checks of hw.cywfm.btc_mode, N loads each (read the OID with
# tools/sysctl-read, which shows the errno that sysctl(8) hides).  Per load
# with the whole bring-up:
#
#   equal    the OID, `sysctl hw.cywfm.fw_get=btc_mode/x` (the first word of
#            its summary) and the OID again give one value
#   calls    READS reads of the OID raise hw.cywfm.ctl_calls by READS, one
#            firmware command per read
#   probe    READS size probes (no buffer) raise it by 0
#   listing  the OID is not in `sysctl hw.cywfm` and not in `sysctl -a`
#   nonroot  a read as CYWFM_USER (default nobody) fails with EPERM and
#            raises ctl_calls by 0
#   equalcreate  after `ifconfig wlan0 create wlandev cywfm0` (no country)
#            the OID and fw_get=btc_mode/x give one value (the firmware
#            changes the value between load and create, so the comparison
#            is made at each step)
#
# After the checks above the load goes on step by step: create, then
# `ifconfig wlan0 country CYWFM_COUNTRY` (default GB), then `up`, and at
# each step, and right after the load, the OID and fw_get are read.  The log
# gets
#   btc-step: load=A create=B country=C up=D       (the OID at each step)
#   btc-step fw: load=A create=B country=C up=D    (the fw_get word)
# and the summary counts, over the loads, the first step at which the OID
# gave 1, or "never".
#
# Then a load with hw.cywfm.stop_after=CYWFM_STOP_AFTER (default firmware,
# no poll thread):
#
#   stopped  every read gives -1 and the kernel log (CYWFM_SYSLOG, default
#            /var/log/messages) has no new cywfm line
#
# The summary counts each check as passed of loads run.  The run takes
# wlan0 down: start it detached (nohup sh tools/btc-mode-test.sh ... &).
# At the end, also after a failure or INT, TERM, HUP, the board is as it
# booted: test module unloaded, kenv values back, /boot/modules/cywfm.ko
# loaded, network of rc.conf started (tools/board-lib.sh; exit 1 when no
# address comes within CYWFM_NET_WAIT s).  Nothing is written to
# /etc/rc.conf, /boot/loader.conf or /boot/modules.
#
# Needs next to it: board-lib.sh, kenv-keep.sh, sysctl-read.c (or a built
# sysctl-read).  The stage must be CYWFM_STAGE (default net80211) for the
# full-load checks.  Written, host-tested (tests/test_btc_mode.sh), not run
# on a board.
#
#   CYWFM_READS (10), CYWFM_USER (nobody), CYWFM_STOP_AFTER (firmware),
#   CYWFM_COUNTRY (GB),
#   CYWFM_STAGE (net80211), CYWFM_TUNE ("name=value ..." for each load),
#   CYWFM_SYSCTL_READ, CYWFM_SYSLOG, CYWFM_LOG
#
# usage: btc-mode-test.sh [loads] [module] [log]

loads=${1:-3}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-${CYWFM_LOG:-/tmp/cywfm-btc-mode.log}}
reads=${CYWFM_READS:-10}
user=${CYWFM_USER:-nobody}
stopStage=${CYWFM_STOP_AFTER:-firmware}
want=${CYWFM_STAGE:-net80211}
tune=${CYWFM_TUNE:-}
syslog=${CYWFM_SYSLOG:-/var/log/messages}
country=${CYWFM_COUNTRY:-GB}
oid=hw.cywfm.btc_mode

for numV in loads reads; do
	eval "numVal=\$$numV"
	case $numVal in
	''|*[!0-9]*|0)
		echo "btc-mode-test: $numV must be a number of at least 1, got '$numVal'" >&2
		exit 2 ;;
	esac
done
case $stopStage in
''|*[!a-z0-9_]*)
	echo "btc-mode-test: CYWFM_STOP_AFTER '$stopStage' is not a stage name" >&2
	exit 2 ;;
esac
case $user in
''|*[!A-Za-z0-9_.-]*)
	echo "btc-mode-test: CYWFM_USER '$user' is not a user name" >&2
	exit 2 ;;
esac
case $country in
[A-Z][A-Z]) ;;
*)	echo "btc-mode-test: CYWFM_COUNTRY must be two capital letters, got '$country'" >&2
	exit 2 ;;
esac

blDir=$(dirname "$0")
if [ ! -r "$blDir/board-lib.sh" ]; then
	echo "btc-mode-test: $blDir/board-lib.sh missing (copy tools/board-lib.sh next to the script)" >&2
	exit 2
fi
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-btc.XXXXXX") || exit 1
. "$blDir/board-lib.sh"
blInit
blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }
blReader || { rm -rf "$work"; exit 2; }

results=$work/results
: > "$results"
tunSaved=0
ran=0
rc=0

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$blDone" = 1 ] || blRestore
	rm -rf "$work"
}

summary() {
	for sumC in equal calls probe listing nonroot equalcreate stopped; do
		blStep "summary: $sumC: passed $(grep -c "^$sumC pass" "$results") of $(grep -c "^$sumC " "$results")"
	done
	blStep "summary: btc_mode first 1 at: load $(grep -c '^first load$' "$results"), create $(grep -c '^first create$' "$results"), country $(grep -c '^first country$' "$results"), up $(grep -c '^first up$' "$results"), never $(grep -c '^first never$' "$results") of $(grep -c '^first ' "$results") loads"
	blStep "summary: loads run $ran of $loads"
}

finish() {
	summary
	blRestore
	restoreRc=$?
	[ "$1" = 0 ] || rc=1
	[ "$restoreRc" = 0 ] || rc=1
	grep -q '^[a-z]* fail' "$results" && rc=1
	[ "$ran" -eq "$loads" ] || rc=1
	exit $rc
}

onSignal() {
	trap '' INT TERM HUP
	blStep "interrupted"
	finish 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

# check name pass|fail text
check() {
	echo "$1 $2 $3" >> "$results"
	blStep "load $n: $1 $2: $3"
}

# The integer the OID gave (reader line with value=), or "none".
btcRead() {
	v=$("$reader" -n 1 -b 4 -v "$oid" 2>&1 | sed -n 's/.*result=ok .*value=\(-*[0-9][0-9]*\).*/\1/p' | head -1)
	echo "${v:-none}"
}

ctlCalls() {
	sysctl -n hw.cywfm.ctl_calls 2>/dev/null
}

# First word of the fw_get summary after a read of btc_mode/x, as a number.
fwWord() {
	sysctl hw.cywfm.fw_get=btc_mode/x >/dev/null 2>&1
	w=$(sysctl -n hw.cywfm.fw_get 2>/dev/null | sed -En 's/.*word (0x[0-9a-fA-F]+|[0-9]+),.*/\1/p' | head -1)
	case $w in
	'') echo none ;;
	*)	echo $((w)) ;;
	esac
}

loadWith() {	# loadWith stop_after-or-empty
	blTune "$tune"
	if [ -n "$1" ]; then
		kenv "hw.cywfm.stop_after=$1" >/dev/null
	else
		kenv -u hw.cywfm.stop_after 2>/dev/null
	fi
	blLoad "$module" || { blStep "load $n: kldload failed"; finish 1; }
	blStep "load $n: stage $(sysctl -n hw.cywfm.stage 2>/dev/null), version $(sysctl -n hw.cywfm.version 2>/dev/null)"
}

unloadIt() {
	kldunload cywfm || { blStep "load $n: kldunload failed"; finish 1; }
}

fullChecks() {
	stage=$(sysctl -n hw.cywfm.stage 2>/dev/null)
	if [ "$stage" != "$want" ]; then
		check equal fail "stage is $stage, not $want"
		return
	fi
	a=$(btcRead)
	f=$(fwWord)
	b=$(btcRead)
	loadA=$a
	loadF=$f
	if [ "$a" != none ] && [ "$a" = "$f" ] && [ "$b" = "$f" ]; then
		check equal pass "btc_mode $a, fw_get word $f, btc_mode again $b"
	else
		check equal fail "btc_mode $a, fw_get word $f, btc_mode again $b"
	fi
	c0=$(ctlCalls)
	"$reader" -n "$reads" -b 4 -v "$oid" > "$work/calls.out" 2>&1
	c1=$(ctlCalls)
	d=$((c1 - c0))
	if [ "$d" -eq "$reads" ]; then
		check calls pass "$reads reads, ctl_calls +$d"
	else
		check calls fail "$reads reads, ctl_calls +$d (expected +$reads)"
	fi
	c0=$(ctlCalls)
	"$reader" -p -n "$reads" "$oid" > "$work/probe.out" 2>&1
	c1=$(ctlCalls)
	d=$((c1 - c0))
	if [ "$d" -eq 0 ]; then
		check probe pass "$reads size probes, ctl_calls +$d"
	else
		check probe fail "$reads size probes, ctl_calls +$d (expected +0)"
	fi
	# Anchored: the fw_get line ("hw.cywfm.fw_get: btc_mode: ...") left by
	# the equal check names btc_mode too and is not the OID.
	inList=$(sysctl hw.cywfm 2>/dev/null | grep -c '^hw\.cywfm\.btc_mode:')
	inAll=$(sysctl -a 2>/dev/null | grep -c '^hw\.cywfm\.btc_mode:')
	if [ "$inList" -eq 0 ] && [ "$inAll" -eq 0 ]; then
		check listing pass "not in sysctl hw.cywfm (0 lines), not in sysctl -a (0 lines)"
	else
		check listing fail "in sysctl hw.cywfm $inList line(s), in sysctl -a $inAll line(s)"
	fi
	cp "$reader" "$work/reader-user"
	chmod 755 "$work" "$work/reader-user"
	c0=$(ctlCalls)
	su -m "$user" -c "$work/reader-user -n 1 -b 4 -v $oid" > "$work/user.out" 2>&1
	c1=$(ctlCalls)
	d=$((c1 - c0))
	if grep -q 'result=EPERM' "$work/user.out" && ! grep -q 'result=ok' "$work/user.out" && [ "$d" -eq 0 ]; then
		check nonroot pass "$user: EPERM, ctl_calls +$d"
	else
		check nonroot fail "$user: $(tr '\n' ' ' < "$work/user.out" | cut -c1-120), ctl_calls +$d"
	fi
	stepLoad
}

# The OID and the fw_get word as "A F" at the step named $1; the steps go on
# in stepLoad: create, country, up (fw_get is read by fwWord).
stepRead() {
	stepA=$(btcRead)
	stepF=$(fwWord)
	stepVals="$stepVals $1=$stepA"
	stepFw="$stepFw $1=$stepF"
	[ "$stepFirst" = never ] || return 0
	[ "$stepA" != 1 ] || stepFirst=$1
}

# The load after the checks above: create without a country, country, up.
stepLoad() {
	stepVals=
	stepFw=
	stepFirst=never
	stepA=$loadA
	stepF=$loadF
	stepVals=" load=$stepA"
	stepFw=" load=$stepF"
	[ "$stepA" != 1 ] || stepFirst=load
	if ! ifconfig wlan0 create wlandev cywfm0 >/dev/null 2>&1; then
		check equalcreate fail "ifconfig wlan0 create failed"
		blStep "load $n: btc-step: not run, create failed"
		echo "first never" >> "$results"
		return
	fi
	stepRead create
	if [ "$stepA" != none ] && [ "$stepA" = "$stepF" ]; then
		check equalcreate pass "after create: btc_mode $stepA, fw_get word $stepF"
	else
		check equalcreate fail "after create: btc_mode $stepA, fw_get word $stepF"
	fi
	ifconfig wlan0 country "$country" >/dev/null 2>&1
	stepRead country
	ifconfig wlan0 up >/dev/null 2>&1
	stepRead up
	blStep "load $n: btc-step:$stepVals"
	blStep "load $n: btc-step fw:$stepFw"
	echo "first $stepFirst" >> "$results"
	ifconfig wlan0 destroy 2>/dev/null
}

stoppedChecks() {
	sleep 2
	mark=$(wc -l < "$syslog" 2>/dev/null | tr -d ' ')
	"$reader" -n 3 -b 4 -v "$oid" > "$work/stop.out" 2>&1
	sleep 2
	lines=$(tail -n +$((${mark:-0} + 1)) "$syslog" 2>/dev/null | grep -c 'cywfm')
	if [ "$(grep -c 'result=ok len=4 value=-1 count=3' "$work/stop.out")" = 1 ] && [ "$lines" -eq 0 ]; then
		check stopped pass "stop_after=$stopStage: 3 reads gave -1, $lines new cywfm log lines"
	else
		check stopped fail "stop_after=$stopStage: $(tr '\n' ' ' < "$work/stop.out" | cut -c1-120), $lines new cywfm log lines"
	fi
}

: > "$log"
blStep "btc-mode-test: $loads loads, $reads reads per check, user $user, stop_after $stopStage, country $country"
kenvSaveAll $(blTuneNames "$tune") stop_after
tunSaved=1
blTune "$tune"
blGuard || { blRestore; exit 2; }
if kldstat -q -m cywfm; then
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || { blStep "start: kldunload failed"; finish 1; }
fi

n=1
while [ "$n" -le "$loads" ]; do
	loadWith ""
	fullChecks
	unloadIt
	loadWith "$stopStage"
	stoppedChecks
	unloadIt
	ran=$((ran + 1))
	n=$((n + 1))
done
blStep "done: $loads loads"
finish 0
