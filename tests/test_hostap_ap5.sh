#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the kit changes after the Pi 4 run ap5 of tools/hostap-test.sh:
# -H with a plain run, vapcycle with no client (-N), the polled wait after
# a start and the late line of a try, the retried channel set, the gate
# lines after a stop, and the text of a refused tag.  Stub commands of
# tests/hostap_stubs.sh; nothing here has run on a board.
#
#   sh tests/test_hostap_ap5.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

PSK=hunter2-pass-9
cnt() { grep -c -- "$1" "$S/calls"; }
scen() { reset; touch "$S/scen"; }
nsleep() { grep -c "^$1\$" "$S/sleeps"; }
export CYWFM_PSK=$PSK

# 1. -H in a run with no kick or vapcycle: the flag is set before the start.
reset
is "plain -H, open: passes" "$(run ap -y -H -t 10)" 0
is "plain -H, open: hidessid once" "$(cnt 'ifconfig wlan0 hidessid')" 1
is "plain -H: hidessid before the BSS start" "$(awk '/hidessid/ { h = 1 } /ssid cywfm-test channel/ && !h { bad++ } END { print bad + 0 }' "$S/calls")" 0
has "plain -H: flag line" "hidessid set, 1 flag lines"
reset
is "plain -H, wpa: passes" "$(run ap -y -H -S wpa -W wpa2 -t 10)" 0
is "plain -H, wpa: hidessid before hostapd" "$(awk '/hidessid/ { h = 1 } /^hostapd / && !h { bad++ } END { print bad + 0 }' "$S/calls")" 0
reset
is "no -H: no hidessid" "$(run ap -y -t 10)$(cnt 'ifconfig wlan0 hidessid')" 00

# 2. vapcycle with no client: BSS starts counted, no station line.
scen; touch "$S/emitopen"
is "vapcycle -N: passes" "$(run ap -y -N -X vapcycle -n 2 -t 60)" 0
has "vapcycle -N: said" "vapcycle: no client (-N): cycles count BSS starts"
has "vapcycle -N: cycle line" "vap cycle 2: BSS started after 0 s"
has "vapcycle -N: summary" "vapcycle: BSS started 2 of 2"
hasnot "vapcycle -N: no station line" "station"
hasnot "vapcycle -N: no ping" "ping 5"
is "vapcycle -N: two re-creates" "$(cnt 'ifconfig wlan0 create')" 3
scen; touch "$S/emitopen"
is "vapcycle -N -H: passes" "$(run ap -y -N -H -X vapcycle -n 2 -t 60)" 0
is "vapcycle -N -H: hidessid after the start and each create" "$(cnt 'ifconfig wlan0 hidessid')" 3
hasnot "vapcycle -N -H: no station line" "station"
scen
is "vapcycle -N, wpa: passes" "$(run ap -y -N -S wpa -W wpa2 -X vapcycle -n 2 -t 60)" 0
has "vapcycle -N, wpa: summary" "vapcycle: BSS started 2 of 2"
scen
is "vapcycle -N, no BSS line: fails" "$(run ap -y -N -X vapcycle -n 1 -t 60)" 1
has "vapcycle -N, no BSS line: said" "FAIL: vap cycle 1: no BSS started within 60 s"
has "vapcycle -N, no BSS line: summary" "vapcycle: BSS started 0 of 1"
scen
is "vapcycle with a client: unchanged" "$(run ap -y -X vapcycle -n 1 -t 60)" 0
has "vapcycle with a client: station line" "vapcycle: station back 1 of 1"
reset
is "-N on the client: usage" "$(run sta -N)" 64
is "-N with kick: usage" "$(run ap -N -X kick)" 64
is "-N without a scenario: usage" "$(run ap -N)" 64

# 3. The wait after a start is polled and a late line stays with its try.
scen
is "poll: passes" "$(CYWFM_START_WAIT=100 run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "poll: the line came at once" "start 1 first: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0, hostapd processes 0, started as WPA2-PSK: yes, line after 0 s"
is "poll: the limit was not slept" "$(nsleep 100)" 0
scen
is "poll, -t: passes" "$(run ap -y -W mixedtt -X starts -n 1 -t 30)" 0
is "poll, -t: the rest of the hold is slept after each line" "$(nsleep 30)" 2
scen; echo "1 40" > "$S/lag"
is "late line: first start fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "late line: the try says so" "start 1 first: no BSS started line within 30 s"
has "late line: failed as not started" "FAIL: start 1 first: BSS not started as WPA2-PSK"
has "late line: seen at the stop of its own try" "start 1 first: late: the BSS started line of this try came after the limit of 30 s"
has "late line: not counted in the next try" "start 1 repeat: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0"
has "late line: the repeat is good" "starts: first 0 of 1, repeat 1 of 1"
has "late line: both stops complete" "gate lines after stop: not-up 2, to-INIT 2, not-restarted-open 0"
scen; echo "1 38" > "$S/lag"; echo 1 > "$S/c.debug"
is "debug limit 60: a start line after 39 s counts" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "debug limit: the seconds" "start 1 first: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0, hostapd processes 0, started as WPA2-PSK: yes, line after 39 s"
scen; echo "1 38" > "$S/lag"
is "limit 30 without debug: 39 s is late" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
scen; echo "1 38" > "$S/lag"
is "CYWFM_START_WAIT overrides the limit" "$(CYWFM_START_WAIT=45 run ap -y -S wpa -W wpa2 -X starts -n 1)" 0

# 4. A refused channel set: said, retried 3 times, counted, distinct failure.
reset
is "channel ok: passes" "$(run ap -y -S wpa -W wpa2 -t 10)" 0
has "channel ok: retries 0" "channel set retries: 0"
base=$(nsleep 1)
reset; echo 1 > "$S/chanfail"
is "channel refused once: passes" "$(run ap -y -S wpa -W wpa2 -t 10)" 0
has "channel refused once: the text of ifconfig" "channel set failed: ifconfig: unknown/undefined channel number 6"
has "channel refused once: set on try 2" "channel 6 set on try 2"
has "channel refused once: retries" "channel set retries: 1"
hasnot "channel refused once: not a refused BSS" "BSS start refused"
is "channel refused once: one second between tries" "$(nsleep 1)" "$((base + 1))"
reset; echo 2 > "$S/chanfail"
is "channel refused twice: passes" "$(run ap -y -S wpa -W wpa2 -t 10)" 0
has "channel refused twice: retries" "channel set retries: 2"
reset; echo 3 > "$S/chanfail"
is "channel refused three times: fails" "$(run ap -y -S wpa -W wpa2 -t 10)" 1
has "channel refused three times: its own line" "FAIL: channel set failed 3 times, no BSS start tried"
has "channel refused three times: retries" "channel set retries: 2"
hasnot "channel refused three times: not a refused BSS" "BSS start refused"
is "channel refused three times: no hostapd start" "$(cnt "^hostapd ")" 0
reset; echo 1 > "$S/chanfail"
is "channel refused once in starts: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "channel refused once in starts: retries" "channel set retries: 1"
reset; echo 9 > "$S/chanfail"
is "channel always refused in starts: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "channel always refused in starts: counted" "starts: first 0 of 1, repeat 0 of 1"
has "channel always refused in starts: retries" "channel set retries: 4"
is "channel always refused in starts: no hostapd" "$(cnt '^hostapd ')" 0

# 5. The gate lines after a stop are counted, never failures.
scen
is "gate lines: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "gate lines: counted per stop" "gate lines after stop: not-up 4, to-INIT 4, not-restarted-open 0"
has "gate lines: the stop is complete" "start 1 first: stop lines complete after 0 s"
hasnot "gate lines: no failure" "FAIL"
scen; touch "$S/gateopen"
is "gate lines with not-restarted-open: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "gate lines with not-restarted-open: counted" "gate lines after stop: not-up 4, to-INIT 4, not-restarted-open 4"
scen; touch "$S/openstop"
is "gate lines with an open BSS: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "gate lines with an open BSS: both counted" "open BSS after hostapd stop: 2 of 2"

# 6. A refused tag says which file to remove, and removes nothing.
reset
is "tag: first run passes" "$(run ap -y -t 10 -g t1)" 0
is "tag: second run refused" "$(run ap -y -t 10 -g t1)" 1
has "tag: the exact file" "to use it again: rm $WORK/cywfm-hostap-t1.done (or take a new tag; nothing is removed here)"
hasnot "tag: no dead-man note when there is none" "may still sleep"
is "tag: nothing removed" "$(test -e "$WORK/cywfm-hostap-t1.done" && echo there)" there
reset; touch "$WORK/cywfm-hostap-t9.dead" "$WORK/cywfm-hostap-t9.done"
is "tag with both files: refused" "$(run ap -y -t 10 -g t9)" 1
has "tag with both files: both named" "to use it again: rm $WORK/cywfm-hostap-t9.dead $WORK/cywfm-hostap-t9.done"
has "tag with both files: the dead-man is killed first" "kill \$(cat $WORK/cywfm-hostap-t9.dead) first"
is "tag with both files: nothing removed" "$(ls "$WORK"/cywfm-hostap-t9.* | wc -l | tr -d ' ')" 2

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
