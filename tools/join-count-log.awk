# SPDX-License-Identifier: BSD-2-Clause
#
# Counts the first join of each module load from the "join-summary:" lines
# that tools/reload-test.sh and tools/irqfix-test.sh write to their test
# logs (one per cycle; format in docs/development.md).  Run it through
# tools/join-count.sh -l.  Variable:
#   mode=table|summary   one line per cycle, or the totals (default summary)
# The line's prefix (a time, "cycle N:") is ignored.

function field(name,    m) {
	if (match($0, name "=[^ ]*") == 0)
		return "-"
	m = substr($0, RSTART + length(name) + 1, RLENGTH - length(name) - 1)
	return m == "" ? "-" : m
}

BEGIN { if (mode == "") mode = "summary" }

/join-summary: / {
	n++
	first = field("first"); ver = field("version")
	if (mode == "table")
		print n, field("start"), ver, first, field("attempts"), \
		    field("ok_attempt"), field("ok_secs")
	if (first == "none") { nNone++; next }
	if (first == "cut") { nCut++; next }
	nUsed++
	k = first == "ok" ? "ok" : "fail"
	tot[k]++
	byVer[ver, k]++; keyVer[ver] = 1
	if (k == "fail") {
		byCause[first]++
		if (field("ok_attempt") != "-")
			failThenOk++
	}
}
END {
	if (mode != "summary")
		exit
	printf "join summaries %d, no join seen %d, cut %d, counted %d\n", n, nNone, nCut, nUsed
	printf "first join failed in %d of %d, ok %d; failed first, joined later %d\n", \
	    tot["fail"], nUsed, tot["ok"], failThenOk
	for (c in byCause)
		printf "first join cause %s %d\n", c, byCause[c]
	for (c in keyVer)
		printf "first join, version %s: failed %d of %d\n", c, byVer[c, "fail"], byVer[c, "fail"] + byVer[c, "ok"]
}
