#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/rf-survey.sh and its parsers (tools/rf-survey.awk).  No board.
#
# The parsers run on made-up samples in tests/fixtures/rf-survey-*: an empty
# input, a header only, one BSS, an even and an odd number of samples for the
# median, 2.4 and 5 GHz channels, a hidden network, a name with spaces, a
# BSSID in two cases, rows that are damaged, frames with no signal field, an
# unreadable signal (also -0 and -00), no frequency and a frequency that is no
# channel (2484 and 5825 MHz are channels 14 and 165); a name that looks like
# an address, long names with extra elements after the row (ifconfig -v), names
# that start with a tab or CR; the text, the CSV (against golden files), the
# masking of names, the bins.
#
# The live commands run on the stubs of tests/board_stubs.sh plus an
# ifconfig, a tcpdump and a timeout of their own: files in the state
# directory say whether wlan0 is up or associated, what the scan lists and
# what tcpdump prints on a channel (cap.<channel>).  Covered: scan with
# wlan0 down, up and associated (no scan started, CYWFM_SCAN_FORCE), no wlan0,
# a signal during a scan; monitor refused without CYWFM_LINK_LOSS_OK, the order of the steps, the
# tunable, the dwell, channels ifconfig refuses, one bad value in the channel
# list (nothing is called), no frame, a failed load or create, the guard
# against card_guard=0 with irq_fix=0 and a signal before the module is touched
# (only the kenv values are put back), a signal in the middle of a dwell, and
# after each of the others the board as it booted.  Not
# covered: what tcpdump, ifconfig and the firmware really print and do.
#
#   sh tests/test_rf_survey.sh

set -u
. "$(dirname "$0")/board_stubs.sh"
RF=$TOOLS/rf-survey.sh
FIX=$REPO/tests/fixtures
OUT=$WORK/rf.out
CSV=$WORK/rf.csv

sameFile() {	# sameFile "what" got want
	if cmp -s "$2" "$3"; then echo "ok   $1"; else
		echo "FAIL $1 (diff follows)"; diff "$2" "$3" | head -10
		fails=$((fails + 1)); fi
}

# run [env...] -- args: output to $OUT, status in $?
rf() {
	env "$@" > "$OUT" 2>&1
	return $?
}

parse() {	# parse command file [env...]
	c=$1
	f=$2
	shift 2
	rf "$@" sh "$RF" "$c" "$f"
}

# ---- parser of the scan: the sample with two scans -----------------------------------
parse parse-scan "$FIX/rf-survey-scan-basic.txt" CYWFM_CSV="$CSV"
same "scan: exit status 0" "$?" 0
has "scan: counts" "$OUT" "rf-survey scan: 13 row(s) of 8 BSS on 5 channel(s)"
has "scan: says it is not calibrated" "$OUT" "Values are NOT CALIBRATED"
has "scan: says the rows are not independent samples" "$OUT" "not independent"
has "scan: the column is rows" "$OUT" "median     rows"
hasNot "scan: no column of samples in the text" "$OUT" "samples"
has "scan: channel 1, even count, median of the two middle values" "$OUT" "    1 2.4      2       -50     -56        4"
has "scan: channel 6, hidden network and a second BSS" "$OUT" "    6 2.4      2       -70     -75        4"
has "scan: channel 11, odd count" "$OUT" "   11 2.4      2       -65     -67        3"
has "scan: channel 36 is 5 GHz" "$OUT" "   36 5        1       -55     -55        1"
has "scan: channel 100 is 5 GHz" "$OUT" "  100 5        1       -75     -75        1"
has "scan: a network on both bands" "$OUT" "net1                     2.4+5     3       -50     -55        5  1,6,36"
has "scan: a network with a space in its name, masked" "$OUT" "net2                     2.4       1       -60     -61        2  1"
has "scan: the hidden network" "$OUT" "(hidden)                 2.4       1       -78     -79        2  6"
has "scan: says the names are masked" "$OUT" "names masked"
hasNot "scan: no network name in the text" "$OUT" "Test-Net"
hasNot "scan: no guest name in the text" "$OUT" "Guest"
hasNot "scan: no address in the text" "$OUT" "02:00:00"
sameFile "scan: CSV is the golden file" "$CSV" "$FIX/rf-survey-scan-basic.csv"
hasNot "scan: no name in the CSV" "$CSV" "Test-Net"

parse parse-scan "$FIX/rf-survey-scan-basic.txt" CYWFM_SHOW_NAMES=1 CYWFM_CSV="$CSV"
same "names shown: exit status 0" "$?" 0
hasRe "names shown: a name with spaces" "$OUT" "^Guest Net 2 +2.4 +1 +-60 +-61 +2  1$"
hasRe "names shown: the first network" "$OUT" "^Test-Net-A +2.4\+5 +3 +-50 +-55 +5  1,6,36$"
hasRe "names shown: the hidden one stays hidden" "$OUT" "^\(hidden\) +2.4 "
hasNot "names shown: no address" "$OUT" "02:00:00"
has "names shown: names in the CSV" "$CSV" "network,Test-Net-A,1+6+36,2.4+5,3,-50,-55,5,no"
has "names shown: a name with spaces in the CSV" "$CSV" "network,Guest Net 2,1,2.4,1,-60,-61,2,no"

# One BSS, one observation.
printf '%s\n' 'SSID/MESH ID BSSID CHAN RATE S:N INT CAPS' \
    'Solo                            02:00:00:00:00:e1    9  54M   -71:-95  100 EP' > "$WORK/one.txt"
parse parse-scan "$WORK/one.txt" CYWFM_CSV="$CSV"
same "one BSS: exit status 0" "$?" 0
has "one BSS: counts" "$OUT" "rf-survey scan: 1 row(s) of 1 BSS on 1 channel(s)"
has "one BSS: median is the value" "$OUT" "    9 2.4      1       -71     -71        1"
has "one BSS: CSV channel row" "$CSV" "channel,,9,2.4,1,-71,-71,1,no"

# Damaged rows are counted and left out.
parse parse-scan "$FIX/rf-survey-scan-bad.txt"
same "bad rows: exit status 0" "$?" 0
has "bad rows: the two good ones are read" "$OUT" "rf-survey scan: 2 row(s) of 2 BSS on 2 channel(s)"
has "bad rows: the rest is counted" "$OUT" "Not read: 5 bad row(s), 2 skipped line(s)."
has "bad rows: channel 11" "$OUT" "   11 2.4      1       -64     -64        1"

# Nothing to report.
: > "$WORK/empty.txt"
parse parse-scan "$WORK/empty.txt" CYWFM_CSV="$CSV"
same "empty input: exit status 3" "$?" 3
has "empty input: says so" "$OUT" "no network in the scan output"
same "empty input: the CSV is the header" "$(cat "$CSV")" "kind,name,channel,band,bss,strongest_dbm,median_dbm,rows,calibrated"
parse parse-scan "$FIX/rf-survey-scan-header.txt"
same "header only: exit status 3" "$?" 3
has "header only: no skipped line" "$OUT" "no network in the scan output"
hasNot "header only: header is not a skipped line" "$OUT" "skipped"
rf sh "$RF" parse-scan - < "$FIX/rf-survey-scan-basic.txt"
same "stdin with -: exit status 0" "$?" 0
has "stdin with -: read" "$OUT" "13 row(s)"
rf sh "$RF" parse-scan < "$FIX/rf-survey-scan-basic.txt"
same "stdin with no argument: exit status 0" "$?" 0
rf sh "$RF" parse-scan < /dev/null
same "empty stdin: exit status 3" "$?" 3

parse parse-scan "$FIX/rf-survey-scan-csvq.txt" CYWFM_SHOW_NAMES=1 CYWFM_CSV="$CSV"
has "CSV: a formula name gets a quote in front and is quoted for the comma" "$CSV" "network,\"'=SUM(1,2)\",3,2.4,1,-50,-50,1,no"
has "CSV: a quote in a name is doubled" "$CSV" "network,\"say \"\"hi\"\"\",3,2.4,1,-60,-60,1,no"
# A name that starts with a tab or a carriage return is a formula too; one with a
# space at an end is quoted so a reader does not trim it.
printf '%s\n' 'SSID/MESH ID BSSID CHAN RATE S:N INT CAPS' \
    "$(printf '\t')=cmd                         02:00:00:00:00:e1    3  54M   -50:-95  100 EP" \
    "$(printf '\r')crlf                         02:00:00:00:00:e2    3  54M   -51:-95  100 EP" \
    "  padded                       02:00:00:00:00:e3    3  54M   -52:-95  100 EP" \
    "+plus                          02:00:00:00:00:e4    3  54M   -53:-95  100 EP" > "$WORK/csvq2.txt"
parse parse-scan "$WORK/csvq2.txt" CYWFM_SHOW_NAMES=1 CYWFM_CSV="$CSV"
same "CSV, odd names: exit status 0" "$?" 0
has "CSV: a name that starts with a tab gets a quote in front" "$CSV" "network,'$(printf '\t')=cmd,3,"
has "CSV: a name that starts with CR gets a quote in front and is quoted" "$CSV" "network,\"'$(printf '\r')crlf\",3,"
has "CSV: a name with a space at the start is quoted" "$CSV" "network,\"  padded\",3,"
has "CSV: a name that starts with plus gets a quote in front" "$CSV" "network,'+plus,3,"

# ifconfig -v: names longer than 14 characters stay apart, extra elements at the end of the row do no harm.
parse parse-scan "$FIX/rf-survey-scan-verbose.txt" CYWFM_SHOW_NAMES=1
same "verbose rows: exit status 0" "$?" 0
has "verbose rows: three rows, three BSS" "$OUT" "rf-survey scan: 3 row(s) of 3 BSS on 2 channel(s)"
hasRe "verbose rows: the long name Alpha is whole" "$OUT" "^Neighbourhood Network Alpha +2.4 +1 +-50 +-50 +1  1$"
hasRe "verbose rows: the long name Beta has two BSS" "$OUT" "^Neighbourhood Network Beta +2.4 +2 +-60 +-65 +2  1,6$"
hasNot "verbose rows: nothing skipped or bad" "$OUT" "Not read"

# A name that looks like an address: the BSSID is the address with a channel and S:N after it.
parse parse-scan "$FIX/rf-survey-scan-macname.txt" CYWFM_SHOW_NAMES=1
same "name like an address: exit status 0" "$?" 0
has "name like an address: both rows read" "$OUT" "rf-survey scan: 2 row(s) of 2 BSS on 2 channel(s)"
hasNot "name like an address: nothing lost" "$OUT" "Not read"
hasRe "name like an address: the name is kept" "$OUT" "^02:00:00:00:00:99 +2.4 +1 +-60 +-60 +1  6$"
hasRe "name equal to the BSSID: the name is kept" "$OUT" "^02:00:00:00:00:b2 +2.4 +1 +-61 +-61 +1  11$"
parse parse-scan "$FIX/rf-survey-scan-macname.txt"
hasNot "name like an address: masked by default" "$OUT" "02:00:00:00:00:99"

# Not read rows are counted with a number each time, also a zero.
printf '%s\n' 'Solo                            02:00:00:00:00:e1    9  54M   -71:-95  100 EP' \
    'Odd                             02:00:00:00:00:e2    9  54M   -0:-95  100 EP' > "$WORK/bad1.txt"
parse parse-scan "$WORK/bad1.txt"
has "one bad row, no skipped line: both numbers" "$OUT" "Not read: 1 bad row(s), 0 skipped line(s)."
printf '%s\n' 'Odd                             02:00:00:00:00:e2    9  54M   -0:-95  100 EP' > "$WORK/bad2.txt"
parse parse-scan "$WORK/bad2.txt"
same "only a bad row: exit status 3" "$?" 3
has "only a bad row, no skipped line: both numbers" "$OUT" "(1 bad row(s), 0 skipped line(s))"
printf '%s\n' 'wlan0: scan failed, busy' > "$WORK/bad3.txt"
parse parse-scan "$WORK/bad3.txt"
has "only a skipped line: both numbers" "$OUT" "(0 bad row(s), 1 skipped line(s))"

# ---- parser of the monitor -----------------------------------------------------------
parse parse-mon "$FIX/rf-survey-mon-basic.txt" CYWFM_CSV="$CSV"
same "monitor: exit status 0" "$?" 0
has "monitor: counts" "$OUT" "rf-survey monitor: 4 channel(s), 16 frame(s), 13 with a signal"
has "monitor: the frames not counted" "$OUT" "Without a signal field: 1, unreadable signal: 1, without a channel: 1, other lines: 2."
has "monitor: says it is not calibrated" "$OUT" "Values are NOT CALIBRATED"
has "monitor: channel 1, a frame with no frequency uses the dwell channel" "$OUT" "chan 1 (2.4 GHz): 8 frame(s), 6 with a signal, strongest -50, median -56.5 dBm"
has "monitor: channel 6, odd count" "$OUT" "chan 6 (2.4 GHz): 3 frame(s), 3 with a signal, strongest -40, median -45 dBm"
has "monitor: a visited channel with no frame" "$OUT" "chan 11 (2.4 GHz): 0 frame(s), none with a signal"
has "monitor: channel 36 is 5 GHz" "$OUT" "chan 36 (5 GHz): 4 frame(s), 4 with a signal, strongest -80, median -80 dBm"
hasRe "monitor: bin -65..-61 holds two frames" "$OUT" "^ +-65\.\.-61 +2 #+$"
hasRe "monitor: an empty bin between two others is shown" "$OUT" "^ +-60\.\.-56 +0 *$"
hasRe "monitor: the biggest bin has the longest bar" "$OUT" "^ +-80\.\.-76 +3 #{40}$"
hasNot "monitor: no name from a frame" "$OUT" "Test-Net"
hasNot "monitor: no address from a frame" "$OUT" "02:00:00"
sameFile "monitor: CSV is the golden file" "$CSV" "$FIX/rf-survey-mon-basic.csv"

parse parse-mon "$FIX/rf-survey-mon-basic.txt" CYWFM_BIN=10 CYWFM_CSV="$CSV"
has "monitor, bin 10: the width is said" "$OUT" "Histogram bins are 10 dBm wide"
has "monitor, bin 10: channel 1 first bin" "$CSV" "1,2.4,-70,-61,3,no"
has "monitor, bin 10: channel 36" "$CSV" "36,5,-90,-81,1,no"

parse parse-mon "$FIX/rf-survey-mon-nosignal.txt" CYWFM_CSV="$CSV"
same "no signal field anywhere: exit status 3" "$?" 3
has "no signal field anywhere: the channel is listed" "$OUT" "chan 6 (2.4 GHz): 1 frame(s), none with a signal"
has "no signal field anywhere: counted" "$OUT" "Without a signal field: 1"
has "no signal field anywhere: CSV row with no bin" "$CSV" "6,2.4,,,0,no"
parse parse-mon "$WORK/empty.txt"
same "empty monitor input: exit status 3" "$?" 3
has "empty monitor input: zero frames" "$OUT" "0 channel(s), 0 frame(s), 0 with a signal"

# Channel 14 (2484 MHz) and 165 (5825 MHz); a frequency outside the bands has no channel.
parse parse-mon "$FIX/rf-survey-mon-edge.txt"
same "edge frequencies: exit status 0" "$?" 0
has "edge frequencies: 2484 MHz is channel 14" "$OUT" "chan 14 (2.4 GHz): 1 frame(s), 1 with a signal, strongest -60, median -60 dBm"
has "edge frequencies: 5825 MHz is channel 165" "$OUT" "chan 165 (5 GHz): 1 frame(s), 1 with a signal, strongest -70, median -70 dBm"
has "edge frequencies: 2400, 2413 and 5900 MHz have no channel" "$OUT" "without a channel: 3"

# A signal of -0 or -00 is no reading.
parse parse-mon "$FIX/rf-survey-mon-zero.txt"
same "signal -0 and -00: exit status 0" "$?" 0
has "signal -0 and -00: unreadable, not in the median" "$OUT" "unreadable signal: 2"
has "signal -0 and -00: one frame is read" "$OUT" "chan 1 (2.4 GHz): 3 frame(s), 1 with a signal, strongest -50, median -50 dBm"

# ---- use and refusals ----------------------------------------------------------------
rf sh "$RF" bogus
same "unknown command: exit status 2" "$?" 2
has "unknown command: usage" "$OUT" "usage: rf-survey.sh scan"
rf sh "$RF"
same "no command: exit status 2" "$?" 2
rf sh "$RF" parse-scan "$WORK/none.txt"
same "missing file: exit status 2" "$?" 2
parse parse-scan "$WORK/empty.txt" CYWFM_SCANS=x
same "CYWFM_SCANS not a number: exit status 2" "$?" 2
parse parse-scan "$WORK/empty.txt" CYWFM_BIN=0
same "CYWFM_BIN 0: exit status 2" "$?" 2
parse parse-scan "$WORK/empty.txt" CYWFM_SHOW_NAMES=2
same "CYWFM_SHOW_NAMES 2: exit status 2" "$?" 2
parse parse-scan "$WORK/empty.txt" CYWFM_COUNTRY=gb
same "country in lower case: exit status 2" "$?" 2
parse parse-scan "$WORK/empty.txt" CYWFM_CSV="$WORK"
same "CSV is a directory: exit status 2" "$?" 2
mkdir "$WORK/alone"
cp "$RF" "$WORK/alone/rf-survey.sh"
rf sh "$WORK/alone/rf-survey.sh" parse-scan "$WORK/empty.txt"
same "no awk file next to the script: exit status 2" "$?" 2
has "no awk file next to the script: named" "$OUT" "rf-survey.awk missing"

# ---- live scan ----------------------------------------------------------------------
stub ifconfig 'echo "ifconfig $*" >> $S/calls
case "$*" in
"wlan0")
    [ -f $S/wlan0 ] || [ -f $S/addr ] || exit 1
    if [ -f $S/up ]; then echo "wlan0: flags=8843<UP,BROADCAST,RUNNING,SIMPLEX,MULTICAST> metric 0 mtu 1500"
    else echo "wlan0: flags=8802<BROADCAST,SIMPLEX,MULTICAST> metric 0 mtu 1500"; fi
    [ ! -f $S/assoc ] || echo "	status: associated"
    [ ! -f $S/addr ] || echo "	inet 192.0.2.2 netmask 0xffffff00" ;;
"wlan0 up scan") [ -f $S/wlan0 ] || exit 1; : > $S/up
    [ ! -f $S/sigscan ] || kill -TERM $PPID ;;
"wlan0 down") rm -f $S/up ;;
"-v wlan0 list scan") cat $S/scanout 2>/dev/null ;;
"wlan0 create "*) [ ! -f $S/nocreate ] || exit 1; : > $S/wlan0 ;;
"wlan0 channel "*" up")
    if [ -f $S/refuse ] && grep -qx "$3" $S/refuse; then exit 1; fi
    echo "$3" > $S/chan ;;
"wlan0 destroy") rm -f $S/wlan0 $S/up ;;
esac
exit 0'
scanReset() {
	stubsReset
	rm -f "$S"/up "$S"/assoc "$S"/scanout "$S"/chan "$S"/refuse "$S"/sigtcp "$S"/sigscan "$S"/sigkenv "$S"/tcprc "$S"/cap.*
	: > "$S/wlan0"
	cp "$FIX/rf-survey-scan-basic.txt" "$S/scanout"
	: > "$CSV"
}

scanReset
rf CYWFM_SCANS=2 CYWFM_CSV="$CSV" sh "$RF" scan
same "scan, wlan0 down: exit status 0" "$?" 0
same "scan, wlan0 down: two scans started" "$(grep -c '^ifconfig wlan0 up scan$' "$S/calls")" 2
same "scan, wlan0 down: two lists read" "$(grep -c '^ifconfig -v wlan0 list scan$' "$S/calls")" 2
has "scan, wlan0 down: the report" "$OUT" "from 2 scan(s)"
has "scan, wlan0 down: put down again" "$S/calls" "ifconfig wlan0 down"
has "scan, wlan0 down: CSV written" "$CSV" "channel,,1,2.4,"
same "scan: no private directory left" "$(ls "$TMPDIR" | grep -c cywfm-rfs)" 0

scanReset
: > "$S/up"
rf sh "$RF" scan
same "scan, wlan0 up: exit status 0" "$?" 0
same "scan, wlan0 up: default is 3 scans" "$(grep -c '^ifconfig wlan0 up scan$' "$S/calls")" 3
hasNot "scan, wlan0 up: not put down" "$S/calls" "ifconfig wlan0 down"

scanReset
: > "$S/up"; : > "$S/assoc"
echo -61 > "$S/sysctl.hw.cywfm.link_rssi"; echo -92 > "$S/sysctl.hw.cywfm.link_noise"
rf sh "$RF" scan
same "scan, associated: exit status 0" "$?" 0
same "scan, associated: no scan started" "$(grep -c '^ifconfig wlan0 up scan$' "$S/calls")" 0
same "scan, associated: the list read once" "$(grep -c '^ifconfig -v wlan0 list scan$' "$S/calls")" 1
has "scan, associated: says so" "$OUT" "wlan0 is associated: no scan started"
has "scan, associated: the link values" "$OUT" "signal -61 dBm, noise -92 dBm"
rf CYWFM_SCAN_FORCE=1 CYWFM_SCANS=2 sh "$RF" scan
same "scan, associated, forced: scans started" "$(grep -c '^ifconfig wlan0 up scan$' "$S/calls")" 2

scanReset
rm -f "$S/wlan0" "$S/addr"
rf sh "$RF" scan
same "scan, no wlan0: exit status 2" "$?" 2
has "scan, no wlan0: says so" "$OUT" "no wlan0"

scanReset
: > "$S/scanout"
rf CYWFM_SCANS=1 sh "$RF" scan
same "scan, empty list: exit status 3" "$?" 3

# A signal while a scan runs: exit 1, wlan0 down again as it was, no private directory.
scanReset
touch "$S/sigscan"
rf CYWFM_SCANS=2 sh "$RF" scan
same "scan interrupted: exit status 1" "$?" 1
has "scan interrupted: wlan0 put down again" "$S/calls" "ifconfig wlan0 down"
same "scan interrupted: no second scan" "$(grep -c '^ifconfig wlan0 up scan$' "$S/calls")" 1
same "scan interrupted: no private directory left" "$(ls "$TMPDIR" | grep -c cywfm-rfs)" 0
scanReset
: > "$S/up"
touch "$S/sigscan"
rf CYWFM_SCANS=2 sh "$RF" scan
same "scan interrupted, wlan0 was up: exit status 1" "$?" 1
hasNot "scan interrupted, wlan0 was up: not put down" "$S/calls" "ifconfig wlan0 down"

# ---- live monitor ------------------------------------------------------------------
stub timeout 'echo "timeout $*" >> $S/calls
while [ "${1#-}" != "$1" ]; do
	case $1 in -k|-s) shift 2 ;; *) shift ;; esac
done
shift
exec "$@"'
stub tcpdump 'echo "tcpdump $*" >> $S/calls
if [ -f $S/sigtcp ]; then kill -TERM $PPID; /bin/sleep 3; exit 0; fi
ch=$(cat $S/chan 2>/dev/null)
cat $S/cap.$ch 2>/dev/null
exit $(cat $S/tcprc 2>/dev/null || echo 0)'
# The same kenv, but it sends TERM to the script when it is told to set monitor=1
# and the file sigkenv exists: a signal after the values are saved, before the
# module is touched.
stub kenv '[ ! -f $S/sigkenv ] || case "$*" in *monitor=1*) kill -TERM $PPID ;; esac
[ "$#" -gt 0 ] || { sed "s/=\(.*\)/=\"\1\"/" $S/env; exit 0; }
case $1 in
-u) echo "$*" >> $S/kenv; grep -v "^$2=" $S/env > $S/env.n; mv $S/env.n $S/env ;;
*=*) echo "$*" >> $S/kenv
    grep -v "^${1%%=*}=" $S/env > $S/env.n; mv $S/env.n $S/env
    echo "$1" >> $S/env ;;
*) l=$(grep "^$1=" $S/env) || exit 1; echo "${l#*=}" ;;
esac
exit 0'
# Frames of the channels: made-up addresses and names, which must not reach the log.
printf '%s\n' \
    '12:00:00.100000 2412 MHz 11g -50dBm signal antenna 1 BSSID:02:00:00:00:00:a1 Beacon (Test-Net-A) [1.0* Mbit] ESS CH: 1' \
    '12:00:00.200000 2412 MHz 11g -60dBm signal antenna 1 02:00:00:00:00:f1 > 02:00:00:00:00:f2, Data' > "$WORK/cap.1"
printf '%s\n' \
    '12:00:10.100000 2437 MHz 11g -70dBm signal antenna 1 Beacon (Test-Net-B) [1.0* Mbit] ESS CH: 6' > "$WORK/cap.6"
monReset() {
	scanReset
	: > "$S/up"
	: > "$S/addr"
	cp "$WORK/cap.1" "$S/cap.1"
	cp "$WORK/cap.6" "$S/cap.6"
	: > "$LOGF"
}
LOGF=$WORK/rf.log
mon() {		# mon [env...]
	rf CYWFM_LINK_LOSS_OK=1 CYWFM_CHANNELS="1 6" CYWFM_LOG="$LOGF" CYWFM_CSV="$CSV" "$@" sh "$RF" monitor "$MODDIR/test-cywfm.ko"
	return $?
}
bootBack() {	# the board is as it booted
	[ -f "$S/bootloaded" ] && echo "ok   $1: boot module loaded" || { echo "FAIL $1: boot module not loaded"; fails=$((fails + 1)); }
	has "$1: network again" "$LOGF" "restore: network again"
	same "$1: no private directory left" "$(ls "$TMPDIR" | grep -c cywfm-rfs)" 0
}

# A refusal or a signal before the module is touched: the kenv values are back and
# nothing else was done (no unload, no load, no network stop, wlan0 as it was).
untouched() {	# untouched "what"
	same "$1: no kldunload, no kldload" "$(grep -cE '^kld(un)?load' "$S/calls")" 0
	same "$1: network not stopped" "$(grep -c 'netif stop' "$S/order")" 0
	same "$1: wlan0 not destroyed" "$(grep -c 'wlan0 destroy' "$S/calls")" 0
	[ -f "$S/loaded" ] && [ -f "$S/addr" ] && echo "ok   $1: module and address as before" || { echo "FAIL $1: module or address gone"; fails=$((fails + 1)); }
	same "$1: kenv back as it was" "$(cat "$S/env")" ""
	same "$1: no private directory left" "$(ls "$TMPDIR" | grep -c cywfm-rfs)" 0
}

# Without the word that says the link goes away, nothing changes.
monReset
rf CYWFM_CHANNELS="1 6" CYWFM_LOG="$LOGF" sh "$RF" monitor "$MODDIR/test-cywfm.ko"
same "no CYWFM_LINK_LOSS_OK: exit status 2" "$?" 2
has "no CYWFM_LINK_LOSS_OK: says the link goes" "$OUT" "takes wlan0 away"
same "no CYWFM_LINK_LOSS_OK: nothing called" "$(grep -c . "$S/calls")" 0
same "no CYWFM_LINK_LOSS_OK: kenv untouched" "$(grep -c . "$S/kenv")" 0

monReset
mon
same "plain: exit status 0" "$?" 0
has "plain: histogram of channel 1" "$OUT" "chan 1 (2.4 GHz): 2 frame(s), 2 with a signal, strongest -50, median -55 dBm"
has "plain: histogram of channel 6" "$OUT" "chan 6 (2.4 GHz): 1 frame(s), 1 with a signal, strongest -70, median -70 dBm"
has "plain: log says the link is gone" "$LOGF" "wlan0 is taken away"
has "plain: log says not calibrated" "$LOGF" "NOT CALIBRATED"
has "plain: log has the histogram" "$LOGF" "chan 1 (2.4 GHz)"
has "plain: visited both" "$LOGF" "visited 2 of 2 channel(s)"
hasNot "plain: no address in the log" "$LOGF" "02:00:00"
hasNot "plain: no network name in the log" "$LOGF" "Test-Net"
has "plain: monitor is set for the load" "$S/env.load.1" "hw.cywfm.monitor=1"
same "plain: kenv as before (monitor gone again)" "$(grep -c '^hw.cywfm.monitor=' "$S/env")" 0
has "plain: the test module, not the boot one, first" "$S/calls" "kldload $MODDIR/test-cywfm.ko"
has "plain: monitor interface, country GB" "$S/calls" "ifconfig wlan0 create wlandev cywfm0 wlanmode monitor country GB"
same "plain: create, channel 1, tcpdump, channel 6, tcpdump" "$(grep -E '^(ifconfig wlan0 (create|channel)|tcpdump)' "$S/calls" | sed -E 's/^ifconfig wlan0 (create|channel) ?([0-9]*).*/\1 \2/; s/^tcpdump.*/tcpdump/' | tr '\n' ',')" "create ,channel 1,tcpdump,channel 6,tcpdump,"
has "plain: dwell 10 s by default, ended with INT, KILL 5 s later for a tcpdump that hangs" "$S/calls" "timeout -k 5 -s INT 10 tcpdump"
has "plain: radiotap link type and the -e flag" "$S/calls" "-l -n -e -s 256 -y IEEE802_11_RADIO -i wlan0"
same "plain: CSV is the header and the bins" "$(cat "$CSV")" "channel,band,bin_low_dbm,bin_high_dbm,frames,calibrated
1,2.4,-60,-56,1,no
1,2.4,-55,-51,0,no
1,2.4,-50,-46,1,no
6,2.4,-70,-66,1,no"
same "plain: no pio_mode" "$(cat "$S/kenv" "$S/sysctl.set" 2>/dev/null | grep -c pio_mode)" 0
bootBack "plain"

# The script does not write boot configuration.
same "script has no write to rc.conf, loader.conf or /boot/modules" "$(grep -v '^#' "$RF" | grep -cE '(>|tee|sed -i|sysrc).*(rc\.conf|loader\.conf|/boot/modules)')" 0
same "script has no pio_mode outside comments" "$(grep -v '^#' "$RF" | grep -c pio_mode)" 0

monReset
mon CYWFM_DWELL=7 CYWFM_SETTLE=0 CYWFM_BIN=10 CYWFM_TUNE="debug=1"
same "dwell, bin, tune: exit status 0" "$?" 0
has "dwell, bin, tune: dwell 7" "$S/calls" "timeout -k 5 -s INT 7 tcpdump"
has "dwell, bin, tune: bin 10" "$OUT" "Histogram bins are 10 dBm wide"
has "dwell, bin, tune: tunable set for the load" "$S/env.load.1" "hw.cywfm.debug=1"
has "dwell, bin, tune: monitor too" "$S/env.load.1" "hw.cywfm.monitor=1"
bootBack "dwell, bin, tune"

monReset
mon CYWFM_CHANNELS="5g"
same "5g: 24 channels set" "$(grep -c '^ifconfig wlan0 channel' "$S/calls")" 24
has "5g: channel 36" "$S/calls" "ifconfig wlan0 channel 36 up"
has "5g: channel 165" "$S/calls" "ifconfig wlan0 channel 165 up"
bootBack "5g"

# The same channel twice, also through 2g: each is visited once, in the order given.
monReset
mon CYWFM_CHANNELS="7 1 07 2g 1"
same "duplicate channels: exit status 0" "$?" 0
same "duplicate channels: 13 channels set, none twice" "$(grep -c '^ifconfig wlan0 channel' "$S/calls")" 13
same "duplicate channels: channel 7 once" "$(grep -c '^ifconfig wlan0 channel 7 up' "$S/calls")" 1
same "duplicate channels: the order is 7, 1, then the rest of 2g" "$(grep '^ifconfig wlan0 channel' "$S/calls" | sed -n '1p;2p;3p' | tr '\n' ' ')" "ifconfig wlan0 channel 7 up ifconfig wlan0 channel 1 up ifconfig wlan0 channel 2 up "
bootBack "duplicate channels"

# A signal while the restore runs (TERM at the second unload, that of the test
# module at the end of a good run): the restore is finished, once, and the data exit status stays.
monReset
cat > "$S/onunload" <<'EOS'
[ "$u" != 2 ] || kill -TERM $PPID
EOS
mon
same "TERM during the restore: exit status 0" "$?" 0
same "TERM during the restore: boot module loaded once" "$(grep -c 'kldload .*boot-cywfm.ko' "$S/calls")" 1
same "TERM during the restore: network started once" "$(grep -c 'netif start wlan0' "$S/order")" 1
bootBack "TERM during the restore"

monReset
printf '1\n6\n' > "$S/refuse"
mon
same "every channel refused: exit status 1" "$?" 1
has "every channel refused: said" "$LOGF" "channel 1: refused by ifconfig, skipped"
has "every channel refused: no capture" "$LOGF" "no channel was captured"
same "every channel refused: tcpdump not run" "$(grep -c '^tcpdump' "$S/calls")" 0
bootBack "every channel refused"

monReset
printf '6\n' > "$S/refuse"
mon
same "one channel refused: exit status 0" "$?" 0
has "one channel refused: counted" "$LOGF" "visited 1 of 2 channel(s), refused by ifconfig: 6"
same "one channel refused: one tcpdump" "$(grep -c '^tcpdump' "$S/calls")" 1
bootBack "one channel refused"

monReset
rm -f "$S/cap.1" "$S/cap.6"
mon
same "no frame: exit status 3" "$?" 3
has "no frame: said" "$LOGF" "none with a signal"
bootBack "no frame"

monReset
echo 2 > "$S/tcprc"
mon
same "tcpdump fails: exit status 1" "$?" 1
has "tcpdump fails: named" "$LOGF" "channel 1: tcpdump ended with status 2"
bootBack "tcpdump fails"
monReset
echo 124 > "$S/tcprc"
mon
same "tcpdump ended by timeout (124): exit status 0" "$?" 0

monReset
echo 1 > "$S/failat"
mon
same "test module does not load: exit status 1" "$?" 1
has "test module does not load: said" "$LOGF" "kldload of the module failed"
bootBack "test module does not load"

monReset
touch "$S/nocreate"
mon
same "create fails: exit status 1" "$?" 1
has "create fails: said" "$LOGF" "monitor interface was not created"
same "create fails: no tcpdump" "$(grep -c '^tcpdump' "$S/calls")" 0
bootBack "create fails"

monReset
mon CYWFM_TUNE="card_guard=0 irq_fix=0"
same "card_guard=0 and irq_fix=0: exit status 2" "$?" 2
same "card_guard=0 and irq_fix=0: test module not loaded" "$(grep -c "^kldload $MODDIR/test-cywfm.ko" "$S/calls")" 0
untouched "card_guard=0 and irq_fix=0"
has "card_guard=0 and irq_fix=0: said" "$LOGF" "refused: hw.cywfm.card_guard and hw.cywfm.irq_fix are both 0"
monReset
mon CYWFM_TUNE="pio_mode"
same "a tunable that is not name=value: exit status 2" "$?" 2
same "a tunable that is not name=value: nothing loaded" "$(grep -c '^kldload' "$S/calls")" 0

monReset
mon CYWFM_CHANNELS="abc"
same "bad channel list: exit status 2" "$?" 2
same "bad channel list: nothing loaded" "$(grep -c '^kldload' "$S/calls")" 0
# One bad value refuses the whole list, whatever its place; nothing is called.
for chans in "1 abc" "1 abc 6" "6 999" "0 6" "6 -1" "1 6 x"; do
	monReset
	mon CYWFM_CHANNELS="$chans"
	same "channel list '$chans': exit status 2" "$?" 2
	has "channel list '$chans': names the variable or the channel" "$OUT" "channel"
	same "channel list '$chans': nothing called" "$(grep -c . "$S/calls")" 0
	same "channel list '$chans': kenv untouched" "$(grep -c . "$S/kenv")" 0
done
monReset
mon CYWFM_CHANNELS="  "
same "blank channel list: exit status 2" "$?" 2
same "blank channel list: nothing called" "$(grep -c . "$S/calls")" 0
monReset
rf CYWFM_LINK_LOSS_OK=1 CYWFM_LOG="$LOGF" sh "$RF" monitor "$WORK/none.ko"
same "no module file: exit status 2" "$?" 2
cp "$RF" "$WORK/alone/rf-survey.sh"
cp "$TOOLS/rf-survey.awk" "$WORK/alone/"
rf CYWFM_LINK_LOSS_OK=1 CYWFM_LOG="$LOGF" sh "$WORK/alone/rf-survey.sh" monitor "$MODDIR/test-cywfm.ko"
same "no board-lib.sh: exit status 2" "$?" 2
has "no board-lib.sh: named" "$OUT" "board-lib.sh missing"

# A signal after the kenv values are saved and set, before anything else was done.
monReset
touch "$S/sigkenv"
mon
same "signal before the module is touched: exit status 2" "$?" 2
has "signal before the module is touched: said" "$LOGF" "interrupted"
has "signal before the module is touched: kenv back, nothing else" "$LOGF" "restore: kenv values back"
untouched "signal before the module is touched"

# A signal in the middle of a dwell: the capture is stopped, the board is back.
monReset
touch "$S/sigtcp"
mon
same "signal during the capture: exit status 1" "$?" 1
has "signal during the capture: said" "$LOGF" "interrupted"
bootBack "signal during the capture"

[ "$fails" -eq 0 ] || { echo "$fails FAILED"; exit 1; }
echo "all passed"
