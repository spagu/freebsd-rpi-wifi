# SPDX-License-Identifier: BSD-2-Clause
#
# Sourced by tools/unload-gate-test.sh, tools/btc-mode-test.sh,
# tools/first-join-delay.sh, tools/teardown-race-test.sh,
# tools/sae-test.sh and the monitor command of tools/rf-survey.sh (not run
# on its own): the parts that scripts which take wlan0 down have in common.
# Copy it to the board with the script, together with tools/kenv-keep.sh,
# tools/join-summary.sh, tools/join-count.awk and tools/sysctl-read.c.
#
# The script sets before the "." command:
#   blDir    the directory of the script ($(dirname "$0"))
#   log      the log file, work  a private directory (mktemp -d)
# and calls blInit.  A missing helper file ends the script with status 2
# before anything on the board has changed.
#
#   blStep text      one log line: time, text, with MAC addresses, network
#                    names and keys masked; also on stdout
#   blTuneCheck s    0 when s is "name=value ..." with plain names and
#                    values; 2 and a message otherwise
#   blTuneNames s    the names of s
#   blTune s         set hw.cywfm.<name>=<value> in kenv for each pair
#   blGuard          2 when card_guard and irq_fix would both be 0 for a
#                    load (the module is never loaded that way)
#   blLoad module    blGuard, then kldload
#   blReader         sets $reader to tools/sysctl-read (built into $work with
#                    cc when only the source is there); 2 if none
#   blHasAddr, blWait  an inet address on wlan0; wait up to CYWFM_NET_WAIT s
#   blSync           fsync(1) on the log, so the last step is on the disk when
#                    the board stops; with no fsync(1), sync(8), which does
#                    not wait (said once in the log)
#   blPanicCheck     logs what a panic would leave behind and changes
#                    nothing: dumpon -l, savecore -C (no argument; its
#                    exit status is logged as is, see below), the newest
#                    $CYWFM_CRASH_DIR/info.N (default /var/crash) with its
#                    panic string, kern.panic_reboot_wait_time; 0 when a
#                    dump device is set, 1 when none
#   blJoinStop W D   stops the wpa_supplicant of the pid file $blWpaPid and,
#                    with D=1, the dhclient of wlan0; W=1 then waits for them
#                    with pwait -t CYWFM_STOP_WAIT (default 10) s and returns
#                    1 (one log line) when one is still there
#   blRestore        once: wlan0 destroyed, the test module unloaded, the
#                    kenv values put back, /boot/modules/cywfm.ko loaded and
#                    the network of rc.conf started, as the board booted; 1
#                    when no address came or a module step failed.  It
#                    catches INT, TERM and HUP from its first line on and
#                    goes on, so a signal cannot end it halfway.  ^C on the
#                    terminal still ends the one step that is running (a
#                    step that hangs), and the next step follows.  It never
#                    restarts the board and never writes /etc/rc.conf,
#                    /boot/loader.conf or /boot/modules.
# The scripts do not set hw.bcm2835.sdhci.pio_mode.
#
# CYWFM_BOOT_MODULE (default /boot/modules/cywfm.ko) names the module that
# is loaded at the end; CYWFM_NET_WAIT (default 120) the seconds to wait
# for the address.

blBootModule=${CYWFM_BOOT_MODULE:-/boot/modules/cywfm.ko}
blNetWait=${CYWFM_NET_WAIT:-120}
blDone=0
blWaited=0
blBad=0
blCrashDir=${CYWFM_CRASH_DIR:-/var/crash}
blStopWait=${CYWFM_STOP_WAIT:-10}
blWpaPid=
blSyncSaid=0

blInit() {
	if [ ! -r "$blDir/kenv-keep.sh" ]; then
		echo "$(basename "$0"): $blDir/kenv-keep.sh missing (copy tools/kenv-keep.sh next to the script)" >&2
		exit 2
	fi
	. "$blDir/kenv-keep.sh"
	case $blNetWait in
	''|*[!0-9]*)
		echo "$(basename "$0"): CYWFM_NET_WAIT must be a number of seconds, got '$blNetWait'" >&2
		exit 2 ;;
	esac
	case $blStopWait in
	''|*[!0-9]*)
		echo "$(basename "$0"): CYWFM_STOP_WAIT must be a number of seconds, got '$blStopWait'" >&2
		exit 2 ;;
	esac
}

# MAC addresses, network names and keys never reach the log.
blMask() {
	sed -E -e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/xx:xx:xx:xx:xx:xx/g' \
	    -e 's/([Ss][Ss][Ii][Dd][ =]*)"[^"]*"/\1"<removed>"/g' \
	    -e 's/([Ss][Ss][Ii][Dd]=)[^ "]+/\1<removed>/g' \
	    -e 's/(join of) "[^"]*"/\1 "<removed>"/g' \
	    -e 's/([Pp][Ss][Kk]|[Pp]assphrase|[Pp]assword)([ =:]+)[^ ]+/\1\2<removed>/g'
}

blStep() {
	echo "$(date +%H:%M:%S) $*" | blMask | tee -a "$log"
}

# sync(2) does not wait for the disk; fsync(2) on the log does.
blSync() {
	if command -v fsync >/dev/null 2>&1; then
		fsync "$log" 2>/dev/null
		return 0
	fi
	if [ "$blSyncSaid" = 0 ]; then
		blSyncSaid=1
		blStep "sync: no fsync(1) on this system, using sync(8), which does not wait for the disk"
	fi
	sync
}

# What a panic would leave behind.  Changes nothing.
blPanicCheck() {
	blDev=$(dumpon -l 2>/dev/null)
	blDevRc=$?
	blHave=1
	case $blDev in
	''|/dev/null|none) ;;
	*)	[ "$blDevRc" != 0 ] || blHave=0 ;;
	esac
	if [ "$blHave" = 0 ]; then
		blStep "panic-check: dump device $blDev"
		# savecore -C [-v] [device ...]: the arguments are dump devices,
		# not the crash directory, so none is given.  Exit status 0 =
		# a dump is waiting, 1 = none: [U], read from savecore(8) of
		# 15.1 on the board before the first run counts on it.
		savecore -C >/dev/null 2>&1
		blStep "panic-check: savecore -C exit status $? (0 = dump present, 1 = none; [U])"
	else
		blStep "panic-check: no dump device (dumpon -l shows none)"
	fi
	blInfo=$(ls -t "$blCrashDir"/info.[0-9]* 2>/dev/null | head -1)
	if [ -n "$blInfo" ]; then
		blStep "panic-check: newest $(basename "$blInfo"): $(sed -n 's/^ *Panic String: *//p' "$blInfo" | head -1)"
	else
		blStep "panic-check: no info.N in $blCrashDir"
	fi
	blStep "panic-check: kern.panic_reboot_wait_time $(sysctl -n kern.panic_reboot_wait_time 2>/dev/null || echo unknown)"
	return $blHave
}

# Stops the join processes; with W=1 waits until they are gone.
blJoinStop() {
	blPids=
	if [ -n "$blWpaPid" ] && [ -r "$blWpaPid" ]; then
		blPids=$(cat "$blWpaPid")
		kill $blPids 2>/dev/null
		rm -f "$blWpaPid"
	fi
	if [ "${2:-0}" = 1 ]; then
		blPids="$blPids $(pgrep -f 'dhclient: wlan0' 2>/dev/null)"
		pkill -f 'dhclient: wlan0' 2>/dev/null
	fi
	[ "${1:-0}" = 1 ] || return 0
	blPids=$(echo $blPids)
	[ -n "$blPids" ] || return 0
	pwait -t "$blStopWait" $blPids 2>/dev/null
	blAlive=
	for blP in $blPids; do
		if kill -0 "$blP" 2>/dev/null; then blAlive="$blAlive $blP"; fi
	done
	[ -z "$blAlive" ] && return 0
	blStep "stop: wpa_supplicant or dhclient still running after $blStopWait s"
	return 1
}

blTuneNames() {
	for blT in $1; do
		echo "${blT%%=*}"
	done
}

blTuneCheck() {
	for blT in $1; do
		case $blT in
		*=*) ;;
		*)	echo "$(basename "$0"): tunable '$blT' is not name=value" >&2
			return 2 ;;
		esac
		blN=${blT%%=*}
		blV=${blT#*=}
		case $blN in
		''|*[!A-Za-z0-9_.]*)
			echo "$(basename "$0"): tunable name '$blN' is not a plain name (hw.cywfm.<name> only)" >&2
			return 2 ;;
		esac
		case $blV in
		''|*[!A-Za-z0-9_.,:/-]*)
			echo "$(basename "$0"): tunable value '$blV' of $blN is empty or has odd characters" >&2
			return 2 ;;
		esac
	done
	return 0
}

blTune() {
	for blT in $1; do
		kenv "hw.cywfm.${blT%%=*}=${blT#*=}" >/dev/null
	done
}

# card_guard and irq_fix both 0 is the combination that lets the shared
# SDHCI interrupt lose events; the effective values (kenv, default 1) are
# looked at before every load.
blGuard() {
	blCg=$(kenv hw.cywfm.card_guard 2>/dev/null)
	blIf=$(kenv hw.cywfm.irq_fix 2>/dev/null)
	if [ "${blCg:-1}" = 0 ] && [ "${blIf:-1}" = 0 ]; then
		blStep "refused: hw.cywfm.card_guard and hw.cywfm.irq_fix are both 0; the module is not loaded that way"
		return 2
	fi
	return 0
}

blLoad() {
	blGuard || return 2
	kldload "$1"
}

blReader() {
	reader=${CYWFM_SYSCTL_READ:-}
	if [ -z "$reader" ] && [ -x "$blDir/sysctl-read" ]; then
		reader=$blDir/sysctl-read
	fi
	if [ -z "$reader" ] && [ -r "$blDir/sysctl-read.c" ]; then
		if cc -O2 -o "$work/sysctl-read" "$blDir/sysctl-read.c" 2>"$work/cc.err"; then
			reader=$work/sysctl-read
		else
			echo "$(basename "$0"): cc could not build $blDir/sysctl-read.c:" >&2
			cat "$work/cc.err" >&2
			return 2
		fi
	fi
	if [ -z "$reader" ] || [ ! -x "$reader" ]; then
		echo "$(basename "$0"): sysctl-read not found (build it: cc -O2 -o sysctl-read tools/sysctl-read.c, or set CYWFM_SYSCTL_READ)" >&2
		return 2
	fi
	return 0
}

blHasAddr() {
	ifconfig wlan0 2>/dev/null | grep -q "inet "
}

# Waits up to $1 seconds (default CYWFM_NET_WAIT); blWaited is the time spent.
blWait() {
	blLimit=${1:-$blNetWait}
	blWaited=0
	while [ "$blWaited" -lt "$blLimit" ] && ! blHasAddr; do
		sleep 2
		blWaited=$((blWaited + 2))
	done
	blHasAddr
}

# The board as it booted, once, also after a failed run or a signal.  INT,
# TERM and HUP are caught by an empty handler from here on, so a signal during
# the restore cannot end it halfway: the handler of the script would call
# blRestore again, which returns at once because of blDone.  The signals are
# caught, not ignored (trap ''): an ignored signal stays ignored in every
# command started below, and the daemons that "service netif start" leaves
# behind would then run with INT, TERM and HUP ignored.
blRestore() {
	trap ':' INT TERM HUP
	[ "$blDone" = 0 ] || return 0
	blDone=1
	service netif stop wlan0 >/dev/null 2>&1
	ifconfig wlan0 destroy 2>/dev/null
	if kldstat -q -m cywfm && ! kldunload cywfm; then
		blStep "restore: kldunload of the test module failed"
		blBad=1
	fi
	kenvRestore
	if [ -r "$blBootModule" ]; then
		if ! kldstat -q -m cywfm; then
			blStep "restore: kldload $blBootModule"
			kldload "$blBootModule" || { blStep "restore: kldload of the boot module failed"; blBad=1; }
		fi
	else
		blStep "restore: no boot module at $blBootModule, none loaded"
		[ "$blBad" = 0 ]
		return
	fi
	blHasAddr || service netif start wlan0 >/dev/null 2>&1
	if blWait; then
		blStep "restore: network again after $blWaited s"
		[ "$blBad" = 0 ]
		return
	else
		blStep "restore: no address on wlan0 after $blWaited s (CYWFM_NET_WAIT=$blNetWait); the board is not restarted by this script"
		return 1
	fi
}
