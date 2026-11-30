# SPDX-License-Identifier: BSD-2-Clause
#
# The hostapd start scenario of tools/hostap-test.sh (-X starts), read by it
# (not run alone).  Each start is counted in the kernel log lines since the
# last call (lmark, lnew of hostap-scen.sh); the lessons are in
# docs/development.md, "Access point runs with the test kit".

# The security the module names in "BSS started" for the hostapd file: its
# wpa= line (1 WPA, 3 both elements, else WPA2).
startSec() {
	case $(sed -n 's/^wpa=\([0-9]\).*/\1/p' "$file" | head -n 1) in
	1) echo WPA-PSK ;; 3) echo WPA/WPA2-PSK ;; *) echo WPA2-PSK ;;
	esac
}

# The wait limit after a start: -t, else CYWFM_START_WAIT, else 30 s, 60 s
# when hw.cywfm.debug is on (starts took 24 s and 39 s there on the Pi 4,
# with the console logging, run ap5; 13 s on the Zero 2 W; one first start
# took 18 s without debug on the Zero 2 W, run ap6, 1 of 12).  It is a limit,
# not a sleep: waitLog (hostap-read.sh) polls once a second and returns when
# the line is there.  -t is also a hold: the BSS is kept up for that long
# when the line came earlier.
startWait() {
	sd=$(getn debug)
	sw=30; [ "$sd" -eq 0 ] || sw=60
	sw=${CYWFM_START_WAIT:-$sw}; [ "$tSet" -eq 0 ] || sw=$secs
	say "wait limit after each start: $sw s, polled every second$([ "$sd" -eq 0 ] || echo " (hw.cywfm.debug is $sd)")"
	[ "$stopHold" -eq 0 ] || say "hold after each hostapd stop: $stopHold s"
}

# hostapd stopped, and the lines of the stop counted apart from the starts:
# a "BSS started ... open" after the stop is a BSS the module began without
# hostapd (sOpen is 1 then); the gate lines that follow each stop ("BSS not
# started: ... is not up and running", "... to INIT", "BSS not restarted
# open") are expected and only counted (gUp, gInit, gOpen).  After a start
# that was seen, or one that is late, it waits for the "to INIT" line (up
# to the limit), so the last line of this try is in before the next try
# marks its start, and a late "BSS started" of this try shows here and is
# never counted in the next.
stopCounted() {
	lmark stop
	hostapdDown
	if [ "$sExp" -eq 1 ]; then
		if sx=$(waitLog stop 'BSS not started: [^ ]* to INIT' "$sw"); then
			say "$1: stop lines complete after $sx s"
		else
			say "$1: no 'to INIT' line within $sx s of the stop"
		fi
	else
		sleep 2; dnew "$kfile.l-stop" > "$kfile.w"
	fi
	so=$(grep -c 'BSS started.*, open, ssid length' "$kfile.w")
	sOpen=0; [ "$so" -lt 1 ] || sOpen=1
	gUp=$((gUp + $(grep -c 'BSS not started: .* is not up and running' "$kfile.w")))
	gInit=$((gInit + $(grep -c 'BSS not started: [^ ]* to INIT' "$kfile.w")))
	gOpen=$((gOpen + $(grep -c 'BSS not restarted open' "$kfile.w")))
	if [ "$sLate" -eq 1 ] && grep -v ', open, ssid length' "$kfile.w" | grep -q 'BSS started'; then
		say "$1: late: the BSS started line of this try came after the limit of $sw s"
	fi
	say "$1: after hostapd stop: open BSS +$so"
}

# CYWFM_STOPHOLD seconds with hostapd down, after a stop and its lines, so a
# second board can scan while the access point is off.  The dead-man of
# hostap-guard.sh counts it.
stopHeld() {
	[ "$stopHold" -eq 0 ] || { sleep "$stopHold"; say "$1: hostapd down, held $stopHold s"; }
}

# One hostapd start: the log is polled for the BSS started line (with
# mixedrefused also the refusal) up to the limit, and the lines are counted:
# the wait and refusal lines, BSS started (and whether one carried the
# security of the file), ap_bss_failed before and after.  A start that took
# must not have raised ap_bss_failed; with -W mixedrefused the refusal is
# the pass.  Sets sOk to 1 for a good start, sExp to 1 when the stop that
# follows should print its lines (a start line was seen or is late).
startOnce() {
	lmark start; sf=$(getn ap_bss_failed)
	sOk=0; sExp=0; sLate=0
	hostapdUp
	[ "$chanFailed" -eq 0 ] || return
	sp='BSS started'; [ "$variant" != mixedrefused ] || sp='BSS started|BSS start refused'
	if sk=$(waitLog start "$sp" "$sw"); then
		sExp=1
		[ "$sk" -le "$slowest" ] || { slowest=$sk; slowName=$1; }
	else
		sk=$sw
	fi
	[ "$tSet" -eq 0 ] || [ "$sk" -ge "$sw" ] || sleep $((sw - sk))
	dnew "$kfile.l-start" >> "$kfile.w"
	sa=$(grep -c 'BSS start waits' "$kfile.w")
	sr=$(grep -c 'BSS start refused' "$kfile.w")
	ss=$(grep -c 'BSS started' "$kfile.w")
	se=$(grep -c "BSS started.*, $expSec, ssid length" "$kfile.w")
	sg=$(getn ap_bss_failed)
	say "$1: waits +$sa, refused +$sr, started +$ss, ap_bss_failed $sf -> $sg, hostapd processes $(pgrep -x hostapd | grep -c .), started as $expSec: $([ "$se" -ge 1 ] && echo yes || echo no), line after $sk s"
	grep 'BSS start refused' "$kfile.w" | tail -n 1 | cut -c1-300 > "$kfile.rf"
	[ ! -s "$kfile.rf" ] || say "  $(cat "$kfile.rf")"
	if [ "$sExp" -eq 0 ] && [ "$ss" -eq 0 ]; then
		sLate=1; sExp=1
		say "$1: no BSS started line within $sw s"
		startMiss "$1"
	fi
	if [ "$variant" = mixedrefused ]; then
		if [ "$sr" -ge 1 ] && [ "$ss" -eq 0 ]; then sOk=1; sExp=0; else fail "$1: not refused"; fi
	elif [ "$se" -lt 1 ]; then
		fail "$1: BSS not started as $expSec"
	elif [ "$sg" -gt "$sf" ]; then
		fail "$1: ap_bss_failed rose by $((sg - sf)) at a start that took"
	else
		sOk=1
	fi
}

# A start with no BSS line at the limit: one line with what wlan0 looked like
# then (the flags of its first line, status, channel), the module's
# ap_up_retries and ap_bss_failed and the gate lines counted so far, so UP
# without RUNNING (an up that was lost) shows without a rerun.
startMiss() {
	im=$(ifconfig wlan0 2>&1)
	fl=$(echo "$im" | sed -n 's/^wlan0:.*<\(.*\)>.*/\1/p' | head -n 1)
	iu=no; ir=no; lost=
	case ",$fl," in *,UP,*) iu=yes ;; esac
	case ",$fl," in *,RUNNING,*) ir=yes ;; esac
	[ "$iu:$ir" != yes:no ] || lost=" (up lost)"
	ist=$(echo "$im" | sed -n 's/^[[:space:]]*status: //p' | head -n 1)
	ich=$(echo "$im" | sed -n 's/.* channel \([0-9][0-9]*\).*/\1/p' | head -n 1)
	say "$1: interface at the limit: UP $iu, RUNNING $ir$lost, status ${ist:-none}, channel ${ich:-none}, ap_up_retries $(getn ap_up_retries), ap_bss_failed $(getn ap_bss_failed), gate lines so far: not-up $gUp, to-INIT $gInit, not-restarted-open $gOpen"
}

# -n hostapd starts (5): each on a fresh vap, then once more after a stop.
# With -t (a hold) and a client or none: the mixed-mode variants (-W).
# Counted apart: the first and the repeat start that took with the
# expected security, and the stops after which an open BSS appeared.
apStarts() {
	sn=${count:-5}; si=1; o1=0; o2=0; on=0; om=0; gUp=0; gInit=0; gOpen=0
	expSec=$(startSec); startWait; slowest=0; slowName=
	g0=$(getn ap_bss_failed)
	while [ "$si" -le "$sn" ]; do
		apMake || return
		ifconfig wlan0 inet "$addr"
		startOnce "start $si first"; o1=$((o1 + sOk))
		stopCounted "start $si first"; on=$((on + sOpen)); om=$((om + 1))
		stopHeld "start $si first"
		startOnce "start $si repeat"; o2=$((o2 + sOk))
		stopCounted "start $si repeat"; on=$((on + sOpen)); om=$((om + 1))
		stopHeld "start $si repeat"
		ifconfig wlan0 destroy; sleep 2
		si=$((si + 1))
	done
	say "starts: first $o1 of $sn, repeat $o2 of $sn, ap_bss_failed $g0 -> $(getn ap_bss_failed)"
	say "starts: slowest start: $slowest s${slowName:+ ($slowName)}"
	say "starts: open BSS after hostapd stop: $on of $om"
	say "gate lines after stop: not-up $gUp, to-INIT $gInit, not-restarted-open $gOpen (expected, not failures)"
}
