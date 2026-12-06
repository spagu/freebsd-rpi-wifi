# SPDX-License-Identifier: BSD-2-Clause
#
# Sourced by tools/reload-test.sh and tools/irqfix-test.sh (not run on its
# own): one "join-summary:" line per cycle from the syslog, which keeps
# what the kernel's message buffer loses when it wraps.  Written,
# host-tested (tests/test_join_summary.sh), not run on a board.
#
#   joinSyslogMark          prints the mark of the syslog, INODE:LINES (0
#                           when there is no syslog); call it before
#                           kldload and keep it
#   joinSince MARK          prints the syslog lines written since MARK
#   joinRotated MARK        prints the file the syslog was rotated to since
#                           MARK, nothing when it was not rotated
#   joinSummary MARK        prints the line for the loads since MARK
#
# newsyslog(8) runs from cron at the full hour and rotates the syslog by
# size, also in the middle of a cycle: the lines from before the rotation
# are then in messages.0 (or messages.0.bz2 and the like), and the new file
# is shorter than the mark.  joinSince sees the rotation by the inode (or,
# for a mark with no inode, by the line count) and prints the rest of the
# rotated file before the new one.  A plain line count is still taken as a
# mark.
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

# The inode of file $1, empty when there is none.
joinInode() {
	[ -e "$1" ] || return 0
	ls -di "$1" | awk '{ print $1 }'
}

joinSyslogMark() {
	if [ -r "$joinSyslog" ]; then
		echo "$(joinInode "$joinSyslog"):$(joinLines "$joinSyslog")"
	else
		echo 0
	fi
}

# The line count of mark $1 (INODE:LINES or LINES).
joinMarkLines() {
	echo "${1##*:}"
}

# The inode of mark $1, empty for a plain line count.
joinMarkInode() {
	case $1 in
	*:*) echo "${1%%:*}" ;;
	esac
}

joinRotated() {
	jrIno=$(joinMarkInode "$1")
	jrNow=$(joinInode "$joinSyslog")
	if [ -n "$jrIno" ]; then
		[ "$jrIno" != "$jrNow" ] || return 0
	else
		[ "$(joinLines "$joinSyslog")" -lt "$(joinMarkLines "$1")" ] ||
		    return 0
	fi
	# The plain file first: the compressed one may still be written.
	for jrF in "$joinSyslog.0" "$joinSyslog.0.bz2" "$joinSyslog.0.gz" \
	    "$joinSyslog.0.xz" "$joinSyslog.0.zst"; do
		if [ -r "$jrF" ]; then
			echo "$jrF"
			return 0
		fi
	done
	echo "(rotated file not found)"
}

# Prints file $1, uncompressed.
joinCat() {
	case $1 in
	*.bz2) bzcat "$1" ;;
	*.gz) gzip -dc "$1" ;;
	*.xz) xz -dc "$1" ;;
	*.zst) zstd -dcq "$1" ;;
	*) cat "$1" ;;
	esac
}

joinSince() {
	jsFrom=$(joinMarkLines "${1:-0}")
	jsOld=$(joinRotated "${1:-0}")
	if [ -n "$jsOld" ]; then
		[ ! -r "$jsOld" ] || joinCat "$jsOld" | tail -n +$((jsFrom + 1))
		jsFrom=0
	fi
	# Same file, but shorter than the mark (truncated): read it all.
	[ "$(joinLines "$joinSyslog")" -ge "$jsFrom" ] || jsFrom=0
	[ ! -r "$joinSyslog" ] || tail -n +$((jsFrom + 1)) "$joinSyslog"
}

joinSummary() {
	if [ -z "$joinAwk" ] || [ ! -r "$joinAwk" ]; then
		echo "join-summary: not available (join-count.awk not found, tried:${joinTried:- no directory}; set CYWFM_TOOLS to the tools directory)"
		return 0
	fi
	sleep "${CYWFM_SUMMARY_WAIT:-2}"
	joinSince "${1:-0}" |
	    awk -v mode=cycle -f "$joinAwk" |
	    sed -E 's/([0-9a-f]{2}:){5}[0-9a-f]{2}/xx:xx:xx:xx:xx:xx/g'
}
