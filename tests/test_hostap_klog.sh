#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of what tools/hostap-test.sh reads and counts from the kernel log
# (the syslog file, the dmesg fallback, the wait after a hostapd start),
# the counters of -X starts, the hold of -w and the baseline of -X kick,
# with the stub commands of tests/hostap_stubs.sh.  Nothing here has run on
# a board.
#
#   sh tests/test_hostap_klog.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

PSK=hunter2-pass-9
cnt() { grep -c -- "$1" "$S/calls"; }
scen() { reset; touch "$S/scen"; }
export CYWFM_PSK=$PSK
NOFILE=$WORK/no-such-syslog
lineOf() { grep -n -F -- "$1" "$out" | head -n 1 | cut -d: -f1; }

# 1. dnew by itself: a byte offset in the syslog file, the dmesg pair as
# the fallback.
reset
D=$WORK/dn; mkdir "$D"; M=$D/messages
printf '%s\n' 'Nov 30 10:00:00 zero kernel: cywfm: old line' > "$M"
dn() { ( CYWFM_SYSLOG=$1; . "$REPO/tools/hostap-read.sh"; shift; "$@" ); }
dn "$M" dnew "$D/st" > /dev/null
printf '%s\n' 'Nov 30 10:00:05 zero kernel: cywfm: ap: BSS started: x' >> "$M"
is "syslog: the new kernel line, its prefix cut" "$(dn "$M" dnew "$D/st")" "cywfm: ap: BSS started: x"
is "syslog: no replay" "$(dn "$M" dnew "$D/st")" ""
printf '%s\n' 'Nov 30 10:00:09 zero kernel: cywfm: one' 'Nov 30 10:00:09 zero kernel: cywfm: one' >> "$M"
is "syslog: equal lines are both new" "$(dn "$M" dnew "$D/st" | wc -l | tr -d ' ')" 2
printf '%s\n' 'Nov 30 10:01:00 zero kernel: cywfm: after rotation' > "$M"
is "syslog: a file that shrank is read from its start" "$(dn "$M" dnew "$D/st")" "cywfm: after rotation"
echo 1 > "$S/ring"; printf '%s\n' "a" "b" "cywfm: only in the ring" > "$S/dmesg"
dn "$NOFILE" dnew "$D/rg" > /dev/null
printf '%s\n' "cywfm: new in dmesg" >> "$S/dmesg"
is "fallback: dmesg when the syslog file is unreadable" "$(PATH=$bin:$PATH dn "$NOFILE" dnew "$D/rg")" "cywfm: new in dmesg"
rm -f "$S/ring"

# 2. A flooded dmesg ring: the starts are counted from the syslog file.
scen; touch "$S/flood"; echo 3 > "$S/ring"
is "flood: starts counted from syslog: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "flood: both counted" "starts: first 2 of 2, repeat 2 of 2"
has "source said: syslog" "kernel lines: syslog file"
scen; touch "$S/flood"; echo 3 > "$S/ring"
is "flood, syslog unreadable: the ring loses the lines" "$(CYWFM_SYSLOG=$NOFILE run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "fallback said" "kernel lines: dmesg ("
has "flood, fallback: said" "FAIL: start 1 first: BSS not started as WPA2-PSK"
scen; touch "$S/flood"; echo 3 > "$S/ring"
is "flood: kicks counted from syslog" "$(run ap -y -t 60 -X kick -n 2)" 0
has "flood: removal lines" "kick: 2 issued, 2 removal lines, ap_kicks +2"
is "one helper: only hostap-read.sh reads the log (and the ev_dump copy at the end)" "$(cat $(ls "$REPO"/tools/hostap-*.sh | grep -v hostap-read.sh) | grep -v '^[[:space:]]*#' | grep -cE '(dmesg|/var/log/messages)')" 1

# 3. The wait limit after a start: longer with hw.cywfm.debug, overridable.
scen
is "wait: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "wait without debug" "wait limit after each start: 30 s, polled every second"
scen; echo 1 > "$S/c.debug"
is "wait, debug on: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "wait with debug" "wait limit after each start: 60 s, polled every second (hw.cywfm.debug is 1)"
scen; echo 1 > "$S/c.debug"
is "wait, CYWFM_START_WAIT: passes" "$(CYWFM_START_WAIT=3 run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "the variable wins over debug" "wait limit after each start: 3 s"
scen; echo 1 > "$S/c.debug"
is "wait, -t: passes" "$(run ap -y -W mixedtt -X starts -n 1 -t 30)" 0
has "-t wins" "wait limit after each start: 30 s"

# 4. Per start: security of the BSS started, and the open BSS after a stop.
scen
is "starts: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "per try: started as the expected security" "start 1 first: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0, hostapd processes 0, started as WPA2-PSK: yes"
has "per try: the repeat too" "start 2 repeat: waits +0, refused +0, started +1"
has "no open BSS after a stop" "open BSS after hostapd stop: 0 of 4"
scen
is "mixedtt: passes" "$(run ap -y -W mixedtt -X starts -n 1 -t 30)" 0
has "mixed: expected security" "started as WPA/WPA2-PSK: yes"
scen
is "tkip: passes" "$(run ap -y -W tkip -X starts -n 1)" 0
has "tkip: expected security" "started as WPA-PSK: yes"
scen; touch "$S/openstop"
is "open after a stop: not a failure by itself" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "open after a stop: counted" "open BSS after hostapd stop: 4 of 4"
has "open after a stop: per stop" "start 1 first: after hostapd stop: open BSS +1"
has "open after a stop: the repeat's stop" "start 2 repeat: after hostapd stop: open BSS +1"
has "an open line is not the expected start" "started as WPA2-PSK: yes"
scen; touch "$S/norepeat"
is "repeat start without a line: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 1
has "repeat: said" "FAIL: start 1 repeat: BSS not started as WPA2-PSK"
has "repeat: counted" "starts: first 2 of 2, repeat 0 of 2"
has "repeat: the try says no" "start 1 repeat: waits +0, refused +0, started +0, ap_bss_failed 0 -> 0, hostapd processes 0, started as WPA2-PSK: no"
has "repeat, no open line: said" "open BSS after hostapd stop: 0 of 4"
scen; touch "$S/norepeat" "$S/openstop"
is "repeat start without a line, open BSS after the stop: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 1
has "the two are counted apart" "starts: first 2 of 2, repeat 0 of 2"
has "the open BSS is counted on its own" "open BSS after hostapd stop: 4 of 4"

# 5. The hold: the BSS stays up after the scenario, the dead-man still runs.
scen
is "hold after kick: passes" "$(run ap -y -t 60 -X kick -n 1 -w 120 -g h1)" 0
has "hold said" "hold: BSS kept up for 120 s"
has "hold ended" "hold: ended, stations 1"
is "hold comes before the stop reads" "$([ "$(lineOf 'hold: ended')" -lt "$(lineOf 'GET_AP (before stop)')" ] && echo before)" before
called "dead-man covers the hold" "sh -c sleep 1080;"
reset
is "hold in the plain run: passes" "$(run ap -y -t 10 -w 20)" 0
has "hold in the plain run" "hold: BSS kept up for 20 s"
reset
is "no hold: no line" "$(run ap -y -t 10)$(grep -c 'hold:' "$out")" 00
reset
is "hold with starts: usage" "$(run ap -y -S wpa -W wpa2 -X starts -w 10)" 64
is "hold on the client: usage" "$(run sta -y -w 10)" 64
is "hold not a number: usage" "$(run ap -y -w soon)" 64

# 6. The baseline of the kick counter.
scen; echo 1 > "$S/c.ap_kicks"
is "kick with a baseline: passes" "$(run ap -y -t 60 -X kick -n 2)" 0
has "baseline printed" "kick: ap_kicks before: 1"
is "baseline comes before kick 1" "$([ "$(lineOf 'ap_kicks before: 1')" -lt "$(lineOf 'kick 1: mac:kick')" ] && echo before)" before
has "the change is still +N" "kick: 2 issued, 2 removal lines, ap_kicks +2"

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
