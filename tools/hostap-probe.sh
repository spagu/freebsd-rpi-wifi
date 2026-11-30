# SPDX-License-Identifier: BSD-2-Clause
#
# The counted probes of tools/hostap-test.sh, read by it (not run alone):
# scans counted by the module's counter (-X scan on the client) and pings
# with the driver's counters, the firmware's entry of the peer and a
# tcpdump around them (-X ping300 on both roles).

# -n scans (3) with `ifconfig wlan0 up scan'.  A scan counts when the
# `scans' counter of the module rose; the result list says what it found.
# The module prints "scan N ended" only on an error or with hw.cywfm.debug,
# so a wait for that line proves nothing.
staScans() {
	pn=${count:-3}; pi=1; seen=0
	while [ "$pi" -le "$pn" ]; do
		ps0=$(getn scans); pb0=$(getn scan_busy); pf0=$(getn scan_refused)
		ifconfig wlan0 up scan > /dev/null 2>&1
		pw=0
		while [ "$(($(getn scans) - ps0))" -lt 1 ] && [ "$pw" -lt 20 ]; do
			sleep 1
			pw=$((pw + 1))
		done
		sleep "${CYWFM_SCAN_WAIT:-6}"
		list=$(ifconfig -v wlan0 list scan 2>/dev/null)
		nets=$(echo "$list" | awk 'NR > 1' | grep -c .)
		rows=$(echo "$list" | awk -v s="$ssid" 'index($0, s " ") == 1 { c++ } END { print c + 0 }')
		say "scan $pi: scans +$(($(getn scans) - ps0)) (after $pw s), networks $nets, rows of the test network $rows, scan_busy +$(($(getn scan_busy) - pb0)), scan_refused +$(($(getn scan_refused) - pf0))"
		[ "$(($(getn scans) - ps0))" -ge 1 ] || fail "scan $pi: the scans counter did not move"
		[ "$rows" -eq 0 ] || seen=$((seen + 1))
		ifconfig wlan0 down
		sleep 3
		pi=$((pi + 1))
	done
	say "scans: test network in $seen of $pn"
	[ "$seen" -ge 1 ] || fail "test network in none of $pn scans"
}

# The peer's entry in the firmware (sta_info through fw_get), words of
# version 4: tx_pkts at 0x34, tx_failures at 0x38, rx_ucast_pkts at 0x3c.
# Sets fwV, fwTx, fwFail, fwRx ("-" when not read).
fwStaWords() {
	fwV=-; fwTx=-; fwFail=-; fwRx=-
	if [ "$role" = ap ]; then
		pm=$(staMacs | head -n 1)
	else
		pm=$(ifconfig wlan0 2>/dev/null | sed -n 's/.*bssid \([0-9a-fA-F:]*\).*/\1/p' | head -n 1)
	fi
	[ -n "$pm" ] || { say "fw station entry $1: no peer"; return; }
	dnew "$kfile.w" > /dev/null
	sysctl "hw.cywfm.fw_get=sta_info+$(echo "$pm" | tr -d :)" > /dev/null 2>&1 ||
	    { say "fw station entry $1: read refused by the module"; return; }
	set -- "$1" $(dnew "$kfile.w" | grep ' fw_get sta_info +' | awk '
	    function hex(s,   i, n) {
		n = 0
		for (i = 1; i <= length(s); i++)
			n = n * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1
		return n
	    }
	    function word(o) { return b[o] + b[o + 1] * 256 + b[o + 2] * 65536 + b[o + 3] * 16777216 }
	    { for (i = 1; i <= NF; i++) if ($i ~ /^\+[0-9a-f]+:$/) {
		o = hex(substr($i, 2, length($i) - 2))
		for (j = 0; j < 16 && i + 1 + j <= NF; j++) b[o + j] = hex($(i + 1 + j))
		have[o] = 1
	    } }
	    END { if (!(0 in have)) { print "-", "-", "-", "-"; exit }
		if (48 in have) print word(0) % 65536, word(52), word(56), word(60)
		else print word(0) % 65536, "-", "-", "-" }')
	[ $# -ge 5 ] || return
	fwV=$2; fwTx=$3; fwFail=$4; fwRx=$5
	say "fw station entry $1: version $fwV, tx_pkts $fwTx, tx_failures $fwFail, rx_ucast_pkts $fwRx"
}

cnt() { v=$(get "$1"); echo "${v:-n/a}"; }
trafficSnap() {	# label
	say "counters $1: tx $(cnt tx_packets) rx $(cnt rx_packets), queue_full $(cnt tx_drop.queue_full), flow stops $(cnt flow_stops), fw errors $(cnt ctl_fw_errors), ap_kicks $(cnt ap_kicks)"
	fwStaWords "$1"
}

# One direction: counters and the peer's firmware entry before and after,
# the pings, and the ICMP requests and replies tcpdump saw.
trafficPhase() {	# label
	trafficSnap "before $1"
	t0=$fwTx; f0=$fwFail; r0=$fwRx
	dump=$pre-$role-$1-icmp.txt
	tcpdump -n -tt -i wlan0 icmp > "$dump" 2>&1 &
	echo $! > "$pre-tcpdump.pid"
	pidfiles="$pidfiles $pre-tcpdump.pid"
	sleep 2
	pp=$(ping -c "$pingN" -i "$pingInt" -q "$peer" 2>&1 | grep -E 'packets' | tr '\n' ' ')
	sleep 2
	kill "$(cat "$pre-tcpdump.pid" 2>/dev/null)" 2>/dev/null
	say "$1: ping $pingN at $pingInt s: $pp"
	trafficSnap "after $1"
	case $t0$fwTx in *-*) ;; *) say "fw station entry $1: tx_pkts +$((fwTx - t0)), tx_failures +$((fwFail - f0)), rx_ucast_pkts +$((fwRx - r0))" ;; esac
	say "$1: tcpdump saw $(grep -c 'ICMP echo request' "$dump") requests, $(grep -c 'ICMP echo reply' "$dump") replies"
	loss=$(echo "$pp" | sed -n 's/.* \([0-9.]*\)% packet loss.*/\1/p')
	if [ -z "$loss" ]; then
		fail "$1: no ping summary"
	elif awk -v l="$loss" -v m="$maxLoss" 'BEGIN { exit !(l + 0 > m + 0) }'; then
		fail "$1: ping loss $loss% (limit $maxLoss%)"
	fi
}

# A listener on the port, its text in $syncFile; the other board talks to
# it with nc.  No timeout(1) anywhere: it waits for every descendant.
syncFile=$pre-sync
syncListen() {
	rm -f "$syncFile"
	nc -l "$1" > "$syncFile" 2>&1 &
	echo $! > "$pre-nc.pid"
	pidfiles="$pidfiles $pre-nc.pid"
}
syncWait() {	# seconds: prints the seconds waited, 1 when nothing came
	yw=0
	while [ ! -s "$syncFile" ] && [ "$yw" -lt "$1" ]; do
		sleep 1
		yw=$((yw + 1))
	done
	echo "$yw"
	[ -s "$syncFile" ]
}
pingSetup() { pingN=${count:-300}; pingInt=${CYWFM_PING_INT:-0.2}; maxLoss=${CYWFM_LOSS_PCT:-$((100 - pingMin))}; }

# Access point: the pings towards the client first, then the client's.
apPing300() {
	pingSetup
	if ! yr=$(waitSta "$secs"); then fail "no station within $secs s"; return; fi
	syncListen 5098
	yn=0
	until ping -c 1 -t 2 "$peer" > /dev/null 2>&1; do
		yn=$((yn + 1))
		[ "$yn" -lt 60 ] || { fail "no ping answered in 60 tries"; break; }
		sleep 1
	done
	say "first ping after $yn failed tries"
	sleep 5
	trafficPhase ap-to-sta
	echo go | nc -N -w 5 "$peer" 5099 > /dev/null 2>&1
	if yr=$(syncWait 400); then say "client finished after $yr s"; else fail "client not finished after $yr s"; fi
}

# Client, after the join and its address (the listener is up by then).
staPing300() {
	pingSetup
	if yr=$(syncWait 400); then say "go after $yr s"; else fail "no go from the access point after $yr s"; return; fi
	trafficPhase sta-to-ap
	echo done | nc -N -w 5 "$peer" 5098 > /dev/null 2>&1
}
