# SPDX-License-Identifier: BSD-2-Clause
#
# Stub commands for the tests of tools/unload-gate-test.sh,
# tools/btc-mode-test.sh, tools/first-join-delay.sh and
# tools/teardown-race-test.sh (and the board-lib.sh they share), sourced by
# tests/test_unload_gate.sh, test_btc_mode.sh, test_first_join_delay.sh and
# test_teardown_race.sh.  They stand for the board: files in the state
# directory $S hold the module (loaded), wlan0, the address, the kenv
# environment (env) and the syslog, and record what was asked of them
# (calls, order, kenv).  The tests add their own stubs for what is specific.
#
# Set by this file: REPO TOOLS WORK S bin MODDIR, the helpers has hasNot same
# count stub, stubsReset, and PATH (bin first).  kenv keeps the environment
# in $S/env as name=value lines; kldload copies it to $S/env.load.N so a test
# can see what the module was loaded with.  The files $S/failat (load number
# that fails), $S/unloadrc (status of kldunload), $S/stage (default
# net80211) and STUB_NOADDR=1 (no address ever) steer them.  fsync, dumpon
# and savecore log to $S/aux.calls (not to calls); dumpon -l prints the file
# $S/dumpdev and exits with the number in $S/dumponrc (default 0), savecore exits with the number in $S/savecorerc (default 1).
# pgrep prints the file $S/dhpids.  pwait writes "pwait ..." to $S/order and
# waits like the real one until the pids are gone or -t seconds have passed.

REPO=$(cd "$(dirname "$0")/.." && pwd)
TOOLS=$REPO/tools
WORK=$(mktemp -d)
trap 'for f in "$WORK"/state/*.pid; do [ ! -f "$f" ] || kill "$(cat "$f")" 2>/dev/null; done; rm -rf "$WORK"' EXIT
fails=0
S=$WORK/state
bin=$WORK/bin
MODDIR=$WORK/mod
mkdir "$S" "$bin" "$MODDIR" "$WORK/tmp"
: > "$MODDIR/boot-cywfm.ko"
: > "$MODDIR/test-cywfm.ko"
CYWFM_SYSLOG=$WORK/syslog
CYWFM_BOOT_MODULE=$MODDIR/boot-cywfm.ko
CYWFM_SUMMARY_WAIT=0
CYWFM_NET_WAIT=4
TMPDIR=$WORK/tmp
export CYWFM_SYSLOG CYWFM_BOOT_MODULE CYWFM_SUMMARY_WAIT CYWFM_NET_WAIT TMPDIR

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasRe() {	# hasRe "what" file "extended regular expression"
	if grep -qE -- "$3" "$2"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasNot() {	# hasNot "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then echo "FAIL $1"; fails=$((fails + 1))
	else echo "ok   $1"; fi
}
same() {	# same "what" got want
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 (got '$2', expected '$3')"; fails=$((fails + 1)); fi
}
count() {	# count file fixed-line: lines equal to it
	grep -cxF -- "$2" "$1"
}

stub() {	# stub name body
	printf '#!/bin/sh\nS=%s\n%s\n' "$S" "$2" > "$bin/$1"
	chmod +x "$bin/$1"
}

stub kenv '[ "$#" -gt 0 ] || { sed "s/=\(.*\)/=\"\1\"/" $S/env; exit 0; }
case $1 in
-u) echo "$*" >> $S/kenv; grep -v "^$2=" $S/env > $S/env.n; mv $S/env.n $S/env ;;
*=*) echo "$*" >> $S/kenv
    grep -v "^${1%%=*}=" $S/env > $S/env.n; mv $S/env.n $S/env
    echo "$1" >> $S/env ;;
*) l=$(grep "^$1=" $S/env) || exit 1; echo "${l#*=}" ;;
esac
exit 0'
stub kldload 'n=$(cat $S/loads 2>/dev/null || echo 0); n=$((n + 1)); echo $n > $S/loads
echo "kldload $*" >> $S/calls
cp $S/env $S/env.load.$n
[ "$n" = "$(cat $S/failat 2>/dev/null)" ] && exit 1
case $1 in *boot-cywfm.ko) : > $S/bootloaded ;; esac
: > $S/loaded
[ ! -f $S/onload ] || . $S/onload
[ -z "${SENDSIG:-}" ] || [ "$n" != "${SIGAT:-2}" ] || kill -$SENDSIG $PPID
exit 0'
stub kldunload 'echo "kldunload $*" >> $S/calls
u=$(cat $S/unloads 2>/dev/null || echo 0); u=$((u + 1)); echo $u > $S/unloads
rc=$(cat $S/unloadrc 2>/dev/null || echo 0)
[ ! -f $S/unloadat ] || [ "$u" = "$(cat $S/unloadat)" ] || rc=0
[ "$rc" != 0 ] || rm -f $S/loaded $S/bootloaded
[ ! -f $S/onunload ] || . $S/onunload
exit $rc'
stub kldstat '[ -f $S/loaded ]'
stub ifconfig 'echo "ifconfig $*" >> $S/calls
case "$*" in
"wlan0") [ -f $S/addr ] && echo "	inet 192.0.2.2 netmask 0xffffff00" ;;
"wlan0 create "*) : > $S/wlan0
    [ ! -f $S/nocreate ] || { rm -f $S/wlan0; exit 1; }
    echo "Dec  1 10:00:00 generic kernel: cywfm: wlan0 created on cywfm0, address aa:bb:cc:dd:ee:ff" >> $CYWFM_SYSLOG ;;
"wlan0 destroy") rm -f $S/wlan0 ;;
esac
exit 0'
stub service 'echo "service $*" >> $S/order
case "$*" in
"netif start wlan0") [ -n "${STUB_NOADDR:-}" ] || : > $S/addr ;;
"netif stop wlan0") rm -f $S/addr ;;
esac
exit 0'
stub sleep 'exit 0'
stub sync 'exit 0'
stub pkill 'echo "pkill $*" >> $S/calls; exit 0'
stub fsync 'echo "fsync $*" >> $S/aux.calls; exit 0'
stub dumpon 'echo "dumpon $*" >> $S/aux.calls
[ "$1" != -l ] || cat $S/dumpdev 2>/dev/null
exit $(cat $S/dumponrc 2>/dev/null || echo 0)'
stub savecore 'echo "savecore $*" >> $S/aux.calls
# -C takes devices, not a directory: refuse an argument that is a directory
if [ "$1" = -C ]; then shift; for a in "$@"; do [ ! -d "$a" ] || { echo "savecore: $a: not a dump device" >&2; exit 1; }; done; fi
exit $(cat $S/savecorerc 2>/dev/null || echo 1)'
stub pgrep 'cat $S/dhpids 2>/dev/null; exit 0'
stub pwait 'echo "pwait $*" >> $S/order
t=10; [ "$1" != -t ] || { t=$2; shift 2; }
i=0; max=$((t * 20))
for p in "$@"; do
	while kill -0 $p 2>/dev/null && [ $i -lt $max ]; do /bin/sleep 0.05; i=$((i + 1)); done
done
exit 0'
stub dmesg 'cat $S/dmesg 2>/dev/null; exit 0'

# sysctl: a value is the file $S/sysctl.<name> (hw.cywfm.stage and version
# have defaults); `sysctl -a` and `sysctl hw.cywfm` print sysctl.all and
# sysctl.list; a write (name=value) is recorded in $S/sysctl.set.
stub sysctl 'for a in "$@"; do last=$a; done
case $last in
*=*) echo "$last" >> $S/sysctl.set; [ ! -f $S/onset ] || . $S/onset; exit 0 ;;
esac
[ "$1" != -a ] || { cat $S/sysctl.all 2>/dev/null; exit 0; }
[ "$last" != hw.cywfm ] || { cat $S/sysctl.list 2>/dev/null; exit 0; }
if [ -f $S/sysctl.$last ]; then cat $S/sysctl.$last; exit 0; fi
case $last in
hw.cywfm.stage) cat $S/stage ;;
hw.cywfm.version) echo 0.22.12-t90 ;;
*) exit 1 ;;
esac'

stubsReset() {
	rm -f "$S"/kenv "$S"/calls "$S"/loads "$S"/unloads "$S"/unloadat "$S"/failat "$S"/unloadrc \
	    "$S"/order "$S"/loaded "$S"/bootloaded "$S"/addr "$S"/wlan0 \
	    "$S"/env.load.* "$S"/dmesg "$S"/onload "$S"/onunload "$S"/nocreate \
	    "$S"/sysctl.* "$S"/sigsent "$S"/onset "$S"/aux.calls "$S"/dumpdev \
	    "$S"/savecorerc "$S"/dhpids "$S"/dumponrc
	: > "$S/kenv"; : > "$S/calls"; : > "$S/order"; : > "$S/aux.calls"
	: > "$S/env"; : > "$CYWFM_SYSLOG"
	echo net80211 > "$S/stage"
	unset SENDSIG SIGAT STUB_NOADDR
	: > "$S/loaded"	# the board starts with the boot module loaded and on Wi-Fi
	: > "$S/addr"
}

PATH=$bin:$PATH
export PATH
