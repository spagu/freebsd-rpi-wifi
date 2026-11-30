# SPDX-License-Identifier: BSD-2-Clause
#
# What puts a board back, read by tools/hostap-test.sh (not run alone): the
# run tag with its dead-man, the way home to the home network, and the role
# `home' that does it alone.

# A tag names one run.  Its dead-man file (the watchdog's pid) and its done
# file stay behind a run, so a second run with the tag is refused before it
# touches the board: an old dead-man still asleep would fire into the new
# run (measured: it restarted the BSS of a later run).
guardBegin() {
	[ -n "$tag" ] || return 0
	gDead=$pre-$tag.dead; gDone=$pre-$tag.done; gSup=$pre-$tag.sup
	if [ -e "$gDead" ] || [ -e "$gDone" ]; then
		gFiles=
		[ ! -e "$gDead" ] || gFiles=" $gDead"
		[ ! -e "$gDone" ] || gFiles="$gFiles $gDone"
		echo "$0: tag $tag was used; to use it again: rm$gFiles (or take a new tag; nothing is removed here)" >&2
		[ ! -e "$gDead" ] || echo "$0: $gDead holds the pid of a dead-man that may still sleep: kill \$(cat $gDead) first, or it fires into the new run" >&2
		exit 1
	fi
	# The watchdog is a background shell, not timeout(1), which waits for
	# every descendant and so for the daemons the run restarts.  After the
	# limit, unless the run ended: stop the run (its restore runs), then
	# put the board home whatever is left.
	# The stop hold of -X starts: 2 stops in each of the tries.
	stopSum=0; [ "$scen" != starts ] || stopSum=$((stopHold * 2 * ${count:-5}))
	lim=${limit:-$((secs + hold + stopSum + 900))}
	# daemon(8) stays as the supervisor of its child: -P records the
	# supervisor, -p the shell, and guardEnd ends both and the sleep.
	daemon -f -P "$gSup" -p "$gDead" sh -c "sleep $lim; [ -e $gDone ] && exit 0; kill $$ 2>/dev/null; sleep 20; kill -9 $$ 2>/dev/null; sh $HERE/hostap-test.sh home -c $country >> $pre-deadman.log 2>&1; touch $gDone"
}

# guardKill pidfile text [kids]: signal the pid in the file only while its
# command line still holds text (a stale file must not hit another
# process); with kids, the children of that pid (the sleep) go first.
guardKill() {
	gp=$(cat "$1" 2>/dev/null)
	case $gp in ""|*[!0-9]*) return 1 ;; esac
	case $(ps -o command= -p "$gp" 2>/dev/null) in *"$2"*) ;; *) return 1 ;; esac
	[ -z "${3:-}" ] || pkill -P "$gp" 2>/dev/null
	kill "$gp" 2>/dev/null
}

# A clean end: the dead-man is ended (shell, its sleep and the daemon
# supervisor, none left behind), the tag is spent, the line the host side
# waits for goes to the progress file.  The done file comes first: a shell
# that wakes when its sleep is killed sees it and exits.
guardEnd() {
	[ -n "$tag" ] || return 0
	touch "$gDone"
	guardKill "$gDead" "$gDone" kids
	guardKill "$gSup" "daemon:"
	rm -f "$gDead" "$gSup"
	echo "$(date +%T) $tag $role finished" >> "$pre-progress.txt"
}

# Associated, with an address that is not the test network's.  Nothing
# but the status is read: the network name is not for the log.
homeOk() {
	hi=$(ifconfig wlan0 2>/dev/null)
	case $hi in *"status: associated"*) ;; *) return 1 ;; esac
	echo "$hi" | awk '$1 == "inet" && $2 !~ /^192\.0\.2\./ { f = 1 } END { exit !f }'
}

# Back on the home network with the module that is loaded: devd running,
# wlan0 from rc.conf, up to 4 tries of 45 s.
restoreHome() {
	service devd onestatus > /dev/null 2>&1 || service devd start > /dev/null 2>&1
	ht=1
	while [ "$ht" -le 4 ]; do
		kldstat -q -m cywfm || kldload cywfm
		ifconfig wlan0 > /dev/null 2>&1 ||
		    ifconfig wlan0 create wlandev cywfm0 ${country:+country $country}
		service netif start wlan0 > /dev/null 2>&1
		hw=0
		while [ "$hw" -lt 9 ]; do
			sleep 5
			if homeOk; then say "restore: home network back, try $ht"; return 0; fi
			hw=$((hw + 1))
		done
		say "restore: home network not back, try $ht"
		service netif stop wlan0 > /dev/null 2>&1
		ifconfig wlan0 destroy 2>/dev/null
		ht=$((ht + 1))
	done
	return 1
}

# `home': what a run that was killed leaves is stopped, the boot module
# (-m) goes in when given, and the board joins its home network.  Run it
# detached, from the serial console, or by the dead-man.
roleHome() {
	: > "$log"
	say "home on $(uname -srm)"
	pkill -x hostapd 2>/dev/null; pkill -x wpa_supplicant 2>/dev/null
	service netif stop wlan0 > /dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	if [ -n "$module" ]; then
		if kldstat -q -m cywfm; then kldunload cywfm || fail "kldunload cywfm"; fi
		sleep 2
		kldload "$module" || fail "kldload $module"
		sleep 3
	fi
	if [ -n "${CYWFM_XAUTH_OFF:-}" ] && kldstat -q -m wlan_xauth; then
		kldunload wlan_xauth && say "home: wlan_xauth unloaded"
	fi
	restoreHome || fail "home network not back"
	say "home: module $(get version)"
	rm -f "$kfile" "$kfile".*
	say "end: $([ "$fails" -eq 0 ] && echo passed || echo "$fails FAILED"), log in $log"
	[ "$fails" -eq 0 ]
}
