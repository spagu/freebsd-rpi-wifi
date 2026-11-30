#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the kit changes after the Zero 2 W (access point) and Pi 5 (client)
# run: a supplicant started in the foreground by -D has its pid recorded and
# is stopped; "supplicant pid unknown" is an error of its own; -D twice asks
# hostapd for -dd; a start that missed its line prints the state of wlan0;
# the vap cycle prints the channel table counters.  Stub commands of
# tests/hostap_stubs.sh; nothing here has run on a board.
#
#   sh tests/test_hostap_ap7.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

cnt() { grep -c -- "$1" "$S/calls"; }
export CYWFM_PSK=hunter2-pass-9
mkdir "$WORK/ctrl"
SOCK=$WORK/ctrl/wlan0
sup() { resetSta; rm -f "$SOCK"; echo "$SOCK" > "$S/supctl"
	printf '%s\n' "ctrl_interface=DIR=$WORK/ctrl GROUP=wheel" "ssid=Secret Home" > "$WORK/wpa.conf"; }

# 1. -D: the supplicant stays in this shell's background, so the kit writes
# its pid file; it is then stopped, and the second join starts clean.
sup; touch "$S/suprun"
is "-D, two joins: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -j 2 -D)" 0
called "-D: started without -B" "wpa_supplicant -i wlan0 -c $WORK/wpa.conf -dd -t"
is "-D: both supplicants got the stop signal" "$(cnt termed)" 2
has "-D: join 1 supplicant gone" "join 1: supplicant gone after"
has "-D: join 2 associated" "join 2: associated"
hasnot "-D: no socket left behind" "control socket still there"
is "-D: pid file removed" "$([ -e "$WORK/cywfm-hostap-wpa.pid" ] && echo left)" ""
sup; echo 3 > "$S/suplate"
is "-D, supplicant leaves after 3 s: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -j 2 -D)" 0
has "-D, 3 s: the kit waited for the process" "join 1: supplicant gone after 3 s"
sup; echo 99999 > "$S/suplate"
is "-D, supplicant never leaves: fails" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -D)" 1
has "-D, never: running, not a socket message" "FAIL: join 1: supplicant still running after 20 s"
sup
is "no -D: still -B and a pid file" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 0
called "no -D: -B with -P" "wpa_supplicant -B -i wlan0 -c $WORK/wpa.conf -P $WORK/cywfm-hostap-wpa.pid"

# 2. No pid recorded: an error of its own, not a wait on nothing.
sup; touch "$S/nopid"
is "no pid: fails" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 1
has "no pid: named" "FAIL: join 1: supplicant pid unknown"
hasnot "no pid: no wait on the socket" "supplicant gone after"

# 3. -D twice: hostapd -dd; once: -d as before.
reset
is "-D -D: passes" "$(run ap -y -t 10 -S wpa -W wpa2 -D -D)" 0
called "-D -D: hostapd -dd" "-dd -t -f $WORK/cywfm-hostap-hostapd.log"
reset
is "-D: passes" "$(run ap -y -t 10 -S wpa -W wpa2 -D)" 0
called "-D: hostapd -d" "-d -t -f $WORK/cywfm-hostap-hostapd.log"
hasnot "-D: not -dd" "-dd -t"

# 4. A start with no BSS line: the interface at the limit, in one line.
reset; echo "1 40" > "$S/lag"; touch "$S/scen"
echo "8843<UP,BROADCAST,SIMPLEX,MULTICAST>" > "$S/flags";
echo 3 > "$S/c.ap_up_retries"
is "missed start: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "missed start: said" "start 1 first: no BSS started line within 30 s"
has "missed start: UP without RUNNING" "start 1 first: interface at the limit: UP yes, RUNNING no (up lost), status running, channel 11, ap_up_retries 3"
has "missed start: gate counters" "ap_bss_failed 0, gate lines so far: not-up 0, to-INIT 0, not-restarted-open 0"
reset; touch "$S/scen"; echo "8943<UP,BROADCAST,RUNNING,SIMPLEX,MULTICAST>" > "$S/flags"; echo "1 40" > "$S/lag"
run ap -y -S wpa -W wpa2 -X starts -n 1 > /dev/null
has "missed start, RUNNING: no lost-up verdict" "RUNNING yes, status"
reset; touch "$S/scen"
is "start with its line: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
hasnot "start with its line: no state line" "interface at the limit"

# 5. -N vapcycle: the channel table counters per cycle and in total.
reset; touch "$S/scen" "$S/emitopen"
is "vapcycle -N: passes" "$(run ap -y -N -X vapcycle -n 2 -t 60)" 0
has "cycle 1 after create" "vap cycle 1: chan_table_writes 3, chan_table_moves 2 after create"
has "cycle 1 after channel set" "vap cycle 1: chan_table_writes 4, chan_table_moves 2 after channel set"
has "cycle 2 after create" "vap cycle 2: chan_table_writes 5, chan_table_moves 3 after create"
has "cycle 2 after channel set" "vap cycle 2: chan_table_writes 6, chan_table_moves 3 after channel set"
has "totals" "vapcycle: chan_table_writes +4 (2 -> 6), chan_table_moves +2 (1 -> 3) over 2 cycles"
reset; touch "$S/scen"
is "vapcycle -N, wpa: passes" "$(run ap -y -N -S wpa -W wpa2 -X vapcycle -n 1 -t 60)" 0
has "wpa: counted at the channel set before hostapd" "vap cycle 1: chan_table_writes 4, chan_table_moves 2 after channel set"
reset; touch "$S/scen"
run ap -y -X starts -n 1 -S wpa -W wpa2 > /dev/null
hasnot "no counters outside vapcycle" "chan_table_writes"

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
