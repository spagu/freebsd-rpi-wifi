# SPDX-License-Identifier: BSD-2-Clause
#
# Checks after a step of tools/hostap-test.sh, read by it (not run alone):
# the wait for a stopped supplicant and its control socket, and the verdict
# on a ping.  It uses say, fail, file and pingMin of the main file.

# The control socket of the supplicant on wlan0: CYWFM_CTRL_DIR, else the
# ctrl_interface line of the -f file, else /var/run/wpa_supplicant.
supSocket() {
	cd0=${CYWFM_CTRL_DIR:-$(sed -n 's/^ctrl_interface=\(DIR=\)\{0,1\}\([^ ]*\).*/\2/p' "$file" 2>/dev/null | head -n 1)}
	echo "${cd0:-/var/run/wpa_supplicant}/wlan0"
}

# supWait pid socket label: after the kill, polls once a second until the
# process $1 is gone and the socket file $2 with it, up to CYWFM_SUP_WAIT s
# (20).  A supplicant that is still there holds the socket, and the next
# join then fails with "Failed to add interface wlan0" (measured, run ap6:
# 3 s or more to leave).  Each late case is its own failure; a process that
# does not leave is killed with -9 so the next join can start.
supWait() {
	su=0; sl=${CYWFM_SUP_WAIT:-20}
	while :; do
		sa=0; [ -z "$1" ] || ! kill -0 "$1" 2>/dev/null || sa=1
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

# pingCheck label summary: says "pings N of M" from a ping summary line and
# fails when fewer than pingMin percent were answered (-P, default 100).
pingCheck() {
	pk=$(echo "$2" | awk '/transmitted/ { for (i = 1; i < NF - 1; i++) {
	    if ($(i + 1) == "packets" && $(i + 2) == "transmitted,") t = $i
	    if ($(i + 1) == "packets" && $(i + 2) == "received,") r = $i }
	    print r + 0, t + 0 }')
	if [ -z "$pk" ] || [ "${pk#* }" -eq 0 ]; then fail "$1: no ping summary"; return; fi
	say "$1: pings ${pk% *} of ${pk#* }"
	[ $((${pk% *} * 100)) -ge $((${pk#* } * pingMin)) ] ||
	    fail "$1: pings lost: ${pk% *} of ${pk#* } answered, $pingMin % needed"
}
