#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Access point test kit for cywfm (T46-T48), one role per board; the
# order of a session is in docs/hostap-test-plan.md.  Nothing in it has
# run on a board yet.
#
#   sh tools/hostap-test.sh ap  [options]   board that becomes the access point
#   sh tools/hostap-test.sh sta [options]   board that joins it as a client
#   sh tools/hostap-test.sh home [-m boot.ko]  put the board back on its
#                 home network (what the dead-man runs; also by hand)
#
#   -m module.ko  load this module first (a loaded cywfm is unloaded and,
#                 at the end, loaded again by name)
#   -k            keep the module of -m loaded at the end: the earlier
#                 wlan0 then comes back on it (station mode after AP mode)
#   -c country    country code for wlan0
#   -s ssid       network name (default cywfm-test)
#   -S security   open (default), wep or wpa
#   -f file       wpa: hostapd.conf (ap) or wpa_supplicant.conf (sta);
#                 wep: a file holding the key in hex (10 or 26 digits)
#   -A authmode   wep: open (default) or shared
#   -C channel    ap: channel (default 6); with wpa it is set before hostapd
#                 starts, hostapd does not set it
#   -a addr/len   address of wlan0 (ap 192.0.2.1/24, sta 192.0.2.2/24)
#   -p peer       address pinged (ap 192.0.2.2, sta 192.0.2.1)
#   -t seconds    ap: how long stations are watched (300); sta: hold (10)
#   -j joins      sta: joins and leaves in a row (default 1)
#   -d            sta: DHCP (address only) instead of the static address
#   -x frames     ap: hw.cywfm.ev_dump for that many event frames; the
#                 hex goes to /tmp/cywfm-hostap-evdump.txt, never printed
#   -D            hostapd -d or wpa_supplicant -dd into /tmp too (they name
#                 the network: keep them out of the repository); the hostapd
#                 log is of this run only: truncated at the start, and named
#                 /tmp/cywfm-hostap-<tag>-hostapd.log when -g gives a tag;
#                 -D -D: hostapd -dd, which logs "WPA IE in AssocReq"
#   -y            remove an existing wlan0: the board loses its Wi-Fi link,
#                 so run from the serial console
#   -X scenario   a counted exercise instead of the watch (ap: kick, starts,
#                 vapcycle, ping300; sta: scan, ping300), -n its repeats
#                 (kick 10, starts 5, vapcycle 3, scan 3, ping300 300 pings)
#   -H            ap: hide the SSID with `ifconfig wlan0 hidessid' (hostapd's
#                 ignore_broadcast_ssid does nothing with driver=bsd)
#   -N            ap, with -X vapcycle: no client station; a cycle counts
#                 when the BSS started, no station line is printed
#   -W variant    write the hostapd (ap) or wpa_supplicant (sta) file of a
#                 named variant into the run's files; the passphrase is
#                 CYWFM_PSK, never printed (hostap-conf.sh lists the names)
#   -w seconds    ap: keep the BSS up that long after the scenario (or the
#                 watch), with the dead-man counting it; not with starts
#   -g tag        run tag: refused when its dead-man or done file exists; a
#                 dead-man puts the board back after -G seconds (default
#                 -t + 900) unless the run ended
#   -P percent    least share of the pings that must be answered (default
#                 100: any lost ping fails); "pings N of M" is always printed
#
# Defaults from the environment: CYWFM_TMP, CYWFM_COUNTRY (GB), CYWFM_SSID,
# CYWFM_PSK, CYWFM_PING_INT (0.2), CYWFM_LOSS_PCT (100 - -P), CYWFM_START_WAIT
# (30, 60 with debug), CYWFM_STOPHOLD (starts: seconds hostapd stays down
# after each stop, 0; the dead-man counts it), CYWFM_SUP_WAIT (20: seconds
# a stopped supplicant may take to leave), CYWFM_CTRL_DIR (its control
# socket directory, else from the -f file), CYWFM_SCAN_WAIT (6),
# CYWFM_XAUTH_OFF (home: unload wlan_xauth).
#
# The files of a run are /tmp/cywfm-hostap-* (CYWFM_TMP names another
# directory).  Every line printed goes to /tmp/cywfm-hostap-<role>.log too,
# masked: no network name, MAC address or IPv4 address other than the test's
# own (shown as <ap> and <sta>).  Keys and passphrases stay in the -f files.
# At the end the script stops what it started, destroys its wlan0, restores
# the module and brings an earlier wlan0 back with `service netif start
# wlan0' (up to 4 tries until it is associated with an address).  Exit
# status: 0, or 1 with FAIL lines.

set -u

HERE=$(cd "$(dirname "$0")" && pwd)
usage() {
	echo "usage: $0 ap|sta|home [-m module [-k]] [-c country] [-s ssid] [-S open|wep|wpa] [-f file | -W variant] [-A open|shared] [-C channel] [-a addr/len] [-p peer] [-t s] [-j n] [-d] [-x n] [-D [-D]] [-y] [-X scenario [-n n]] [-H] [-N] [-w s] [-P pct] [-g tag [-G s]]" >&2
	[ -z "${kfile:-}" ] || rm -f "$kfile"
	exit 64
}

role=${1:-}
case $role in ap|sta|home) shift ;; *) usage ;; esac
module=; keep=0; country=${CYWFM_COUNTRY:-GB}; ssid=${CYWFM_SSID:-cywfm-test}
sec=open; file=; auth=open; chan=6; addr=; peer=; secs=; joins=1; dhcp=0
evdump=0; debug=0; yes=0; noSta=0; scen=; count=; hide=0; variant=; tag=; limit=; hold=0
genConf=; pingMin=100; stopHold=${CYWFM_STOPHOLD:-0}
while getopts "m:kc:s:S:f:A:C:a:p:t:j:dx:DyX:n:HNW:g:G:w:P:" opt; do
	case $opt in
	m) module=$OPTARG ;; k) keep=1 ;; c) country=$OPTARG ;;
	s) ssid=$OPTARG ;; S) sec=$OPTARG ;; f) file=$OPTARG ;;
	A) auth=$OPTARG ;; C) chan=$OPTARG ;; a) addr=$OPTARG ;;
	p) peer=$OPTARG ;; t) secs=$OPTARG ;; j) joins=$OPTARG ;;
	d) dhcp=1 ;; x) evdump=$OPTARG ;; D) debug=$((debug + 1)) ;; y) yes=1 ;;
	X) scen=$OPTARG ;; n) count=$OPTARG ;; H) hide=1 ;; N) noSta=1 ;;
	W) variant=$OPTARG ;; g) tag=$OPTARG ;; G) limit=$OPTARG ;;
	w) hold=$OPTARG ;; P) pingMin=$OPTARG ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || usage
case $role:$scen in
ap:|sta:|home:|ap:kick|ap:starts|ap:vapcycle|ap:ping300|sta:ping300|sta:scan) ;;
*) usage ;;
esac
case $sec in open) ;; wep|wpa) [ -r "$file" ] || [ -n "$variant" ] || usage ;; *) usage ;; esac
case $auth in open|shared) ;; *) usage ;; esac
[ "$scen" != starts ] || [ "$sec" = wpa ] || [ -n "$variant" ] || usage
case $count$limit$hold$stopHold in *[!0-9]*) usage ;; esac
case $pingMin in ""|*[!0-9]*) usage ;; esac
[ "$pingMin" -le 100 ] || usage
[ "$hold" -eq 0 ] || { [ "$role" = ap ] && [ "$scen" != starts ]; } || usage
case $tag in *[!0-9A-Za-z._-]*) usage ;; esac
[ "$hide" -eq 0 ] || [ "$role" = ap ] || usage
[ "$noSta" -eq 0 ] || [ "$scen" = vapcycle ] || usage
tSet=0; [ -z "$secs" ] || tSet=1
if [ "$role" = ap ]; then
	addr=${addr:-192.0.2.1/24}; peer=${peer:-192.0.2.2}; secs=${secs:-300}
	apIp=${addr%/*}; staIp=$peer
else
	addr=${addr:-192.0.2.2/24}; peer=${peer:-192.0.2.1}; secs=${secs:-10}
	apIp=$peer; staIp=${addr%/*}
fi
[ "$(id -u)" -eq 0 ] || { echo "$0: run as root" >&2; exit 77; }

pre=${CYWFM_TMP:-/tmp}/cywfm-hostap	# files of the run
log=$pre-$role.log
hostapdLog=$pre${tag:+-$tag}-hostapd.log	# -D: the hostapd output of this run
kfile=$(mktemp) || exit 1
reEsc() { printf '%s' "$1" | sed 's/[][\/.^$*+?(){}|]/\\&/g'; }
ssidRe=$(reEsc "$ssid")
pskRe=$(reEsc "${CYWFM_PSK:-no passphrase set}")
dotRe() { printf '%s' "$1" | sed 's/\./\\./g'; }
apRe=$(dotRe "$apIp"); staRe=$(dotRe "$staIp")

mask() {	# network name, MAC and IPv4 addresses out
	sed -E -e "s/$ssidRe/<ssid>/g" -e "s/$pskRe/<psk>/g" \
	    -e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/xx:xx:xx:xx:xx:xx/g' \
	    -e "s/(^|[^0-9.])$apRe([^0-9.]|$)/\\1<ap>\\2/g" \
	    -e "s/(^|[^0-9.])$staRe([^0-9.]|$)/\\1<sta>\\2/g" \
	    -e 's/[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+/<ipv4>/g'
}
fails=0
say() { echo "$(date +%H:%M:%S) $*" | mask | tee -a "$log"; }
fail() { say "FAIL: $*"; fails=$((fails + 1)); }
get() { sysctl -n "hw.cywfm.$1" 2>/dev/null; }
getn() { gv=$(get "$1"); echo "${gv:-0}"; }	# a counter, 0 when the module has none

# State found, and what the run started (pid files), to be undone.
hadModule=0; hadWlan=0; swapped=0; loaded=0; made=0; xauth=0; devd=0; pidfiles=
stopPids() {
	for f in $pidfiles; do kill "$(cat "$f" 2>/dev/null)" 2>/dev/null; rm -f "$f"; done
	pidfiles=
}
restore() {
	trap - EXIT INT TERM
	stopPids
	[ "$made" -eq 0 ] || ifconfig wlan0 destroy 2>/dev/null
	if [ "$loaded" -eq 1 ] && [ "$keep" -eq 0 ]; then
		kldunload cywfm && say "restore: module unloaded"
		loaded=0
	fi
	if [ "$devd" -eq 1 ]; then
		service devd start > /dev/null 2>&1
		devd=0
	fi
	if [ "$xauth" -eq 1 ]; then
		kldunload wlan_xauth && say "restore: wlan_xauth unloaded"
		xauth=0
	fi
	if [ "$swapped" -eq 1 ] && [ "$loaded" -eq 0 ]; then
		kldload cywfm && say "restore: booted module loaded again"
	fi
	homeBack=1
	if [ "$hadWlan" -eq 1 ]; then
		restoreHome || { homeBack=0; fail "wlan0 not back on its network"; }
	fi
	[ "$evdump" -eq 0 ] || dmesg | grep -E 'cywfm: (ev [0-9a-f]+:|event frame)' > "$pre-evdump.txt"
	[ -z "$genConf" ] || rm -f "$genConf"
	rm -f "$kfile" "$kfile".*
	say "end: $([ "$fails" -eq 0 ] && echo passed || echo "$fails FAILED"), log in $log"
	[ "$homeBack" -eq 0 ] || guardEnd
	[ "$fails" -eq 0 ] || exit 1
}

. "$HERE/hostap-read.sh"
. "$HERE/hostap-vap.sh"
. "$HERE/hostap-setup.sh"
. "$HERE/hostap-roles.sh"
. "$HERE/hostap-scen.sh"
. "$HERE/hostap-starts.sh"
. "$HERE/hostap-probe.sh"
. "$HERE/hostap-guard.sh"
. "$HERE/hostap-conf.sh"
. "$HERE/hostap-check.sh"
. "$HERE/hostap-sup.sh"

if [ "$role" = home ]; then roleHome; exit $?; fi
[ -z "$variant" ] || confWrite || usage
guardBegin
[ "$debug" -eq 0 ] || { : > "$hostapdLog"; say "hostapd log: $hostapdLog (this run only)"; }
setup
if [ "$role" = ap ]; then roleAp; else roleSta; fi
exit 0
