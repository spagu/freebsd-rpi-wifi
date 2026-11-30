#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the scenarios of tools/hostap-test.sh (-X kick, starts, vapcycle,
# ping300, scan), the variants (-W), the run tag with its dead-man, and
# the `home' role, with the stub commands of tests/hostap_stubs.sh.  Each
# lesson of "Access point runs with the test kit" in docs/development.md
# has a case that fails without it; they are marked "lesson".
#
#   sh tests/test_hostap_scen.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

PSK=hunter2-pass-9
cnt() { grep -c -- "$1" "$S/calls"; }
scen() { reset; touch "$S/scen"; }
export CYWFM_PSK=$PSK

# 1. Removals: both ways, the line and its status, ap_kicks against lines.
scen; touch "$S/extrakick"
is "kick wpa: passes" "$(run ap -y -S wpa -W wpa2 -X kick -n 4 -t 60)" 0
called "kick by ifconfig" "ifconfig wlan0 mac:kick 02:11:22:33:44:55"
called "kick by hostapd_cli" "hostapd_cli -i wlan0 deauthenticate 02:11:22:33:44:55"
has "odd kick is ifconfig" "kick 1: mac:kick"
has "even kick is hostapd_cli" "kick 2: hostapd_cli"
has "removal line with its status" "kick 2: cywfm: ap: station removed (command 201, reason 5): firmware status 0, errno 0"
has "return time" "kick 1: station back after 1 s"
has "lesson ap_kicks: hostapd's own removal counted, not a failure" "kick: 4 issued, 5 removal lines, ap_kicks +5"
hasnot "lesson ap_kicks: no mismatch" "does not match"
scen; touch "$S/ghost"
is "kick, ap_kicks without a line: fails" "$(run ap -y -t 60 -X kick -n 2)" 1
has "kick, ap_kicks without a line: said" "FAIL: ap_kicks +4 does not match 2 removal lines"
scen; echo -14 > "$S/rmstatus"
is "kick, status -14: fails" "$(run ap -y -t 60 -X kick -n 1)" 1
has "kick, status -14: said" "FAIL: kick 1: removal status -14"
scen; : > "$S/gone"; echo 200 > "$S/goneFor"
is "kick, station never back: fails" "$(run ap -y -t 60 -X kick -n 1)" 1
has "kick, station never back: said" "FAIL: kick 1: station not back after 90 s"
scen; echo 6 > "$S/ring"
is "lesson offset: kicks in a full ring log (dmesg fallback)" "$(CYWFM_SYSLOG=$WORK/no-syslog run ap -y -t 60 -X kick -n 3)" 0
has "lesson offset: three removal lines in a ring of six lines" "kick: 3 issued, 3 removal lines, ap_kicks +3"
is "lesson offset: no dmesg | tail or line count in the tools" "$(cat "$REPO"/tools/hostap-*.sh | grep -v '^[[:space:]]*#' | grep -cE 'dmesg *\| *(tail|wc)')" 0

# 2. Starts: ap_bss_failed before and after, wait and refusal lines.
scen
is "starts: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 2)" 0
is "starts: four hostapd starts" "$(cnt '^hostapd ')" 4
has "starts: counted by start" "start 1 first: waits +0, refused +0, started +1, ap_bss_failed 0 -> 0"
has "starts: summary" "starts: first 2 of 2, repeat 2 of 2, ap_bss_failed 0 -> 0"
is "lesson channel: set before every hostapd, after every create" "$(awk '/ifconfig wlan0 create/ { c = 0 } /ifconfig wlan0 channel/ { c = 1 } /^hostapd / && !c { bad++ } END { print bad + 0 }' "$S/calls")" 0
called "lesson xauth: loaded for hostapd" "kldload wlan_xauth"
called "lesson xauth: unloaded at the end" "unload wlan_xauth"
scen; touch "$S/waitline"
is "starts with a wait line: passes" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 0
has "wait line counted" "start 1 first: waits +1, refused +0, started +1"
scen; touch "$S/failrise"
is "starts, ap_bss_failed rises: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "starts, ap_bss_failed rises: said" "FAIL: start 1 first: ap_bss_failed rose by 1 at a start that took"
scen; touch "$S/refusestart"
is "starts, refused: fails" "$(run ap -y -S wpa -W wpa2 -X starts -n 1)" 1
has "starts, refused: said" "FAIL: start 1 first: BSS not started"
has "refusal line shown" "BSS start refused before any command: stub"
scen; touch "$S/refusestart"
is "mixedrefused, refused: passes" "$(run ap -y -W mixedrefused -X starts -n 1)" 0
has "mixedrefused: counted as expected" "starts: first 1 of 1, repeat 1 of 1"
scen
is "mixedrefused, started: fails" "$(run ap -y -W mixedrefused -X starts -n 1)" 1
has "mixedrefused, started: said" "FAIL: start 1 first: not refused"
scen
is "mixedtt with a hold: passes" "$(run ap -y -W mixedtt -X starts -n 1 -t 30)" 0
is "mixedtt file: both elements TKIP" "$(grep -E '^(wpa|wpa_pairwise|rsn_pairwise)=' "$S/conf.last" | tr '\n' ' ')" "wpa=3 wpa_pairwise=TKIP rsn_pairwise=TKIP "

# 3. Hidden SSID and vap re-create with a client.
scen
is "vapcycle open, hidden: passes" "$(run ap -y -H -X vapcycle -n 2 -t 60)" 0
is "lesson hidessid: after the start and after each create" "$(cnt 'ifconfig wlan0 hidessid')" 3
is "lesson hidessid: before the BSS start of a re-create" "$(awk '/ifconfig wlan0 create/ { n++; h = 0 } /hidessid/ { h = 1 } /ssid cywfm-test channel/ && n > 1 && !h { bad++ } END { print bad + 0 }' "$S/calls")" 0
has "vapcycle: station back" "vapcycle: station back 2 of 2"
has "hidden: flag lines" "hidessid set, 1 flag lines"
scen
is "vapcycle wpa, hidden: passes" "$(run ap -y -H -S wpa -W wpa2 -X vapcycle -n 2 -t 60)" 0
is "vapcycle wpa: hidessid before each hostapd of a re-create" "$(awk '/ifconfig wlan0 create/ { n++; h = 0 } /hidessid/ { h = 1 } /^hostapd / && n > 1 && !h { bad++ } END { print bad + 0 }' "$S/calls")" 0
is "vapcycle wpa: channel before every hostapd" "$(awk '/ifconfig wlan0 create/ { c = 0 } /ifconfig wlan0 channel/ { c = 1 } /^hostapd / && !c { bad++ } END { print bad + 0 }' "$S/calls")" 0
scen; printf '%s\n' interface=wlan0 ssid=x ignore_broadcast_ssid=1 > "$WORK/hid.conf"
is "hidden with ignore_broadcast_ssid in the file: passes" "$(run ap -y -H -S wpa -f "$WORK/hid.conf" -X vapcycle -n 1 -t 60)" 0
has "lesson hidessid: the file's setting is called useless" "ignore_broadcast_ssid does nothing with driver=bsd"

# 4. 300 pings: counters, the firmware's entry, tcpdump, both roles.
scen; echo 17 > "$S/fw.tx"; echo 0 > "$S/fw.fail"; echo 16 > "$S/fw.rx"; echo 171 > "$S/fwfailstep"
is "ping300 ap: passes" "$(run ap -y -X ping300 -t 60)" 0
called "ping 300 at 0.2 s" "ping -c 300 -i 0.2 -q 192.0.2.2"
has "firmware entry before" "fw station entry before ap-to-sta: version 4, tx_pkts 17, tx_failures 0, rx_ucast_pkts 16"
has "firmware entry after" "fw station entry after ap-to-sta: version 4, tx_pkts 317, tx_failures 171, rx_ucast_pkts 266"
has "firmware entry change" "fw station entry ap-to-sta: tx_pkts +300, tx_failures +171, rx_ucast_pkts +250"
has "tcpdump counts" "ap-to-sta: tcpdump saw 3 requests, 2 replies"
has "driver counters" "counters before ap-to-sta: tx 0 rx 0, queue_full 0, flow stops 0, fw errors 0, ap_kicks 0"
called "go to the client" "nc -N -w 5 192.0.2.2 5099"
has "client done" "client finished after 0 s"
called "sta_info of the station" "fw_get sta_info+021122334455"
scen; echo 17 > "$S/fw.tx"; echo 0 > "$S/fw.fail"; echo 16 > "$S/fw.rx"; echo 0 > "$S/fwfailstep"
echo associated > "$S/status_up"
is "ping300 sta: passes" "$(run sta -y -X ping300 -n 300)" 0
has "client got go" "go after 0 s"
called "sta_info of the access point" "fw_get sta_info+34e1a9000001"
has "client phase" "fw station entry sta-to-ap: tx_pkts +300, tx_failures +0, rx_ucast_pkts +250"
called "done to the access point" "nc -N -w 5 192.0.2.1 5098"
scen; echo '300 packets transmitted, 246 packets received, 18.0% packet loss' > "$S/ping"
is "ping300 with loss: fails" "$(run ap -y -X ping300 -t 60)" 1
has "ping300 with loss: said" "FAIL: ap-to-sta: ping loss 18.0% (limit 0%)"
scen; echo '300 packets transmitted, 246 packets received, 18.0% packet loss' > "$S/ping"
is "ping300 with a loss limit: passes" "$(CYWFM_LOSS_PCT=20 run ap -y -X ping300 -t 60)" 0
scen; echo 17 > "$S/fw.tx"; echo 0 > "$S/fw.fail"; echo 16 > "$S/fw.rx"; echo 0 > "$S/fwfailstep"
is "ping300 -n 50: passes" "$(run ap -y -X ping300 -n 50 -t 60)" 0
called "ping 50" "ping -c 50 -i 0.2 -q 192.0.2.2"

# 5. Scans counted by the module's counter.
reset; echo associated > "$S/status_up"
is "scan x3: passes" "$(run sta -y -X scan -n 3 -j 0)" 0
has "lesson scans: counted by the counter" "scan 1: scans +1 (after 0 s), networks 2, rows of the test network 1"
has "lesson scans: all three" "scan 3: scans +1"
has "scans: seen" "scans: test network in 3 of 3"
hasnot "lesson scans: no 'ended' line was needed" "ended"
reset; touch "$S/noscan"
is "scan, counter does not move: fails" "$(run sta -y -X scan -n 1 -j 0)" 1
has "scan, counter does not move: said" "FAIL: scan 1: the scans counter did not move"
resetSta; touch "$S/noscan"
is "plain join, counter does not move: fails" "$(run sta -y)" 1
has "plain join: said" "FAIL: no scan started: the scans counter did not move"
resetSta
is "plain join: scans counted" "$(run sta -y)$(grep -c 'scans +1)' "$out")" 01
reset; sed -i.bak '/cywfm-test/d' "$S/scan"; echo associated > "$S/status_up"
is "scan, network missing: fails" "$(run sta -y -X scan -n 2 -j 0)" 1
has "scan, network missing: said" "FAIL: test network in none of 2 scans"

# 6. devd: stopped for a static address, left alone for a DHCP run.
resetSta
is "sta -d: passes" "$(run sta -y -d)" 0
is "lesson devd: not stopped for a DHCP run" "$(cnt 'service devd stop')" 0
has "lesson devd: said" "devd left running: this run takes a DHCP lease"
resetSta
is "sta static: passes" "$(run sta -y)" 0
is "devd stopped for a static run" "$(cnt 'service devd stop')" 1

# 7. Tag and dead-man.
reset
is "tag: passes" "$(run ap -y -t 10 -g t1)" 0
called "dead-man is a daemon" "daemon -f -P $WORK/cywfm-hostap-t1.sup -p $WORK/cywfm-hostap-t1.dead sh -c sleep 910;"
called "dead-man puts the board home" "hostap-test.sh home -c GB"
# Nothing of the guard is left: the shell, its sleep and the supervisor.
alive() { kill -0 "$(cat "$1" 2>/dev/null)" 2>/dev/null && echo alive || echo gone; }
is "lesson dead-man: shell killed at a clean end" "$(kill -0 "$(cat "$S/daemon.pid")" 2>/dev/null && echo alive || echo gone)" gone
is "lesson dead-man: its sleep killed" "$(alive "$S/kid")" gone
is "lesson dead-man: supervisor killed" "$(alive "$S/sup.daemon")" gone
called "dead-man: children signalled before the shell" "pkill -P $(cat "$S/daemon.pid")"
is "supervisor file removed" "$(test -e "$WORK/cywfm-hostap-t1.sup" && echo there || echo gone)" gone
is "dead file removed" "$(test -e "$WORK/cywfm-hostap-t1.dead" && echo there || echo gone)" gone
is "done file written" "$(test -e "$WORK/cywfm-hostap-t1.done" && echo there)" there
is "progress line" "$(grep -c ' t1 ap finished' "$WORK/cywfm-hostap-progress.txt")" 1
reset
is "lesson tag: reused tag refused" "$(run ap -y -t 10 -g t1)" 1
has "lesson tag: said" "tag t1 was used"
is "lesson tag: nothing touched" "$(cat "$S/calls")" ""
# A dead-man that fires: its command runs the restore and spends the tag.
reset
is "fired dead-man: run for it" "$(run ap -y -t 10 -g t8)" 0
rm -f "$WORK/cywfm-hostap-t8.done"; : > "$S/calls"
PATH=$bin:$PATH sh -c "$(sed 's/^sh -c //' "$S/daemon.cmd" | sed "s/^sleep 910/sleep 1/")" > /dev/null 2>&1 || true
is "fired dead-man: the home role ran and passed" "$(grep -c "end: passed" "$WORK/cywfm-hostap-deadman.log")" 1
called "fired dead-man: restore ran" "service netif start wlan0"
is "fired dead-man: done file written" "$(test -e "$WORK/cywfm-hostap-t8.done" && echo there)" there
# A done file stops a dead-man that wakes after its sleep was killed.
reset
is "dead-man woken after the end: run for it" "$(run ap -y -t 10 -g t9)" 0
: > "$S/calls"
PATH=$bin:$PATH sh -c "$(sed 's/^sh -c //' "$S/daemon.cmd")" > /dev/null 2>&1 || true
is "dead-man woken after the end: does nothing" "$(cat "$S/calls")" ""
# Stale pid files: a live pid that is not the guard is left alone.
reset
PATH=${PATH#*:} sleep 60 & other=$!
echo $other > "$WORK/cywfm-hostap-ta.dead"; echo $other > "$WORK/cywfm-hostap-ta.sup"
. "$REPO/tools/hostap-guard.sh"
tag=ta; gDead=$WORK/cywfm-hostap-ta.dead; gDone=$WORK/cywfm-hostap-ta.done; gSup=$WORK/cywfm-hostap-ta.sup
pre=$WORK/cywfm-hostap; role=ap
PATH=$bin:$PATH guardEnd
is "stale pid files: the other process lives" "$(kill -0 $other 2>/dev/null && echo alive || echo gone)" alive
is "stale pid files: nothing signalled by pkill" "$(cnt 'pkill -P')" 0
kill $other 2>/dev/null
echo $other > "$WORK/cywfm-hostap-tb.dead"; echo $other > "$WORK/cywfm-hostap-tb.sup"
tag=tb; gDead=$WORK/cywfm-hostap-tb.dead; gDone=$WORK/cywfm-hostap-tb.done; gSup=$WORK/cywfm-hostap-tb.sup
wait $other 2>/dev/null
PATH=$bin:$PATH guardEnd
is "stale pid files, process gone: tag spent, no error" "$(test -e "$gDone" && echo there)" there
reset; touch "$WORK/cywfm-hostap-t2.dead"
is "lesson tag: dead-man file alone refuses" "$(run ap -y -t 10 -g t2)" 1
is "lesson tag: nothing touched, dead file" "$(cat "$S/calls")" ""
reset; touch "$WORK/cywfm-hostap-t3.done"
is "lesson tag: done file alone refuses" "$(run ap -y -t 10 -g t3)" 1
reset
is "dead-man limit: -G" "$(run ap -y -t 10 -g t4 -G 100)" 0
called "dead-man limit 100" "sh -c sleep 100;"
reset
is "tag with a failing run: ends clean, dead-man gone" "$(run ap -y -t 10 -g t5 -x 3 -S wep -f "$WORK/none" 2>/dev/null)" 64
is "usage error before any dead-man" "$(cnt daemon)" 0
reset
is "lesson watchdog: no timeout(1) in a run with scenario and tag" "$(run ap -y -X kick -n 2 -t 60 -g t6)$(cnt '^timeout ')" "00"
is "lesson watchdog: no timeout(1) in the tools" "$(cat "$REPO"/tools/hostap-*.sh | grep -v '^[[:space:]]*#' | grep -cE '(^|[;&|(] *)timeout +[0-9$]')" 0

# 8. Variants and secrets.
reset; touch "$S/leak"
is "lesson secrets: ap -W wpa2 passes" "$(run ap -y -t 10 -W wpa2 -D)" 0
called "hostapd with the written file" "$WORK/cywfm-hostap-ap-wpa2.conf"
is "lesson secrets: file mode 600" "$(cat "$S/hostapd.modes")" "-rw-------"
is "lesson secrets: passphrase in the file" "$(grep -c "^wpa_passphrase=$PSK\$" "$S/conf.last")" 1
is "variant file: ssid and channel" "$(grep -E '^(ssid|channel|hw_mode)=' "$S/conf.last" | tr '\n' ' ')" "ssid=cywfm-test hw_mode=g channel=6 "
is "lesson secrets: file removed at the end" "$(test -e "$WORK/cywfm-hostap-ap-wpa2.conf" && echo there || echo gone)" gone
hasnot "lesson secrets: not in the output" "$PSK"
is "lesson secrets: not in the log" "$(grep -c "$PSK" "$WORK/cywfm-hostap-ap.log")" 0
has "lesson secrets: masked where a line carried it" "cywfm: leak <psk>"
resetSta
is "sta -W wpa2bad passes" "$(run sta -y -W wpa2bad -D)" 0
is "wrong passphrase differs" "$(grep -c "psk=\"$PSK-wrong\"" "$S/conf.last")" 1
is "client file: proto" "$(grep -E '^\s*(proto|pairwise|group)=' "$S/conf.last" | tr -d '\t' | tr '\n' ' ')" "proto=RSN pairwise=CCMP group=CCMP "
is "lesson wpa_supplicant: no -f" "$(grep '^wpa_supplicant' "$S/calls" | grep -c ' -f ')" 0
resetSta
is "sta -W tkip: WPA TKIP" "$(run sta -y -W tkip)$(grep -E '^\s*(proto|pairwise)=' "$S/conf.last" | tr -d '\t' | tr '\n' ' ')" "0proto=WPA pairwise=TKIP "
resetSta
is "sta -W tkipbad: WPA TKIP, wrong passphrase" "$(run sta -y -W tkipbad)$(grep -c "psk=\"$PSK-wrong\"" "$S/conf.last")" "01"
is "no passphrase: usage" "$(CYWFM_PSK= run ap -y -W wpa2)" 64
is "short passphrase: usage" "$(CYWFM_PSK=short run ap -y -W wpa2)" 64
is "unknown variant: usage" "$(run ap -y -W nothing)" 64
is "-W with -f: usage" "$(run ap -y -W wpa2 -f "$WORK/wpa.conf")" 64

# 9. The way home.
reset; touch "$S/devdoff"; touch "$S/xauth"
is "home: passes" "$(CYWFM_XAUTH_OFF=1 run home -m /boot/modules/cywfm.ko)" 0
is "home: module swapped" "$(grep -E '^(unload|kldload)' "$S/calls" | tr '\n' ';')" "unload;kldload /boot/modules/cywfm.ko;unload wlan_xauth;"
called "home: devd started" "service devd start"
called "home: netif" "service netif start wlan0"
has "home: back" "restore: home network back, try 1"
hasnot "lesson secrets: the home network name is not logged" "Secret Home"
is "lesson secrets: not in the home log" "$(grep -c 'Secret Home' "$WORK/cywfm-hostap-home.log")" 0
reset; touch "$S/nohome"; echo "no carrier" > "$S/status"
is "home, never associated: fails after 4 tries" "$(run home)" 1
is "home: four tries" "$(cnt 'service netif start wlan0')" 4
has "home: said" "FAIL: home network not back"
reset; touch "$S/nohome"
is "ap run, home never back: fails" "$(run ap -y -t 10 -g t7)" 1
has "ap run: said" "FAIL: wlan0 not back on its network"
is "lesson dead-man: kept when the board is not home" "$(test -e "$WORK/cywfm-hostap-t7.dead" && echo there)" there

# 10. Refusals.
reset
is "unknown scenario" "$(run ap -X nothing)" 64
is "scan on the access point" "$(run ap -X scan)" 64
is "kick on the client" "$(run sta -X kick)" 64
is "starts without wpa" "$(run ap -X starts)" 64
is "hide on the client" "$(run sta -H)" 64
is "count not a number" "$(run ap -X kick -n many)" 64
is "tag with a slash" "$(run ap -g a/b)" 64
is "limit not a number" "$(run ap -g t8 -G soon)" 64

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
