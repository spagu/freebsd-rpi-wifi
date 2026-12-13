#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# A signal survey of the Wi-Fi channels, from what the module already
# reports.  Two live commands and two that only read text:
#
#   rf-survey.sh scan              N scans of wlan0 (`ifconfig -v wlan0 list
#                                  scan`): per channel the number of BSS and
#                                  the strongest and median signal, then the
#                                  same per network.  wlan0 stays as it is.
#   rf-survey.sh monitor [module]  a dwell of CYWFM_DWELL seconds on each
#                                  channel of CYWFM_CHANNELS on a monitor
#                                  interface, `tcpdump -e` on it, and per
#                                  channel a histogram of the signal of the
#                                  frames received.  TAKES wlan0 AWAY: see
#                                  below.
#   rf-survey.sh parse-scan [file] the table of `scan` from the text of a
#                                  list scan (stdin with no file or "-")
#   rf-survey.sh parse-mon [file]  the histograms of `monitor` from the text
#                                  of tcpdump -e, with a "# channel N" line
#                                  before the frames of each channel
#
# The two parse commands need no board; the parsers are tools/rf-survey.awk
# (next to this file), tested on made-up samples by tests/test_rf_survey.sh.
#
# The values are NOT CALIBRATED, and the output says so.  A scan gives the
# signal of each BSS as the firmware reports it in dBm (S of S:N); a
# monitor frame gives the dBm signal field of its radiotap header.  Use them
# to compare channels on one board, not boards with each other.  Bands: 2.4
# GHz on every board; 5 GHz on the Pi 4 and Pi 5 (the Pi 3 Model B and the
# Zero 2 W have no 5 GHz radio, so ifconfig refuses those channels and they
# are skipped).  What the firmware leaves out of its scan or does not
# receive in monitor mode is not in the result.
#
# What a scan row is: `list scan` reads the scan cache of net80211.  A BSS
# can stay in the cache from one scan to the next without being heard again,
# and the signal in it may be an average, so the rows of different scans are
# NOT known to be independent samples (not measured).  The output counts
# "rows", gives the strongest and the median over the rows, and says so; do
# not read the number of rows as a number of measurements.  The -v flag is
# there because without it ifconfig cuts a name to 14 characters and networks
# with a common start merge (from memory of ifconfig; the cut was not
# checked, no name in range was long enough).  The -v format itself was read
# on a Pi 3 Model B, where a name shows twice in a row and the parser copes.
#
# Names and addresses: the table of networks shows net1, net2, ... for the
# names (a hidden network is "(hidden)"); CYWFM_SHOW_NAMES=1 shows the
# names.  No address is ever printed, and a monitor capture lives only in a
# private directory that is removed at the end.  The log of the monitor run
# passes the same mask as the other board scripts.
#
# Monitor run, what it does to the board: it saves the hw.cywfm.* kenv
# values, sets hw.cywfm.monitor=1 (read at load), unloads and loads the
# module, creates a monitor wlan0 (`ifconfig wlan0 create wlandev cywfm0
# wlanmode monitor country GB`), sets each channel and runs tcpdump for the
# dwell.  The board has NO Wi-Fi link meanwhile, so an ssh session over
# Wi-Fi ends: start it detached from a serial console or an Ethernet login
# (`nohup sh tools/rf-survey.sh monitor ... &`), and set
# CYWFM_LINK_LOSS_OK=1 to say you know.  Without it nothing is changed and
# the exit status is 2.  The run lasts about
#   (CYWFM_DWELL + 2) * channels + the load and the restore
# seconds, and up to 5 s more per channel for a tcpdump that does not stop at
# INT (timeout -k 5 kills it).  At the end, also after a failure or INT,
# TERM, HUP, the board is as it booted (tools/board-lib.sh): monitor wlan0
# destroyed, test module unloaded, kenv values back, CYWFM_BOOT_MODULE
# loaded, the network of rc.conf started; exit 1 when no address comes
# within CYWFM_NET_WAIT s.  A signal that arrives while the board is being
# put back is caught and dropped (board-lib.sh, blRestore): the restore runs
# to its end, no "interrupted" line is logged and the exit status is the one
# the run had earned by then, 0 after a complete survey (measured on a Pi 3
# Model B with TERM, 3 of 3).  The survey was complete before the restore
# began, so the status stays that of the survey; a caller that sent the
# signal cannot tell from the status that it arrived.
# Nothing is written to /etc/rc.conf, /boot/loader.conf or /boot/modules;
# hw.bcm2835.sdhci.pio_mode is not touched and a load with card_guard and
# irq_fix both 0 is refused.  Needs next to it: board-lib.sh, kenv-keep.sh,
# rf-survey.awk; the commands tcpdump and timeout.
#
# The scan command starts a scan with `ifconfig wlan0 up scan` and reads the
# list after CYWFM_SCAN_WAIT s, CYWFM_SCANS times.  The wait is 0 by default:
# `up scan` returns after the scan with the list current (read at 0 to 4 s on
# a Pi 3 Model B; 0 against 4 s gave the same rows on a Pi 4 and a Pi 5).
# When wlan0 is associated it starts none (a scan of a station in use can
# disturb the link): it reads the list net80211 holds once, unless
# CYWFM_SCAN_FORCE=1.  A wlan0 that was
# down is put down again at the end.
#
# Variables (all optional):
#   CYWFM_SCANS (3), CYWFM_SCAN_WAIT (0), CYWFM_SCAN_FORCE (0)
#   CYWFM_CHANNELS  channel numbers, or 2g (1 to 13) or 5g (36 to 165);
#                   default 2g.  The 5 GHz channels with radar detection may
#                   be silent in monitor mode: a result of 0 frames there is
#                   a result, not a failure of the script.
#   CYWFM_DWELL (10) seconds on a channel, CYWFM_SETTLE (1) seconds before it
#   CYWFM_BIN (5) width of a histogram bin in dBm
#   CYWFM_CSV       file for the CSV (header, a "calibrated" column of "no")
#   CYWFM_SHOW_NAMES (0), CYWFM_COUNTRY (GB), CYWFM_TUNE ("name=value ...")
#   CYWFM_LOG (/tmp/cywfm-rf-survey.log; monitor), CYWFM_LINK_LOSS_OK (0)
#   CYWFM_BOOT_MODULE, CYWFM_NET_WAIT (see board-lib.sh)
#
# Exit status: 0 ok, 1 the run failed (module, interface, capture, restore),
# 2 refused or wrong use (nothing changed), 3 nothing to report (no network
# in the scan, no frame with a signal).
#
# Written, host-tested for the parsers and the control flow with stub
# commands (tests/test_rf_survey.sh), not run on a board.
#
# usage: rf-survey.sh scan | monitor [module] | parse-scan [file] | parse-mon [file]

rfDir=$(dirname "$0")
rfAwk=$rfDir/rf-survey.awk
rfName=rf-survey

rfDie() {
	echo "$rfName: $*" >&2
	exit 2
}

rfUsage() {
	sed -n 's/^# usage: //p' "$0" | sed "s/^/usage: /" >&2
	exit 2
}

rfNumber() {	# rfNumber name value minimum
	case $2 in
	''|*[!0-9]*) rfDie "$1 must be a number, got '$2'" ;;
	esac
	[ "$2" -ge "$3" ] || rfDie "$1 must be at least $3, got '$2'"
}

scans=${CYWFM_SCANS:-3}
scanWait=${CYWFM_SCAN_WAIT:-0}
scanForce=${CYWFM_SCAN_FORCE:-0}
dwell=${CYWFM_DWELL:-10}
settle=${CYWFM_SETTLE:-1}
bin=${CYWFM_BIN:-5}
csv=${CYWFM_CSV:-}
showNames=${CYWFM_SHOW_NAMES:-0}
country=${CYWFM_COUNTRY:-GB}
tune=${CYWFM_TUNE:-}
chanSpec=${CYWFM_CHANNELS:-2g}
log=${CYWFM_LOG:-/tmp/cywfm-rf-survey.log}

rfNumber CYWFM_SCANS "$scans" 1
rfNumber CYWFM_SCAN_WAIT "$scanWait" 0
rfNumber CYWFM_DWELL "$dwell" 1
rfNumber CYWFM_SETTLE "$settle" 0
rfNumber CYWFM_BIN "$bin" 1
case $showNames in
0|1) ;;
*) rfDie "CYWFM_SHOW_NAMES must be 0 or 1, got '$showNames'" ;;
esac
case $scanForce in
0|1) ;;
*) rfDie "CYWFM_SCAN_FORCE must be 0 or 1, got '$scanForce'" ;;
esac
case $country in
[A-Z][A-Z]) ;;
*) rfDie "CYWFM_COUNTRY must be two capital letters, got '$country'" ;;
esac
if [ -n "$csv" ] && [ -d "$csv" ]; then
	rfDie "CYWFM_CSV '$csv' is a directory"
fi
[ -r "$rfAwk" ] || rfDie "$rfAwk missing (copy tools/rf-survey.awk next to the script)"

# 2g and 5g stand for the channel lists the firmware may offer; ifconfig
# refuses the ones it does not, and the run skips them.  Run in the main
# shell (no pipe, no $(...)): one bad value ends the script with status 2
# before anything is changed.  The list is left in $channels.
rfChannels() {
	channels=
	set -f
	for rfC in $chanSpec; do
		case $rfC in
		2g) channels="$channels 1 2 3 4 5 6 7 8 9 10 11 12 13" ;;
		5g) channels="$channels 36 40 44 48 52 56 60 64 100 104 108 112 116 120 124 128 132 136 140 149 153 157 161 165" ;;
		''|*[!0-9]*) rfDie "CYWFM_CHANNELS has '$rfC': channel numbers, 2g or 5g" ;;
		*) rfC=${rfC#"${rfC%%[!0]*}"}	# 07 is channel 7
		   { [ "${rfC:-0}" -ge 1 ] && [ "$rfC" -le 196 ]; } 2>/dev/null || rfDie "channel ${rfC:-0} is out of range (1 to 196)"
		   channels="$channels $rfC" ;;
		esac
	done
	set +f
	# each channel once, in the order given
	rfList=
	for rfC in $channels; do
		case " $rfList " in
		*" $rfC "*) ;;
		*) rfList="$rfList $rfC" ;;
		esac
	done
	channels=${rfList# }
}

# rfParse mode file: the text to stdout, the CSV to $csv when it is set.
rfParse() {
	rfM=$1
	rfF=$2
	rfRc=0
	awk -f "$rfAwk" -v mode="$rfM" -v fmt=text -v names="$showNames" \
	    -v scans="${rfScansDone:-0}" -v bin="$bin" "$rfF" || rfRc=$?
	if [ -n "$csv" ]; then
		awk -f "$rfAwk" -v mode="$rfM" -v fmt=csv -v names="$showNames" \
		    -v bin="$bin" "$rfF" > "$csv" || true
	fi
	return $rfRc
}

# Standard input or a file, copied to a private file so it can be read twice.
rfInput() {
	rfIn=$1
	rfTmp=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-rfs.XXXXXX") || exit 1
	trap 'rm -rf "$rfTmp"' EXIT
	trap 'exit 1' INT TERM HUP
	case $rfIn in
	''|-)	cat > "$rfTmp/in" ;;
	*)	[ -r "$rfIn" ] || rfDie "cannot read $rfIn"
		cp "$rfIn" "$rfTmp/in" ;;
	esac
	rfParse "$2" "$rfTmp/in"
	exit $?
}

# ---- scan ---------------------------------------------------------------

rfScan() {
	ifconfig wlan0 >/dev/null 2>&1 || rfDie "no wlan0 (load the module and create it first)"
	rfTmp=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-rfs.XXXXXX") || exit 1
	rfWasUp=0
	ifconfig wlan0 2>/dev/null | head -1 | grep -Eq '[<,]UP[,>]' && rfWasUp=1
	rfAssoc=0
	ifconfig wlan0 2>/dev/null | grep -q 'status: associated' && rfAssoc=1
	rfStarted=0
	rfBack() {
		[ "$rfWasUp" = 1 ] || [ "$rfStarted" = 0 ] || ifconfig wlan0 down >/dev/null 2>&1
		rm -rf "$rfTmp"
	}
	trap rfBack EXIT
	trap 'exit 1' INT TERM HUP
	rfN=$scans
	rfNote=
	if [ "$rfAssoc" = 1 ] && [ "$scanForce" = 0 ]; then
		rfN=1
		rfNote="wlan0 is associated: no scan started, the list net80211 holds was read once (CYWFM_SCAN_FORCE=1 starts scans)"
	fi
	: > "$rfTmp/scan.txt"
	rfI=1
	while [ "$rfI" -le "$rfN" ]; do
		if [ -z "$rfNote" ]; then
			rfStarted=1
			# If `up scan` itself waits for the end of the scan, the sleep and the
			# second read are spare; not measured, to check on a board.
			ifconfig wlan0 up scan >/dev/null 2>&1
			sleep "$scanWait"
		fi
		ifconfig -v wlan0 list scan >> "$rfTmp/scan.txt" 2>/dev/null
		rfI=$((rfI + 1))
	done
	rfScansDone=$rfN
	[ -z "$rfNote" ] || echo "$rfName: $rfNote"
	if [ "$rfAssoc" = 1 ]; then
		echo "$rfName: link now: signal $(sysctl -n hw.cywfm.link_rssi 2>/dev/null || echo '?') dBm, noise $(sysctl -n hw.cywfm.link_noise 2>/dev/null || echo '?') dBm (hw.cywfm.link_rssi, link_noise)"
	fi
	rfParse scan "$rfTmp/scan.txt"
	exit $?
}

# ---- monitor ------------------------------------------------------------

rfMonitor() {
	module=${1:-$(cd "$rfDir/.." && pwd)/driver/cywfm.ko}
	if [ "${CYWFM_LINK_LOSS_OK:-0}" != 1 ]; then
		rfDie "monitor takes wlan0 away: the board has no Wi-Fi link until the end, and an ssh login over Wi-Fi ends. Run it from the serial console or detached (nohup), then set CYWFM_LINK_LOSS_OK=1"
	fi
	command -v tcpdump >/dev/null 2>&1 || rfDie "no tcpdump"
	command -v timeout >/dev/null 2>&1 || rfDie "no timeout(1)"
	[ -r "$module" ] || rfDie "no module at $module"
	rfChannels
	[ -n "$channels" ] || rfDie "no channel to visit"

	blDir=$rfDir
	if [ ! -r "$blDir/board-lib.sh" ]; then
		rfDie "$blDir/board-lib.sh missing (copy tools/board-lib.sh and tools/kenv-keep.sh next to the script)"
	fi
	work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-rfs.XXXXXX") || exit 1
	. "$blDir/board-lib.sh"
	blInit
	blTuneCheck "$tune" || { rm -rf "$work"; exit 2; }

	tunSaved=0
	touched=0
	rc=0
	dataRc=0
	capPid=

	# Before the module is touched only the kenv values can differ: put those
	# back and do not unload, load or restart the network.
	cleanup() {
		if [ "$touched" = 1 ]; then
			[ "$blDone" = 1 ] || blRestore
		elif [ "$tunSaved" = 1 ]; then
			kenvRestore
			blStep "restore: kenv values back, nothing else was changed"
		fi
		rm -rf "$work"
	}
	finish() {
		blRestore
		restoreRc=$?
		[ "$restoreRc" = 0 ] || rc=1
		[ "$1" = 0 ] || rc=1
		[ "$rc" = 0 ] || exit 1
		exit "$dataRc"
	}
	onSignal() {
		trap '' INT TERM HUP
		blStep "interrupted"
		[ "$touched" = 1 ] || exit 2
		if [ -n "$capPid" ]; then
			kill "$capPid" 2>/dev/null
			wait "$capPid" 2>/dev/null
		fi
		finish 1
	}
	trap cleanup EXIT
	trap onSignal INT TERM HUP

	: > "$log"
	blStep "rf-survey monitor: channels$(echo " $channels" | sed 's/ *$//'), dwell $dwell s, country $country"
	blStep "NOTE: wlan0 is taken away for the run; the board has no Wi-Fi link until the restore at the end"
	blStep "NOTE: values are NOT CALIBRATED (dBm as the firmware reports them): compare channels on this board only"

	kenvSaveAll monitor $(blTuneNames "$tune")
	tunSaved=1
	blTune "monitor=1 $tune"
	blGuard || exit 2
	touched=1
	if kldstat -q -m cywfm; then
		service netif stop wlan0 >/dev/null 2>&1
		ifconfig wlan0 destroy 2>/dev/null
		kldunload cywfm || { blStep "start: kldunload failed"; finish 1; }
	fi
	blLoad "$module" || { blStep "kldload of the module failed"; finish 1; }
	blStep "loaded: stage $(sysctl -n hw.cywfm.stage 2>/dev/null), version $(sysctl -n hw.cywfm.version 2>/dev/null), monitor $(sysctl -n hw.cywfm.monitor 2>/dev/null)"
	# wlanmode monitor comes right after wlandev; a country after it.
	if ! ifconfig wlan0 create wlandev cywfm0 wlanmode monitor country "$country" >/dev/null 2>&1; then
		blStep "ifconfig: the monitor interface was not created (monitor mode refused by the module or the card)"
		finish 1
	fi

	: > "$work/cap.txt"
	: > "$work/tcpdump.err"
	visited=0
	refused=
	failed=0
	for ch in $channels; do
		if ! ifconfig wlan0 channel "$ch" up >/dev/null 2>&1; then
			blStep "channel $ch: refused by ifconfig, skipped"
			refused="$refused $ch"
			continue
		fi
		sleep "$settle"
		echo "# channel $ch" >> "$work/cap.txt"
		timeout -k 5 -s INT "$dwell" tcpdump -l -n -e -s 256 -y IEEE802_11_RADIO -i wlan0 \
		    >> "$work/cap.txt" 2>> "$work/tcpdump.err" &
		capPid=$!
		wait "$capPid"
		capRc=$?
		capPid=
		case $capRc in
		0|124|130) visited=$((visited + 1)) ;;
		*)	failed=$((failed + 1))
			blStep "channel $ch: tcpdump ended with status $capRc: $(tail -1 "$work/tcpdump.err")" ;;
		esac
	done
	blStep "visited $visited of $(echo $channels | wc -w | tr -d ' ') channel(s)${refused:+, refused by ifconfig:$refused}$([ "$failed" = 0 ] || echo ", capture failed on $failed")"
	if [ "$visited" -eq 0 ]; then
		blStep "no channel was captured"
		finish 1
	fi

	rfParse mon "$work/cap.txt" > "$work/result.txt"
	dataRc=$?
	blMask < "$work/result.txt" | tee -a "$log"
	[ "$failed" -eq 0 ] || rc=1
	[ -z "$csv" ] || blStep "csv: $csv"
	blStep "done"
	finish 0
}

case ${1:-} in
scan)		[ "$#" -le 1 ] || rfUsage
		rfScan ;;
monitor)	[ "$#" -le 2 ] || rfUsage
		rfMonitor "${2:-}" ;;
parse-scan)	[ "$#" -le 2 ] || rfUsage
		rfInput "${2:-}" scan ;;
parse-mon)	[ "$#" -le 2 ] || rfUsage
		rfInput "${2:-}" mon ;;
*)		rfUsage ;;
esac
