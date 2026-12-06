#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the "join-summary:" line of tools/reload-test.sh and
# tools/irqfix-test.sh (tools/join-summary.sh, mode=cycle of
# tools/join-count.awk) and of tools/join-count.sh -l, which counts them.
# No board: the commands of the scripts (kldload, sysctl, dmesg, ...) are
# stubs in a PATH of their own; the stub kldload appends made-up module
# lines to a made-up syslog.  The kernel message buffer of the stubs is
# empty, as after a wrap: the join lines exist in the syslog only.
#
#   sh tests/test_join_summary.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
TOOLS=$REPO/tools
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then
		echo "ok   $1"
	else
		echo "FAIL $1"
		fails=$((fails + 1))
	fi
}

hasNot() {	# hasNot "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then
		echo "FAIL $1"
		fails=$((fails + 1))
	else
		echo "ok   $1"
	fi
}

same() {	# same "what" got want
	if [ "$2" = "$3" ]; then
		echo "ok   $1"
	else
		echo "FAIL $1 (got '$2', expected '$3')"
		fails=$((fails + 1))
	fi
}

status() {	# status "what" expected command...
	what=$1; want=$2; shift 2
	"$@" >/dev/null 2>&1
	got=$?
	if [ "$got" -eq "$want" ]; then
		echo "ok   $what"
	else
		echo "FAIL $what (status $got, expected $want)"
		fails=$((fails + 1))
	fi
}

# One syslog line of the module (with the address and network name that
# the summary must never carry).
k() {	# k HH:MM:SS text
	echo "Nov 29 $1 generic kernel: cywfm: $2"
}
load() {	# load HH:MM:SS version
	k "$1" "version $2, bus mmcbr"
	k "$1" "stage net80211"
	k "$1" "wlan0 created on cywfm0, address aa:bb:cc:dd:ee:ff"
}
start() { k "$1" "join started: WPA2-PSK, ssid HomeNet, authentication 0, channel $2"; }
authTimeout() {
	k "$1" "event authentication: status 2 (timeout), reason 0, address aa:bb:cc:dd:ee:ff"
	k "$1" "join failed: authentication status 2 (timeout), reason 0"
}
assocTimeout() { k "$1" "join failed: association status 2 (timeout), reason 0"; }
other() { k "$1" "join failed: join result status 3 (other), reason 1"; }
success() {
	k "$1" "join: association status 0 after 79 ms"
	k "$1" "event join result: status 0 (success), reason 0, address aa:bb:cc:dd:ee:ff"
}

# --- the classification, on a syslog -----------------------------------
sum() {		# sum file: the summary of the last load in the file
	awk -v mode=cycle -f "$TOOLS/join-count.awk" "$1"
}

{	# first join times out, the second attempt joins 3 s after wlan0 was created
	load 00:20:00 0.1.0-a
	start 00:20:02 11; authTimeout 00:20:02
	start 00:20:02 36; success 00:20:03
} > "$WORK/a-timeout"
same "auth timeout, then success" "$(sum "$WORK/a-timeout")" \
    "join-summary: start=Nov_29_00:20:00 version=0.1.0-a first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3 busy=0"

{ load 00:10:00 0.1.0-a; start 00:10:05 11; success 00:10:05; } > "$WORK/a-ok"
same "first join succeeds" "$(sum "$WORK/a-ok")" \
    "join-summary: start=Nov_29_00:10:00 version=0.1.0-a first=ok attempts=1 ok_attempt=1 ok_secs=5 busy=0"

{ load 00:11:00 0.1.0-a; start 00:11:01 36
  k 00:11:01 "join failed: authentication status 5 (no ack), reason 0"
  start 00:11:02 11; success 00:11:02; } > "$WORK/a-noack"
same "no ack, then success" "$(sum "$WORK/a-noack")" \
    "join-summary: start=Nov_29_00:11:00 version=0.1.0-a first=auth-noack attempts=2 ok_attempt=2 ok_secs=2 busy=0"

{ load 00:12:00 0.1.0-a; start 00:12:01 11; assocTimeout 00:12:01
  start 00:12:02 11; assocTimeout 00:12:02; } > "$WORK/a-assoc"
same "association timeout, never joined" "$(sum "$WORK/a-assoc")" \
    "join-summary: start=Nov_29_00:12:00 version=0.1.0-a first=assoc-timeout attempts=2 ok_attempt=- ok_secs=- busy=0"

{ load 00:13:00 0.1.0-a; start 00:13:01 11; other 00:13:01; } > "$WORK/a-other"
same "any other failure" "$(sum "$WORK/a-other")" \
    "join-summary: start=Nov_29_00:13:00 version=0.1.0-a first=other attempts=1 ok_attempt=- ok_secs=- busy=0"

{ load 00:14:00 0.1.0-b; } > "$WORK/a-none"
same "no join seen" "$(sum "$WORK/a-none")" \
    "join-summary: start=Nov_29_00:14:00 version=0.1.0-b first=none attempts=0 ok_attempt=- ok_secs=- busy=0"

{ k 00:15:00 "version 0.1.0-b, bus mmcbr"; k 00:15:00 "stopping after stage ram"; } > "$WORK/a-ram"
same "load that stopped before net80211" "$(sum "$WORK/a-ram")" \
    "join-summary: start=Nov_29_00:15:00 version=0.1.0-b first=none attempts=0 ok_attempt=- ok_secs=- busy=0"

{ load 00:16:00 0.1.0-b; authTimeout 00:16:01; } > "$WORK/a-cut"
same "join result with no start in the log" "$(sum "$WORK/a-cut")" \
    "join-summary: start=Nov_29_00:16:00 version=0.1.0-b first=cut attempts=0 ok_attempt=- ok_secs=- busy=0"

: > "$WORK/a-empty"
same "empty input" "$(sum "$WORK/a-empty")" \
    "join-summary: start=- version=- first=none attempts=0 ok_attempt=- ok_secs=- busy=0"

# Scans the firmware refused as busy: "scan N not started: errno 16" lines of
# the load, nothing else (errno 22 is another refusal), and nothing from a
# line before the first load of the input.
busyLine() { k "$1" "scan $2 not started: errno ${3:-16}"; }
{ busyLine 00:29:00 2; load 00:30:00 0.1.0-c; busyLine 00:30:01 3; busyLine 00:30:01 4
  busyLine 00:30:01 5; busyLine 00:30:01 6 22; start 00:30:02 36; success 00:30:03; } > "$WORK/a-busy"
same "refused scans counted in the load" "$(sum "$WORK/a-busy")" \
    "join-summary: start=Nov_29_00:30:00 version=0.1.0-c first=ok attempts=1 ok_attempt=1 ok_secs=3 busy=3"
{ load 00:32:00 0.1.0-c; busyLine 00:32:01 3; busyLine 00:32:01 4; } > "$WORK/a-busy-none"
same "refused scans in a load with no join" "$(sum "$WORK/a-busy-none")" \
    "join-summary: start=Nov_29_00:32:00 version=0.1.0-c first=none attempts=0 ok_attempt=- ok_secs=- busy=2"
{ cat "$WORK/a-busy" "$WORK/a-ok"; } > "$WORK/a-busy-then-ok"
same "refused scans of the load before are not counted" "$(sum "$WORK/a-busy-then-ok")" "$(sum "$WORK/a-ok")"
{ busyLine 00:33:00 2; } > "$WORK/a-busy-only"
same "refused scan line with no load" "$(sum "$WORK/a-busy-only")" \
    "join-summary: start=- version=- first=none attempts=0 ok_attempt=- ok_secs=- busy=0"

{ cat "$WORK/a-ok" "$WORK/a-timeout"; } > "$WORK/a-two"
same "two loads in the input: the last one" "$(sum "$WORK/a-two")" "$(sum "$WORK/a-timeout")"

line=$(sum "$WORK/a-timeout")
case $line in
*aa:bb:*|*HomeNet*|*192.168*) echo "FAIL the line has an address or a network name"; fails=$((fails + 1)) ;;
*) echo "ok   the line has no MAC address, SSID or LAN address" ;;
esac
same "the line is one line" "$(printf '%s\n' "$line" | wc -l | tr -d ' ')" 1

# --- tools/join-summary.sh on a growing syslog -------------------------
export CYWFM_SYSLOG=$WORK/messages CYWFM_SUMMARY_WAIT=0
{ load 00:01:00 0.0.9; start 00:01:01 11; success 00:01:01; } > "$CYWFM_SYSLOG"
sh -c ". '$TOOLS/join-summary.sh'; joinSyslogMark" "$TOOLS/x" > "$WORK/mark.txt"
same "mark is the inode and the line count" "$(cat "$WORK/mark.txt")" \
    "$(ls -di "$CYWFM_SYSLOG" | awk '{ print $1 }'):$(wc -l < "$CYWFM_SYSLOG" | tr -d ' ')"
mark=$(cat "$WORK/mark.txt")
cat "$WORK/a-timeout" >> "$CYWFM_SYSLOG"
sh -c ". '$TOOLS/join-summary.sh'; joinSummary $mark" "$TOOLS/x" > "$WORK/s.txt"
same "only the lines after the mark count" "$(cat "$WORK/s.txt")" "$line"
sh -c ". '$TOOLS/join-summary.sh'; joinSummary ${mark##*:}" "$TOOLS/x" > "$WORK/s.txt"
same "a plain line count is still a mark" "$(cat "$WORK/s.txt")" "$line"
sh -c ". '$TOOLS/join-summary.sh'; joinSummary 9999" "$TOOLS/x" > "$WORK/s.txt"
has "a syslog shorter than the mark (rotated) is read whole" "$WORK/s.txt" 'version=0.1.0-a first=auth-timeout'
CYWFM_SYSLOG=$WORK/nofile sh -c ". '$TOOLS/join-summary.sh'; joinSyslogMark; joinSummary 0" "$TOOLS/x" > "$WORK/s.txt"
has "no syslog: mark 0" "$WORK/s.txt" '0'
has "no syslog: no join seen" "$WORK/s.txt" 'first=none attempts=0'

# --- a syslog rotated after the mark (newsyslog) ------------------------------
# The load starts before the rotation and joins after it: the rest of the
# rotated file, then the new one.  jsh "commands": runs them with the helper.
jsh() { sh -c ". '$TOOLS/join-summary.sh'; $1" "$TOOLS/x"; }
rotate() {	# rotate SUFFIX: newsyslog with compression SUFFIX (or none)
	rm -f "$CYWFM_SYSLOG".0*
	mv "$CYWFM_SYSLOG" "$CYWFM_SYSLOG.0"
	case $1 in
	bz2) bzip2 "$CYWFM_SYSLOG.0" ;;
	gz) gzip "$CYWFM_SYSLOG.0" ;;
	xz) xz "$CYWFM_SYSLOG.0" ;;
	zst) zstd -q --rm "$CYWFM_SYSLOG.0" ;;
	esac
	echo "Nov 29 01:00:00 generic newsyslog[1]: logfile turned over due to size>1000K" > "$CYWFM_SYSLOG"
}
for z in plain bz2 gz xz zst; do
	{ load 00:01:00 0.0.9; start 00:01:01 11; success 00:01:01; } > "$CYWFM_SYSLOG"
	mark=$(jsh joinSyslogMark)
	{ load 00:20:00 0.1.0-a; start 00:20:02 11; authTimeout 00:20:02; } >> "$CYWFM_SYSLOG"
	rotate "$z"
	{ start 00:20:02 36; success 00:20:03; } >> "$CYWFM_SYSLOG"
	same "rotated ($z): the load across the rotation" "$(jsh "joinSummary $mark")" "$line"
	got=$(jsh "joinRotated $mark")
	case $z in plain) want=$CYWFM_SYSLOG.0 ;; *) want=$CYWFM_SYSLOG.0.$z ;; esac
	same "rotated ($z): the rotated file" "$got" "$want"
	same "rotated ($z): no line from before the mark" "$(jsh "joinSince $mark" | grep -c '0\.0\.9')" 0
	same "rotated ($z): the newsyslog line once" "$(jsh "joinSince $mark" | grep -c 'turned over')" 1
done
# The plain .0 is read when both are there (the compressed one may be half written).
{ load 00:01:00 0.0.9; } > "$CYWFM_SYSLOG"
mark=$(jsh joinSyslogMark)
cat "$WORK/a-ok" >> "$CYWFM_SYSLOG"
rotate plain
echo garbage > "$CYWFM_SYSLOG.0.bz2"
same "rotated: the plain file before the compressed one" "$(jsh "joinRotated $mark")" "$CYWFM_SYSLOG.0"
same "rotated: read from the plain file" "$(jsh "joinSummary $mark")" "$(sum "$WORK/a-ok")"
# Rotated, the old file gone: the new file whole.
rm -f "$CYWFM_SYSLOG".0*
same "rotated, old file gone: said so" "$(jsh "joinRotated $mark")" "(rotated file not found)"
same "rotated, old file gone: the new file read whole" "$(jsh "joinSince $mark" | wc -l | tr -d ' ')" 1
# A plain line count as the mark: rotation seen by the shorter file.
{ load 00:01:00 0.0.9; start 00:01:01 11; success 00:01:01; } > "$CYWFM_SYSLOG"
n=$(wc -l < "$CYWFM_SYSLOG" | tr -d ' ')
{ load 00:20:00 0.1.0-a; start 00:20:02 11; authTimeout 00:20:02; } >> "$CYWFM_SYSLOG"
rotate bz2
{ start 00:20:02 36; success 00:20:03; } >> "$CYWFM_SYSLOG"
same "rotated, plain line-count mark: the load across the rotation" "$(jsh "joinSummary $n")" "$line"
# Not rotated: nothing to name, only the lines after the mark.
{ load 00:01:00 0.0.9; } > "$CYWFM_SYSLOG"
mark=$(jsh joinSyslogMark)
cat "$WORK/a-ok" >> "$CYWFM_SYSLOG"
same "not rotated: no rotated file" "$(jsh "joinRotated $mark")" ""
same "not rotated, plain mark: no rotated file" "$(jsh "joinRotated ${mark##*:}")" ""
same "not rotated: the lines after the mark" "$(jsh "joinSince $mark")" "$(cat "$WORK/a-ok")"
# The same file, truncated in place (same inode, shorter): read whole.
: > "$CYWFM_SYSLOG"
cat "$WORK/a-ok" >> "$CYWFM_SYSLOG"
mark=$(jsh joinSyslogMark)
: > "$CYWFM_SYSLOG"
k 00:30:00 "stage net80211" >> "$CYWFM_SYSLOG"
same "truncated in place: read whole" "$(jsh "joinSince $mark")" "$(k 00:30:00 "stage net80211")"
rm -f "$CYWFM_SYSLOG".0*

# --- where join-count.awk is looked for ------------------------------------
# A sourced file cannot ask a POSIX sh for its own path, so the awk file is
# found through the hint of the caller (joinToolsDir), CYWFM_TOOLS, bash's
# BASH_SOURCE, the directory of $0, the current directory and ./tools.
other=$WORK/other
mkdir -p "$other/empty"
cp "$WORK/a-timeout" "$other/syslog"
want=$(sum "$WORK/a-timeout")
run() {		# run dir "shell text": the text as a script in dir, started there
	( cd "$1" && unset CYWFM_TOOLS joinToolsDir &&
	    CYWFM_SYSLOG=$other/syslog CYWFM_SUMMARY_WAIT=0 sh -c "$2" "$1/wrapper.sh" )
}
contains() {	# contains "what" "text" "fixed part"
	case $2 in
	*"$3"*) echo "ok   $1" ;;
	*) echo "FAIL $1 (got '$2')"; fails=$((fails + 1)) ;;
	esac
}
same "sourced from a script in another directory, joinToolsDir given" \
    "$(run "$other/empty" "joinToolsDir='$TOOLS'; . '$TOOLS/join-summary.sh'; joinSummary 0")" "$want"
same "sourced from a script in another directory, CYWFM_TOOLS given" \
    "$(run "$other/empty" "CYWFM_TOOLS='$TOOLS'; . '$TOOLS/join-summary.sh'; joinSummary 0")" "$want"
same "run from the repository root: ./tools is searched" \
    "$(run "$REPO" ". '$TOOLS/join-summary.sh'; joinSummary 0")" "$want"
same "run from the tools directory" \
    "$(run "$TOOLS" ". '$TOOLS/join-summary.sh'; joinSummary 0")" "$want"
same "the awk file is not looked for again after a cd" \
    "$(run "$TOOLS" ". '$TOOLS/join-summary.sh'; cd '$other/empty'; joinSummary 0")" "$want"
if command -v bash >/dev/null 2>&1; then
	got=$( cd "$other/empty" && unset CYWFM_TOOLS joinToolsDir &&
	    CYWFM_SYSLOG=$other/syslog CYWFM_SUMMARY_WAIT=0 bash -c ". '$TOOLS/join-summary.sh'; joinSummary 0" "$other/empty/wrapper.sh" )
	same "bash: found through BASH_SOURCE, from another directory" "$got" "$want"
else
	echo "skip bash: BASH_SOURCE case (no bash)"
fi
got=$(sh -c ". '$TOOLS/join-summary.sh'; echo \$joinAwk" "$TOOLS/join-summary.sh")
same "\$0 is the file itself: the awk file next to it" "$got" "$TOOLS/join-count.awk"

# The file really is missing: a copy of join-summary.sh alone, in a
# directory that is neither the repository nor under it.
cp "$TOOLS/join-summary.sh" "$other/empty/"
got=$(run "$other/empty" ". '$other/empty/join-summary.sh'; joinSummary 0")
contains "file missing: the line says so" "$got" "join-summary: not available"
contains "file missing: names the directory of the caller" "$got" "$other/empty/join-count.awk"
contains "file missing: says how to give the directory" "$got" "CYWFM_TOOLS"
same "file missing: one line" "$(printf '%s\n' "$got" | wc -l | tr -d ' ')" 1
got=$(run "$other/empty" "joinToolsDir='$other/nothere'; . '$other/empty/join-summary.sh'; joinSummary 0")
contains "file missing: names a given directory that does not exist" "$got" "$other/nothere/join-count.awk"

# --- the scripts, with stub commands -----------------------------------
STUBS=$WORK/bin
mkdir "$STUBS"
stub() {	# stub name body
	printf '#!/bin/sh\n%s\n' "$2" > "$STUBS/$1"
	chmod +x "$STUBS/$1"
}
stub kldload 'n=$(cat "$STUBLOADS/n" 2>/dev/null || echo 0); n=$((n + 1)); echo $n > "$STUBLOADS/n"
[ -f "$STUBLOADS/fail" ] && exit 1
cat "$STUBLOADS/load.$n" >> "$CYWFM_SYSLOG" 2>/dev/null; exit 0'
stub kldunload '[ -f "$STUBLOADS/unloadfail" ] && exit 1; exit 0'
stub kldstat 'exit 1'
stub kenv 'exit 0'
stub sync 'exit 0'
stub pkill 'exit 0'
stub fsync 'exit 0'
stub dmesg 'exit 0'
stub vmstat 'exit 0'
stub ifconfig 'exit 1'
stub sysctl 'for a in "$@"; do last=$a; done
case $last in
hw.cywfm.stage) echo "${STUBSTAGE:-net80211}" ;;
hw.cywfm.version) echo 0.1.0-a ;;
hw.cywfm.polling) echo 0 ;;
*) echo 0 ;;
esac'
export STUBLOADS=$WORK/loads
mkdir "$STUBLOADS"
PATHSAVE=$PATH
PATH=$STUBS:$PATH

{ cat "$WORK/a-timeout"; } > "$STUBLOADS/load.1"
{ cat "$WORK/a-none"; } > "$STUBLOADS/load.2"
{ cat "$WORK/a-assoc"; } > "$STUBLOADS/load.3"
: > "$CYWFM_SYSLOG"
: > "$WORK/old"

RUN=$WORK/run
mkdir "$RUN"
cp "$TOOLS/reload-test.sh" "$TOOLS/kenv-keep.sh" "$TOOLS/join-summary.sh" "$TOOLS/join-count.awk" "$TOOLS/join-count.sh" \
    "$TOOLS/join-count-log.awk" "$RUN/"

CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RUN/reload-test.sh" 3 /nonexistent.ko "$WORK/reload.log" > "$WORK/reload.out" 2>&1
status "reload-test.sh: exit status 0" 0 test $? -eq 0
log=$WORK/reload.log
has "reload-test: cycle 1 summary" "$log" 'cycle 1: join-summary: start=Nov_29_00:20:00 version=0.1.0-a first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3'
has "reload-test: cycle 2 summary" "$log" 'cycle 2: join-summary: start=Nov_29_00:14:00 version=0.1.0-b first=none attempts=0'
has "reload-test: cycle 3 summary" "$log" 'cycle 3: join-summary: start=Nov_29_00:12:00 version=0.1.0-a first=assoc-timeout attempts=2 ok_attempt=- ok_secs=-'
same "reload-test: one summary per cycle" "$(grep -c 'join-summary:' "$log")" 3
has "reload-test: kldload line unchanged" "$log" 'cycle 1: kldload'
has "reload-test: stage line unchanged" "$log" 'cycle 2: stage net80211 reset_status 0 vendor 0 device 0 chip 0 rev 0'
has "reload-test: unload line unchanged" "$log" 'cycle 3: unloaded, GPIO 48 0, GPIO 34 0'
has "reload-test: end line unchanged" "$log" 'done: 3 cycles'
same "reload-test: the other lines of the log are as before (4 per cycle, the debug line and the end)" \
    "$(grep -vc 'join-summary:' "$log")" 14
has "reload-test: first line says debug logging is on" "$log" 'debug logging is on (hw.cywfm.debug=1)'
has "reload-test: the line says how to turn it off" "$log" 'CYWFM_DEBUG=0 turns it off'
same "reload-test: the debug line comes first" "$(head -n 1 "$log" | grep -c 'debug logging is on')" 1
hasNot "reload-test: no MAC address or network name in the log" "$log" 'aa:bb'
hasNot "reload-test: no network name in the log" "$log" 'HomeNet'

# The log can be counted by join-count.sh -l.
sh "$RUN/join-count.sh" -l "$log" > "$WORK/count.txt"
has "join-count -l: totals" "$WORK/count.txt" 'join summaries 3, no join seen 1, cut 0, counted 2'
has "join-count -l: failed first" "$WORK/count.txt" 'first join failed in 2 of 2, ok 0; failed first, joined later 1'
has "join-count -l: cause" "$WORK/count.txt" 'first join cause auth-timeout 1'
has "join-count -l: cause association" "$WORK/count.txt" 'first join cause assoc-timeout 1'
has "join-count -l: version" "$WORK/count.txt" 'first join, version 0.1.0-a: failed 2 of 2'
sh "$RUN/join-count.sh" -l -t "$log" > "$WORK/count.txt"
has "join-count -l -t: one line per cycle" "$WORK/count.txt" '1 Nov_29_00:20:00 0.1.0-a auth-timeout 2 2 3'
has "join-count -l -t: no join" "$WORK/count.txt" '2 Nov_29_00:14:00 0.1.0-b none 0 - -'
status "join-count -l without a file refused" 2 sh "$RUN/join-count.sh" -l

# A stage other than the wanted one still ends the run, after the summary.
: > "$CYWFM_SYSLOG"; echo 0 > "$STUBLOADS/n"
STUBSTAGE=ram CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$RUN/reload-test.sh" 3 /nonexistent.ko "$WORK/reload2.log" > /dev/null 2>&1
status "reload-test: wrong stage ends the run with 1" 1 sh -c "STUBSTAGE=ram CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh '$RUN/reload-test.sh' 1 /nonexistent.ko '$WORK/reload3.log'"
has "reload-test: wrong stage named" "$WORK/reload2.log" 'cycle 1: stopped, stage was ram'
has "reload-test: summary of the cycle that stopped" "$WORK/reload2.log" 'cycle 1: join-summary:'
same "reload-test: wrong stage: one cycle only" "$(grep -c 'kldload$' "$WORK/reload2.log")" 1

# kldload and kldunload that fail: no summary, as before.
echo 0 > "$STUBLOADS/n"; touch "$STUBLOADS/unloadfail"
status "reload-test: kldunload failure ends the run with 1" 1 sh -c "CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh '$RUN/reload-test.sh' 2 /nonexistent.ko '$WORK/reload4.log'"
has "reload-test: kldunload failure named" "$WORK/reload4.log" 'cycle 1: kldunload failed'
hasNot "reload-test: no summary after a failed unload" "$WORK/reload4.log" 'join-summary:'
rm "$STUBLOADS/unloadfail"

# The script copied alone (no tools/join-summary.sh next to it) still runs.
ALONE=$WORK/alone
mkdir "$ALONE"
cp "$TOOLS/reload-test.sh" "$TOOLS/kenv-keep.sh" "$ALONE/"
echo 0 > "$STUBLOADS/n"
CYWFM_SYNC=0 CYWFM_STAGE=net80211 sh "$ALONE/reload-test.sh" 1 /nonexistent.ko "$WORK/alone.log" > /dev/null 2>&1
status "reload-test: copy without the helper runs to the end" 0 grep -q 'done: 1 cycles' "$WORK/alone.log"
has "reload-test: copy without the helper says so" "$WORK/alone.log" 'join-summary: not available'

# irqfix-test.sh: one cycle, no scan, no WPA.  Its log is CYWFM_LOG.
cp "$TOOLS/irqfix-test.sh" "$TOOLS/kenv-keep.sh" "$RUN/"
CYWFM_LOG=$WORK/irqfix.log; export CYWFM_LOG
echo 0 > "$STUBLOADS/n"
: > "$CYWFM_SYSLOG"
{ cat "$WORK/a-ok"; } > "$STUBLOADS/load.1"
CYWFM_DWELL=0 sh "$RUN/irqfix-test.sh" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$WORK/irqfix.out" 2>&1
has "irqfix-test: summary of the cycle" "$WORK/irqfix.out" 'cycle 1: join-summary: start=Nov_29_00:10:00 version=0.1.0-a first=ok attempts=1 ok_attempt=1 ok_secs=5'
has "irqfix-test: kldload line unchanged" "$WORK/irqfix.out" 'cycle 1: kldload, writer '
has "irqfix-test: stage line unchanged" "$WORK/irqfix.out" 'cycle 1: stage net80211 irq_fix_active 0 irq_hidden 0 writer '
has "irqfix-test: end line unchanged" "$WORK/irqfix.out" 'done: 1 cycles, writer '
same "irqfix-test: one summary" "$(grep -c 'join-summary:' "$WORK/irqfix.out")" 1
cp "$TOOLS/irqfix-test.sh" "$ALONE/"
echo 0 > "$STUBLOADS/n"
CYWFM_DWELL=0 sh "$ALONE/irqfix-test.sh" 1 "$WORK/cywfm-test.ko" "$WORK/writer.txt" > "$WORK/irqfix2.out" 2>&1
has "irqfix-test: copy without the helper says so" "$WORK/irqfix2.out" 'join-summary: not available'
has "irqfix-test: copy without the helper runs to the end" "$WORK/irqfix2.out" 'done: 1 cycles'

PATH=$PATHSAVE
echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
