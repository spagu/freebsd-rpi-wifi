#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/hostap-test.sh and tools/hostap-roles.sh (the plain roles,
# the module and wlan0 handling, the refusals).  The scenarios, the guard
# and the lessons are in tests/test_hostap_scen.sh; both use the stub
# commands of tests/hostap_stubs.sh.
#
#   sh tests/test_hostap_test.sh

set -u
. "$(dirname "$0")/hostap_stubs.sh"

# 1. Access point, open network: reads, a station, the restore.
reset
is "ap open: passes" "$(run ap -y -t 60 -s cywfm-test)" 0
has "header" "hostap-test ap on FreeBSD 15.1-RELEASE-p7 arm64, security open"
has "wlan0 removed" "wlan0 removed"
called "vap in hostap mode" "ifconfig wlan0 create wlandev cywfm0 wlanmode hostap"
called "BSS with ssid and channel" "ifconfig wlan0 ssid cywfm-test channel 6 up"
called "address" "ifconfig wlan0 inet 192.0.2.1/24"
has "running" "vap running after 0 s"
called "defaults at load" "fw_get apsta"
called "command beside the variable" "fw_get 133"
has "GET_AP read" "fw_get GET_AP (at load): cmd 117: 4 bytes, word 0x1"
called "assoclist with capacity 80" "fw_get 159/484+50000000"
called "sta_info with the address" "fw_get sta_info+021122334455"
has "sta_info rows, address masked" "sta_info +010: xx xx xx xx xx xx 00 00 01 00"
has "station counted" "stations: 1 (were 0)"
has "event line passed on" "event association indication: status 0, reason 0, address xx:xx:xx:xx:xx:xx"
called "group key ping" "ping -c 5 -i 0.5 -q 192.0.2.2"
has "counters" "counters: tx 0 rx 0, drops none, flow stops 0"
called "BSS down" "ifconfig wlan0 down"
called "restore from rc.conf" "service netif start wlan0"
has "end line" "end: passed"
called "devd stopped" "service devd stop"
called "devd started again" "service devd start"
has "devd said" "devd stopped for the run"
hasnot "no station address" "02:11:22"
hasnot "no address in the answer text" "d8:3a:dd"
hasnot "no home network name" "My Home Net"
is "sta_info rows only after the join" "$(grep -c 'sta_info +000' "$out")" 1
is "log written" "$(grep -c 'stations: 1' "$WORK/cywfm-hostap-ap.log")" 1

# 2. The module: replaced, restored, kept.
reset
is "ap -m: passes" "$(run ap -y -t 10 -m /boot/t46/cywfm.ko)" 0
is "ap -m: unload, load, unload, load by name" "$(grep -E '^(unload|kldload)' "$S/calls" | tr '\n' ';')" "unload;kldload /boot/t46/cywfm.ko;unload;kldload cywfm;"
reset
is "ap -m -k: passes" "$(run ap -y -t 10 -m /boot/t46/cywfm.ko -k)" 0
is "ap -k: module kept" "$(grep -E '^(unload|kldload)' "$S/calls" | tr '\n' ';')" "unload;kldload /boot/t46/cywfm.ko;"
reset; touch "$S/noload"
is "failing load: fails" "$(run ap -y -m /x.ko)" 1
has "failing load: said" "FAIL: kldload /x.ko"
called "failing load: wlan0 back" "service netif start wlan0"
is "failing load: booted module back" "$(grep -E '^(unload|kldload)' "$S/calls" | tr '\n' ';')" "unload;kldload /x.ko;kldload cywfm;kldload cywfm;"
reset; echo 3 > "$S/nonode"
is "drop counter: still passes" "$(run ap -y -t 10)" 0
has "drop counter: named" "drops rx_drop.no_node: 3, flow stops"

# A full kernel log is a ring: a short one keeps the line count constant.
reset; echo 4 > "$S/ring"
is "ap, ring log: passes" "$(CYWFM_SYSLOG=$WORK/no-syslog run ap -y -t 60)" 0
has "ring log: event line passed on" "event association indication: status 0, reason 0, address xx:xx:xx:xx:xx:xx"
has "ring log: sta_info rows" "sta_info +010: xx xx xx xx xx xx 00 00 01 00"
is "ring log: no replay of old lines" "$(grep -c 'booted on' "$out")" 0

# 3. WEP and WPA2 on the access point.
reset
is "ap wep: passes" "$(run ap -y -t 10 -S wep -f "$WORK/wep.key" -A shared -C 11)" 0
called "wep settings" "ssid cywfm-test channel 11 authmode shared wepmode on wepkey 1:0x0123456789 weptxkey 1 up"
hasnot "wep key not printed" "0123456789"
reset; echo "no carrier" > "$S/status_up"
is "ap wpa: passes" "$(run ap -y -t 10 -S wpa -f "$WORK/wpa.conf" -D -x 4)" 0
called "hostapd with debug" "hostapd -B -P $WORK/cywfm-hostap-hostapd.pid -d -t -f $WORK/cywfm-hostap-hostapd.log $WORK/wpa.conf"
called "ev_dump" "hw.cywfm.ev_dump=4"
called "channel set before hostapd" "ifconfig wlan0 channel 6"
called "wlan_xauth loaded for hostapd" "kldload wlan_xauth"
has "wlan_xauth said" "wlan_xauth loaded for hostapd"
called "wlan_xauth unloaded again" "unload wlan_xauth"
reset; touch "$S/xauth"; echo "no carrier" > "$S/status_up"
is "ap wpa, wlan_xauth already there: passes" "$(run ap -y -t 10 -S wpa -f "$WORK/wpa.conf")" 0
is "ap wpa, wlan_xauth already there: left alone" "$(grep -c wlan_xauth "$S/calls")" 0
reset
is "ap open: no wlan_xauth" "$(run ap -y -t 10)$(grep -c wlan_xauth "$S/calls")" 00
is "evdump file" "$(test -f "$WORK/cywfm-hostap-evdump.txt" && echo yes)" yes

# 4. Access point failures.
reset; echo "no carrier" > "$S/status_up"
is "vap not running: fails" "$(run ap -y -t 10)" 1
has "not running: said" "FAIL: vap not running after 20 s"
reset; echo "117" > "$S/refuse"
is "refused read: passes" "$(run ap -y -t 10)" 0
has "refused read: said" "fw_get GET_AP (at load): refused by the module"
reset
is "no -y with wlan0: stops" "$(run ap)" 1
has "no -y: says why" "run from the serial console with -y"
is "no -y: nothing changed" "$(grep -v '^ifconfig wlan0$' "$S/calls")" ""
reset; echo chipid > "$S/stage"
is "wrong stage: fails" "$(run ap -y)" 1
reset; echo '5 packets transmitted, 0 packets received, 100.0% packet loss' > "$S/ping"
is "ap ping lost: fails" "$(run ap -y -t 60)" 1
has "ap ping lost: said" "FAIL: ping from the access point"

# 5. Client: scan, joins, pings, leave.
resetSta
is "sta open: passes" "$(run sta -y -j 2 -c GB)" 0
called "station wlan0 with country" "ifconfig wlan0 create wlandev cywfm0 country GB"
has "scan row" "scan: test network: channel 6, rate 54M, signal:noise -40:-92, beacon interval 100, caps E, elements WME"
called "join" "ifconfig wlan0 ssid cywfm-test up"
called "static address" "ifconfig wlan0 inet 192.0.2.2/24"
called "ping the access point" "ping -c 20 -i 0.2 -q 192.0.2.1"
has "join 2" "join 2: left"
has "pings" "join 1: ping 20 to <ap>: 20 packets transmitted, 20 packets received, 0.0% packet loss"
hasnot "other networks out" "Secret Home"
hasnot "no access point address" "02:aa:bb"
resetSta
is "sta wpa dhcp: passes" "$(run sta -y -S wpa -f "$WORK/wpa.conf" -d -D)" 0
called "wpa_supplicant, log on its output" "wpa_supplicant -i wlan0 -c $WORK/wpa.conf -P $WORK/cywfm-hostap-wpa.pid -dd -t"
has "wpa state" "wpa_state=COMPLETED key_mgmt=WPA2-PSK pairwise_cipher=CCMP"
has "lease" "join 1: lease after 0 s"
called "address removed" "ifconfig wlan0 inet 198.51.100.7 -alias"
hasnot "lease address masked" "198.51.100.7"
has "mismatch count" "element mismatch: 1"
resetSta
is "sta wep: passes" "$(run sta -y -S wep -f "$WORK/wep.key")" 0
called "sta wep settings" "ifconfig wlan0 ssid cywfm-test authmode open wepmode on wepkey 1:0x0123456789 weptxkey 1 up"
resetSta; sed -i.bak '/cywfm-test/d' "$S/scan"
is "network missing: fails" "$(run sta -y)" 1
has "network missing: said" "FAIL: test network not in the scan after 20 s"
has "network missing: joins still run" "join 1: left"
resetSta; echo "no carrier" > "$S/status_up"
is "no association: fails" "$(run sta -y)" 1
has "no association: said" "FAIL: join 1: not associated after 30 s"
resetSta; echo '20 packets transmitted, 15 packets received, 25.0% packet loss' > "$S/ping"
is "sta pings lost: fails" "$(run sta -y)" 1

# 6. Refusals.
reset; echo 1001 > "$S/uid"
is "not root" "$(run ap)" 77
is "no role" "$(run)" 64
is "unknown role" "$(run mesh)" 64
is "unknown option" "$(run ap -z)" 64
is "stray argument" "$(run sta stray)" 64
is "wpa without file" "$(run ap -S wpa)" 64
is "bad security" "$(run ap -S tkip)" 64
is "bad authmode" "$(run ap -A auto)" 64

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
