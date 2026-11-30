#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Reproducer: interface routes stay behind in the old FIB when an
# interface is moved to another FIB before its address is removed.
#
# Needs: FreeBSD, root, net.fibs >= 2 (raise at run time with
#        `sysctl net.fibs=2`; it cannot be lowered without a reboot).
# Acts only on a scratch interface it creates itself (lo9, epair9a/b or
# tap9) and on test addresses from the documentation ranges
# 198.51.100.0/24 (RFC 5737) and 2001:db8:9::/64 (RFC 3849).
# It never touches other interfaces or routes outside those prefixes.
#
# Usage: sh fib-route-repro.sh [moved|control|aliasonly|cleanup]
#   moved     (default) address added in FIB $FROM, interface moved to
#             FIB $TO, address removed, interface destroyed, created
#             again in FIB $FROM and the address added again.
#   control   the same without the FIB move; must come out clean.
#   aliasonly as moved, but no destroy: after `-alias` the interface is
#             moved back to FIB $FROM and the address added again.
#   cleanup   as moved, plus `route delete` of the stale routes before
#             the address is added again.
# Environment:
#   REPRO_IF      lo (default), epair or tap
#   REPRO_AF      inet (default) or inet6
#   REPRO_FROM    FIB the address is added in (default 0)
#   REPRO_TO      FIB the interface is moved to (default 1)
#   REPRO_ALLFIBS 0 or 1: set net.add_addr_allfibs for the run and
#                 restore it at the end; unset = leave as it is
#
# Exit status: 0 = clean (no stale route, address can be added again),
#              1 = stale route left in FIB $FROM and/or re-adding failed,
#              2 = precondition not met.
# Cleans up after itself, also on error.

mode=${1:-moved}
iftype=${REPRO_IF:-lo}
af=${REPRO_AF:-inet}
from=${REPRO_FROM:-0}
to=${REPRO_TO:-1}
status=0

case $mode in moved|control|aliasonly|cleanup) ;;
	*) echo "unknown mode: $mode"; exit 2 ;; esac
case $iftype in
	lo)    ifc=lo9;     make=lo9 ;;
	epair) ifc=epair9a; make=epair9 ;;
	tap)   ifc=tap9;    make=tap9 ;;
	*) echo "REPRO_IF must be lo, epair or tap"; exit 2 ;;
esac
case $af in
	inet)  addr=198.51.100.9; plen=24; pfx=198.51.100.
	       addcmd="inet $addr/$plen" ;;
	inet6) addr=2001:db8:9::9; plen=64; pfx=2001:db8:9:
	       addcmd="inet6 $addr prefixlen $plen" ;;
	*) echo "REPRO_AF must be inet or inet6"; exit 2 ;;
esac

[ "$(id -u)" -eq 0 ] || { echo "run as root"; exit 2; }
fibs=$(sysctl -n net.fibs)
[ "$from" -lt "$fibs" ] && [ "$to" -lt "$fibs" ] ||
	{ echo "net.fibs=$fibs too small: sysctl net.fibs=2"; exit 2; }
ifconfig $ifc >/dev/null 2>&1 && { echo "$ifc exists, remove it first"; exit 2; }
case $iftype in
	epair) kldstat -qm if_epair || kldload -n if_epair || exit 2 ;;
	tap)   kldstat -qm if_tuntap || kldstat -qm if_tap ||
	           kldload -n if_tuntap || exit 2 ;;
esac

oldall=$(sysctl -n net.add_addr_allfibs)
[ -n "$REPRO_ALLFIBS" ] && sysctl net.add_addr_allfibs="$REPRO_ALLFIBS" >/dev/null

cleanup() {
	ifconfig $ifc destroy 2>/dev/null
	for f in $from $to; do
		route -qn delete -fib $f -$af $addr >/dev/null 2>&1
		route -qn delete -fib $f -$af $addr/$plen >/dev/null 2>&1
	done
	[ -n "$REPRO_ALLFIBS" ] && sysctl net.add_addr_allfibs="$oldall" >/dev/null
}
trap cleanup EXIT
trap 'exit 2' INT TERM HUP

echo "uname:  $(uname -a)"
echo "sysctl: net.fibs=$fibs net.add_addr_allfibs=$(sysctl -n net.add_addr_allfibs)"
echo "mode:   $mode  if=$ifc  af=$af  addr=$addr/$plen  fib $from -> $to"
msgs=$(dmesg | wc -l)

show() { # $1 = fib
	echo "--- netstat -rn -f $af -F $1 (lines with $pfx)"
	netstat -rn -f $af -F "$1" | grep -F "$pfx" || echo "(none)"
}
both() { echo "== $*"; show $from; show $to; }
mkif() {
	ifconfig $make create >/dev/null || exit 2
	[ "$from" -ne 0 ] && ifconfig $ifc fib $from
	echo "($ifc created, $(ifconfig $ifc | grep -o 'fib: [0-9]*' || echo 'fib: 0'))"
	[ "$af" = inet6 ] && ifconfig $ifc inet6 -ifdisabled
	ifconfig $ifc up
}
readd() {
	if ifconfig $ifc $addcmd; then
		echo "RESULT: address added again"
	else
		echo "RESULT: adding the address failed"
		status=1
	fi
}

mkif
ifconfig $ifc $addcmd
both "address added in FIB $from"

[ "$mode" != control ] && { ifconfig $ifc fib $to; both "after: ifconfig $ifc fib $to"; }

ifconfig $ifc $af $addr -alias
both "after: ifconfig $ifc $af $addr -alias"

if [ "$mode" = aliasonly ]; then
	netstat -rn -f $af -F $from | grep -qF "$pfx" &&
		{ echo "RESULT: stale route left in FIB $from after -alias"; status=1; }
	ifconfig $ifc fib $from
	echo "== move $ifc back to FIB $from and add $addr again"
	readd
else
	ifconfig $ifc destroy
	both "after: ifconfig $ifc destroy"
	netstat -rn -f $af -F $from | grep -qF "$pfx" &&
		{ echo "RESULT: stale route left in FIB $from"; status=1; }
	if [ "$mode" = cleanup ]; then
		echo "== route delete in FIB $from"
		route -n delete -fib $from -$af $addr
		route -n delete -fib $from -$af $addr/$plen
		show $from
	fi
	echo "== create $ifc again in FIB $from and add $addr"
	mkif
	readd
fi
route -n get -fib $from -$af $addr 2>&1 | sed -n '1,9p'
echo "--- kernel messages during the run"
dmesg | tail -n +$((msgs + 1)) | grep -v '^$' || true
exit $status
