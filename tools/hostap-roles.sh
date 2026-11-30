# SPDX-License-Identifier: BSD-2-Clause
#
# The two roles of tools/hostap-test.sh, read by it (not run alone): it
# defines the options, say, fail, fwget, fwstate, counters, knew and the
# restore at exit that these use.

# Reads after a station joined: the association list (capacity 80, the
# most one control frame holds) and sta_info of each station, rows too.
stationReads() {
	fwget 159/484+50000000 "GET_ASSOCLIST, capacity 80"
	i=0
	for s in $1; do
		i=$((i + 1))
		fwget "sta_info+$(echo "$s" | tr -d :)" "sta_info of station $i" "${2:-}"
	done
}

# 20 s after a join: a ping from this side, after an ARP request that
# goes out as a group frame (group key on the client).
groupPing() {
	arp -d "$peer" >/dev/null 2>&1
	p=$(ping -c 5 -i 0.5 -q "$peer" 2>&1 | grep -E 'packets|round-trip' | tr '\n' ' ')
	say "ping to <sta> after an ARP broadcast: $p"
	pingCheck "ping from the access point" "$p"
}

# The access point role, then the count of channel retries (said even when
# the run stopped early).
roleAp() { roleApRun; chanReport; }
roleApRun() {
	fwstate "at load"
	if [ "$hide" -eq 1 ] && [ "$sec" = wpa ] && grep -q ignore_broadcast_ssid "$file"; then
		say "note: ignore_broadcast_ssid does nothing with driver=bsd; the SSID is hidden with hidessid"
	fi
	if [ "$scen" = starts ]; then apStarts; return; fi
	hb=$hide	# kick and vapcycle hide on the running BSS, after the client came
	case $scen in kick|vapcycle) hb=0 ;; esac
	apBring "$hb" || return
	knew
	fwstate running
	case $scen in
	kick) apKick ;; vapcycle) apVapCycle ;; ping300) apPing300 ;;
	*) apWatch ;;
	esac
	apHold
	fwstate "before stop"
	counters
	stopPids
	ifconfig wlan0 down
	sleep 2
	knew
	fwget 117 "GET_AP (down)"
}

# The plain run: watch the station list for -t seconds, read the firmware
# on each new station, ping after a join, counters every 30 s.
apWatch() {
	end=$(($(date +%s) + secs)); last=0; tick=0; pingAt=0
	while [ "$(date +%s)" -lt "$end" ]; do
		knew
		stas=$(ifconfig wlan0 list sta 2>/dev/null | awk 'NR > 1 { print $1 }')
		n=$(echo "$stas" | grep -c .)
		if [ "$n" -ne "$last" ]; then
			say "stations: $n (were $last)"
			if [ "$n" -gt "$last" ]; then
				stationReads "$stas" rows
				pingAt=$(($(date +%s) + 20))
			fi
			last=$n
		fi
		if [ "$pingAt" -ne 0 ] && [ "$(date +%s)" -ge "$pingAt" ]; then
			pingAt=0
			[ "$n" -eq 0 ] || groupPing
		fi
		tick=$((tick + 1))
		if [ $((tick % 6)) -eq 0 ]; then
			counters
			[ "$n" -eq 0 ] || stationReads "$stas"
		fi
		sleep 5
	done
}

# Join once: settings, association, address, pings, hold, leave.
staJoin() {
	jn=$1	# set -- below takes the positional parameters
	case $sec in
	open)	ifconfig wlan0 ssid "$ssid" up ;;
	wep)	# shellcheck disable=SC2046
		ifconfig wlan0 ssid "$ssid" $(wepArgs) up ;;
	wpa)	pidfiles="$pidfiles $pre-wpa.pid"
		# The base wpa_supplicant has no -f: the debug log is its
		# standard output, so with -D it runs in the background of
		# this shell instead of with -B.
		if [ "$debug" -eq 0 ]; then
			wpa_supplicant -B -i wlan0 -c "$file" -P "$pre-wpa.pid"
		else
			wpa_supplicant -i wlan0 -c "$file" -P "$pre-wpa.pid" -dd -t \
			    > "$pre-wpa.log" 2>&1 &
		fi ;;
	esac
	if w=$(waitStatus associated 30); then
		say "join $jn: associated after $w s"
	else
		fail "join $jn: not associated after $w s"; knew; return
	fi
	[ "$sec" != wpa ] || say "join $jn: $(wpa_cli -i wlan0 status 2>/dev/null | grep -E '^(wpa_state|key_mgmt|pairwise_cipher|group_cipher)=' | tr '\n' ' ')"
	staAddress "$jn"
	[ "$scen" != ping300 ] || syncListen 5099
	arp -d "$peer" >/dev/null 2>&1
	p=$(ping -c 20 -i 0.2 -q "$peer" 2>&1 | grep -E 'packets|round-trip' | tr '\n' ' ')
	say "join $jn: ping 20 to <ap>: $p"
	pingCheck "join $jn" "$p"
	if [ "$scen" = ping300 ]; then staPing300; else sleep "$secs"; fi
	counters
	if [ "$debug" -eq 1 ]; then
		n=$(grep -c 'does not match' "$pre-wpa.log" 2>/dev/null)
		say "join $jn: wpa_supplicant lines with an element mismatch: ${n:-no log}"
	fi
	supPid=$(cat "$pre-wpa.pid" 2>/dev/null)
	stopPids
	ifconfig wlan0 down
	ifconfig wlan0 inet "$staIp" -alias 2>/dev/null
	if [ "$sec" = wpa ]; then supWait "$supPid" "$(supSocket)" "join $jn"; else sleep 2; fi
	knew
	say "join $jn: left"
}

# Static address, or a DHCP lease that sets the address only (no routes,
# no resolv.conf), with the time it took.
staAddress() {
	if [ "$dhcp" -eq 0 ]; then
		ifconfig wlan0 inet "$addr" || fail "join $1: address $addr"
		return
	fi
	printf '%s\n' '#!/bin/sh' 'case $reason in BOUND|RENEW|REBIND|REBOOT)' \
	    '	ifconfig "$interface" inet "$new_ip_address" netmask "$new_subnet_mask"' \
	    "	echo \"\$new_ip_address\" > \"$pre-lease\" ;; esac" 'exit 0' \
	    > "$pre-dhclient-script"
	chmod 700 "$pre-dhclient-script"
	echo "script \"$pre-dhclient-script\";" > "$pre-dhclient.conf"
	rm -f "$pre-lease"
	pidfiles="$pidfiles $pre-dhclient.pid"
	dhclient -b -c "$pre-dhclient.conf" -l "$pre-dhclient.leases" \
	    -p "$pre-dhclient.pid" wlan0 >/dev/null 2>&1
	d=0
	while [ "$d" -lt 60 ] && [ ! -s "$pre-lease" ]; do sleep 1; d=$((d + 1)); done
	if [ -s "$pre-lease" ]; then
		staIp=$(cat "$pre-lease")
		say "join $1: lease after $d s"
	else
		fail "join $1: no lease in $d s"
	fi
}

roleSta() {
	# shellcheck disable=SC2086
	ifconfig wlan0 create wlandev cywfm0 ${country:+country $country} ||
	    { fail "wlan0 not created"; return; }
	made=1
	[ "$scen" != scan ] || staScans
	[ "$joins" -gt 0 ] || return 0
	sc0=$(getn scans)
	ifconfig wlan0 up scan >/dev/null 2>&1
	# A scan that is aborted or refused as busy shows nothing new, so look
	# again for up to 20 s; a miss is a failure, the joins still run (the
	# supplicant scans for the name itself).  The scan itself is counted by
	# hw.cywfm.scans: the module prints "scan N ended" only on an error.
	tries=0; row=
	while [ -z "$row" ] && [ "$tries" -lt 5 ]; do
		sleep 4
		tries=$((tries + 1))
		row=$(ifconfig -v wlan0 list scan 2>/dev/null | awk -v s="$ssid" '
		    index($0, s " ") == 1 { $0 = substr($0, length(s) + 1)
			printf "channel %s, rate %s, signal:noise %s, beacon interval %s, caps %s, elements", $2, $3, $4, $5, $6
			for (i = 7; i <= NF; i++) printf " %s", $i
			exit }')
	done
	scans=$(($(getn scans) - sc0))
	[ "$scans" -ge 1 ] || fail "no scan started: the scans counter did not move"
	if [ -z "$row" ]; then
		fail "test network not in the scan after $((tries * 4)) s (scans +$scans)"; knew
	else
		say "scan: test network: $row (after $((tries * 4)) s, scans +$scans)"
	fi
	ifconfig wlan0 down
	j=1
	while [ "$j" -le "$joins" ]; do
		staJoin "$j"
		j=$((j + 1))
	done
}
