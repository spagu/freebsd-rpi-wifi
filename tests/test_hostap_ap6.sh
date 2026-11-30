#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the kit changes after run ap6 of tools/hostap-test.sh (Zero 2 W as
# access point, Pi 5 as client): no head with a count of 0, the wait for a
# supplicant and its control socket, the start limit of 30 s with the
# slowest start named, the hold after a hostapd stop, the hostapd log of one
# run, and the ping threshold -P.  Stub commands of tests/hostap_stubs.sh;
# nothing here has run on a board.
#
#   sh tests/test_hostap_ap6.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

PSK=hunter2-pass-9
cnt() { grep -c -- "$1" "$S/calls"; }
scen() { reset; touch "$S/scen"; }
nsleep() { grep -c "^$1\$" "$S/sleeps"; }
lineOf() { grep -n -F -- "$1" "$out" | head -n 1 | cut -d: -f1; }
export CYWFM_PSK=$PSK
mkdir "$WORK/ctrl"

# 1. head is never asked for 0 bytes (FreeBSD: "illegal byte count -- 0").
reset
D=$WORK/dn; mkdir "$D"; M=$D/messages
printf '%s\n' 'Nov 30 10:00:00 zero kernel: cywfm: old line' > "$M"
dn() { ( CYWFM_SYSLOG=$1; . "$REPO/tools/hostap-read.sh"; shift; "$@" ); }
PATH=$bin:$PATH dn "$M" dnew "$D/st" > /dev/null
is "no new bytes: nothing printed" "$(PATH=$bin:$PATH dn "$M" dnew "$D/st" 2>&1)" ""
is "no new bytes: head not called with 0" "$(cat "$S/headzero" 2>/dev/null)" ""
printf '%s\n' 'Nov 30 10:00:05 zero kernel: cywfm: new line' >> "$M"
is "new bytes: the line is read" "$(PATH=$bin:$PATH dn "$M" dnew "$D/st" 2>&1)" "cywfm: new line"
scen
is "starts run: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
hasnot "starts run: no head error" "illegal byte count"
is "starts run: head never asked for 0" "$(cat "$S/headzero" 2>/dev/null)" ""

# 2. A supplicant that leaves late, never, or leaves its socket behind.
SOCK=$WORK/ctrl/wlan0
sup() { resetSta; mkdir -p "$WORK/ctrl"; rm -f "$SOCK"; echo "$SOCK" > "$S/supctl"
	printf '%s\n' "ctrl_interface=DIR=$WORK/ctrl GROUP=wheel" "ssid=Secret Home" > "$WORK/wpa.conf"; }
sup
is "supplicant gone at once: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -j 2)" 0
has "supplicant gone at once: said" "join 1: supplicant gone after 0 s"
sup; echo 3 > "$S/suplate"
is "supplicant leaves after 3 s: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -j 2)" 0
has "supplicant after 3 s: said" "join 1: supplicant gone after 3 s"
is "supplicant after 3 s: join 2 only after it" "$([ "$(lineOf 'join 1: supplicant gone')" -lt "$(lineOf 'join 2: associated')" ] && echo yes)" yes
is "supplicant after 3 s: polled, not slept long" "$(nsleep 3)" 0
sup; echo 19 > "$S/suplate"
is "supplicant leaves after 19 s: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 0
has "supplicant after 19 s: said" "join 1: supplicant gone after 19 s"
sup; echo 99999 > "$S/suplate"
is "supplicant never leaves: fails" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -j 2)" 1
has "supplicant never: its own failure, default 20 s" "FAIL: join 1: supplicant still running after 20 s"
has "supplicant never: killed so the next join can run" "join 1: supplicant killed with -9"
has "supplicant never: join 2 still tried" "join 2: associated"
sup; echo 99999 > "$S/suplate"
is "CYWFM_SUP_WAIT: fails" "$(CYWFM_SUP_WAIT=5 run sta -y -S wpa -f "$WORK/wpa.conf")" 1
has "CYWFM_SUP_WAIT: the limit" "FAIL: join 1: supplicant still running after 5 s"
sup; echo 4 > "$S/socklate"
is "socket stays 4 s: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 0
has "socket stays 4 s: waited for the file" "join 1: supplicant gone after 4 s"
is "socket stays 4 s: file gone" "$([ -e "$SOCK" ] && echo there || echo gone)" gone
sup; echo 99999 > "$S/socklate"
is "socket never goes: fails" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 1
has "socket never goes: named" "FAIL: join 1: control socket still there after 20 s"
hasnot "socket never goes: the process is not blamed" "supplicant still running"
sup; echo 2 > "$S/suplate"; echo 3 > "$S/socklate"
is "late process and socket: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf")" 0
has "late process and socket: the later one counts" "join 1: supplicant gone after 3 s"
sup; echo 2 > "$S/socklate"
is "socket path from the file: passes" "$(CYWFM_CTRL_DIR= run sta -y -S wpa -f "$WORK/wpa.conf")" 0
has "socket path from the file: waited" "join 1: supplicant gone after 2 s"
resetSta
is "open join: no supplicant wait" "$(run sta -y)$(grep -c 'supplicant' "$out")" 00

# 3. The start limit is 30 s; each start's time is printed, the slowest named.
scen
is "default limit: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "default limit 30 s" "wait limit after each start: 30 s, polled every second"
has "slowest of quick starts" "starts: slowest start: 0 s"
scen; echo "1 17" > "$S/lag"
is "start at 18 s: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "start at 18 s: its time" "start 1 first: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0, hostapd processes 0, started as WPA2-PSK: yes, line after 18 s"
has "start at 18 s: named slowest" "starts: slowest start: 18 s (start 1 first)"
scen; echo "1 40" > "$S/lag"
is "start at 41 s: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "start at 41 s: past the limit" "start 1 first: no BSS started line within 30 s"
hasnot "start at 41 s: not a measurement" "slowest start: 30 s"
scen; echo "1 17" > "$S/lag"; echo 1 > "$S/c.debug"
is "debug keeps 60 s: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "debug keeps 60 s" "wait limit after each start: 60 s"

# 4. CYWFM_STOPHOLD: hostapd stays down that long after each stop.
scen
is "stop hold: passes" "$(CYWFM_STOPHOLD=7 run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
has "stop hold: said at the start" "hold after each hostapd stop: 7 s"
is "stop hold: 2 per try" "$(nsleep 7)" 4
has "stop hold: line" "start 1 first: hostapd down, held 7 s"
is "stop hold: after the stop lines, before the next start" "$([ "$(lineOf 'start 1 first: after hostapd stop')" -lt "$(lineOf 'start 1 first: hostapd down, held')" ] && [ "$(lineOf 'start 1 first: hostapd down, held')" -lt "$(lineOf 'start 1 repeat: waits')" ] && echo yes)" yes
is "stop hold: after the repeat stop, before the next vap" "$([ "$(lineOf 'start 1 repeat: hostapd down, held')" -lt "$(lineOf 'start 2 first: waits')" ] && echo yes)" yes
scen
is "no stop hold: no hold lines" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)$(grep -c 'held' "$out")" 00
hasnot "no stop hold: not said" "hold after each hostapd stop"
scen
is "stop hold 0: no sleep of 0" "$(CYWFM_STOPHOLD=0 run ap -y -S wpa -W wpa2 -X starts -n 1)$(nsleep 0)" 00
scen
is "stop hold not a number: usage" "$(CYWFM_STOPHOLD=soon run ap -y -S wpa -W wpa2 -X starts -n 1)" 64
# The dead-man: -t 300 + 900 + 2 stops * 3 tries * 7 s.
scen
is "dead-man with a hold: passes" "$(CYWFM_STOPHOLD=7 run ap -y -S wpa -W wpa2 -X starts -n 3 -g h1)" 0
called "dead-man counts the hold" "sh -c sleep 1242;"
scen
is "dead-man without a hold: unchanged" "$(run ap -y -S wpa -W wpa2 -X starts -n 3 -g h2)" 0
called "dead-man without hold" "sh -c sleep 1200;"
scen
is "dead-man, hold, -G: -G wins" "$(CYWFM_STOPHOLD=7 run ap -y -S wpa -W wpa2 -X starts -n 3 -g h3 -G 500)" 0
called "dead-man -G" "sh -c sleep 500;"
reset
is "hold ignored outside starts: dead-man unchanged" "$(CYWFM_STOPHOLD=7 run ap -y -t 10 -g h4)" 0
called "dead-man outside starts" "sh -c sleep 910;"

# 5. The hostapd log is one run's: truncated, named by the tag.
reset; echo "old run line" > "$WORK/cywfm-hostap-hostapd.log"
is "-D: passes" "$(run ap -y -t 10 -S wpa -W wpa2 -D)" 0
is "-D: log truncated at the start" "$(wc -c < "$WORK/cywfm-hostap-hostapd.log" | tr -d ' ')" 0
called "-D: hostapd writes to it" "-f $WORK/cywfm-hostap-hostapd.log"
reset; echo "old run line" > "$WORK/cywfm-hostap-hostapd.log"; echo "tag leftover" > "$WORK/cywfm-hostap-h5-hostapd.log"
is "-D with a tag: passes" "$(run ap -y -t 10 -S wpa -W wpa2 -D -g h5)" 0
called "-D with a tag: named by the tag" "-f $WORK/cywfm-hostap-h5-hostapd.log"
is "-D with a tag: that log truncated" "$(wc -c < "$WORK/cywfm-hostap-h5-hostapd.log" | tr -d ' ')" 0
is "-D with a tag: the untagged log left alone" "$(cat "$WORK/cywfm-hostap-hostapd.log")" "old run line"
has "-D: the log is named in the output" "hostapd log: $WORK/cywfm-hostap-h5-hostapd.log (this run only)"
reset; echo "old run line" > "$WORK/cywfm-hostap-hostapd.log"
is "no -D: log not touched" "$(run ap -y -t 10 -S wpa -W wpa2)$(cat "$WORK/cywfm-hostap-hostapd.log")" "0old run line"

# 6. -P: the least share of pings that must be answered (default 100).
resetSta; echo '20 packets transmitted, 17 packets received, 15.0% packet loss' > "$S/ping"
is "17 of 20, default: fails" "$(run sta -y)" 1
has "17 of 20: counts printed" "join 1: pings 17 of 20"
has "17 of 20, default: said" "FAIL: join 1: pings lost: 17 of 20 answered, 100 % needed"
resetSta; echo '20 packets transmitted, 17 packets received, 15.0% packet loss' > "$S/ping"
is "17 of 20, -P 80: passes" "$(run sta -y -P 80)" 0
has "17 of 20, -P 80: counts printed" "join 1: pings 17 of 20"
hasnot "17 of 20, -P 80: no failure" "FAIL"
resetSta; echo '20 packets transmitted, 17 packets received, 15.0% packet loss' > "$S/ping"
is "17 of 20, -P 85: passes at the edge" "$(run sta -y -P 85)" 0
resetSta; echo '20 packets transmitted, 17 packets received, 15.0% packet loss' > "$S/ping"
is "17 of 20, -P 90: fails" "$(run sta -y -P 90)" 1
has "17 of 20, -P 90: said" "FAIL: join 1: pings lost: 17 of 20 answered, 90 % needed"
resetSta
is "20 of 20, default: passes" "$(run sta -y -j 2)" 0
has "20 of 20: counts printed" "join 2: pings 20 of 20"
resetSta; echo 'ping: sendto: No route to host' > "$S/ping"
is "no summary: fails" "$(run sta -y -P 50)" 1
has "no summary: said" "FAIL: join 1: no ping summary"
reset; echo '5 packets transmitted, 0 packets received, 100.0% packet loss' > "$S/ping"
is "ap, 0 of 5, -P 80: fails" "$(run ap -y -t 60 -P 80)" 1
has "ap, 0 of 5: counts printed" "ping from the access point: pings 0 of 5"
has "ap, 0 of 5: said" "FAIL: ping from the access point: pings lost: 0 of 5 answered, 80 % needed"
reset; echo '5 packets transmitted, 4 packets received, 20.0% packet loss' > "$S/ping"
is "ap, 4 of 5, -P 80: passes" "$(run ap -y -t 60 -P 80)" 0
scen; echo '300 packets transmitted, 246 packets received, 18.0% packet loss' > "$S/ping"
is "ping300, -P 80: the same threshold" "$(run ap -y -X ping300 -t 60 -P 80)" 0
scen; echo '300 packets transmitted, 246 packets received, 18.0% packet loss' > "$S/ping"
is "ping300, default: fails as before" "$(run ap -y -X ping300 -t 60)" 1
has "ping300, default: said as before" "FAIL: ap-to-sta: ping loss 18.0% (limit 0%)"
scen; echo '300 packets transmitted, 246 packets received, 18.0% packet loss' > "$S/ping"
is "ping300, CYWFM_LOSS_PCT still wins" "$(CYWFM_LOSS_PCT=20 run ap -y -X ping300 -t 60)" 0
reset
is "-P 101: usage" "$(run sta -P 101)" 64
is "-P x: usage" "$(run sta -P x)" 64
is "-P empty: usage" "$(run sta -P '')" 64

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
