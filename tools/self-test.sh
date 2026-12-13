#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# One run of the cywfm module on this board, written up as a Markdown
# report for an issue: load, chip, scan, association, DHCP, pings, error
# counters, kernel messages.  No network name, no passphrase and no MAC
# address goes into the report.
#
#   sh tools/self-test.sh > report.md            the module as it runs now
#   sh tools/self-test.sh -m driver/cywfm.ko     load this module first
#   sh tools/self-test.sh -c GB                  country for a new wlan0
#   sh tools/self-test.sh -k                     leave what the run loaded
#
# The run leaves the system as it found it: a module it loaded is
# unloaded again and a wlan0 it created is destroyed, unless -k is given.
# It joins no network by itself: with wlan0 already associated
# (rc.conf, or wpa_supplicant started by hand) the association, the
# lease and 20 pings to the default router are checked too.  The ping step
# passes with up to CYWFM_PING_LOST_MAX lost pings (default 2 of 20): a
# 2.4 GHz link that works loses a ping now and then.  Lost pings are
# shown in the row either way.
# A board without a profile in the module is refused before any load.
#
# Two rules keep the run from disturbing or misjudging a board that is on
# a network:
# - Scan: on an associated wlan0 no active scan is started (the
#   supplicant would leave the channel to look at the other band and the
#   link would drop for seconds); the row counts the networks of the
#   scan list net80211 already holds.  A fresh scan runs only on a wlan0
#   that is not associated, so with -m as before.
# - Error counters: while a join runs, wpa_supplicant asks for scans and
#   the firmware answers "busy" (-16, logged as "set escan: firmware
#   error -16 (busy)").  A module that has hw.cywfm.scan_busy counts
#   those answers there and not in hw.cywfm.ctl_fw_errors, so the row
#   judges ctl_fw_errors (must be 0) in both modes and shows scan_busy
#   as information.  An older module (no scan_busy sysctl) counts them
#   in ctl_fw_errors, so on a board that was already running the row
#   shows ctl_fw_errors and its change during the run as information and
#   judges it only when this run loaded the module (-m: no network,
#   nothing else asks the firmware, so any error is real).  Every other
#   counter listed in the row must stay 0 in both cases.

set -u

usage() {
	echo "usage: $0 [-m module.ko] [-c country] [-k]" >&2
	exit 64
}

HERE=$(cd "$(dirname "$0")" && pwd)
module=; country=; keep=0
while getopts "m:c:k" opt; do
	case $opt in
	m) module=$OPTARG ;;
	c) country=$OPTARG ;;
	k) keep=1 ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || usage
[ "$(id -u)" -eq 0 ] || { echo "$0: run as root" >&2; exit 77; }

pingLostMax=${CYWFM_PING_LOST_MAX:-2}
fails=0
rows=
detail=$(mktemp) || exit 1
trap 'rm -f "$detail"' EXIT

mask() {	# MAC addresses, network names and addresses out
	sed -E -e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/xx:xx:xx:xx:xx:xx/g' \
	    -e 's/ssid .* channel/ssid <removed> channel/' \
	    -e 's/(ssid|join of) "[^"]*"/\1 "<removed>"/g' \
	    -e 's/(inet6? )[^ ]+/\1<removed>/; s/broadcast [^ ]+/broadcast <removed>/'
}

row() {		# row step result text
	rows="$rows| $1 | $2 | $3 |
"
	[ "$2" != FAIL ] || fails=$((fails + 1))
}

block() {	# block title: stdin goes to the details as a code block
	{ printf '\n### %s\n\n```\n' "$1"; mask; echo '```'; } >> "$detail"
}

get() { sysctl -n "hw.cywfm.$1" 2>/dev/null; }

isAssociated() { ifconfig wlan0 2>/dev/null | grep -q 'status: associated'; }

# 1. The board: no load where the module would use another board's pins.
# On a board without a device tree (ACPI) the report is the one of its
# SMBIOS strings; without any report the module's own answer counts.
report=$(sh "$HERE/board-report.sh" 2>/dev/null)
moduleBoard=$(get board)
if echo "$report" | grep -q 'Profile in .*\*\*no\*\*'; then
	row "Board profile" FAIL "none: load refused, send the report of tools/board-report.sh"
	loadable=0
elif echo "$report" | grep -q '^- Board name'; then
	row "Board profile" ok "$(echo "$report" | sed -n 's/^- Board name.*: `\(.*\)`$/\1/p')"
	loadable=1
elif echo "$report" | grep -q 'Profile in .*\*\*yes\*\*, board'; then
	row "Board profile" ok "$(echo "$report" | sed -n 's/^- Profile in .*\*\*yes\*\*, board `\([^`]*\)`.*/\1/p') (no device tree, found by SMBIOS)"
	loadable=1
elif [ -n "$moduleBoard" ]; then
	row "Board profile" ok "skipped: no device tree; module reports board $moduleBoard"
	loadable=1
else
	row "Board profile" skip "tools/board-report.sh gave no report"
	loadable=1
fi

# 2. The module.
loaded=0
if kldstat -q -m cywfm 2>/dev/null || kldstat -q -n cywfm.ko 2>/dev/null; then
	row "Module" ok "already loaded, version $(get version)"
elif [ "$loadable" -eq 0 ]; then
	row "Module" skip "not loaded"
elif [ -z "$module" ]; then
	row "Module" FAIL "not loaded; give the file with -m"
elif kldload "$module" 2>> "$detail"; then
	loaded=1
	row "Module" ok "loaded $module, version $(get version)"
else
	row "Module" FAIL "kldload $module failed"
fi

stage=$(get stage)
if [ -n "$stage" ]; then
	if [ "$stage" = net80211 ]; then res=ok; else res=FAIL; fi
	row "Bring-up" $res "stage \`$stage\`, bus $(get bus) $(get bus_width) bit at $(get bus_clock) Hz"
	row "Chip" ok "$(get chip_name) rev $(get chip_rev), ID register $(get chipid_reg), firmware $(get fw_version | cut -c1-60)"
fi

fwBase=$(get ctl_fw_errors); fwBase=${fwBase:-0}

# 3. Scan, on wlan0 as it is or on a new one.
made=0
if [ "$stage" = net80211 ]; then
	if ! ifconfig wlan0 >/dev/null 2>&1; then
		# shellcheck disable=SC2086
		ifconfig wlan0 create wlandev cywfm0 ${country:+country $country} \
		    >/dev/null 2>> "$detail" && made=1
	fi
	if isAssociated; then
		associated=1
		scan=$(ifconfig wlan0 list scan 2>/dev/null)
		note=" (list held by net80211: wlan0 is associated, no new scan started)"
	else
		associated=0
		ifconfig wlan0 up scan >/dev/null 2>&1
		sleep 4
		scan=$(ifconfig wlan0 scan 2>/dev/null)
		note=
	fi
	counts=$(echo "$scan" | awk '{ for (i = 1; i < NF; i++)
	    if ($i ~ /^([0-9a-f][0-9a-f]:)+[0-9a-f][0-9a-f]$/) {
		if ($(i + 1) > 14) hi++; else lo++; break } }
	    END { printf "%d %d", lo, hi }')
	set -- $counts
	if [ $(($1 + $2)) -gt 0 ]; then
		row "Scan" ok "$(($1 + $2)) networks: $1 at 2.4 GHz, $2 at 5 GHz$note"
	elif [ "$associated" -eq 1 ]; then
		row "Scan" skip "associated, and net80211 holds no scan list: no scan started, so as not to disturb the link"
	else
		row "Scan" FAIL "0 networks: 0 at 2.4 GHz, 0 at 5 GHz"
	fi
fi

# 4. Association, lease and pings, when wlan0 is on a network.
if [ "$stage" = net80211 ] && isAssociated; then
	row "Association" ok "channel $(ifconfig wlan0 | sed -n 's/.* channel \([0-9]*\).*/\1/p'), signal $(get link_rssi) dBm, noise $(get link_noise) dBm"
	if ifconfig wlan0 | grep -q 'inet '; then
		row "Address" ok "IPv4 address on wlan0"
	else
		row "Address" FAIL "no IPv4 address on wlan0"
	fi
	router=$(route -n get default 2>/dev/null | awk '/gateway:/ { print $2 }')
	if [ -n "$router" ]; then
		ping=$(ping -c 20 -i 0.2 -q "$router" 2>&1 | tail -2)
		sent=$(echo "$ping" | sed -n 's/^\([0-9]*\) packets transmitted.*/\1/p')
		got=$(echo "$ping" | sed -n 's/.*, \([0-9]*\) packets received.*/\1/p')
		pct=$(echo "$ping" | sed -n 's/.* \([0-9.]*\)% packet loss.*/\1/p')
		rtt=$(echo "$ping" | sed -n 's/^round-trip/round trip/p')
		if [ -n "$sent" ] && [ -n "$got" ]; then
			nLost=$((sent - got))
		elif [ -n "$pct" ]; then	# no counts: whole percent of 20, rounded up
			sent=20; nLost=$(( (${pct%%.*} * 20 + 99) / 100 ))
		else
			nLost=
		fi
		if [ -z "$nLost" ]; then
			res=FAIL; txt="no answer, 100% lost"; sep=", "
		else
			if [ "$nLost" -le "$pingLostMax" ]; then res=ok; lim=within; else res=FAIL; lim=above; fi
			if [ "$nLost" -eq 0 ]; then txt="${pct:-0.0}% lost"; sep=", "
			else sep="; "; txt="$nLost of $sent lost (${pct:-?}%), $lim the limit of $pingLostMax"; fi
		fi
		row "Ping, 20 to the default router" $res "$txt${rtt:+$sep$rtt}"
	else
		row "Ping" skip "no default route"
	fi
	ifconfig wlan0 | block "ifconfig wlan0"
elif [ "$stage" = net80211 ]; then
	row "Association" skip "wlan0 is not associated: start wpa_supplicant and run again to cover it"
fi

# 5. Counters that must stand still.
if [ -n "$stage" ]; then
	# ctl_fw_errors and scan_busy are judged apart (see the header).
	bad=$(sysctl hw.cywfm 2>/dev/null | grep -E '(_drop\.|rx_errors|rx_seq_lost|ctl_timeouts|ev_dropped|ctl_dropped)' | grep -v ': 0$' | tr '\n' ' ')
	fwErrors=$(get ctl_fw_errors); fwErrors=${fwErrors:-0}
	scanBusy=$(get scan_busy)
	fwNote=
	if [ -n "$scanBusy" ]; then
		[ "$fwErrors" -eq 0 ] || bad="${bad}hw.cywfm.ctl_fw_errors: $fwErrors "
		fwNote="; scan_busy $scanBusy (firmware's busy answers to scans, not an error)"
	elif [ "$loaded" -eq 1 ]; then
		[ "$fwErrors" -eq 0 ] || bad="${bad}hw.cywfm.ctl_fw_errors: $fwErrors "
	elif [ "$fwErrors" -ne 0 ]; then
		fwNote="; ctl_fw_errors $fwErrors (+$((fwErrors - fwBase)) in this run), not judged: while a join runs the firmware answers scans with busy, errno 16, and the module counts each answer"
	fi
	if [ -z "$bad" ]; then
		row "Error counters" ok "all 0$fwNote"
	else
		row "Error counters" FAIL "$bad"
	fi
	sysctl hw.cywfm 2>/dev/null | grep -v -E '\.(erom|mac|cores)[:=]' | block "sysctl hw.cywfm"
fi
dmesg 2>/dev/null | grep 'cywfm' | tail -60 | block "Kernel messages (last 60 of cywfm)"

# 6. Back to the state found.
if [ "$keep" -eq 0 ]; then
	[ "$made" -eq 0 ] || ifconfig wlan0 destroy >/dev/null 2>&1
	if [ "$loaded" -eq 1 ]; then
		if kldunload cywfm 2>> "$detail"; then
			row "Unload" ok "module unloaded"
		else
			row "Unload" FAIL "kldunload failed"
		fi
	fi
fi

echo "# cywfm self-test"
echo
echo "- System: $(uname -srm)"
echo "- Result: $([ "$fails" -eq 0 ] && echo "passed" || echo "$fails step(s) FAILED")"
echo
echo "| Step | Result | Detail |"
echo "| --- | --- | --- |"
printf '%s' "$rows"
echo
echo "## Details"
cat "$detail"
if [ -n "$report" ]; then
	printf '\n## Board\n\n'
	echo "$report" | sed 's/^#/##/'
fi
[ "$fails" -eq 0 ]
