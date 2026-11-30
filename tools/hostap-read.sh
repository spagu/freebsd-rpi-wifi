# SPDX-License-Identifier: BSD-2-Clause
#
# What the kit reads from the board, read by tools/hostap-test.sh (not run
# alone): new kernel log lines from a saved position, the module's
# messages as step lines, firmware reads through hw.cywfm.fw_get, and the
# counters line.  It uses say, fail and get of the main file.

# Where the kit takes kernel log lines from: the syslog file, which keeps
# every line, and only when it cannot be read the dmesg ring.  With
# hw.cywfm.debug the module logs every CMD53 and the ring overflows within
# a start (measured: the kit lost the "BSS started" lines of 5 starts that
# /var/log/messages held).  This is the only place that reads the log.
klogFile=${CYWFM_SYSLOG:-/var/log/messages}
klogSource() {
	if [ -r "$klogFile" ]; then say "kernel lines: syslog file $klogFile"
	else say "kernel lines: dmesg ($klogFile unreadable; a full ring can lose lines)"; fi
}

# The kernel log lines new since the last call with state file $1, printed
# without the syslog prefix, and the new position saved in $1.  A call with
# no usable state prints nothing (it is the mark).
dnew() {
	if [ -r "$klogFile" ]; then dnewSyslog "$1"; else dnewRing "$1"; fi
}

# By byte offset ("@bytes" in the state file): syslog does not drop lines,
# so no pair of lines is needed.  A file smaller than the offset was
# rotated and is read from its start.
dnewSyslog() {
	dSize=$(wc -c < "$klogFile" | tr -d ' ')
	dOff=$(sed -n '1s/^@\([0-9][0-9]*\)$/\1/p' "$1" 2>/dev/null)
	if [ -n "$dOff" ]; then
		[ "$dOff" -le "$dSize" ] || dOff=0
		# FreeBSD head refuses a count of 0: no new bytes, no call.
		if [ "$dSize" -gt "$dOff" ]; then
			tail -c +$((dOff + 1)) "$klogFile" | head -c $((dSize - dOff)) |
			    sed 's/^.* kernel: //'
		fi
	fi
	echo "@$dSize" > "$1"
}

# The dmesg fallback: the lines after the two lines saved in file $1 (all of
# them when that pair is gone), then the last two lines of the log saved
# there, and the number of lines.  The log is a ring: once it is full its
# line count stays put or falls, so a count cannot say what is new; while
# it is not full the saved count tells where the pair was, which keeps
# repeated lines (the same removal line twice) from hiding new ones.  In a
# full ring a pair that repeats at the end still hides them.
dnewRing() {
	dmesg > "$1.all"
	awk -v mf="$1" '
	    BEGIN { getline a < mf; getline b < mf; getline c < mf }
	    { l[NR] = $0 }
	    END {
		s = 1
		if (c > 0 && NR > c && l[c - 1] == a && l[c] == b) s = c + 1
		else for (i = 1; i <= NR; i++) if (l[i - 1] == a && l[i] == b) s = i + 1
		for (i = s; i <= NR; i++) print l[i]
	    }' "$1.all"
	{ echo; tail -n 2 "$1.all"; } | tail -n 2 > "$1"	# a log of one line: a blank first
	wc -l < "$1.all" | tr -d ' ' >> "$1"
}

# waitLog name pattern max: polls the kernel log once a second, from the
# mark `name' (lmark of hostap-scen.sh), until a new line matches the
# extended regular expression or max seconds passed.  The new lines are
# collected in "$kfile.w"; the seconds waited are printed; returns 1 when
# nothing matched.  The wait ends when the line is there, not after a
# fixed time.
waitLog() {
	: > "$kfile.w"; wl=0
	while :; do
		dnew "$kfile.l-$1" >> "$kfile.w"
		if grep -Eq -- "$2" "$kfile.w"; then echo "$wl"; return 0; fi
		[ "$wl" -lt "$3" ] || { echo "$wl"; return 1; }
		sleep 1
		wl=$((wl + 1))
	done
}

# Module messages since the last call, without hex dumps (fw_get rows,
# event frames), printed as step lines.
kmark() { dnew "$kfile.k" > /dev/null; }
knew() {
	dnew "$kfile.k" | grep 'cywfm' |
	    grep -v -E 'cywfm: (ev [0-9a-f]+:|fw_get )' > "$kfile"
	while read -r l; do say "  $l"; done < "$kfile"
}

# fwget request label [rows]: one read through hw.cywfm.fw_get.  The
# text of the answer is left out; hex rows are printed only with rows
# (sta_info), the station address in them (bytes 16-21) masked.
fwget() {
	[ "${3:-}" != rows ] || dnew "$kfile.f" > /dev/null
	if sysctl "hw.cywfm.fw_get=$1" >/dev/null 2>&1; then
		say "fw_get $2: $(get fw_get | sed 's/, text ".*//')"
	else
		say "fw_get $2: refused by the module"
	fi
	[ "${3:-}" = rows ] || return 0
	dnew "$kfile.f" | grep ' fw_get sta_info +' |
	    sed -E 's/(\+010: )([0-9a-f]{2} ){6}/\1xx xx xx xx xx xx /' |
	    sed 's/.*fw_get /  /' > "$kfile"
	while read -r l; do say "$l"; done < "$kfile"
}

# Firmware state named in docs/hostap-firmware.md: variables and gets.
fwstate() {
	for v in apsta mpc maxassoc ap_isolate closednet wme_bss_disable mfp \
	    wsec chanspec; do
		fwget "$v" "$v ($1)"
	done
	fwget 117 "GET_AP ($1)"; fwget 75 "GET_BCNPRD ($1)"
	fwget 77 "GET_DTIMPRD ($1)"; fwget 46 "GET_REGULATORY ($1)"
	# The commands beside the variables auth, wsec, wpa_auth.
	fwget 21 "GET_AUTH ($1)"; fwget 133 "GET_WSEC ($1)"
	fwget 164 "GET_WPA_AUTH ($1)"
}

counters() {	# packets, the drop counters that are not 0, errors
	d=$(sysctl hw.cywfm 2>/dev/null | grep -E '_drop\.' | grep -v ': 0$' |
	    sed 's/hw.cywfm.//' | tr '\n' ' ' | sed 's/ $//')
	say "counters: tx $(get tx_packets) rx $(get rx_packets), drops ${d:-none}, flow stops $(get flow_stops), fw errors $(get ctl_fw_errors), events dropped $(get ev_dropped)"
}
