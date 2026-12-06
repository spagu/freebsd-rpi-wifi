#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Board steps of the WPA3-SAE (external authentication) work, on one board:
# the probes P1 to P3 and the steps B1 and B2 (docs/wpa3-sae-plan.md), and
# B3 to B5 behind CYWFM_SAE_AP=1.  Every check is logged as "passed N of M".
#
#   P1  load without hw.cywfm.sae; `fw_get=cap` lists sae_ext, and
#       sae_external_auth_timeout, extsae_transition_mode and extauth_enable
#       read (no errno); fault stays none.
#   P2  event_msgs_ext: the read with input (`+01001818`, else `+01000000`)
#       answers.  The write (`:01031800` and the 24 mask bytes with byte 23
#       ORed with 0x38) runs only with CYWFM_SAE_P2_WRITE=1, because it may
#       halt the firmware; then the mask is read back, wlan0 is created and a
#       scan lists networks.  Without the option the step ends "partial".
#   P3  wpa_auth 0x40000 with no wlan0: written, read back as 0x40000, then
#       0 written again (also after a failure).
#   B1  tools/reload-test.sh, CYWFM_SAE_CYCLES cycles (first argument,
#       default 20) with hw.cywfm.sae=0 and CYWFM_NET=1: every cycle joined
#       (a success in its join-summary line, or an address on wlan0),
#       no module line "cywfm: sae", sae_cap and every sae_* counter 0 in the
#       cycle's counters line; then one load: `sae-probe caps wlan0` is EINVAL
#       and sae_cap reads 0.
#   B2  sae=1 without a WPA3 network.
#       pi4, pi5: with mfp=1, the same cycles (with a scan each) join with
#         sae_cap 1 and all other sae_* counters 0; one load shows the event
#         mask line followed by an event_msgs_ext line, `sae-probe caps`
#         shows SAE, and `sae-probe tx wlan0` is ENOTCONN with sae_tx_refused
#         1, sae_tx 0, ctl_fw_errors unchanged and fault none.  pi4 also
#         loads with sae=1 mfp=0: sae_cap 0 and one line that names mfp.
#       zero2w: with mfp=1 sae_cap is 0, one line says "no firmware route",
#         `caps` shows no SAE, and the cycles join as in B1, each with that
#         line.  That is the expected result for this board, so it passes.
#   B3  (WPA3 network) the request event: `sae-probe join ... fail`: exit 0,
#       sae_requests 1, sae_status 1, fault none, the event dump kept.
#   B4  (WPA3 network) `join ... badcommit`, CYWFM_SAE_LOADS loads (5): exit
#       0, sae_tx 1, no halt after 6 s, a received record printed.
#   B5  (WPA3 network) `join ... hold`, then `ifconfig wlan0 destroy` in
#       CYWFM_SAE_LOADS loads and `kldunload cywfm` in as many: every one
#       returns 0 within CYWFM_SAE_LIMIT s, an "auth_status fail" line, no panic.
#
# Pass and fail.  Each check has a count of loads or cycles passed over a
# count run.  A step PASSES when every check passed all, FAILS when one
# passed fewer, and is PARTIAL when a check was not run (P2 without the
# write).  The last lines are "summary: <step> <check>: N of M" and
# "summary: <step>: PASS|FAIL|PARTIAL"; "summary: steps ..." counts them.
#
# Exit status: 0 every step run passed or was partial, the board is back;
# 1 a check failed, a load or unload failed, a step stopped early, or the
# board is not back (no address within CYWFM_NET_WAIT s); 2 a refusal before
# anything changed (bad parameter, B3 to B5 without CYWFM_SAE_AP=1, a helper
# missing, card_guard and irq_fix both 0).
#
# The run takes wlan0 down, the way you reach the board over Wi-Fi: start it
# detached (nohup sh tools/sae-test.sh ... &) or use the serial console.  At
# the end, also after a failure or INT, TERM, HUP, the test module is
# unloaded, the kenv values are put back, /boot/modules/cywfm.ko is loaded
# and the network of rc.conf started (tools/board-lib.sh).  Nothing is written
# to /etc/rc.conf, /boot/loader.conf or /boot/modules, and
# hw.bcm2835.sdhci.pio_mode is not touched.  The log has no network name,
# passphrase or MAC address; the hex dump of B3 and B4 (BSSID bytes) goes to
# CYWFM_SAE_DUMP, not to the log.
#
# Needs next to it: board-lib.sh, kenv-keep.sh, reload-test.sh,
# join-summary.sh, join-count.awk, and sae-probe (built with
# `cc -I driver -o sae-probe tools/sae-probe.c`, or give the source and
# CYWFM_SAE_INC, default ../driver, and the script builds it).  The module
# must have the sae_cap and sae_* sysctls, except for P1 to P3, which also run
# against the module of main.
#
#   CYWFM_SAE_BOARD     pi4, pi5 or zero2w (required)
#   CYWFM_SAE_STEPS     steps in order (default pi4 "P1 P2 P3 B1 B2",
#                       else "B1 B2"; with CYWFM_SAE_AP=1 also "B3 B4 B5"
#                       on pi4 and "B3" on pi5)
#   CYWFM_SAE_AP        1 allows B3 to B5; they also need CYWFM_SAE_SSID and
#                       CYWFM_SAE_BSSID of the WPA3 access point
#   CYWFM_SAE_LOADS     loads of B4 and of each part of B5 (default 5)
#   CYWFM_SAE_LIMIT     seconds for a destroy or unload (default 60)
#   CYWFM_SAE_JOIN_SECS seconds the probe waits in B3 and B4 (default 30)
#   CYWFM_SAE_P2_WRITE  1 runs the event_msgs_ext write of P2 (default 0)
#   CYWFM_SAE_MASK_OFFSET  bytes before the 24 mask bytes in the answer of
#                       the P2 read (default 0; [U])
#   CYWFM_SAE_MASK_RE   the event mask log line (default "event mask:")
#   CYWFM_SAE_RECV_RE   the line of sae-probe for a received frame record
#                       (default "recv.*frame", any case)
#   CYWFM_SAE_DEBUG     hw.cywfm.debug for the reload cycles (default 0)
#   CYWFM_SAE_DUMP      file for the event dump (default <log>.dump)
#   CYWFM_SAE_PROBE     the sae-probe binary, CYWFM_SAE_INC its include path
#   CYWFM_COUNTRY       country of wlan0 (default GB)
#   CYWFM_TUNE          "name=value ..." set for every load (not sae, mfp)
#   CYWFM_SYSLOG, CYWFM_NET_WAIT, CYWFM_LOG
#
# Written, host-tested (tests/test_sae_test.sh), not run on a board.  The
# lines of sae-probe it reads are the errno names (EINVAL, ENOTCONN), the word
# SAE in a `caps` answer, and a line with "recv" and "frame" per received
# frame record; [U] until the tool exists on a board.
#
# usage: CYWFM_SAE_BOARD=pi4 sae-test.sh [cycles] [module] [log]

cycles=${1:-20}
module=${2:-$(cd "$(dirname "$0")/.." && pwd)/driver/cywfm.ko}
log=${3:-${CYWFM_LOG:-/tmp/cywfm-sae.log}}
board=${CYWFM_SAE_BOARD:-}
ap=${CYWFM_SAE_AP:-0}
loads=${CYWFM_SAE_LOADS:-5}
limit=${CYWFM_SAE_LIMIT:-60}
joinSecs=${CYWFM_SAE_JOIN_SECS:-30}
p2Write=${CYWFM_SAE_P2_WRITE:-0}
maskOff=${CYWFM_SAE_MASK_OFFSET:-0}
maskRe=${CYWFM_SAE_MASK_RE:-event mask:}
recvRe=${CYWFM_SAE_RECV_RE:-recv.*frame}
debugVal=${CYWFM_SAE_DEBUG:-0}
dumpFile=${CYWFM_SAE_DUMP:-$log.dump}
country=${CYWFM_COUNTRY:-GB}
tune=${CYWFM_TUNE:-}
syslog=${CYWFM_SYSLOG:-/var/log/messages}
ssid=${CYWFM_SAE_SSID:-}
bssid=${CYWFM_SAE_BSSID:-}
saeCounters="sae_requests sae_aborts sae_rx sae_rx_dropped sae_tx sae_tx_refused sae_status sae_tx_status"

refuse() {
	echo "sae-test: $*" >&2
	exit 2
}

case $board in
pi4|pi5|zero2w) ;;
*)	refuse "CYWFM_SAE_BOARD must be pi4, pi5 or zero2w, got '$board'" ;;
esac
for numV in cycles loads limit joinSecs maskOff; do
	eval "numVal=\$$numV"
	case $numVal in
	''|*[!0-9]*) refuse "$numV must be a number, got '$numVal'" ;;
	esac
done
for numV in cycles loads limit joinSecs; do
	eval "numVal=\$$numV"
	[ "$numVal" -ge 1 ] || refuse "$numV must be at least 1"
done
case $country in
[A-Z][A-Z]) ;;
*)	refuse "CYWFM_COUNTRY must be two capital letters, got '$country'" ;;
esac
case $ap in 0|1) ;; *) refuse "CYWFM_SAE_AP must be 0 or 1" ;; esac
case $p2Write in 0|1) ;; *) refuse "CYWFM_SAE_P2_WRITE must be 0 or 1" ;; esac
case $debugVal in 0|1) ;; *) refuse "CYWFM_SAE_DEBUG must be 0 or 1" ;; esac

if [ -n "${CYWFM_SAE_STEPS:-}" ]; then
	steps=$CYWFM_SAE_STEPS
else
	case $board in
	pi4) steps="P1 P2 P3 B1 B2"; [ "$ap" = 0 ] || steps="$steps B3 B4 B5" ;;
	pi5) steps="B1 B2"; [ "$ap" = 0 ] || steps="$steps B3" ;;
	*)	steps="B1 B2" ;;
	esac
fi
steps=$(echo $steps)
needProbe=0
needAp=0
for st in $steps; do
	case $st in
	P1|P2|P3) ;;
	B1|B2) needProbe=1 ;;
	B3|B4|B5) needProbe=1; needAp=1 ;;
	*)	refuse "unknown step '$st' (P1 P2 P3 B1 B2 B3 B4 B5)" ;;
	esac
done
if [ "$needAp" = 1 ]; then
	[ "$ap" = 1 ] || refuse "B3 to B5 need a WPA3 access point: CYWFM_SAE_AP=1 with CYWFM_SAE_SSID and CYWFM_SAE_BSSID; this run has none"
	[ "$board" != zero2w ] || refuse "B3 to B5 are not run on zero2w: its firmware has no route for external SAE"
	[ -n "$ssid" ] || refuse "CYWFM_SAE_SSID is empty"
	case $bssid in
	[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f]) ;;
	*)	refuse "CYWFM_SAE_BSSID must be six hex pairs separated by colons" ;;
	esac
fi
case $tune in
*sae=*|*mfp=*) refuse "CYWFM_TUNE must not set sae or mfp: the steps set them" ;;
esac

blDir=$(dirname "$0")
helpers="board-lib.sh kenv-keep.sh"
case " $steps " in
*" B1 "*|*" B2 "*|*" B3 "*|*" B4 "*|*" B5 "*) helpers="$helpers reload-test.sh join-summary.sh join-count.awk" ;;
esac
for helper in $helpers; do
	[ -r "$blDir/$helper" ] || refuse "$blDir/$helper missing (copy tools/$helper next to the script)"
done
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-sae.XXXXXX") || exit 1
. "$blDir/board-lib.sh"
blInit
blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }

# sae-probe: a binary named by CYWFM_SAE_PROBE, one next to the script, or
# built from tools/sae-probe.c.
probe=
if [ "$needProbe" = 1 ]; then
	probe=${CYWFM_SAE_PROBE:-}
	[ -n "$probe" ] || [ ! -x "$blDir/sae-probe" ] || probe=$blDir/sae-probe
	if [ -z "$probe" ] && [ -r "$blDir/sae-probe.c" ]; then
		incDir=${CYWFM_SAE_INC:-$blDir/../driver}
		if cc -O2 -I "$incDir" -I "$incDir/.." -o "$work/sae-probe" "$blDir/sae-probe.c" 2>"$work/cc.err"; then
			probe=$work/sae-probe
		else
			cat "$work/cc.err" >&2
			rm -rf "$work"
			refuse "cc could not build $blDir/sae-probe.c (CYWFM_SAE_INC=$incDir)"
		fi
	fi
	if [ -z "$probe" ] || [ ! -x "$probe" ]; then
		rm -rf "$work"
		refuse "sae-probe not found (cc -I driver -o sae-probe tools/sae-probe.c, or set CYWFM_SAE_PROBE)"
	fi
fi

results=$work/results
: > "$results"
tunSaved=0
rc=0
ran=
mark=0

cleanup() {
	[ "$tunSaved" = 0 ] || [ "$blDone" = 1 ] || blRestore
	rm -rf "$work"
}

# ---- results -----------------------------------------------------------

# rec STEP CHECK PASSED TOTAL [note]; total 0 is a check that was not run.
rec() {
	echo "$1|$2|$3|$4" >> "$results"
	if [ "$4" = 0 ]; then
		blStep "$1 $2: not run${5:+ ($5)}"
	else
		blStep "$1 $2: passed $3 of $4${5:+ ($5)}"
	fi
}

# recBool STEP CHECK 0|1 note: a check that has one try.
recBool() {
	rec "$1" "$2" "$3" 1 "$4"
}

verdict() {
	awk -F'|' -v s="$1" '$1 == s { n++; if ($3 + 0 < $4 + 0) f = 1; if ($4 == 0) p = 1 }
	    END { if (n == 0) print "NONE"; else if (f) print "FAIL"; else if (p) print "PARTIAL"; else print "PASS" }' "$results"
}

summary() {
	nPass=0
	nFail=0
	nPart=0
	for sumS in $ran; do
		awk -F'|' -v s="$sumS" '$1 == s { if ($4 == 0) printf "summary: %s %s: not run\n", s, $2; else printf "summary: %s %s: %d of %d\n", s, $2, $3, $4 }' "$results" | while read -r sumLine; do blStep "$sumLine"; done
		v=$(verdict "$sumS")
		blStep "summary: $sumS: $v"
		case $v in
		PASS) nPass=$((nPass + 1)) ;;
		FAIL) nFail=$((nFail + 1)) ;;
		PARTIAL) nPart=$((nPart + 1)) ;;
		esac
	done
	blStep "summary: steps $(echo $ran | wc -w | tr -d ' ') run: $nPass PASS, $nPart PARTIAL, $nFail FAIL"
}

finish() {
	summary
	blRestore
	restoreRc=$?
	[ "$1" = 0 ] || rc=1
	[ "$restoreRc" = 0 ] || rc=1
	[ "$nFail" -eq 0 ] || rc=1
	[ "$ran" = "$steps" ] || rc=1
	blStep "exit status $rc"
	exit $rc
}

onSignal() {
	trap '' INT TERM HUP
	blStep "interrupted"
	finish 1
}
trap cleanup EXIT
trap onSignal INT TERM HUP

# ---- helpers ----------------------------------------------------------------

sv() {
	sysctl -n "hw.cywfm.$1" 2>/dev/null
}

# Information, not pass/fail: the join_ie counters, before or after a join.
joinIeInfo() {
	blStep "$1: join_ie_differs $(sv join_ie_differs), join_ie_rejoins $(sv join_ie_rejoins)"
}

# A line of the probe's output with the network name removed.
plain() {
	S=$ssid awk 'BEGIN { s = ENVIRON["S"] }
	{ line = $0; out = ""
	  while (s != "" && (i = index(line, s)) > 0) {
		out = out substr(line, 1, i - 1) "<removed>"
		line = substr(line, i + length(s)) }
	  print out line }'
}

syslogMark() {
	wc -l < "$syslog" 2>/dev/null | tr -d ' '
}

# The syslog lines since $mark, after syslogd had time to write them.
sinceMark() {
	sleep "${CYWFM_SAE_SYSLOG_WAIT:-2}"
	tail -n +$((${mark:-0} + 1)) "$syslog" 2>/dev/null
}

faultNone() {
	[ "$(sv fault)" = none ]
}

# "N of M" stand-in for a count that needs a number: 0 when not numeric.
num() {
	case $1 in
	''|*[!0-9]*) echo 0 ;;
	*)	echo "$1" ;;
	esac
}

# Runs a command with a time limit when timeout(1) exists; 124 = limit hit.
limited() {
	if command -v timeout >/dev/null 2>&1; then
		timeout "$limit" "$@"
	else
		"$@"
	fi
}

freeBoard() {
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	if kldstat -q -m cywfm; then
		kldunload cywfm || { blStep "kldunload failed"; finish 1; }
	fi
}

# setSaeMfp SAE MFP: the tunables of one load; empty means unset.
setSaeMfp() {
	kenv -u hw.cywfm.sae 2>/dev/null
	kenv -u hw.cywfm.mfp 2>/dev/null
	[ -z "$1" ] || kenv "hw.cywfm.sae=$1" >/dev/null
	[ -z "$2" ] || kenv "hw.cywfm.mfp=$2" >/dev/null
	blTune "$tune"
	kenv -u hw.cywfm.stop_after 2>/dev/null
}

# loadMod SAE MFP: one load of the module under test; sets mark.
loadMod() {
	setSaeMfp "$1" "$2"
	mark=$(syslogMark)
	blLoad "$module" || { blStep "kldload failed"; finish 1; }
	stageNow=$(sv stage)
	blStep "load: sae ${1:-unset} mfp ${2:-unset}, stage $stageNow, version $(sv version)"
}

unloadMod() {
	ifconfig wlan0 destroy 2>/dev/null
	kldunload cywfm || { blStep "kldunload failed"; finish 1; }
}

createIf() {
	ifconfig wlan0 create wlandev cywfm0 country "$country" >/dev/null 2>&1 &&
	    ifconfig wlan0 up >/dev/null 2>&1
}

# The sum of the sae_* counters of this load, or "-" when one is unreadable.
saeSum() {
	sumT=0
	for sumN in $saeCounters; do
		sumV=$(sv "$sumN")
		case $sumV in
		''|*[!0-9]*) echo -; return ;;
		esac
		sumT=$((sumT + sumV))
	done
	echo $sumT
}

# The first fw_get read's summary of a name ($1), optional +input ($2).
fwRead() {
	sysctl "hw.cywfm.fw_get=$1$2" >/dev/null 2>&1
	sv fw_get
}

# 0 when a fw_get summary is an answer, not an errno.
answered() {
	case $1 in
	*": errno "*) return 1 ;;
	*" bytes, word "*) return 0 ;;
	esac
	return 1
}

# The word of a fw_get summary, as hex text without 0x ("-" when none).
fwWord() {
	w=$(echo "$1" | sed -n 's/.* bytes, word 0x\([0-9a-fA-F]*\),.*/\1/p')
	echo "${w:--}"
}

# The sae-probe call: output in $work/probe.out, status in probeRc.
runProbe() {
	"$probe" "$@" > "$work/probe.out" 2>&1
	probeRc=$?
	plain < "$work/probe.out" > "$work/probe.txt"
}

probeText() {
	tr '\n' ' ' < "$work/probe.txt" | cut -c1-140
}

# The kind of a caps answer: EINVAL, SAE, or other.
capsKind() {
	if grep -qi 'einval' "$work/probe.txt"; then echo EINVAL
	elif grep -qiw 'sae' "$work/probe.txt"; then echo SAE
	else echo other; fi
}

# B1 and B2 use the cycles of tools/reload-test.sh (WPA2 over rc.conf).
# runReload STEP SCAN; the log is $work/reload.STEP.log, copied masked to
# "$log.reload".
runReload() {
	rlLog=$work/reload.$1.log
	env CYWFM_NET=1 CYWFM_STAGE=net80211 CYWFM_DEBUG="$debugVal" \
	    CYWFM_SCAN="$2" CYWFM_COUNTRY="$country" \
	    sh "$blDir/reload-test.sh" "$cycles" "$module" "$rlLog" \
	    > "$work/reload.$1.out" 2>&1
	rlRc=$?
	{ echo "== $1"; cat "$rlLog" 2>/dev/null; } | blMask >> "$log.reload"
	freeBoard
	rlDone=$(grep -c 'cycle [0-9]*: kldload' "$rlLog" 2>/dev/null)
	rec "$1" "reload-test exit status 0" $((rlRc == 0 ? 1 : 0)) 1 "status $rlRc, $(num "$rlDone") cycles run"
}

# The cycle numbers of $rlLog whose join-summary line has a success, and
# (with "addr") those with an address on wlan0.  A cycle whose module lines
# did not reach the log still joined when it had an address.
rlJoinCycles() {
	sed -n 's/.*cycle \([0-9]*\): join-summary:.*ok_attempt=[0-9].*/\1/p' "$rlLog"
	[ "${1:-}" != addr ] ||
	    sed -n 's/.*cycle \([0-9]*\): address after [0-9]* s: [1-9].*/\1/p' "$rlLog"
}

# reloadChecks STEP CAP SCAN LINES: joins, module lines, the counters line.
# SCAN is scan or noscan; LINES is none (no "cywfm: sae" line in a cycle),
# noroute (the "no firmware route" line in every cycle) or skip.
reloadChecks() {
	rlJoined=$(rlJoinCycles addr | sort -u | wc -l | tr -d ' ')
	rlBySum=$(rlJoinCycles | sort -u | wc -l | tr -d ' ')
	[ "$rlJoined" = "$rlBySum" ] ||
	    blStep "$1: $((rlJoined - rlBySum)) cycle(s) joined by the address only (no join in the module lines of the cycle)"
	rlSae=$(grep -o 'cycle [0-9]*: cywfm: sae' "$rlLog" | sort -u | wc -l | tr -d ' ')
	rlRoute=$(grep -o 'cycle [0-9]*: cywfm: sae.*no firmware route' "$rlLog" | sort -u | wc -l | tr -d ' ')
	rlCap=$(grep -cE "cycle [0-9]+: counters:.* sae_cap: $2( |\$)" "$rlLog")
	rlNon=$(grep -cE 'cycle [0-9]+: counters:.* sae_(requests|aborts|rx|rx_dropped|tx|tx_refused|status|tx_status): [1-9]' "$rlLog")
	rlCnt=$(grep -c 'cycle [0-9]*: counters:' "$rlLog")
	rec "$1" "cycles run" "$(num "$rlDone")" "$cycles"
	rec "$1" "cycles joined" "$rlJoined" "$cycles"
	case $4 in
	none) rec "$1" "cycles without a cywfm: sae line" $((cycles - rlSae)) "$cycles" ;;
	noroute) rec "$1" "cycles with the no firmware route line" "$rlRoute" "$cycles" ;;
	esac
	rec "$1" "counters line with sae_cap $2" "$rlCap" "$cycles"
	rec "$1" "counters line with all other sae_* at 0" $((rlCnt - rlNon)) "$cycles" "$rlCnt lines read"
	if [ "$3" = scan ]; then
		rlScan=$(grep -c 'cycle [0-9]*: scan lists [1-9][0-9]* network' "$rlLog")
		rec "$1" "cycles whose scan listed networks" "$rlScan" "$cycles"
	fi
}

# ---- the steps ------------------------------------------------------------------

stepP1() {
	loadMod "" ""
	[ "$stageNow" = net80211 ] || { recBool P1 "stage net80211" 0 "stage $stageNow"; return; }
	sysctl hw.cywfm.fw_get=cap >/dev/null 2>&1
	if sinceMark | grep -Eq '(^|[^a-z_])sae_ext([^a-z_]|$)'; then
		recBool P1 "cap lists sae_ext" 1
	else
		recBool P1 "cap lists sae_ext" 0 "word not in the log"
	fi
	pOk=0
	for name in sae_external_auth_timeout extsae_transition_mode extauth_enable; do
		out=$(fwRead "$name")
		if answered "$out"; then
			pOk=$((pOk + 1))
			blStep "P1 $name: word 0x$(fwWord "$out")"
		else
			blStep "P1 $name: $(echo "$out" | sed 's/^[^:]*: //')"
		fi
	done
	rec P1 "variables that answer" "$pOk" 3
	recBool P1 "fault none" $(faultNone && echo 1 || echo 0)
	unloadMod
}

# The hex bytes of the dump lines of a name after $mark, no spaces.
dumpHex() {
	sinceMark | sed -n "s/.*fw_get $1 +[0-9a-fA-F]*: //p" | tr -d ' \n'
}

stepP2() {
	loadMod "" ""
	[ "$stageNow" = net80211 ] || { recBool P2 "stage net80211" 0 "stage $stageNow"; return; }
	form=
	for inp in +01001818 +01000000; do
		mark=$(syslogMark)
		out=$(fwRead event_msgs_ext "$inp")
		if answered "$out"; then form=$inp; break; fi
	done
	if [ -z "$form" ]; then
		recBool P2 "event_msgs_ext read answers" 0 "refused in both forms"
		recBool P2 "fault none" $(faultNone && echo 1 || echo 0)
		unloadMod
		return
	fi
	recBool P2 "event_msgs_ext read answers" 1 "form $form"
	if [ "$p2Write" != 1 ]; then
		rec P2 "write, read back and scan" 0 0 "CYWFM_SAE_P2_WRITE=1 runs it; it may halt the firmware"
		recBool P2 "fault none" $(faultNone && echo 1 || echo 0)
		unloadMod
		return
	fi
	hex=$(dumpHex event_msgs_ext)
	hexOff=$((maskOff * 2))
	mask=$(echo "$hex" | cut -c$((hexOff + 1))-$((hexOff + 48)))
	if [ "${#mask}" -ne 48 ]; then
		recBool P2 "mask of 24 bytes in the answer" 0 "answer has $((${#hex} / 2)) bytes after offset $maskOff"
		unloadMod
		return
	fi
	last=$(echo "$mask" | cut -c47-48)
	newLast=$(printf '%02x' $((0x$last | 0x38)))
	newMask=$(echo "$mask" | cut -c1-46)$newLast
	out=$(fwRead event_msgs_ext ":01031800$newMask")
	case $out in
	*"set 28 bytes, errno 0"*) recBool P2 "event_msgs_ext write accepted" 1 "byte 23 $last to $newLast" ;;
	*)	recBool P2 "event_msgs_ext write accepted" 0 "$(echo "$out" | sed 's/^[^:]*: //')" ;;
	esac
	if faultNone; then
		mark=$(syslogMark)
		fwRead event_msgs_ext "$form" >/dev/null
		back=$(dumpHex event_msgs_ext | cut -c$((hexOff + 1))-$((hexOff + 48)))
		backLast=$(echo "$back" | cut -c47-48)
		case $backLast in
		??) [ $((0x$backLast & 0x38)) -eq 56 ] && gotBits=1 || gotBits=0 ;;
		*)	gotBits=0 ;;
		esac
		recBool P2 "read back has events 187 to 189" "$gotBits" "byte 23 ${backLast:--}"
		if createIf; then
			ifconfig wlan0 scan >/dev/null 2>&1
			sleep 5
			scanN=$(ifconfig wlan0 list scan 2>/dev/null | sed 1d | wc -l | tr -d ' ')
			recBool P2 "scan lists networks after the write" $([ "$(num "$scanN")" -ge 1 ] && echo 1 || echo 0) "$scanN networks"
		else
			recBool P2 "scan lists networks after the write" 0 "wlan0 create failed"
		fi
	fi
	recBool P2 "fault none" $(faultNone && echo 1 || echo 0)
	unloadMod
}

stepP3() {
	loadMod "" ""
	[ "$stageNow" = net80211 ] || { recBool P3 "stage net80211" 0 "stage $stageNow"; return; }
	out=$(fwRead wpa_auth ":00000400")
	case $out in
	*"set 4 bytes, errno 0"*) recBool P3 "wpa_auth 0x40000 write accepted" 1 ;;
	*)	recBool P3 "wpa_auth 0x40000 write accepted" 0 "$(echo "$out" | sed 's/^[^:]*: //')" ;;
	esac
	out=$(fwRead wpa_auth)
	w=$(fwWord "$out")
	case $w in
	40000) recBool P3 "wpa_auth reads back 0x40000" 1 ;;
	*)	recBool P3 "wpa_auth reads back 0x40000" 0 "word 0x$w" ;;
	esac
	fwRead wpa_auth ":00000000" >/dev/null
	out=$(fwRead wpa_auth)
	blStep "P3 wpa_auth after the reset write: word 0x$(fwWord "$out")"
	recBool P3 "fault none" $(faultNone && echo 1 || echo 0)
	unloadMod
}

stepB1() {
	setSaeMfp 0 ""
	runReload B1 0
	reloadChecks B1 0 noscan none
	loadMod 0 ""
	if [ "$stageNow" = net80211 ] && createIf; then
		runProbe caps wlan0
		k=$(capsKind)
		recBool B1 "sae-probe caps wlan0 is EINVAL" $([ "$k" = EINVAL ] && echo 1 || echo 0) "$(probeText)"
		recBool B1 "sae_cap reads 0" $([ "$(sv sae_cap)" = 0 ] && echo 1 || echo 0) "read $(sv sae_cap)"
		sumNow=$(saeSum)
		recBool B1 "sae_* counters all 0" $([ "$sumNow" = 0 ] && echo 1 || echo 0) "sum $sumNow"
	else
		recBool B1 "load for caps" 0 "stage $stageNow or wlan0 create failed"
	fi
	unloadMod
}

# The one load of B2 on a board with the route: mask lines, caps, refused tx.
b2Route() {
	loadMod 1 1
	if [ "$stageNow" != net80211 ] || ! createIf; then
		recBool B2 "load for caps and tx" 0 "stage $stageNow or wlan0 create failed"
		unloadMod
		return
	fi
	recBool B2 "sae_cap reads 1" $([ "$(sv sae_cap)" = 1 ] && echo 1 || echo 0) "read $(sv sae_cap)"
	lines=$(sinceMark)
	maskAt=$(echo "$lines" | grep -n "$maskRe" | head -1 | cut -d: -f1)
	extAt=$(echo "$lines" | grep -n 'event_msgs_ext' | head -1 | cut -d: -f1)
	ordered=0
	[ -n "$maskAt" ] && [ -n "$extAt" ] && [ "$extAt" -gt "$maskAt" ] && ordered=1
	recBool B2 "event mask line, then an event_msgs_ext line" "$ordered" "mask line ${maskAt:-none}, event_msgs_ext line ${extAt:-none}"
	runProbe caps wlan0
	recBool B2 "sae-probe caps shows SAE" $([ "$(capsKind)" = SAE ] && echo 1 || echo 0) "$(probeText)"
	fwBefore=$(sv ctl_fw_errors)
	mark=$(syslogMark)
	runProbe tx wlan0
	enotconn=0
	grep -qi 'enotconn' "$work/probe.txt" && enotconn=1
	recBool B2 "sae-probe tx wlan0 is ENOTCONN" "$enotconn" "status $probeRc: $(probeText)"
	recBool B2 "sae_tx_refused 1" $([ "$(sv sae_tx_refused)" = 1 ] && echo 1 || echo 0) "read $(sv sae_tx_refused)"
	recBool B2 "sae_tx 0, nothing written to the firmware" $([ "$(sv sae_tx)" = 0 ] && echo 1 || echo 0) "read $(sv sae_tx)"
	recBool B2 "ctl_fw_errors unchanged" $([ "$(sv ctl_fw_errors)" = "$fwBefore" ] && echo 1 || echo 0) "$fwBefore to $(sv ctl_fw_errors)"
	recBool B2 "fault none" $(faultNone && echo 1 || echo 0) "$(sv fault)"
	unloadMod
}

# sae=1 with mfp=0 (pi4): off, one line that names mfp.
b2NoMfp() {
	loadMod 1 0
	lineN=$(sinceMark | grep -ciE 'cywfm: .*(sae.*mfp|mfp.*sae)')
	recBool B2 "sae=1 mfp=0: sae_cap reads 0" $([ "$(sv sae_cap)" = 0 ] && echo 1 || echo 0) "read $(sv sae_cap)"
	recBool B2 "sae=1 mfp=0: one line that names mfp" $([ "$lineN" = 1 ] && echo 1 || echo 0) "$lineN lines"
	unloadMod
}

# zero2w: no route.
b2NoRoute() {
	loadMod 1 1
	lineN=$(sinceMark | grep -c 'no firmware route')
	recBool B2 "sae_cap reads 0 (no firmware route)" $([ "$(sv sae_cap)" = 0 ] && echo 1 || echo 0) "read $(sv sae_cap)"
	recBool B2 "one line \"no firmware route\"" $([ "$lineN" = 1 ] && echo 1 || echo 0) "$lineN lines"
	if [ "$stageNow" = net80211 ] && createIf; then
		runProbe caps wlan0
		k=$(capsKind)
		recBool B2 "sae-probe caps shows no SAE" $([ "$k" != SAE ] && echo 1 || echo 0) "$k: $(probeText)"
	else
		recBool B2 "sae-probe caps shows no SAE" 0 "stage $stageNow or wlan0 create failed"
	fi
	unloadMod
}

stepB2() {
	setSaeMfp 1 1
	runReload B2 1
	case $board in
	zero2w) reloadChecks B2 0 scan noroute; b2NoRoute ;;
	*)	reloadChecks B2 1 scan skip; b2Route
		[ "$board" != pi4 ] || b2NoMfp ;;
	esac
	[ "$board" != zero2w ] || blStep "B2: no firmware route on zero2w is the expected result"
}

# B3 to B5: a load with the route, wlan0 up, roaming manual, one scan.
apLoad() {
	loadMod 1 1
	[ "$stageNow" = net80211 ] && [ "$(sv sae_cap)" = 1 ] && createIf || return 1
	ifconfig wlan0 roaming manual >/dev/null 2>&1
	ifconfig wlan0 scan >/dev/null 2>&1
	sleep 5
	return 0
}

# Keeps the hex dump lines since $mark in the dump file, not in the log.
keepDump() {
	dumpAll=$(sinceMark | grep 'cywfm:')
	( umask 077; echo "$dumpAll" >> "$dumpFile" )
	blStep "$1: $(echo "$dumpAll" | grep -c '+[0-9a-fA-F]*: ') dump lines kept in the dump file"
}

stepB3() {
	: > "$dumpFile"
	chmod 600 "$dumpFile" 2>/dev/null
	if ! apLoad; then
		recBool B3 "load with the route" 0 "stage $stageNow, sae_cap $(sv sae_cap)"
		unloadMod
		return
	fi
	sysctl hw.cywfm.debug=1 >/dev/null 2>&1
	sysctl hw.cywfm.ev_dump=8 >/dev/null 2>&1
	mark=$(syslogMark)
	joinIeInfo "B3 before"
	runProbe join wlan0 "$ssid" "$bssid" fail "$joinSecs"
	joinIeInfo "B3 after"
	recBool B3 "probe join fail ran through (exit 0)" $([ "$probeRc" = 0 ] && echo 1 || echo 0) "status $probeRc: $(probeText)"
	recBool B3 "sae_requests 1" $([ "$(sv sae_requests)" = 1 ] && echo 1 || echo 0) "read $(sv sae_requests)"
	recBool B3 "sae_status 1" $([ "$(sv sae_status)" = 1 ] && echo 1 || echo 0) "read $(sv sae_status)"
	recBool B3 "fault none" $(faultNone && echo 1 || echo 0) "$(sv fault)"
	keepDump B3
	blStep "B3: wlan0 $(ifconfig wlan0 2>/dev/null | sed -n 's/^[[:space:]]*\(status: .*\)/\1/p' | head -1) (read it: the join should end in SCAN)"
	unloadMod
}

stepB4() {
	n=1
	while [ "$n" -le "$loads" ]; do
		blStep "B4 load $n of $loads"
		if ! apLoad; then
			recBool B4 "load $n with the route" 0 "stage $stageNow, sae_cap $(sv sae_cap)"
			unloadMod
			n=$((n + 1))
			continue
		fi
		sysctl hw.cywfm.debug=1 >/dev/null 2>&1
		sysctl hw.cywfm.ev_dump=8 >/dev/null 2>&1
		mark=$(syslogMark)
		joinIeInfo "B4 load $n before"
		runProbe join wlan0 "$ssid" "$bssid" badcommit "$joinSecs"
		sleep 6
		joinIeInfo "B4 load $n after"
		recvN=$(grep -ci "$recvRe" "$work/probe.txt")
		blStep "B4 load $n: $(grep -i "$recvRe" "$work/probe.txt" | head -2 | tr '\n' '|' | cut -c1-140)"
		okLoad=0
		[ "$probeRc" = 0 ] && [ "$(sv sae_tx)" = 1 ] && faultNone && [ "$recvN" -ge 1 ] && okLoad=1
		recBool B4 "load $n: exit 0, sae_tx 1, no halt, a record received" "$okLoad" "status $probeRc, sae_tx $(sv sae_tx), fault $(sv fault), $recvN record lines"
		keepDump B4
		unloadMod
		n=$((n + 1))
	done
}

# B5: hold, then destroy or unload while the external authentication runs.
stepB5() {
	for how in destroy unload; do
		n=1
		good=0
		while [ "$n" -le "$loads" ]; do
			blStep "B5 $how $n of $loads"
			if ! apLoad; then
				blStep "B5 $how $n: load failed, stage $stageNow"
				unloadMod
				n=$((n + 1))
				continue
			fi
			# The driver logs auth_status on an error or with debug only.
			sysctl hw.cywfm.debug=1 >/dev/null 2>&1
			mark=$(syslogMark)
			"$probe" join wlan0 "$ssid" "$bssid" hold "$joinSecs" > "$work/probe.out" 2>&1 &
			probePid=$!
			t=0
			while [ "$t" -lt 10 ] && [ "$(num "$(sv sae_requests)")" -lt 1 ]; do
				sleep 1
				t=$((t + 1))
			done
			started=$(num "$(sv sae_requests)")
			if [ "$how" = destroy ]; then
				limited ifconfig wlan0 destroy; hrc=$?
			else
				limited kldunload cywfm; hrc=$?
			fi
			kill "$probePid" 2>/dev/null
			wait "$probePid" 2>/dev/null
			authN=$(sinceMark | grep -c 'auth_status fail')
			panicN=$(sinceMark | grep -cE 'panic|Fatal trap')
			sysctl hw.cywfm.debug=0 >/dev/null 2>&1
			blStep "B5 $how $n: started $started, status $hrc, auth_status lines $authN, panic lines $panicN"
			[ "$started" -ge 1 ] && [ "$hrc" = 0 ] && [ "$authN" -ge 1 ] && [ "$panicN" = 0 ] && good=$((good + 1))
			if kldstat -q -m cywfm; then
				ifconfig wlan0 destroy 2>/dev/null
				kldunload cywfm || { blStep "kldunload failed"; finish 1; }
			fi
			n=$((n + 1))
		done
		rec B5 "$how during a held authentication: status 0, auth_status line, no panic" "$good" "$loads"
	done
}

# ---- run -----------------------------------------------------------------------

: > "$log"
: > "$log.reload"
blStep "sae-test: board $board, steps: $steps; $cycles cycles, $loads loads, country $country, tunables: ${tune:-none}"
[ "$ap" = 1 ] || blStep "no WPA3 access point (CYWFM_SAE_AP unset): B3 to B5 are not run"
kenvSaveAll $(blTuneNames "$tune") stop_after sae mfp
tunSaved=1
blTune "$tune"
blGuard || { blRestore; exit 2; }
freeBoard

for st in $steps; do
	blStep "== $st"
	ran=$(echo $ran $st)
	"step$st"
done
finish 0
