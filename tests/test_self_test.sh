#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/self-test.sh.  Stub commands stand for the board: files
# in a work directory say whether the module is loaded, whether wlan0
# exists and is associated, and what the stubs were asked to do.
#
#   sh tests/test_self_test.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
TEST=$REPO/tools/self-test.sh
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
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

stub() { printf '#!/bin/sh\nS=%s\n%s\n' "$S" "$2" > "$bin/$1"; chmod +x "$bin/$1"; }
stub id 'cat $S/uid'
stub uname 'echo "FreeBSD 15.0-RELEASE-p13 arm64"'
stub sleep ':'
stub ofwdump 'cat "$(cat $S/tree)"'
stub kldstat '[ -f $S/loaded ]'
stub kldload '[ -f $S/noload ] && exit 1; echo "$*" >> $S/calls; touch $S/loaded'
stub kldunload '[ -f $S/nounload ] && exit 1; echo unload >> $S/calls; rm -f $S/loaded'
stub dmesg 'echo "cywfm: MAC address d8:3a:dd:11:22:33"; echo "uart0: other"'
stub route 'cat $S/route 2>/dev/null'
stub ping 'cat $S/ping'
stub sysctl '[ -f $S/loaded ] || exit 1
case "$*" in
"-n hw.cywfm.stage") cat $S/stage ;;
"-n hw.cywfm.board") cat $S/board ;;
"-n hw.cywfm.version") echo 0.16.1-t36 ;;
"-n hw.cywfm.chip_name") echo BCM43430 ;;
"-n hw.cywfm.link_rssi") echo -70 ;;
"-n hw.cywfm.ctl_fw_errors") cat $S/fwerrors ;;
"-n hw.cywfm.scan_busy") [ -f $S/scanbusy ] || exit 1; cat $S/scanbusy ;;
"-n hw.cywfm."*) echo 4 ;;
"hw.cywfm") echo "hw.cywfm.stage: net80211"; echo "hw.cywfm.mac: d8:3a:dd:11:22:33"
	echo "hw.cywfm.rx_errors: $(cat $S/errors)"
	echo "hw.cywfm.ctl_fw_errors: $(cat $S/fwerrors)"; echo "hw.cywfm.tx_drop.bus: 0" ;;
esac'
stub ifconfig 'case "$*" in
"wlan0 create"*) echo "$*" >> $S/calls; touch $S/wlan ;;
"wlan0 destroy") echo destroy >> $S/calls; rm -f $S/wlan ;;
"wlan0 up scan") echo upscan >> $S/calls ;;
"wlan0 scan") echo scanread >> $S/calls; cat $S/scan ;;
"wlan0 list scan") cat $S/scan ;;
"wlan0") [ -f $S/wlan ] || exit 1; cat $S/ifconfig ;;
esac'

reset() {	# the board as booted from rc.conf, on a network
	rm -rf "$S"; mkdir "$S"
	echo 0 > "$S/uid"; echo net80211 > "$S/stage"; echo 0 > "$S/errors"; echo 0 > "$S/fwerrors"
	echo "$REPO/tests/fixtures/zero2w-device-tree.txt" > "$S/tree"
	touch "$S/loaded" "$S/wlan"; : > "$S/calls"
	printf '%s\n' 'SSID/MESH ID    BSSID              CHAN RATE    S:N     INT CAPS' \
	    'My Home Net     34:e1:a9:00:00:01   11   54M  -70:-92   100 EP' \
	    'other           34:e1:a9:00:00:02    1   54M  -80:-92   100 EP' \
	    'five            34:e1:a9:00:00:03   36   54M  -80:-92   100 EP' > "$S/scan"
	printf '%s\n' 'wlan0: flags=8843<UP> metric 0 mtu 1500' \
	    '	ether d8:3a:dd:11:22:33' \
	    '	inet 192.168.1.37 netmask 0xffffff00 broadcast 192.168.1.255' \
	    '	ssid My Home Net channel 11 (2462 MHz 11g) bssid 34:e1:a9:00:00:01' \
	    '	status: associated' > "$S/ifconfig"
	echo '    gateway: 192.168.1.1' > "$S/route"
	printf '%s\n' '20 packets transmitted, 20 packets received, 0.0% packet loss' \
	    'round-trip min/avg/max/stddev = 9.1/10.2/12.3/0.5 ms' > "$S/ping"
}

run() { PATH=$bin:$PATH sh "$TEST" "$@" > "$out" 2>&1; echo $?; }

# 1. A running, associated board: everything read, nothing changed.
reset
is "running board: passes" "$(run)" 0
has "result line" "- Result: passed"
has "system line" "FreeBSD 15.0-RELEASE-p13 arm64"
has "board from the device tree" "| Board profile | ok | raspberrypi,model-zero-2-w |"
has "module found loaded" "already loaded, version 0.16.1-t36"
has "stage" 'stage `net80211`'
has "chip" "BCM43430 rev 4"
has "scan counted by band" "3 networks: 2 at 2.4 GHz, 1 at 5 GHz"
has "scan from the held list" "no new scan started"
has "association" "channel 11, signal -70 dBm"
has "address" "IPv4 address on wlan0"
has "ping" "0.0% lost, round trip min/avg/max/stddev = 9.1/10.2/12.3/0.5 ms"
has "counters" "| Error counters | ok | all 0 |"
has "board report appended" "## Proposed profile"
hasnot "no network name" "My Home Net"
hasnot "no MAC address" "d8:3a:dd"
hasnot "no access point address" "34:e1:a9"
hasnot "no IP address" "192.168.1.37"
hasnot "other devices' messages left out" "uart0"
is "nothing loaded, created, removed or scanned" "$(cat "$S/calls")" ""

# 2. Not loaded and no module named.
reset; rm "$S/loaded" "$S/wlan"
is "no module: fails" "$(run)" 1
has "says how" "not loaded; give the file with -m"

# 3. Loads, creates wlan0, restores the state.
reset; rm "$S/loaded" "$S/wlan"
sed -i.bak 's/status: associated/status: no carrier/' "$S/ifconfig"
is "load run: passes" "$(run -m /tmp/cywfm.ko -c GB)" 0
has "loaded" "loaded /tmp/cywfm.ko"
has "association skipped" "wlan0 is not associated"
has "not associated: fresh scan" "3 networks: 2 at 2.4 GHz, 1 at 5 GHz |"
has "unloaded" "| Unload | ok | module unloaded |"
is "calls in order" "$(tr '\n' ';' < "$S/calls")" "/tmp/cywfm.ko;wlan0 create wlandev cywfm0 country GB;upscan;scanread;destroy;unload;"

reset; rm "$S/loaded" "$S/wlan"
is "-k: passes" "$(run -m /tmp/cywfm.ko -k)" 0
is "-k: nothing removed" "$(tr '\n' ';' < "$S/calls")" "/tmp/cywfm.ko;wlan0 create wlandev cywfm0;"

reset; rm "$S/loaded" "$S/wlan"; touch "$S/nounload"
is "failing unload: fails" "$(run -m /tmp/cywfm.ko)" 1
has "failing unload: said" "kldunload failed"

reset; rm "$S/loaded"; touch "$S/noload"
is "failing load: fails" "$(run -m /tmp/cywfm.ko)" 1
has "failing load: said" "kldload /tmp/cywfm.ko failed"

# 4. A board without a profile is never loaded.
reset; rm "$S/loaded" "$S/wlan"
{ echo "Node 0x48: "; echo "  compatible:"; echo "    65 78 2c 62 00 "
  echo "  model:"; echo "    45 78 00 "; } > "$WORK/unknown.txt"
echo "$WORK/unknown.txt" > "$S/tree"
is "no profile: fails" "$(run -m /tmp/cywfm.ko)" 1
has "no profile: refused" "none: load refused"
is "no profile: no load" "$(cat "$S/calls")" ""

reset; echo /nonexistent > "$S/tree"
is "no device tree: still runs" "$(run)" 0
has "no device tree: skipped" "| Board profile | skip |"

# 4b. A board without a device tree (ACPI): the report is the SMBIOS one.
stub ofwdump 'exit 1'
stub kenv 'case "$2" in smbios.system.product) echo "Raspberry Pi 5 Model B" ;; *) exit 1 ;; esac'
stub devinfo 'echo "      sdhci_acpi1 <Arasan>"'
reset
is "ACPI board: passes" "$(run)" 0
has "ACPI board: profile from the report" "| Board profile | ok | raspberrypi,5-model-b (no device tree, found by SMBIOS) |"
has "ACPI board: report appended" "(no device tree)"

reset; rm "$S/loaded" "$S/wlan"
stub kenv 'case "$2" in smbios.system.product) echo "Example Board" ;; *) exit 1 ;; esac'
is "ACPI board, no profile: fails" "$(run -m /tmp/cywfm.ko)" 1
has "ACPI board, no profile: refused" "none: load refused"
is "ACPI board, no profile: no load" "$(cat "$S/calls")" ""

# Without a report (no board-report.sh output) the module's own answer counts.
stub kenv 'exit 1'
stub ofwdump 'exit 1'
stub id 'cat $S/uid'
reset; echo raspberrypi,5-model-b > "$S/board"
cp "$TEST" "$WORK/self-test-alone.sh"
out0=$(PATH=$bin:$PATH sh "$WORK/self-test-alone.sh" 2>&1); echo "$out0" > "$out"
has "no report script: module's answer" "| Board profile | ok | skipped: no device tree; module reports board raspberrypi,5-model-b |"
hasnot "no report script: not failed" "FAILED"
stub ofwdump 'cat "$(cat $S/tree)"'

# 5. Each check can fail.
reset; echo chipid > "$S/stage"
is "wrong stage: fails" "$(run)" 1
has "wrong stage: named" 'stage `chipid`'
hasnot "wrong stage: no scan" "| Scan |"

reset; echo 3 > "$S/errors"
is "error counter: fails" "$(run)" 1
has "error counter: named" "hw.cywfm.rx_errors: 3"

reset; : > "$S/scan"
is "associated, empty list: passes" "$(run)" 0
has "associated, empty list: skipped, no scan" "| Scan | skip | associated"
is "associated, empty list: no scan started" "$(cat "$S/calls")" ""

reset; : > "$S/scan"; sed -i.bak 's/status: associated/status: no carrier/' "$S/ifconfig"
is "not associated, empty scan: fails" "$(run)" 1
has "not associated, empty scan: said" "| Scan | FAIL | 0 networks"

reset; sed -i.bak '/inet /d' "$S/ifconfig"
is "no address: fails" "$(run)" 1
has "no address: said" "no IPv4 address on wlan0"

pingFile() {	# pingFile received: a 20-ping summary with that many answers
	lostN=$((20 - $1))
	printf '%s\n' "20 packets transmitted, $1 packets received, $((lostN * 5)).0% packet loss" \
	    'round-trip min/avg/max/stddev = 9/10/12/0.5 ms' > "$S/ping"
}

reset; pingFile 19
is "1 of 20 lost: passes" "$(run)" 0
has "1 of 20 lost: shown" "| Ping, 20 to the default router | ok | 1 of 20 lost (5.0%), within the limit of 2; round trip min/avg/max/stddev = 9/10/12/0.5 ms |"
has "1 of 20 lost: result" "- Result: passed"

reset; pingFile 18
is "2 of 20 lost: passes" "$(run)" 0
has "2 of 20 lost: shown" "2 of 20 lost (10.0%), within the limit of 2; round trip"
has "2 of 20 lost: result" "- Result: passed"

reset; printf '%s\n' '20 packets transmitted, 18 packets received, 10.0% packet loss' 'round-trip min/avg/max/stddev = 9/10/12/0.5 ms' > "$S/ping"
is "10.0% lost: passes" "$(run)" 0

reset; pingFile 17
is "3 of 20 lost: fails" "$(run)" 1
has "3 of 20 lost: shown" "| Ping, 20 to the default router | FAIL | 3 of 20 lost (15.0%), above the limit of 2;"
has "3 of 20 lost: result" "Result: 1 step(s) FAILED"

reset; printf '%s\n' '20 packets transmitted, 15 packets received, 25.0% packet loss' 'round-trip min/avg/max/stddev = 9/10/12/0.5 ms' > "$S/ping"
is "25 percent lost: fails" "$(run)" 1
has "25 percent lost: counted" "5 of 20 lost (25.0%), above the limit of 2"

reset; printf '%s\n' '20 packets transmitted, 0 packets received, 100.0% packet loss' > "$S/ping"
is "all lost: fails" "$(run)" 1
has "all lost: shown" "20 of 20 lost (100.0%), above the limit of 2"
has "all lost: result" "Result: 1 step(s) FAILED"

reset; printf '%s\n' '20 packets transmitted, 18 packets received, 10.0% packet loss' > "$S/ping"
is "no round trip line: passes" "$(run)" 0

# Only the percentage in the summary line: the same limit applies.
reset; printf '%s\n' 'PING summary: 10.0% packet loss' > "$S/ping"
is "percentage only, 10.0: passes" "$(run)" 0
has "percentage only, 10.0: shown" "2 of 20 lost (10.0%), within the limit of 2"
reset; printf '%s\n' 'PING summary: 15.0% packet loss' > "$S/ping"
is "percentage only, 15.0: fails" "$(run)" 1

reset; : > "$S/ping"
is "no ping answer: fails" "$(run)" 1
has "no ping answer: said" "| Ping, 20 to the default router | FAIL | no answer"
has "no ping answer: result" "Result: 1 step(s) FAILED"

# A limit set in the environment: 0 allows no loss, 5 allows 5.
reset; pingFile 19
is "limit 0, 1 lost: fails" "$(CYWFM_PING_LOST_MAX=0 run)" 1
reset; pingFile 15
is "limit 5, 5 lost: passes" "$(CYWFM_PING_LOST_MAX=5 run)" 0
has "limit 5: shown" "within the limit of 5"

reset; : > "$S/route"
is "no default route: passes" "$(run)" 0
has "no default route: skipped" "| Ping | skip | no default route |"

# 5b. ctl_fw_errors: scan-busy answers during a join are not a fault.
reset; echo 28 > "$S/fwerrors"
is "associated, firmware errors: passes" "$(run)" 0
has "firmware errors: shown" "| Error counters | ok | all 0; ctl_fw_errors 28 (+0 in this run), not judged"

reset; echo 28 > "$S/fwerrors"; echo 3 > "$S/errors"
is "firmware errors and rx_errors: fails" "$(run)" 1
has "firmware errors and rx_errors: named" "hw.cywfm.rx_errors: 3"

reset; rm "$S/loaded" "$S/wlan"; echo 2 > "$S/fwerrors"
sed -i.bak 's/status: associated/status: no carrier/' "$S/ifconfig"
is "own load, firmware errors: fails" "$(run -m /tmp/cywfm.ko)" 1
has "own load, firmware errors: named" "hw.cywfm.ctl_fw_errors: 2"

# 5b2. A module with hw.cywfm.scan_busy: ctl_fw_errors is judged in both modes.
reset; echo 28 > "$S/scanbusy"
is "scan_busy sysctl, no firmware errors: passes" "$(run)" 0
has "scan_busy sysctl: shown" "| Error counters | ok | all 0; scan_busy 28 (firmware's busy answers to scans, not an error) |"

reset; echo 28 > "$S/scanbusy"; echo 2 > "$S/fwerrors"
is "scan_busy sysctl, firmware errors: fails" "$(run)" 1
has "scan_busy sysctl, firmware errors: named" "hw.cywfm.ctl_fw_errors: 2"

reset; rm "$S/loaded" "$S/wlan"; echo 0 > "$S/scanbusy"; echo 2 > "$S/fwerrors"
sed -i.bak 's/status: associated/status: no carrier/' "$S/ifconfig"
is "own load, scan_busy sysctl, firmware errors: fails" "$(run -m /tmp/cywfm.ko)" 1

# 5c. Names and addresses stay out of the report and the logs.
reset; printf '%s\n' 'cywfm: join of "My Home Net" 34:e1:a9:00:00:01' > "$S/dm"
stub dmesg 'cat $S/dm'
is "debug join line: passes" "$(run)" 0
hasnot "debug join line: no network name" "My Home Net"
hasnot "debug join line: no access point address" "34:e1:a9"
IRQ=$REPO/tools/irqfix-test.sh
mm=$(awk '/^maskMac\(\)/,/^}/' "$IRQ")
is "irqfix maskMac" "$(eval "$mm"; echo 'mac d8:3a:DD:11:22:33 join of "My Net" ssid "x y"' | maskMac)" 'mac xx:xx:xx:xx:xx:xx join of "<removed>" ssid "<removed>"'
if grep -n 'hw.cywfm.mac' "$REPO"/tools/*.sh | grep -v 'maskMac\|grep -v' | grep -q .; then
	echo "FAIL a tool prints hw.cywfm.mac unmasked"; fails=$((fails + 1))
else echo "ok   no tool prints hw.cywfm.mac unmasked"; fi

# 6. Refusals.
reset; echo 1001 > "$S/uid"
is "not root" "$(run)" 77
reset
is "unknown option" "$(run -x)" 64
is "stray argument" "$(run stray)" 64

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
