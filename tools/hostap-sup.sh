# SPDX-License-Identifier: BSD-2-Clause
#
# The wpa_supplicant of tools/hostap-test.sh (read by it, not run alone):
# its start, the control socket and the wait for it to leave.  It uses say,
# fail, file, debug, pre and pidfiles of the main file.

# supStart: the one place that starts the supplicant, the pid file of the
# run written either way.  Without -D it goes to the background with -B and
# writes the pid file itself (-P).  The base wpa_supplicant has no -f: the
# debug log is its standard output, so with -D it runs in the background of
# this shell, which does not write a pid file: `$!' is recorded here.  The
# stop is stopPids (main file) for both.
supStart() {
	pidfiles="$pidfiles $pre-wpa.pid"
	if [ "$debug" -eq 0 ]; then
		wpa_supplicant -B -i wlan0 -c "$file" -P "$pre-wpa.pid"
	else
		wpa_supplicant -i wlan0 -c "$file" -dd -t > "$pre-wpa.log" 2>&1 &
		echo "$!" > "$pre-wpa.pid"
	fi
}

# The control socket of the supplicant on wlan0: CYWFM_CTRL_DIR, else the
# ctrl_interface line of the -f file, else /var/run/wpa_supplicant.
supSocket() {
	cd0=${CYWFM_CTRL_DIR:-$(sed -n 's/^ctrl_interface=\(DIR=\)\{0,1\}\([^ ]*\).*/\2/p' "$file" 2>/dev/null | head -n 1)}
	echo "${cd0:-/var/run/wpa_supplicant}/wlan0"
}

# supWait pid socket label: after the kill, fails at once when no pid was
# recorded (supStart writes it); else polls once a second until the
# process $1 is gone and the socket file $2 with it, up to CYWFM_SUP_WAIT s
# (20).  A supplicant that is still there holds the socket, and the next
# join then fails with "Failed to add interface wlan0" (measured, run ap6:
# 3 s or more to leave).  Each late case is its own failure; a process that
# does not leave is killed with -9 so the next join can start.
supWait() {
	su=0; sl=${CYWFM_SUP_WAIT:-20}
	[ -n "$1" ] || { fail "$3: supplicant pid unknown, not stopped by the kit"; return 1; }
	while :; do
		sa=0; ! kill -0 "$1" 2>/dev/null || sa=1
		[ "$sa" -eq 1 ] || [ -e "$2" ] || break
		if [ "$su" -ge "$sl" ]; then
			if [ "$sa" -eq 1 ]; then
				fail "$3: supplicant still running after $su s"
				kill -9 "$1" 2>/dev/null; say "$3: supplicant killed with -9"
			else
				fail "$3: control socket still there after $su s"
			fi
			return 1
		fi
		sleep 1
		su=$((su + 1))
	done
	say "$3: supplicant gone after $su s"
}
