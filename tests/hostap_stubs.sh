# SPDX-License-Identifier: BSD-2-Clause
#
# Stub commands for the tests of tools/hostap-test.sh and the files it
# reads (test_hostap_test.sh, test_hostap_scen.sh), sourced by them.  They
# stand for the board: files in a work directory hold the module's state,
# wlan0, the station list and the kernel log, and record what the stubs
# were asked to do (the syslog file is the whole kernel log, the dmesg stub
# can show only a ring of it).  A clock stub moves 5 s per call of `date +%s', so the
# watch loop of the access point role ends at once.

REPO=$(cd "$(dirname "$0")/.." && pwd)
TEST=$REPO/tools/hostap-test.sh
WORK=$(mktemp -d)
trap 'for f in "$WORK"/*.dead "$WORK"/*.sup "$S/kid" "$S/sup.daemon"; do [ ! -f "$f" ] || kill "$(cat "$f")" 2>/dev/null; done; rm -rf "$WORK"' EXIT
fails=0
S=$WORK/state; bin=$WORK/bin; out=$WORK/out.txt
mkdir "$bin"

has() {		# has "what" "fixed text"
	if grep -qF -- "$2" "$out"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasnot() {
	if grep -qF -- "$2" "$out"; then echo "FAIL $1"; fails=$((fails + 1))
	else echo "ok   $1"; fi
}
is() {		# is "what" got expected
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 (got $2, expected $3)"; fails=$((fails + 1)); fi
}
called() {	# called "what" "fixed text in the calls"
	if grep -qF -- "$2" "$S/calls"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}

stub() { printf '#!/bin/sh\nS=%s\nbin=%s\n%s\n' "$S" "$bin" "$2" > "$bin/$1"; chmod +x "$bin/$1"; }
stub id 'cat $S/uid'
stub uname 'echo "FreeBSD 15.1-RELEASE-p7 arm64"'
# sleep: logged; each second released one line of the kernel log that is
# held back (file pending: "." is a second with no line), so a late line
# of the module comes after as many seconds of waiting as it was held.
stub sleep 'echo "$1" >> $S/sleeps; n=1; case $1 in ""|*[!0-9]*) ;; *) n=$1 ;; esac; i=0
while [ "$i" -lt "$n" ] && [ -s $S/pending ]; do l=$(head -n 1 $S/pending); tail -n +2 $S/pending > $S/pending.n; mv $S/pending.n $S/pending
	[ "$l" = . ] || echo "$l" >> $S/dmesg; i=$((i + 1)); done
sh $bin/_suptick $n'
# _bump counter: a hw.cywfm counter of the stub module goes up by one.
stub _bump 'echo $(($(cat $S/c.$1 2>/dev/null || echo 0) + 1)) > $S/c.$1'
stub _emit 'if [ -s $S/pending ]; then echo "$1" >> $S/pending; else echo "$1" >> $S/dmesg; fi'
# head: GNU head takes a count of 0, FreeBSD's refuses it; the stub refuses
# it too and records the call, so a kit that asks for 0 bytes fails a test.
stub head 'case "$*" in "-c 0"|"-n 0") echo "head: illegal $([ "$1" = -c ] && echo byte || echo line) count -- 0" >&2; echo zero >> $S/headzero; exit 1 ;; esac
PATH=${PATH#*:} exec head "$@"'
# _suptick n: n seconds pass for the supplicant stub, but only once the kit
# has stopped it (its pid file is gone).  suplate: seconds until the process
# is gone; socklate: seconds until its control socket file is gone.
stub _suptick '[ -f $S/suppf ] || exit 0
[ ! -e "$(cat $S/suppf)" ] || exit 0
[ ! -f $S/suprun ] || { w=0; while kill -0 "$(cat $S/sup.pid)" 2>/dev/null && [ $w -lt 40 ]; do PATH=${PATH#*:} sleep 0.05; w=$((w + 1)); done; }
i=0; while [ "$i" -lt "$1" ]; do i=$((i + 1))
	for f in suplate socklate; do [ -f $S/$f ] || continue
		l=$(cat $S/$f); [ "$l" -gt 0 ] || continue
		echo $((l - 1)) > $S/$f
		[ $((l - 1)) -gt 0 ] || if [ $f = suplate ]; then touch $S/supgo; w=0
			while kill -0 "$(cat $S/sup.pid)" 2>/dev/null && [ $w -lt 40 ]; do PATH=${PATH#*:} sleep 0.05; w=$((w + 1)); done
		else rm -f "$(cat $S/supctl)"; fi
	done
done'
stub date 'case "$1" in +%s) n=$(cat $S/clock); echo $((n + 5)) > $S/clock; echo $n ;; *) echo 10:00:00 ;; esac'
stub kldstat 'case "$*" in *wlan_xauth*) [ -f $S/xauth ] ;; *) [ -f $S/loaded ] ;; esac'
stub kldload 'echo "kldload $*" >> $S/calls; [ "$1" = wlan_xauth ] && { touch $S/xauth; exit 0; }; [ -f $S/noload ] && exit 1; touch $S/loaded'
stub kldunload '[ "$1" = wlan_xauth ] && { echo "unload wlan_xauth" >> $S/calls; rm -f $S/xauth; exit 0; }; echo unload >> $S/calls; rm -f $S/loaded'
stub dmesg 'if [ -f $S/ring ]; then tail -n "$(cat $S/ring)" $S/dmesg; else cat $S/dmesg; fi'
stub arp ':'
stub ping 'echo "ping $*" >> $S/calls
case "$*" in *"-c 300"*) [ ! -f $S/fw.tx ] || { echo $(($(cat $S/fw.tx) + 300)) > $S/fw.tx; echo $(($(cat $S/fw.fail) + $(cat $S/fwfailstep))) > $S/fw.fail; echo $(($(cat $S/fw.rx) + 250)) > $S/fw.rx; } ;; esac
cat $S/ping'
stub service 'echo "service $*" >> $S/calls; touch $S/wlan
case "$*" in "netif start wlan0") [ -f $S/nohome ] || echo associated > $S/status ;;
"devd onestatus") [ ! -f $S/devdoff ] || exit 1 ;; "devd start") rm -f $S/devdoff ;; esac'
stub hostapd 'echo "hostapd $*" >> $S/calls; while [ $# -gt 0 ]; do [ "$1" = -P ] && echo 999999 > "$2"; last=$1; shift; done
echo "$last" >> $S/hostapd.confs; ls -l "$last" | cut -c1-10 >> $S/hostapd.modes; cp "$last" $S/conf.last; [ ! -f $S/leak ] || echo "cywfm: leak $CYWFM_PSK" >> $S/dmesg
if [ -f $S/refusestart ]; then echo "cywfm: ap: BSS start refused before any command: stub" >> $S/dmesg
else n=$(($(cat $S/hn 2>/dev/null || echo 0) + 1)); echo $n > $S/hn
	if [ -f $S/norepeat ] && [ $((n % 2)) -eq 0 ]; then :; else
	[ ! -f $S/waitline ] || echo "cywfm: ap: BSS start waits: SSID not set yet" >> $S/dmesg
	d=0; [ ! -f $S/lag ] || { read ln ld < $S/lag; [ "$ln" != "$n" ] || d=$ld; }
	i=0; while [ "$i" -lt "$d" ]; do echo . >> $S/pending; i=$((i + 1)); done
	sec=WPA2-PSK; case $(sed -n "s/^wpa=//p" "$last") in 1) sec=WPA-PSK ;; 3) sec=WPA/WPA2-PSK ;; esac
	sh $bin/_emit "cywfm: ap: BSS started: generation 1, channel 6, 20 MHz, chanspec 0x1006, $sec, ssid length 11, beacon 100 TU, dtim 2, 12 steps at 1000 ms"; touch $S/started
	[ ! -f $S/flood ] || for i in 1 2 3 4 5 6; do echo "cywfm: cmd53 write $i" >> $S/dmesg; done
	echo running > $S/status; fi; fi
[ ! -f $S/failrise ] || echo $(($(cat $S/c.ap_bss_failed 2>/dev/null || echo 0) + 1)) > $S/c.ap_bss_failed'
stub hostapd_cli 'echo "hostapd_cli $*" >> $S/calls; sh $bin/_remove'
stub _remove 'echo $(cat $S/goneFor) > $S/gone; k=1
echo "cywfm: ap: station removed (command 201, reason $(($(cat $S/c.ap_kicks) + 3))): firmware status $(cat $S/rmstatus), errno 0" >> $S/dmesg
[ ! -f $S/extrakick ] || { echo "cywfm: ap: station removed (command 201, reason 15): firmware status 0, errno 0" >> $S/dmesg; k=2; rm -f $S/extrakick; }
[ ! -f $S/ghost ] || k=$((k + 1))
echo $(($(cat $S/c.ap_kicks) + k)) > $S/c.ap_kicks'
stub pgrep 'exit 1'
# pkill: a BSS that started is stopped with the lines of the kernel (stop,
# then the gate lines); a BSS that began open after the stop (openstop).
stub pkill 'if [ "$1" = -P ]; then echo "pkill -P $2" >> $S/calls; [ ! -s $S/kid ] || kill "$(cat $S/kid)" 2>/dev/null; exit 0; fi
g=
[ ! -f $S/started ] || { rm -f $S/started; g=1; sh $bin/_emit "cywfm: ap: BSS stopped: generation 1, station event mask 0x0"; }
[ ! -f $S/openstop ] || sh $bin/_emit "cywfm: ap: BSS started: generation 2, channel 6, 20 MHz, chanspec 0x1006, open, ssid length 11, beacon 100 TU, dtim 2, 12 steps at 1000 ms"
[ -z "$g" ] || { [ ! -f $S/gateopen ] || sh $bin/_emit "cywfm: ap: BSS not restarted open: it ran with security and privacy was cleared (hostapd stopping)"
	sh $bin/_emit "cywfm: ap: BSS not started: wlan0 is not up and running (net80211 dropped its stop); the vap goes to INIT"
	sh $bin/_emit "cywfm: ap: BSS not started: wlan0 to INIT"; }
exit 0'
stub tcpdump 'echo "tcpdump $*" >> $S/calls
for i in 1 2 3; do echo "1.0 IP 192.0.2.1 > 192.0.2.2: ICMP echo request, id 1, seq $i, length 64"; done
for i in 1 2; do echo "1.1 IP 192.0.2.2 > 192.0.2.1: ICMP echo reply, id 1, seq $i, length 64"; done'
stub nc 'case "$*" in *"-l 5099"*) echo go ;; *"-l 5098"*) echo done ;; *) cat > /dev/null; echo "nc $*" >> $S/calls ;; esac'
# daemon: -P records a supervisor, -p the shell that runs the command (with
# a sleep child of its own, as the real dead-man has), as processes that
# live until killed.  ps shows their command lines; the command is kept
# in daemon.cmd so a test can run it as a fired dead-man.
stub daemon 'echo "daemon $*" >> $S/calls; sp=; cp=
while [ $# -gt 0 ]; do case $1 in -P) sp=$2; shift ;; -p) cp=$2; shift ;; -f) ;; *) break ;; esac; shift; done
echo "$*" > $S/daemon.cmd
export PATH=${PATH#*:}
sleep 300 > /dev/null 2>&1 &
sup=$!; echo "daemon: sh[$$]" > $S/cmd.$sup
sh -c "sleep 300 > /dev/null 2>&1 & echo \$! > $S/kid; wait" > /dev/null 2>&1 &
ch=$!; echo "$*" > $S/cmd.$ch; echo $ch > $S/daemon.pid; echo $sup > $S/sup.daemon
[ -z "$sp" ] || echo $sup > "$sp"; [ -z "$cp" ] || echo $ch > "$cp"
w=0; while [ ! -s $S/kid ] && [ $w -lt 40 ]; do sleep 0.05; w=$((w + 1)); done'
# ps: the command line of a stub process (cmd.<pid>), any other live pid
# shows as "other"; a pid that is gone is an error, as in ps(1).
stub ps 'p=$(echo "$*" | sed "s/.*-p *//"); kill -0 "$p" 2>/dev/null || exit 1
cat $S/cmd.$p 2>/dev/null || echo other'
stub timeout 'echo "timeout $*" >> $S/calls; shift; "$@"'
# wpa_supplicant: like the real one, the pid file is written only when the
# process goes to the background (-B); started with -dd in the foreground
# it is the kit's own `&' that has to record the pid.  suprun: runs until
# TERM; suplate: ignores TERM until supgo; nopid: -B writes no pid file.
stub wpa_supplicant 'echo "wpa_supplicant $*" >> $S/calls; pf=; bg=0; echo "$CYWFM_TMP/cywfm-hostap-wpa.pid" > $S/suppf
for a in "$@"; do [ "$a" = -B ] && bg=1; done
while [ $# -gt 0 ]; do [ "$1" = -P ] && pf=$2
	[ "$1" = -c ] && cp "$2" $S/conf.last
	[ "$1" = -dd ] && echo "WPA: IE in 3/4 msg does not match with IE in Beacon/ProbeResp"; shift; done
[ "$bg" -eq 0 ] || [ -z "$pf" ] || [ -f $S/nopid ] || echo 999999 > $pf
[ ! -f $S/socklate ] || touch "$(cat $S/supctl)"
if [ -f $S/suplate ] || [ -f $S/suprun ]; then
	if [ "$bg" -eq 1 ]; then
		( trap "" TERM; while [ ! -f $S/supgo ] && [ -d $S ]; do PATH=${PATH#*:} sleep 0.1; done ) > /dev/null 2>&1 &
		[ -f $S/nopid ] || echo $! > $pf; echo $! > $S/sup.pid
	else
		echo $$ > $S/sup.pid; echo associated > $S/status
		if [ -f $S/suprun ]; then trap "echo termed >> $S/calls; exit 0" TERM; else trap "" TERM; fi
		while [ ! -f $S/supgo ] && [ -d $S ]; do PATH=${PATH#*:} sleep 0.1; done
		exit 0
	fi
fi
echo associated > $S/status'
stub wpa_cli 'printf "%s\n" "ssid=Secret Home" "wpa_state=COMPLETED" "key_mgmt=WPA2-PSK" "pairwise_cipher=CCMP"'
stub dhclient 'echo "dhclient $*" >> $S/calls; echo 198.51.100.7 > "$CYWFM_TMP/cywfm-hostap-lease"'
stub sysctl '[ -f $S/loaded ] || exit 1
case "$*" in
"-n hw.cywfm.stage") cat $S/stage ;;
"-n hw.cywfm.version") echo 0.18.0-t46 ;;
"-n hw.cywfm.chip_name") echo BCM4345 ;;
"-n hw.cywfm.fw_get") cat $S/fwget ;;
"-n hw.cywfm."*) n=${2#hw.cywfm.}; if [ -f "$S/c.$n" ]; then cat "$S/c.$n"; else echo 0; fi ;;
hw.cywfm.fw_get=*) r=${1#hw.cywfm.fw_get=}; echo "fw_get $r" >> $S/calls
	grep -qxF "$r" $S/refuse 2>/dev/null && exit 1
	n=${r%%[+/]*}; case $n in [0-9]*) n="cmd $n" ;; esac
	echo "$n: 4 bytes, word 0x1, text \"d8:3a:dd:00:00:09\"" > $S/fwget
	case $r in sta_info+*) printf "%s\n" "cywfm: fw_get sta_info +000: 04 00 b4 00" \
	    "cywfm: fw_get sta_info +010: 02 11 22 33 44 55 00 00 01 00" >> $S/dmesg
	    if [ -f $S/fw.tx ]; then w() { printf "%02x %02x %02x %02x" $(($1 & 255)) $((($1 >> 8) & 255)) $((($1 >> 16) & 255)) $((($1 >> 24) & 255)); }
		echo "cywfm: fw_get sta_info +030: 00 00 00 00 $(w $(cat $S/fw.tx)) $(w $(cat $S/fw.fail)) $(w $(cat $S/fw.rx))" >> $S/dmesg; fi ;; esac ;;
hw.cywfm.ev_dump=*) echo "$1" >> $S/calls ;;
hw.cywfm) echo "hw.cywfm.rx_drop.no_node: $(cat $S/nonode)"; echo "hw.cywfm.tx_drop.port: 0" ;;
esac'
stub ifconfig 'echo "ifconfig $*" >> $S/calls
case "$*" in
"wlan0") [ -f $S/wlan ] || exit 1
	[ ! -f $S/flags ] || echo "wlan0: flags=$(cat $S/flags) metric 0 mtu 1500"
	echo "	ssid Secret Home channel 11 bssid 34:e1:a9:00:00:01"; echo "	status: $(cat $S/status)"
	[ ! -f $S/hidden ] || echo "	flags=8043<UP,hidessid>"
	[ "$(cat $S/status)" != associated ] || echo "	inet 203.0.113.9 netmask 0xffffff00" ;;
"wlan0 hidessid") touch $S/hidden ;;
"wlan0 channel"*) if [ -s $S/chanfail ] && [ "$(cat $S/chanfail)" -gt 0 ]; then echo $(($(cat $S/chanfail) - 1)) > $S/chanfail
	echo "ifconfig: unknown/undefined channel number $3" >&2; exit 1; fi
	sh $bin/_bump chan_table_writes ;;
"wlan0 mac:kick"*) sh $bin/_remove ;;
"wlan0 up scan") [ -f $S/noscan ] || echo $(($(cat $S/c.scans) + 1)) > $S/c.scans ;;
"wlan0 create"*) touch $S/wlan; sh $bin/_bump chan_table_writes; sh $bin/_bump chan_table_moves ;;
"wlan0 destroy") rm -f $S/wlan ;;
"wlan0 list sta") if [ -f $S/scen ]; then echo "ADDR AID CHAN RATE RSSI IDLE"; g=$(cat $S/gone)
	if [ "$g" -gt 0 ]; then echo $((g - 1)) > $S/gone; else echo "02:11:22:33:44:55 1 6 54M -50 0"; fi; exit 0; fi
	n=$(cat $S/stacalls); echo $((n + 1)) > $S/stacalls
	echo "ADDR               AID CHAN RATE RSSI IDLE"
	[ "$n" -ge 1 ] && echo "02:11:22:33:44:55    1    6  54M  -50    0"
	echo "cywfm: event association indication: status 0, reason 0, address 02:11:22:33:44:55" >> $S/dmesg ;;
"-v wlan0 list scan") cat $S/scan ;;
"wlan0 ssid"*) cat $S/status_up > $S/status
	case "$*" in *" channel "*) sh $bin/_bump chan_table_writes ;; esac
	[ ! -f $S/emitopen ] || sh $bin/_emit "cywfm: ap: BSS started: generation 1, channel 6, 20 MHz, chanspec 0x1006, open, ssid length 11, beacon 100 TU, dtim 2, 12 steps at 1000 ms" ;;
esac'

reset() {	# a board on its home network, module loaded, wlan0 associated
	rm -rf "$S"; mkdir "$S"
	echo 0 > "$S/uid"; echo net80211 > "$S/stage"; echo 1000 > "$S/clock"
	echo 0 > "$S/stacalls"; echo 0 > "$S/nonode"; : > "$S/calls"
	echo 0 > "$S/gone"; echo 2 > "$S/goneFor"; echo 0 > "$S/rmstatus"
	echo 0 > "$S/c.ap_kicks"; echo 0 > "$S/c.scans"
	echo "cywfm: booted on My Home Net, address d8:3a:dd:00:00:01" > "$S/dmesg"
	echo associated > "$S/status"; echo running > "$S/status_up"
	touch "$S/loaded" "$S/wlan"
	ln -s "$S/dmesg" "$S/messages"	# the syslog file: all of the log, never a ring
	printf '%s\n' '20 packets transmitted, 20 packets received, 0.0% packet loss' \
	    'round-trip min/avg/max/stddev = 2.1/3.2/4.3/0.5 ms' > "$S/ping"
	printf '%s\n' 'SSID/MESH ID                      BSSID              CHAN RATE    S:N     INT CAPS' \
	    'Secret Home                       34:e1:a9:00:00:01   11   54M  -70:-92   100 EP   RSN<v1>' \
	    'cywfm-test                        02:aa:bb:cc:dd:ee    6   54M  -40:-92   100 E    WME' > "$S/scan"
	echo "0123456789" > "$WORK/wep.key"
	echo "ssid=Secret Home" > "$WORK/wpa.conf"
}

resetSta() { reset; echo associated > "$S/status_up"; }

run() { CYWFM_SYSLOG=${CYWFM_SYSLOG:-$S/messages} CYWFM_TMP=$WORK CYWFM_CTRL_DIR=${CYWFM_CTRL_DIR-$WORK/ctrl} PATH=$bin:$PATH sh "$TEST" "$@" > "$out" 2>&1; echo $?; }
