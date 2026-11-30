# SPDX-License-Identifier: BSD-2-Clause
#
# The access point scenarios of tools/hostap-test.sh (-X kick, vapcycle,
# and the hold of -w; -X starts is in hostap-starts.sh), read by it (not
# run alone).  Each is a counted exercise: it
# prints one line per repeat and a total, and fails a repeat that did not
# come out as the plan says.  The lessons they carry are in
# docs/development.md, "Access point runs with the test kit".

# Kernel log lines since the last call with the same name: by the lines
# saved at that call (dnew), never by `dmesg | tail' or a line count, which
# a ring that is full cannot give.
lmark() { dnew "$kfile.l-$1" > /dev/null; }
lnew() { dnew "$kfile.l-$1"; }
lcount() { lnew "$1" | grep -c "$2"; }	# matches in the new lines

staMacs() { ifconfig wlan0 list sta 2>/dev/null | awk 'NR > 1 { print $1 }'; }
staCount() { staMacs | grep -c .; }

# waitSta max: prints the seconds until a station is listed; returns 1
# (and prints the seconds waited) when none came.
waitSta() {
	ws=0
	while [ "$(staCount)" -lt 1 ]; do
		[ "$ws" -lt "$1" ] || { echo "$ws"; return 1; }
		sleep 1
		ws=$((ws + 1))
	done
	echo "$ws"
}

pingPeer() { ping -c "$1" -i 0.5 -q "$peer" 2>&1 | grep -E 'packets' | tr '\n' ' '; }

# hostapd up (on the channel set first, hostapd does not set one; chanSet
# of hostap-vap.sh repeats a refusal) and down (its pid file, then whatever
# is left).
hostapdUp() {
	chanSet || return 1
	set --
	dl=-d; [ "$debug" -lt 2 ] || dl=-dd	# -D -D: "WPA IE in AssocReq" shows
	[ "$debug" -eq 0 ] || set -- "$dl" -t -f "$hostapdLog"
	pidfiles="$pidfiles $pre-hostapd.pid"
	hostapd -B -P "$pre-hostapd.pid" "$@" "$file"
}
hostapdDown() {
	kill "$(cat "$pre-hostapd.pid" 2>/dev/null)" 2>/dev/null
	hn=0
	while pgrep -x hostapd > /dev/null && [ "$hn" -lt 10 ]; do
		sleep 1
		hn=$((hn + 1))
	done
	pkill -9 -x hostapd 2>/dev/null
	rm -f "$pre-hostapd.pid"
}

# The SSID is hidden with the vap flag; hostapd's ignore_broadcast_ssid is
# not passed on by its bsd driver.
apHide() {
	ifconfig wlan0 hidessid
	say "hidessid set, $(ifconfig wlan0 2>/dev/null | grep -ci hide) flag lines"
}
apHideWait() {	# on a running BSS: the start is repeated, the client leaves
	sleep 3
	apHide
	[ "$noSta" -eq 0 ] || return 0
	if hr=$(waitSta 60); then
		say "station listed $hr s after hidessid, ping 5: $(pingPeer 5)"
	else
		fail "no station $hr s after hidessid"
	fi
}

# Station removals, -n of them (10): odd ones by `ifconfig mac:kick', even
# ones by `hostapd_cli deauthenticate' (wpa only).  Each: the removal line
# of the module with its firmware status, and the seconds until a station
# is listed again, counted from 2 s after the kick.  ap_kicks counts every
# removal sent, hostapd's own after a failed handshake too, so it is
# compared with the removal lines, not with the kicks.
apKick() {
	kn=${count:-10}; ki=1; kl=0
	if ! kr=$(waitSta "$secs"); then fail "no station within $secs s"; return; fi
	say "kick: station listed after $kr s"
	[ "$hide" -eq 0 ] || apHideWait
	lmark kickall; k0=$(getn ap_kicks)
	say "kick: ap_kicks before: $k0"
	while [ "$ki" -le "$kn" ]; do
		km=$(staMacs | head -n 1)
		if [ -z "$km" ] && ! kr=$(waitSta 60); then
			fail "kick $ki: no station to remove"; ki=$((ki + 1)); continue
		fi
		km=$(staMacs | head -n 1)
		how=mac:kick
		[ $((ki % 2)) -eq 1 ] || [ "$sec" != wpa ] || how=hostapd_cli
		lmark kick; kk=$(getn ap_kicks)
		if [ "$how" = mac:kick ]; then
			ifconfig wlan0 mac:kick "$km" > /dev/null 2>&1
		else
			hostapd_cli -i wlan0 deauthenticate "$km" > /dev/null 2>&1
		fi
		say "kick $ki: $how, stations now $(staCount), ap_kicks $kk -> $(getn ap_kicks)"
		sleep 2
		lnew kick | grep 'station removed (command 201' > "$kfile.rm"
		if [ -s "$kfile.rm" ]; then
			say "kick $ki: $(tail -n 1 "$kfile.rm" | cut -c1-200)"
			ks=$(tail -n 1 "$kfile.rm" | sed -n 's/.*firmware status \(-*[0-9]*\).*/\1/p')
			[ "$ks" = 0 ] || fail "kick $ki: removal status ${ks:-unreadable}"
		else
			fail "kick $ki: no removal line"
		fi
		if kr=$(waitSta 90); then
			say "kick $ki: station back after $kr s, ping 5: $(pingPeer 5)"
		else
			fail "kick $ki: station not back after $kr s"
		fi
		sleep 8
		ki=$((ki + 1))
	done
	sleep 2
	kl=$(lcount kickall 'station removed (command 201')
	kd=$(($(getn ap_kicks) - k0))
	say "kick: $kn issued, $kl removal lines, ap_kicks +$kd"
	[ "$kd" -eq "$kl" ] || fail "ap_kicks +$kd does not match $kl removal lines"
}

# -w seconds after the scenario, the BSS up and the dead-man running (it
# counts the hold in its limit): for a step on the clock of someone else.
apHold() {
	[ "$hold" -gt 0 ] || return 0
	say "hold: BSS kept up for $hold s"
	he=$(($(date +%s) + hold))
	while [ "$(date +%s)" -lt "$he" ]; do sleep 5; done
	say "hold: ended, stations $(staCount)"
}

# -n destroys and creates of the vap (3) with the client associated; with
# -H the SSID is hidden after the start and again after each create.  With
# -N (no client) a cycle counts when a BSS started line came within the
# wait limit of the starts scenario, and no station line is printed.
apVapCycle() {
	vn=${count:-3}; vi=1; vok=0
	if [ "$noSta" -eq 1 ]; then
		startWait
		say "vapcycle: no client (-N): cycles count BSS starts"
	elif ! vr=$(waitSta "$secs"); then
		fail "no station within $secs s"; return
	else
		say "vapcycle: station listed after $vr s, ping 5: $(pingPeer 5)"
	fi
	[ "$hide" -eq 0 ] || apHideWait
	tabOn=1; tw0=$(getn chan_table_writes); tm0=$(getn chan_table_moves)
	while [ "$vi" -le "$vn" ]; do
		[ "$noSta" -eq 1 ] || say "vap cycle $vi: stations before $(staCount)"
		[ "$sec" != wpa ] || hostapdDown
		ifconfig wlan0 destroy; sleep 3
		lmark cyc
		if apBring "$hide"; then
			if [ "$noSta" -eq 1 ]; then
				cycleStarted
			elif vr=$(waitSta 120); then
				vok=$((vok + 1))
				say "vap cycle $vi: station back after $vr s, ping 5: $(pingPeer 5)"
			else
				fail "vap cycle $vi: station not back after $vr s"
			fi
		fi
		sleep 5
		vi=$((vi + 1))
	done
	if [ "$noSta" -eq 1 ]; then
		say "vapcycle: BSS started $vok of $vn"
	else
		say "vapcycle: station back $vok of $vn"
	fi
	tw1=$(getn chan_table_writes); tm1=$(getn chan_table_moves)
	say "vapcycle: chan_table_writes +$((tw1 - tw0)) ($tw0 -> $tw1), chan_table_moves +$((tm1 - tm0)) ($tm0 -> $tm1) over $vn cycles"
	tabOn=0
}

# One cycle without a client: the BSS started line since the create.
cycleStarted() {
	if cw=$(waitLog cyc 'BSS started' "$sw"); then
		vok=$((vok + 1))
		say "vap cycle $vi: BSS started after $cw s"
	else
		fail "vap cycle $vi: no BSS started within $cw s"
	fi
}
