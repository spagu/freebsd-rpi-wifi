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

joinSyslog=${CYWFM_SYSLOG:-/var/log/messages}
joinAwk=$(cd "$(dirname "$0")" && pwd)/join-count.awk

joinLines() {
	[ -r "$1" ] || { echo 0; return; }
	n=$(wc -l < "$1" | tr -d ' ')
	echo "${n:-0}"
}

joinSyslogMark() {
	joinLines "$joinSyslog"
}

joinSummary() {
	if [ ! -r "$joinAwk" ]; then
		echo "join-summary: not available (tools/join-count.awk missing)"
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
