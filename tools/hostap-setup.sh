# SPDX-License-Identifier: BSD-2-Clause
#
# The set-up of tools/hostap-test.sh before a role runs (read by it, not
# run alone): wlan0 and devd out of the way, the module, wlan_xauth.  The
# undoing is `restore' in the main file.

setup() {
	: > "$log"
	say "hostap-test $role on $(uname -srm), security $sec"
	if ifconfig wlan0 >/dev/null 2>&1; then
		[ "$yes" -eq 1 ] || { say "wlan0 exists: removing it cuts this board's Wi-Fi link; run from the serial console with -y"; exit 1; }
		hadWlan=1
	fi
	kldstat -q -m cywfm 2>/dev/null && hadModule=1
	trap restore EXIT
	trap 'exit 130' INT TERM
	[ "$hadWlan" -eq 0 ] || { ifconfig wlan0 destroy; say "wlan0 removed"; }
	# devd's LINK_UP rule starts dhclient on every 802.11 interface that
	# comes up; with no DHCP server it gives up after about 75 s and takes
	# the static test address away (seen as traffic that stops by itself).
	# So it is stopped for a static test address, and left alone for a
	# run that takes a DHCP lease (-d).
	if [ "$dhcp" -eq 1 ]; then
		say "devd left running: this run takes a DHCP lease"
	elif service devd onestatus > /dev/null 2>&1; then
		service devd stop > /dev/null 2>&1 && devd=1
		[ "$devd" -eq 0 ] || say "devd stopped for the run (started again at the end)"
	fi
	if [ -n "$module" ]; then
		if [ "$hadModule" -eq 1 ]; then
			kldunload cywfm || { fail "kldunload of the loaded module"; exit 1; }
			swapped=1
		fi
		kldload "$module" || { fail "kldload $module"; exit 1; }
		loaded=1
		sleep 3
	fi
	# hostapd sets authmode WPA; without wlan_xauth net80211 answers EINVAL
	# ("Failed to enable WPA/802.1X") and no BSS starts.
	if [ "$role" = ap ] && [ "$sec" = wpa ] && ! kldstat -q -m wlan_xauth; then
		kldload wlan_xauth || { fail "kldload wlan_xauth (hostapd needs it for authmode WPA)"; exit 1; }
		xauth=1
		say "wlan_xauth loaded for hostapd"
	fi
	[ "$(get stage)" = net80211 ] || { fail "module at stage $(get stage), not net80211"; exit 1; }
	say "module $(get version), chip $(get chip_name), firmware $(get fw_version | cut -c1-40)"
	[ "$evdump" -eq 0 ] || sysctl hw.cywfm.ev_dump="$evdump" >/dev/null
	klogSource
	kmark
}
