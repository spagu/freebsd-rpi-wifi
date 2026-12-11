# SPDX-License-Identifier: BSD-2-Clause
#
# The parsers of tools/rf-survey.sh (run from it; they need no board and are
# tested on made-up samples by tests/test_rf_survey.sh).  POSIX awk, no
# interval expressions, no gawk extensions.
#
#   awk -f rf-survey.awk -v mode=scan -v fmt=text|csv [-v names=1] [-v scans=N] FILE
#   awk -f rf-survey.awk -v mode=mon  -v fmt=text|csv [-v bin=5] FILE
#
# mode=scan reads the output of `ifconfig -v wlan0 list scan`, one or more
# lists one after the other.  Columns, as ifconfig(8) prints them: SSID/MESH
# ID, BSSID, CHAN, RATE, S:N, INT, CAPS, then more elements that are
# ignored.  The name is everything before the BSSID (it may hold spaces, and
# it may look like an address; a hidden network has none).  The BSSID is the
# last address-like word with a channel number right after it and an S:N
# field two words after that; S:N is the signal and the noise floor in dBm.
# A row is read only when it has a BSSID, a channel number and a signal
# between -127 and -1; a row with an address-like word and anything else
# wrong counts as "bad", a line with none (other than the header) as
# "skipped".  Per channel: distinct BSSIDs,
# strongest and median signal over every row.  The rows come from the scan
# cache of net80211, so a BSS may repeat between lists without having been
# heard again, and the signal may be an average the stack keeps: that the
# rows of different lists are independent samples is NOT measured, and the
# output calls them "rows", never measurements.  Per network (same name):
# the same, with the channels.  Names are replaced by net1, net2, ... unless
# names=1; a hidden network is "(hidden)".
#
# mode=mon reads the output of `tcpdump -n -e -y IEEE802_11_RADIO`, with a
# line "# channel N" written before the frames of each dwell (tools/
# rf-survey.sh does that; the channel then counts as visited even with no
# frame).  A frame line starts with a time (hh:mm:ss).  The channel of a
# frame comes from its "<n> MHz" field, or from the last "# channel" line
# when the frame has no such field; a frequency that is no Wi-Fi channel
# puts the frame in "without channel".  The signal is "<n>dBm signal"
# (noise, "<n>dBm noise", is not read); a frame with no signal field counts
# as "without signal", one whose field is not a number from -127 to -1 as
# "unreadable".  Neither goes into the histogram.  The histogram has bins of
# bin dBm (default 5), the weakest bin first.  No frame line is printed and
# no address or name is read from it.
#
# Both modes: values are not calibrated (the text and the CSV say so).  CSV
# has a header and a "calibrated" column of "no".  A name that starts with
# = + - or @ gets a ' in front (spreadsheets read it as a formula), and one
# with a comma or a quote is quoted.
#
# Exit status: 0, or 3 when there was nothing to report (no row of a scan,
# no frame with a signal).

function isMac(s) {
	return length(s) == 17 && s ~ /^([0-9a-fA-F][0-9a-fA-F]:)+[0-9a-fA-F][0-9a-fA-F]$/
}

function num(x) {
	return sprintf("%g", x)
}

function bandOf(ch) {
	return ch <= 14 ? "2.4" : "5"
}

# A name that starts with = + - @ TAB or CR is a formula to a spreadsheet and
# gets a ' in front; a name with a comma, a quote, a line break or a space at
# an end is quoted.
function csvq(s,   c) {
	c = substr(s, 1, 1)
	if (c != "" && index("=+-@\t\r", c) > 0)
		s = "'" s
	if (s ~ /[,"\n\r]/ || s ~ /^ / || s ~ / $/) {
		gsub(/"/, "\"\"", s)
		s = "\"" s "\""
	}
	return s
}

# Median of the n values counted in cnt[k, v], v from -127 to -1.
function medianOf(k, n,   v, c, a, b, p1, p2) {
	p1 = int((n + 1) / 2)
	p2 = int(n / 2) + 1
	c = 0
	a = ""
	b = ""
	for (v = -127; v <= -1; v++) {
		c += cnt[k, v] + 0
		if (a == "" && c >= p1)
			a = v
		if (b == "" && c >= p2) {
			b = v
			break
		}
	}
	return (a + b) / 2
}

function addSample(k, sig) {
	cnt[k, sig]++
	if (!(k in top) || sig > top[k])
		top[k] = sig
}

function notice() {
	return "Values are NOT CALIBRATED: they are what the firmware reports in dBm, not a measurement against a reference. Compare channels on one board; do not compare boards or read them as absolute levels."
}

# ---- scan ---------------------------------------------------------------

# Start of word i in the line, 1-based: the name is what comes before it.
function wordStart(w,   j, rest, off, st) {
	rest = $0
	off = 0
	for (j = 1; j <= w; j++) {
		match(rest, /[^ \t]+/)
		st = off + RSTART
		off += RSTART + RLENGTH - 1
		rest = substr($0, off + 1)
	}
	return st
}

function scanLine(   i, found, anyMac, ssid, ch, sn, parts, sig, bssid, k, n) {
	if ($0 ~ /^[ \t]*$/)
		return
	found = 0
	anyMac = 0
	for (i = 1; i <= NF; i++) {
		if (!isMac($i))
			continue
		anyMac = i
		if ($(i + 1) ~ /^[0-9]+$/ && $(i + 3) ~ /^-?[0-9]+:-?[0-9]+$/)
			found = i
	}
	if (found > 0)
		i = found
	else if (anyMac > 0)
		i = anyMac
	else {
		if ($1 !~ /^SSID/)
			skipped++
		return
	}
	ch = $(i + 1)
	sn = $(i + 3)
	if (ch !~ /^[0-9]+$/ || ch + 0 < 1 || ch + 0 > 196 ||
	    sn !~ /^-?[0-9]+:-?[0-9]+$/) {
		bad++
		return
	}
	split(sn, parts, ":")
	sig = parts[1] + 0
	if (sig < -127 || sig > -1) {
		bad++
		return
	}
	ch += 0
	bssid = tolower($i)
	ssid = substr($0, 1, wordStart(i) - 1)
	sub(/[ \t]+$/, "", ssid)

	obs++
	if (!(bssid in seen)) {
		seen[bssid] = 1
		nBss++
	}
	k = "c" ch
	if (!((ch, bssid) in chanBss)) {
		chanBss[ch, bssid] = 1
		chanBssN[ch]++
	}
	chanObs[ch]++
	chanSeen[ch] = 1
	addSample(k, sig)

	if (!(ssid in netIdx)) {
		nNet++
		netIdx[ssid] = nNet
		netName[nNet] = ssid
	}
	n = netIdx[ssid]
	if (!((n, bssid) in netBss)) {
		netBss[n, bssid] = 1
		netBssN[n]++
	}
	netObs[n]++
	netChan[n, ch] = 1
	addSample("n" n, sig)
}

# Network numbers in order of strongest signal, ties by first sight.
function sortNets(   i, j, t) {
	for (i = 1; i <= nNet; i++)
		order[i] = i
	for (i = 2; i <= nNet; i++) {
		t = order[i]
		for (j = i - 1; j >= 1 && top["n" order[j]] < top["n" t]; j--)
			order[j + 1] = order[j]
		order[j + 1] = t
	}
}

function netLabel(n) {
	if (netName[n] == "")
		return "(hidden)"
	if (names)
		return netName[n]
	return "net" netNo[n]
}

function netChans(n, sep,   ch, s) {
	s = ""
	for (ch = 1; ch <= 196; ch++)
		if ((n, ch) in netChan)
			s = s (s == "" ? "" : sep) ch
	return s
}

function netBands(n,   ch, lo, hi) {
	lo = 0
	hi = 0
	for (ch = 1; ch <= 196; ch++)
		if ((n, ch) in netChan) {
			if (ch <= 14)
				lo = 1
			else
				hi = 1
		}
	return lo && hi ? "2.4+5" : (lo ? "2.4" : "5")
}

function scanReport(   ch, i, n, nc, k, cnn) {
	if (obs == 0) {
		if (fmt == "csv")
			print "kind,name,channel,band,bss,strongest_dbm,median_dbm,rows,calibrated"
		else {
			print "rf-survey scan: no network in the scan output" (bad + skipped > 0 ? " (" bad + 0 " bad row(s), " skipped + 0 " skipped line(s))" : "")
			print notice()
		}
		exit 3
	}
	sortNets()
	cnn = 0
	for (i = 1; i <= nNet; i++) {
		n = order[i]
		if (netName[n] != "")
			netNo[n] = ++cnn
	}
	for (ch = 1; ch <= 196; ch++)
		if (ch in chanSeen)
			nc++
	if (fmt == "csv") {
		print "kind,name,channel,band,bss,strongest_dbm,median_dbm,rows,calibrated"
		for (ch = 1; ch <= 196; ch++) {
			if (!(ch in chanSeen))
				continue
			k = "c" ch
			print "channel,," ch "," bandOf(ch) "," chanBssN[ch] "," top[k] "," num(medianOf(k, chanObs[ch])) "," chanObs[ch] ",no"
		}
		for (i = 1; i <= nNet; i++) {
			n = order[i]
			k = "n" n
			print "network," csvq(netLabel(n)) "," netChans(n, "+") "," netBands(n) "," netBssN[n] "," top[k] "," num(medianOf(k, netObs[n])) "," netObs[n] ",no"
		}
		return
	}
	print "rf-survey scan: " obs " row(s) of " nBss " BSS on " nc " channel(s)" (scans > 0 ? " from " scans " scan(s)" : "")
	print notice()
	print "Rows are lines of the scan cache of net80211, not independent measurements: a BSS can stay in the cache between scans, and a signal may be an average."
	if (bad + skipped > 0)
		print "Not read: " bad + 0 " bad row(s), " skipped + 0 " skipped line(s)."
	print ""
	print "Per channel (dBm)"
	printf "%5s %-5s %4s %9s %7s %8s\n", "chan", "band", "BSS", "strongest", "median", "rows"
	for (ch = 1; ch <= 196; ch++) {
		if (!(ch in chanSeen))
			continue
		k = "c" ch
		printf "%5d %-5s %4d %9s %7s %8d\n", ch, bandOf(ch), chanBssN[ch], top[k], num(medianOf(k, chanObs[ch])), chanObs[ch]
	}
	print ""
	print "Per network (dBm)" (names ? "" : ", names masked; CYWFM_SHOW_NAMES=1 shows them")
	printf "%-24s %-6s %4s %9s %7s %8s  %s\n", "network", "band", "BSS", "strongest", "median", "rows", "channels"
	for (i = 1; i <= nNet; i++) {
		n = order[i]
		k = "n" n
		printf "%-24s %-6s %4d %9s %7s %8d  %s\n", netLabel(n), netBands(n), netBssN[n], top[k], num(medianOf(k, netObs[n])), netObs[n], netChans(n, ",")
	}
}

# ---- monitor ------------------------------------------------------------

# The Wi-Fi channel of a frequency in MHz, 0 when it is none.
function freqChan(f) {
	if (f >= 2412 && f <= 2472 && (f - 2407) % 5 == 0)
		return (f - 2407) / 5
	if (f == 2484)
		return 14
	if (f >= 5160 && f <= 5885 && f % 5 == 0)
		return (f - 5000) / 5
	return 0
}

function monLine(   i, f, ch, tok, val, hasSig, lo) {
	if ($0 ~ /^# channel [0-9]+$/) {
		cur = $3 + 0
		visited[cur] = 1
		return
	}
	if ($0 ~ /^[ \t]*$/)
		return
	if ($1 !~ /^[0-9][0-9]:[0-9][0-9]:[0-9][0-9]/) {
		other++
		return
	}
	frames++
	f = ""
	hasSig = 0
	for (i = 2; i <= NF; i++) {
		if ($i == "MHz" && $(i - 1) ~ /^[0-9]+$/)
			f = $(i - 1)
		if ($i ~ /dBm$/ && $(i + 1) == "signal") {
			hasSig = 1
			tok = $i
			val = substr(tok, 1, length(tok) - 3)
		}
	}
	if (f != "")
		ch = freqChan(f + 0)
	else
		ch = cur
	if (ch == 0 || ch == "") {
		noChan++
		return
	}
	chanFrames[ch]++
	chanSeen[ch] = 1
	if (!hasSig) {
		chanNoSig[ch]++
		return
	}
	if (val !~ /^-[1-9][0-9]*$/ || val + 0 < -127) {
		chanBad[ch]++
		return
	}
	val += 0
	chanSig[ch]++
	sigTotal++
	addSample("c" ch, val)
	lo = -bin * int((-val + bin - 1) / bin)
	hist[ch, lo]++
	if (!(ch in loMin) || lo < loMin[ch])
		loMin[ch] = lo
	if (!(ch in loMax) || lo > loMax[ch])
		loMax[ch] = lo
	if (hist[ch, lo] > histMax[ch])
		histMax[ch] = hist[ch, lo]
}

function monReport(   ch, lo, nv, n, w, bar, k) {
	for (ch = 1; ch <= 196; ch++)
		if (ch in visited || ch in chanSeen)
			nv++
	if (fmt == "csv") {
		print "channel,band,bin_low_dbm,bin_high_dbm,frames,calibrated"
		for (ch = 1; ch <= 196; ch++) {
			if (!(ch in visited || ch in chanSeen))
				continue
			if (!(ch in loMin)) {
				print ch "," bandOf(ch) ",,,0,no"
				continue
			}
			for (lo = loMin[ch]; lo <= loMax[ch]; lo += bin)
				print ch "," bandOf(ch) "," lo "," (lo + bin - 1) "," (hist[ch, lo] + 0) ",no"
		}
		if (sigTotal == 0)
			exit 3
		return
	}
	for (ch = 1; ch <= 196; ch++) {
		nNo += chanNoSig[ch]
		nBad += chanBad[ch]
	}
	print "rf-survey monitor: " nv + 0 " channel(s), " frames + 0 " frame(s), " sigTotal + 0 " with a signal"
	print "Without a signal field: " nNo + 0 ", unreadable signal: " nBad + 0 ", without a channel: " noChan + 0 ", other lines: " other + 0 "."
	print notice()
	print "Histogram bins are " bin " dBm wide; the first column is the weakest value of a bin."
	for (ch = 1; ch <= 196; ch++) {
		if (!(ch in visited || ch in chanSeen))
			continue
		print ""
		if (!(ch in loMin)) {
			print "chan " ch " (" bandOf(ch) " GHz): " (chanFrames[ch] + 0) " frame(s), none with a signal"
			continue
		}
		k = "c" ch
		print "chan " ch " (" bandOf(ch) " GHz): " (chanFrames[ch] + 0) " frame(s), " chanSig[ch] " with a signal, strongest " top[k] ", median " num(medianOf(k, chanSig[ch])) " dBm"
		for (lo = loMin[ch]; lo <= loMax[ch]; lo += bin) {
			n = hist[ch, lo] + 0
			w = int(n * 40 / histMax[ch])
			if (n > 0 && w < 1)
				w = 1
			bar = ""
			while (length(bar) < w)
				bar = bar "#"
			printf "  %5d..%-5d %7d %s\n", lo, lo + bin - 1, n, bar
		}
	}
	if (sigTotal == 0)
		exit 3
}

BEGIN {
	if (bin + 0 < 1)
		bin = 5
	bin += 0
	cur = ""
}

{
	if (mode == "scan")
		scanLine()
	else
		monLine()
}

END {
	if (mode == "scan")
		scanReport()
	else
		monReport()
}
