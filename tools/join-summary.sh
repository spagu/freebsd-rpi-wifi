# SPDX-License-Identifier: BSD-2-Clause
#
# Sourced by tools/reload-test.sh and tools/irqfix-test.sh (not run on its
# own): one "join-summary:" line per cycle from the syslog, which keeps
# what the kernel's message buffer loses when it wraps.  Written,
# host-tested (tests/test_join_summary.sh), not run on a board.
#
#   joinSyslogMark          prints the number of lines in the syslog; call
#                           it before kldload and keep the number
#   joinSummary MARK        prints the line for the loads since MARK
#
# The classification is tools/join-count.awk (mode=cycle), the same as in
# tools/join-count.sh.  The line has no SSID, MAC or IP address: only the
# start time and version of the load and the counts below.  Format:
#   join-summary: start=Mon_DD_HH:MM:SS version=V first=R attempts=N ok_attempt=K ok_secs=S
# R is ok, auth-timeout, auth-noack, assoc-timeout, assoc-noack, other,
# cut (a join result with no start in the log) or none (no join seen);
# N all attempts of the load, K the attempt of the first success and S the
# seconds from "wlan0 created" to it, "-" when there was none or it is not
# known.  Variables: CYWFM_SYSLOG (default /var/log/messages),
# CYWFM_SUMMARY_WAIT (seconds to wait for syslogd before reading, default 2).
#
# join-count.awk is looked for next to this file.  A POSIX sh does not say
# which file a "." command reads, so the directories tried, in this order,
# are: $joinToolsDir (set it before the "." when the script knows where it
# keeps this file), $CYWFM_TOOLS, the directory of this file where the shell
# tells it (bash: BASH_SOURCE), the directory of $0 (the script that
# sources this file, or this file when it is run), the current directory and
# its tools/ subdirectory.  A wrapper in another directory then works with
# CYWFM_TOOLS=<tools directory> or from the checkout.  When none has the
# file, joinSummary prints one line that names every path it tried.

joinSyslog=${CYWFM_SYSLOG:-/var/log/messages}
joinAwk=
joinTried=

# Sets joinAwk to the first join-count.awk found, else leaves it empty
# and joinTried holds the paths looked at.  Directories are made absolute
# now, so a later cd does not change the answer.
joinLocate() {
	joinSelf=
	eval 'joinSelf=${BASH_SOURCE:-}'
	[ -z "$joinSelf" ] || joinSelf=$(dirname "$joinSelf")
	for joinD in "${joinToolsDir:-}" "${CYWFM_TOOLS:-}" "$joinSelf" \
	    "$(dirname "$0")" "$PWD" "$PWD/tools"; do
		[ -n "$joinD" ] || continue
		joinAbs=$(cd "$joinD" 2>/dev/null && pwd) && joinD=$joinAbs
		joinTried="$joinTried $joinD/join-count.awk"
		if [ -r "$joinD/join-count.awk" ]; then
			joinAwk=$joinD/join-count.awk
			return 0
		fi
	done
	return 1
}
joinLocate || :

joinLines() {
	[ -r "$1" ] || { echo 0; return; }
	n=$(wc -l < "$1" | tr -d ' ')
	echo "${n:-0}"
}

joinSyslogMark() {
	joinLines "$joinSyslog"
}

joinSummary() {
	if [ -z "$joinAwk" ] || [ ! -r "$joinAwk" ]; then
		echo "join-summary: not available (join-count.awk not found, tried:${joinTried:- no directory}; set CYWFM_TOOLS to the tools directory)"
		return 0
	fi
	sleep "${CYWFM_SUMMARY_WAIT:-2}"
	from=${1:-0}
	now=$(joinLines "$joinSyslog")
	# A syslog rotated in the cycle is shorter than the mark: read it all.
	[ "$now" -ge "$from" ] || from=0
	{ [ ! -r "$joinSyslog" ] || tail -n +$((from + 1)) "$joinSyslog"; } |
	    awk -v mode=cycle -f "$joinAwk" |
	    sed -E 's/([0-9a-f]{2}:){5}[0-9a-f]{2}/xx:xx:xx:xx:xx:xx/g'
}
