#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# T29b/T29c boot-time test harness, started by /root/t29b/rc.d/t29b in a
# one-shot MMCCAM boot.  Order: clear the one-shot setting, arm two
# fallback reboots, then run the steps of /root/t29b/steps.sh, logging
# each to disk with a sync, then reboot into the default kernel.
# Every log line and every new kernel message also goes out on the USB
# serial adapter (/dev/cuaU0, 115200), the board's only line to the test
# host while it is off the network; the kernel console itself is on a
# UART that is not wired (docs/pi5.md).
D=/root/t29b
TTY=/dev/cuaU0
# Every write to the root file system synchronous from here: sync(2)
# only schedules the writes and soft updates hold back new files, so a
# boot that wedges within a minute can leave no line at all.
mount -u -o sync / 2>/dev/null
n=$(cat $D/bootno 2>/dev/null || echo 0)
n=$((n + 1))
echo $n > $D/bootno
L=$D/boot-$n.log
LIMIT=$(cat $D/limit 2>/dev/null || echo 600)
# The next boot's files now, while this boot still runs: soft updates
# delay a new directory entry by up to about 30 s even on a sync mount,
# so a boot that wedges early leaves its own new file empty or absent;
# a file made in an earlier boot is only written into (T29h, not run).
: >> $D/boot-$((n + 1)).log
: >> $D/boot-$((n + 1)).dmesg

# T29h: when the USB adapter is an active kernel console (rc.test), it
# carries kernel messages only, and any open and close of /dev/cuaU0
# stops it (usb_serial.c ucom_close), so the harness leaves the port
# alone then: no harness lines and no relay on the line (not run).
UCOMCONS=0
case "$(sysctl -n kern.console 2>/dev/null | cut -d/ -f1)" in
*ucom,*) UCOMCONS=1 ;;
esac

# Board temperature, from the owner's fan module when it is loaded.
temp() {
	t=$(sysctl -n hw.rp1fan.temp 2>/dev/null) && echo " ${t} mC"
}

# One line to the serial adapter.  Opened per line: the getty revokes
# the line when it starts, which would end a descriptor kept open.
say() {
	[ $UCOMCONS = 0 ] && [ -c $TTY ] &&
	    timeout 3 sh -c "echo \"\$1\" > $TTY" sh "$*" 2>/dev/null
}

log() {
	echo "== $(date -u '+%H:%M:%S')$(temp) $*" >> $L
	say "t29: $(date -u '+%H:%M:%S')$(temp) $*"
	sync
}

run() {
	log "STEP $*"
	"$@" >> $L 2>&1
	rc=$?
	echo "-- exit $rc" >> $L
	say "t29: exit $rc"
	sync
}

: > $L
sync
# New kernel messages to the serial line every second, through tmpfs,
# so that a hang shows its last lines on the test host even when the SD
# card no longer takes writes; from the first message once the line is
# there.
[ $UCOMCONS = 0 ] && /usr/sbin/daemon -f /bin/sh -c ": > /tmp/t29.old; while :; do sleep 1; [ -c $TTY ] || continue; dmesg > /tmp/t29.new; diff /tmp/t29.old /tmp/t29.new | sed -n 's/^> /k: /p' > /tmp/t29.out; [ -s /tmp/t29.out ] && timeout 10 sh -c 'cat /tmp/t29.out > $TTY'; mv /tmp/t29.new /tmp/t29.old; done"
log "boot $n, limit ${LIMIT}s, ucom console $UCOMCONS"
cat /boot/nextboot.conf >> $L 2>&1
nextboot -D >> $L 2>&1
sync
# Fallbacks: an orderly reboot, then one without sync from a program
# that is already in memory (needs no disk to start the reboot).
/usr/sbin/daemon -f /bin/sh -c "sleep $LIMIT; echo 'fallback reboot' >> $L; sync; /sbin/shutdown -r now"
if [ -x $D/fallback ]; then
	/usr/sbin/daemon -f $D/fallback $((LIMIT + 150))
else
	/usr/sbin/daemon -f /bin/sh -c "sleep $((LIMIT + 150)); /sbin/reboot -nq"
fi
log "fallbacks armed"
# The kernel log, every 5 s, so that a hang leaves its last lines.
/usr/sbin/daemon -f /bin/sh -c "while :; do dmesg > $D/boot-$n.dmesg; sync; sleep 5; done"
# The USB serial driver comes with devd, late in rc on a kernel that has
# it as a module: wait for it, so that the lines of the module load
# reach the test host.
i=0
while [ ! -c $TTY ] && [ $i -lt 300 ]; do
	sleep 5
	i=$((i + 5))
done
# 115200 for an open before the getty's (which sets the same speed).
[ $UCOMCONS = 0 ] && [ -c $TTY ] &&
    stty -f $TTY.init 115200 clocal -crtscts 2>/dev/null
log "serial line $TTY after ${i}s"
run uname -a
run kenv cywfm_t29b
run sysctl kern.console debug.debugger_on_panic
# The owner's fan module, if there is one (built for GENERIC).
if [ -f /boot/modules/rp1fan.ko ]; then
	run kldload rp1fan
	run sh -c 'sysctl hw.rp1fan.temp hw.rp1fan.rpm hw.rp1fan.state 2>&1'
fi
if [ -f $D/steps.sh ]; then
	. $D/steps.sh
fi
log "steps done, rebooting"
sleep 5
sync
/sbin/shutdown -r now
