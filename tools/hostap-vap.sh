# SPDX-License-Identifier: BSD-2-Clause
#
# The vap and its BSS for tools/hostap-test.sh (read by it, not run alone):
# create, channel, start, wait for the status.  It uses say, fail, hostapdUp
# (hostap-scen.sh) and the options of the main file.

# Wait up to $2 seconds until `ifconfig wlan0' shows status $1; prints
# the seconds waited, fails with 1 after the time.
waitStatus() {
	w=0
	until ifconfig wlan0 2>/dev/null | grep -q "status: $1"; do
		[ "$w" -lt "$2" ] || { echo "$w"; return 1; }
		sleep 1
		w=$((w + 1))
	done
	echo "$w"
}

# `ifconfig wlan0 channel $chan' before a hostapd start.  Right after a vap
# create it was refused once in 15 ("unknown/undefined channel number 6",
# run ap5, Pi 4): each refusal is said with the text of ifconfig, the call
# is repeated up to 3 times, 1 s apart, and the repeats are counted in
# chanRetries (printed by chanReport) because they are the measurement of
# a suspected race.  Sets chanFailed to 1 when all three were refused.
chanRetries=0; chanFailed=0
# chanTab label: in a vap cycle (tabOn, hostap-scen.sh) the channel table
# counters of the module after the create and after the channel set; the
# module is unloaded at the end, so this is the only time to read them.
tabOn=0
chanTab() {
	[ "$tabOn" -eq 0 ] || say "vap cycle $vi: chan_table_writes $(getn chan_table_writes), chan_table_moves $(getn chan_table_moves) $1"
}
chanSet() {
	cn=1; chanFailed=0
	while :; do
		if cm=$(ifconfig wlan0 channel "$chan" 2>&1); then
			[ "$cn" -eq 1 ] || say "channel $chan set on try $cn"
			chanTab "after channel set"
			return 0
		fi
		say "channel set failed: $(echo "$cm" | head -n 1 | cut -c1-150)"
		[ "$cn" -lt 3 ] || break
		cn=$((cn + 1)); chanRetries=$((chanRetries + 1))
		sleep 1
	done
	chanFailed=1
	fail "channel set failed 3 times, no BSS start tried"
	return 1
}
chanReport() { say "channel set retries: $chanRetries"; }

# WEP settings for ifconfig: authmode before wepmode (docs/hostap-net80211.md, 5).
wepkey() { tr -cd '0-9a-fA-F' < "$file"; }	# hex digits of the file
wepArgs() { echo "authmode $auth wepmode on wepkey 1:0x$(wepkey) weptxkey 1"; }

# Start the BSS: open or WEP with ifconfig, WPA2 with hostapd.
apStart() {
	case $sec in
	open)	ifconfig wlan0 ssid "$ssid" channel "$chan" up ;;
	wep)	# shellcheck disable=SC2046
		ifconfig wlan0 ssid "$ssid" channel "$chan" $(wepArgs) up ;;
	wpa)	hostapdUp ;;
	esac
}

# The vap alone, in hostap mode.
apMake() {
	# shellcheck disable=SC2086
	ifconfig wlan0 create wlandev cywfm0 wlanmode hostap \
	    ${country:+country $country} || { fail "hostap vap not created"; return 1; }
	made=1
	say "hostap vap created"
	chanTab "after create"
}

# A vap and its BSS: created, hidden when $1 is 1 (before the start),
# started, running, with its address.  Failures are named; a vap that was
# not created, or a channel refused 3 times, stops the caller.
apBring() {
	apMake || return 1
	[ "${1:-0}" -eq 0 ] || apHide
	chanFailed=0
	if ! apStart; then
		[ "$chanFailed" -eq 0 ] || return 1	# said by chanSet
		fail "BSS start refused"
	fi
	[ "$sec" = wpa ] || chanTab "after channel set"	# up and channel in one call
	if w=$(waitStatus running 20); then
		say "vap running after $w s"
	else
		fail "vap not running after $w s"
	fi
	ifconfig wlan0 inet "$addr" || fail "address $addr"
}
