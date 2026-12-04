#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/join-count.sh on a small made-up syslog: one load after a
# restart (rc.conf) whose first join times out, reloads that succeed,
# fail with no acknowledgement or never answer, a load without a join, a
# load that stopped before net80211, a wlan0 created twice in one load, a
# cut load (a join result with no start) and a log that starts mid-load.
#
#   sh tests/test_join_count.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
COUNT=$REPO/tools/join-count.sh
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

# One syslog line of the module.
k() {	# k HH:MM:SS text
	echo "Nov 29 $1 generic kernel: cywfm: $2"
}

load() {	# load HH:MM:SS version
	k "$1" "version $2, bus mmcbr"
	k "$1" "stage net80211"
	k "$1" "wlan0 created on cywfm0"
}

start() { k "$1" "join started: WPA2-PSK, authentication 0, channel $2"; }
authTimeout() {
	k "$1" "event authentication: status 2 (timeout), reason 0, address xx"
	k "$1" "join: authentication status 2 after 780 ms"
	k "$1" "join failed: authentication status 2 (timeout), reason 0"
	k "$1" "event join result: status 1 (fail), reason 0, address xx"
	k "$1" "join failed: join result status 1 (fail), reason 0"
}
authNoAck() {
	k "$1" "join: authentication status 5 after 700 ms"
	k "$1" "join failed: authentication status 5 (no ack), reason 0"
}
success() {
	k "$1" "join: authentication status 0 after 64 ms"
	k "$1" "join: association status 0 after 79 ms"
	k "$1" "event join result: status 0 (success), reason 0, address xx"
}

{
	echo "Nov 29 00:00:00 generic kernel: ---<<BOOT>>---"
	# 1. rc.conf load of the boot, stamped with the boot's second:
	#    5 GHz fails by no ack, then 2.4 GHz joins.
	load 00:00:00 0.1.0-a
	start 00:00:00 36; authNoAck 00:00:00
	start 00:00:00 11; success 00:00:00
	# 2. reload, joins at once, 5 s after wlan0 was created.
	load 00:10:00 0.1.0-a
	start 00:10:05 11; success 00:10:05
	# 3. reload, 2.4 GHz times out, 5 GHz joins.
	load 00:20:00 0.1.0-a
	start 00:20:02 11; authTimeout 00:20:02
	start 00:20:02 36; success 00:20:03
	# 4. a load without a join attempt
	load 00:30:00 0.1.0-b
	# 5. a load that stopped before net80211
	k 00:35:00 "version 0.1.0-b, bus mmcbr"
	k 00:35:00 "stopping after stage ram (hw.cywfm.stop_after)"
	# 6. reload, two timeouts in a row, then no answer: never joined
	load 00:40:00 0.1.0-b
	start 00:40:01 11; authTimeout 00:40:01
	start 00:40:02 11; authTimeout 00:40:02
	# 7. wlan0 destroyed and created again in the same load
	k 00:45:00 "wlan0 created on cywfm0"
	start 00:45:01 11; success 00:45:01
	# 8. a join result with no start in the log: cut
	load 00:50:00 0.1.0-b
	authTimeout 00:50:01
	# 9. a first attempt with no result before the next load: cut
	load 00:55:00 0.1.0-b
	start 00:55:01 11
	load 01:00:00 0.1.0-b
	start 01:00:01 11; success 01:00:01
} > "$WORK/syslog"

# A log that begins in the middle of a load (no version line).
{
	k 02:00:00 "wlan0 created on cywfm0"
	start 02:00:01 11; success 02:00:01
} > "$WORK/midload"

out=$WORK/out.txt
sh "$COUNT" "$WORK/syslog" > "$out"
has "totals: loads counted" "$out" 'counted 6'
has "totals: no join attempt" "$out" 'no join attempt 1'
has "totals: cut loads" "$out" 'cut 2'
has "totals: first join failed" "$out" 'first join failed in 3 of 6, ok 3; failed first, joined later 2'
has "totals: cause" "$out" 'first join cause auth-timeout 2'
has "totals: cause no ack" "$out" 'first join cause auth-noack 1'
has "totals: first load after the restart" "$out" 'first join, load boot-rc: failed 1 of 1'
has "totals: reloads" "$out" 'first join, load reload: failed 2 of 4'
has "totals: recreated wlan0" "$out" 'first join, load recreate: failed 0 of 1'
has "totals: version a" "$out" 'first join, version 0.1.0-a: failed 2 of 3'
has "totals: version b" "$out" 'first join, version 0.1.0-b: failed 1 of 3'
has "totals: 2.4 GHz first joins" "$out" 'first join, band 2.4GHz: failed 2 of 5'
has "totals: 5 GHz first joins" "$out" 'first join, band 5GHz: failed 1 of 1'
has "totals: attempts up to the first success" "$out" 'attempts to first success, band 2.4GHz: failed 3 of 7'

sh "$COUNT" -t "$WORK/syslog" > "$out"
has "table: rc.conf load" "$out" '1 Nov_29_00:00:00 0.1.0-a boot-rc 5GHz 36 auth-noack 2 2 - - 36:auth-noack,11:ok'
has "table: reload at once, seconds from wlan0 created" "$out" '2 Nov_29_00:10:00 0.1.0-a reload 2.4GHz 11 ok 1 1 5 5 11:ok'
has "table: timeout then 5 GHz" "$out" '3 Nov_29_00:20:00 0.1.0-a reload 2.4GHz 11 auth-timeout 2 2 3 2 11:auth-timeout,36:ok'
has "table: never joined" "$out" 'auth-timeout 2 - - 1 11:auth-timeout,11:auth-timeout'
has "table: recreated" "$out" 'recreate 2.4GHz 11 ok 1 1 1 1 11:ok'
has "table: cut, join result with no start" "$out" '0.1.0-b reload - - cut 0 - - - '
has "table: cut, first attempt with no result" "$out" 'cut 1 - - 1 11:none'

sh "$COUNT" -s "$WORK/syslog" "$WORK/midload" > "$out"
has "stream: log without a version line joins the load before" "$out" 'first join, load recreate: failed 0 of 2'
sh "$COUNT" "$WORK/syslog" "$WORK/midload" > "$out"
has "separate files: a log that starts mid-load is cut" "$out" 'cut 3'

# Two files as one log: a load that runs from the first into the second.
head -n 13 "$WORK/syslog" > "$WORK/part1"
tail -n +14 "$WORK/syslog" > "$WORK/part2"
sh "$COUNT" -s -t "$WORK/part1" "$WORK/part2" > "$WORK/stream.txt"
sh "$COUNT" -t "$WORK/syslog" > "$WORK/whole.txt"
status "stream of two files equals the whole log" 0 cmp "$WORK/stream.txt" "$WORK/whole.txt"

# Refused scans ("scan N not started: errno 16") are not joins: the same log
# with such lines after every "wlan0 created" counts the same, in the totals
# and in the table, and the cycle line of its last load carries busy=2.
awk '{ print } /cywfm: wlan0 created/ {
	sub(/cywfm: .*/, "cywfm: scan 3 not started: errno 16"); print
	sub(/scan 3/, "scan 4"); print }' "$WORK/syslog" > "$WORK/busylog"
sh "$COUNT" "$WORK/busylog" > "$WORK/busy-totals.txt"
sh "$COUNT" "$WORK/syslog" > "$WORK/plain-totals.txt"
status "refused scans do not change the totals" 0 cmp "$WORK/busy-totals.txt" "$WORK/plain-totals.txt"
sh "$COUNT" -t "$WORK/busylog" > "$WORK/busy-table.txt"
status "refused scans do not change the table" 0 cmp "$WORK/busy-table.txt" "$WORK/whole.txt"
awk -v mode=cycle -f "$REPO/tools/join-count.awk" "$WORK/busylog" > "$out"
has "cycle line of the last load: busy=2" "$out" 'first=ok attempts=1 ok_attempt=1 ok_secs=1 busy=2'
awk -v mode=cycle -f "$REPO/tools/join-count.awk" "$WORK/syslog" > "$out"
has "cycle line of the same log without them: busy=0" "$out" 'first=ok attempts=1 ok_attempt=1 ok_secs=1 busy=0'

status "no file refused" 2 sh "$COUNT"
status "unknown option refused" 2 sh "$COUNT" -x "$WORK/syslog"

if [ "$fails" -ne 0 ]; then
	echo "$fails test(s) failed"
	exit 1
fi
echo "all tests passed"
