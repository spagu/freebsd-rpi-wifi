# SPDX-License-Identifier: BSD-2-Clause
#
# Counts the first join of each module load in a syslog or test log.
# Run it through tools/join-count.sh.  Input lines carry "cywfm: ..."
# messages, with a "Mon DD HH:MM:SS host kernel:" or "HH:MM:SS" prefix
# or none, and the "---<<BOOT>>---" line of a restart.  Variables:
#   mode=table|summary   one line per load, or the totals (default table)
#   mode=cycle           one "join-summary:" line for the last load of the
#                        input (tools/join-summary.sh; format in
#                        docs/development.md)
#   stream=1             one log in several files (oldest first): loads and
#                        boots carry over from file to file
#
# The cycle line ends with busy=N, the "cywfm: scan N not started: errno 16"
# lines of the load: scans the firmware refused as busy.
#
# A load starts at "cywfm: version V," and counts when "wlan0 created"
# follows.  An attempt starts at "join started: ... channel N" and ends
# with "event join result: status 0" (success) or the first
# "join failed: ..." line.  A load is cut, and left out of the totals, when
# a join result has no start or the first attempt has no result.

function secs(s,    a) {		# HH:MM:SS of the line, -1 when none
	if (match(s, /[0-9][0-9]:[0-9][0-9]:[0-9][0-9]/) == 0)
		return -1
	split(substr(s, RSTART, 8), a, ":")
	return a[1] * 3600 + a[2] * 60 + a[3]
}

function band(ch) {
	return ch == "" ? "-" : (ch + 0 <= 14 ? "2.4GHz" : "5GHz")
}

function cause(line,    n) {	# the cause of a failed attempt
	if (match(line, /authentication status [0-9]+/) > 0) {
		n = substr(line, RSTART + 22, RLENGTH - 22) + 0
		return n == 2 ? "auth-timeout" : n == 5 ? "auth-noack" : \
		    n == 4 ? "auth-abort" : n == 6 ? "auth-unsolicited" : "auth-other"
	}
	if (match(line, /association status [0-9]+/) > 0) {
		n = substr(line, RSTART + 19, RLENGTH - 19) + 0
		return n == 2 ? "assoc-timeout" : n == 5 ? "assoc-noack" : "assoc-other"
	}
	return "join-other"
}

function endAttempt(r) {		# the result of the attempt that is open
	chain = chain (chain == "" ? "" : ",") curCh ":" r
	pend = 0
	if (r == "none" || firstOk)
		return
	bandKey[band(curCh)] = 1
	att[band(curCh), r == "ok" ? "ok" : "fail"]++
	if (r != "ok")
		attCause[band(curCh), r]++
}

function since(t) {		# seconds from "wlan0 created", "-" when not known
	if (t < 0 || createSecs < 0 || replayed)
		return "-"		# a boot load carries the stamp of the boot
	t -= createSecs
	return (t < 0 || t > 600) ? "-" : t	# the clock was set in between
}

# The "first=" word of the join-summary line.
function firstWord(res) {
	if (res == "ok" || res == "auth-timeout" || res == "auth-noack" || \
	    res == "assoc-timeout" || res == "assoc-noack" || res == "cut" || \
	    res == "none")
		return res
	return "other"
}

function summary(res, ok) {
	return sprintf("join-summary: start=%s version=%s first=%s attempts=%d ok_attempt=%s ok_secs=%s busy=%d", \
	    stamp, ver, firstWord(res), attempts, ok, since(okSecs), busy)
}

function closeLoad(why,    res, ok, row) {
	if (!open)
		return
	if (pend)
		endAttempt("none")
	open = 0
	if (!created) {
		last = summary("none", "-")	# stopped before net80211
		return			# not a join load
	}
	nCreated++
	if (attempts == 0 && !cut) {
		nNoJoin++
		last = summary("none", "-")
		return
	}
	if (cut || res1 == "") {
		nCut++
		res = "cut"
	} else {
		res = res1
	}
	ok = firstOk > 0 ? firstOk : "-"
	last = summary(res, ok)
	row = sprintf("%d %s %s %s %s %s %s %s %s %s %s %s", ++n, stamp, ver, how, \
	    band(ch1), ch1 == "" ? "-" : ch1, res, attempts, ok, \
	    since(okSecs), since(joinSecs), chain)
	if (mode == "table")
		print row
	if (res == "cut")
		return
	nUsed++
	k = res == "ok" ? "ok" : "fail"
	tot[k]++
	byAfter[how, k]++
	byBand[band(ch1), k]++
	byVer[ver, k]++
	byCause[res]++
	if (res != "ok" && firstOk > 0)
		failThenOk++
	keyAfter[how] = keyBand[band(ch1)] = keyVer[ver] = 1
	if (res != "ok")
		keyCause[res] = 1
}

function openLoad(v, again) {
	closeLoad("next")
	open = 1; created = 0; cut = 0; attempts = 0; res1 = ""; firstOk = 0; busy = 0
	okSecs = joinSecs = createSecs = -1; ch1 = ""; chain = ""; pend = 0
	ver = v; stamp = "-"
	if (match($0, /^[A-Z][a-z][a-z] +[0-9]+ [0-9:]+/)) {
		stamp = substr($0, RSTART, RLENGTH); gsub(/ +/, "_", stamp)
	} else if (match($0, /[0-9][0-9]:[0-9][0-9]:[0-9][0-9]/)) {
		stamp = substr($0, RSTART, RLENGTH)
	}
	if (again) {			# wlan0 destroyed and created in the same load
		replayed = 0; how = how2 = "recreate"
		return
	}
	sinceBootLoads++
	replayed = (sinceBoot && secs($0) == bootSecs && sinceBootLoads == 1)
	how = replayed ? "boot-rc" : (sinceBootLoads == 1 ? "boot-manual" : "reload")
	how2 = sinceBootLoads == 1 ? "first-after-boot" : "reload"
}

BEGIN { if (mode == "") mode = "table" }
FNR == 1 && !stream { closeLoad("eof"); sinceBoot = 0; sinceBootLoads = 0 }

/---<<BOOT>>---/ {
	closeLoad("boot")
	sinceBoot = 1; sinceBootLoads = 0; bootSecs = secs($0)
	next
}
/cywfm: version [^ ,]+,/ {
	v = $0; sub(/.*cywfm: version /, "", v); sub(/,.*/, "", v)
	openLoad(v)
	next
}
!/cywfm: / { next }
/cywfm: wlan0 created/ {
	if (open && created)
		openLoad(ver, 1)
	else if (!open) {		# the version line is not in the log
		openLoad("?"); cut = 1
	}
	created = 1; createSecs = secs($0)
	next
}
/cywfm: scan [0-9]+ not started: errno 16/ {
	if (open)
		busy++
	next
}
/cywfm: join started:/ {
	if (!open)
		next
	if (pend)
		endAttempt("none")	# the attempt before has no result in the log
	attempts++; pend = 1; curCh = $NF
	if (attempts == 1) {
		ch1 = curCh; joinSecs = secs($0)
	}
	next
}
/cywfm: (event authentication|join failed|event join result)/ && attempts == 0 && open {
	cut = 1; next
}
/cywfm: join failed:/ && open && pend {
	c = cause($0)
	if (attempts == 1)
		res1 = c
	endAttempt(c)
	next
}
/cywfm: (event join result: status 0|join: association status 0)/ && open {
	if (pend) {
		if (attempts == 1)
			res1 = "ok"
		endAttempt("ok")
	}
	if (!firstOk) {
		firstOk = attempts; okSecs = secs($0)
	}
	next
}
END { closeLoad("end")
	if (mode == "cycle") {
		print (last != "" ? last : "join-summary: start=- version=- first=none attempts=0 ok_attempt=- ok_secs=- busy=0")
		exit
	}
	if (mode != "summary")
		exit
	printf "wlan0 creations %d (loads and recreations), no join attempt %d, cut %d, counted %d\n", \
	    nCreated, nNoJoin, nCut, nUsed
	printf "first join failed in %d of %d, ok %d; failed first, joined later %d\n", \
	    tot["fail"], nUsed, tot["ok"], failThenOk
	for (c in keyCause)
		printf "first join cause %s %d\n", c, byCause[c]
	for (c in keyAfter)
		printf "first join, load %s: failed %d of %d\n", c, byAfter[c, "fail"], byAfter[c, "fail"] + byAfter[c, "ok"]
	for (c in keyBand)
		printf "first join, band %s: failed %d of %d\n", c, byBand[c, "fail"], byBand[c, "fail"] + byBand[c, "ok"]
	for (c in keyVer)
		printf "first join, version %s: failed %d of %d\n", c, byVer[c, "fail"], byVer[c, "fail"] + byVer[c, "ok"]
	for (c in bandKey)
		printf "attempts to first success, band %s: failed %d of %d\n", c, att[c, "fail"], att[c, "fail"] + att[c, "ok"]
	for (k in attCause) {
		split(k, a, SUBSEP)
		printf "attempts to first success, band %s cause %s %d\n", a[1], a[2], attCause[k]
	}
}
