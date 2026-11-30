#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/board-report.sh: the two captured device trees in tests/fixtures/
# must give the profiles the module has for those boards, and made-up
# device trees cover the boards the module does not know.  The running
# system is replaced by stub commands.
#
#   sh tests/test_board_report.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
REPORT=$REPO/tools/board-report.sh
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then
		echo "ok   $1"
	else
		echo "FAIL $1"
		fails=$((fails + 1))
	fi
}

hasnot() {	# hasnot "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then
		echo "FAIL $1"
		fails=$((fails + 1))
	else
		echo "ok   $1"
	fi
}

status() {	# status "what" expected command...
	what=$1; want=$2; shift 2
	"$@" >/dev/null 2>&1
	got=$?
	if [ "$got" -eq "$want" ]; then
		echo "ok   $what"
	else
		echo "FAIL $what (status $got, expected $want)"
		fails=$((fails + 1))
	fi
}

# The lines of one property as ofwdump -ap prints them.
strprop() {	# strprop indent name string...
	ind=$1; name=$2; shift 2
	echo "$ind$name:"
	for s in "$@"; do printf '%s\0' "$s"; done | od -An -tx1 -v |
	    sed "s/^ */$ind  /; s/\$/ /"
}

cellprop() {	# cellprop indent name number...
	ind=$1; name=$2; shift 2
	echo "$ind$name:"
	for n in "$@"; do printf "$ind  %s \n" \
	    "$(printf '%08x' "$n" | sed 's/../& /g; s/ $//')"; done
}

# A board the module has no profile for, as it looks once the Wi-Fi slot
# has its controller: card on SDHOST, WL_ON on the expander, no table.
unknownBoard() {
	echo "Node 0x48: "
	strprop "  " compatible "example,board-x" "brcm,bcm2837"
	strprop "  " model "Example Board X Rev 1.2"
	strprop "  " serial-number "0000000012345678"
	echo "  Node 0x100: aliases"
	strprop "    " serial0 "/soc/serial@7e201000"
	echo "  Node 0x200: soc"
	echo "    Node 0x210: gpio@7e200000"
	strprop "      " compatible "brcm,bcm2835-gpio"
	echo "      Node 0x220: sdio_pins"
	cellprop "        " brcm,pins 34 35 36 37 38 39
	cellprop "        " phandle 26
	echo "      Node 0x230: sdhost_gpio48"
	cellprop "        " brcm,pins 48 49 50 51 52 53
	cellprop "        " phandle 12
	echo "    Node 0x300: mmc@7e202000"
	strprop "      " compatible "brcm,bcm2835-sdhost"
	cellprop "      " interrupts 2 24
	cellprop "      " pinctrl-0 12
	echo "    Node 0x400: mmcnr@7e300000"
	strprop "      " compatible "brcm,bcm2835-mmc" "brcm,bcm2835-sdhci"
	cellprop "      " interrupts 2 30
	cellprop "      " pinctrl-0 26
	strprop "      " status "okay"
	echo "      Node 0x410: wifi@1"
	strprop "        " compatible "brcm,bcm4329-fmac"
	echo "    Node 0x500: firmware"
	echo "      Node 0x510: gpio"
	strprop "        " compatible "raspberrypi,firmware-gpio"
	strprop "        " gpio-line-names "BT_ON" "WL_ON"
	echo "    Node 0x600: ethernet@7d580000"
	echo "      local-mac-address:"
	echo "        dc a6 32 11 22 33 "
}

out=$WORK/out.txt

# 1. The Zero 2 W as captured (stock boot, dtoverlay=mmc).
sh "$REPORT" -f "$REPO/tests/fixtures/zero2w-device-tree.txt" > "$out"
has "zero2w: board name" "$out" '`raspberrypi,model-zero-2-w`'
has "zero2w: has a profile" "$out" '**yes**'
has "zero2w: card on the Wi-Fi controller" "$out" 'Remove the line `dtoverlay=mmc`'
has "zero2w: WL_ON on SoC GPIO 41" "$out" '41,	/* wlOnSocPin */'
has "zero2w: card pins left alone" "$out" 'false,	/* freeCardPins */'
has "zero2w: separate interrupts" "$out" 'false,	/* sharedIrq */'
has "zero2w: firmware of revision 1" "$out" '{ 0xa9a6, 0x2, "brcmfmac43436s-sdio", false },'
has "zero2w: firmware of revision 2" "$out" '{ 0xa9a6, 0x4, "brcmfmac43436-sdio", false },'
has "zero2w: slow clock pin" "$out" '`WIFI_CLK` (the chip'"'"'s slow clock) is SoC GPIO 43'
has "zero2w: first step is config.txt" "$out" '1. Remove `dtoverlay=mmc`'
hasnot "zero2w: no running system part from a file" "$out" '## Running system'

# 2. The Pi 4 as captured.
sh "$REPORT" -f "$REPO/tests/fixtures/pi4-device-tree.txt" > "$out"
has "pi4: expander line" "$out" 'line 1 of the firmware GPIO expander'
has "pi4: Arasan idle on 48-53" "$out" 'the Raspberry Pi 4 pattern'
has "pi4: card pins freed" "$out" 'true,	/* freeCardPins */'
has "pi4: shared interrupt" "$out" 'true,	/* sharedIrq */'
has "pi4: WL_ON not a SoC pin" "$out" '-1,	/* wlOnSocPin */'
has "pi4: no firmware table" "$out" 'NULL, 0 },'
has "pi4: NVRAM named after the board" "$out" '<base>.raspberrypi,4-model-b.txt'

# 3. A board without a profile.
unknownBoard > "$WORK/unknown.txt"
sh "$REPORT" -f "$WORK/unknown.txt" -d "$WORK/masked.txt" > "$out"
has "unknown: no profile, warning" "$out" 'Do not load the module before a profile exists'
has "unknown: controller ready" "$out" 'The Wi-Fi slot has its controller'
has "unknown: profile line" "$out" '{ "example,board-x", "Example Board X",'
has "unknown: card pins not freed" "$out" 'nothing shows that they are free'
has "unknown: step to add the profile" "$out" 'Add the proposed profile to `cywfmBoards[]`'
has "unknown: Wi-Fi node listed" "$out" '`/soc/mmcnr@7e300000/wifi@1`'
hasnot "unknown: no config.txt step" "$out" 'Remove `dtoverlay=mmc`'
hasnot "saved dump: no MAC address" "$WORK/masked.txt" 'dc a6 32 11 22 33'
hasnot "saved dump: no serial number" "$WORK/masked.txt" '31 32 33 34 35 36 37 38'
has "saved dump: serial alias kept" "$WORK/masked.txt" '2f 73 6f 63 2f 73 65 72 69 61 6c'
has "saved dump: marks what it took out" "$WORK/masked.txt" '<removed>'
sh "$REPORT" -f "$WORK/masked.txt" > "$WORK/again.txt"
status "saved dump gives the same report" 0 cmp "$out" "$WORK/again.txt"

# 4. WL_ON not named anywhere; no controller; another controller type.
unknownBoard | sed '/gpio-line-names/,/^ *Node/{/Node/!d;}' > "$WORK/noline.txt"
sh "$REPORT" -f "$WORK/noline.txt" > "$out"
has "no line name: said so" "$out" '`WL_ON` is **not named**'
has "no line name: marked in the profile" "$out" 'wlOnSocPin: NOT KNOWN'
has "no line name: step to find it" "$out" 'Find the `WL_ON` line'

{ echo "Node 0x48: "; strprop "  " compatible "example,bare"
  strprop "  " model "Example Bare"; } > "$WORK/bare.txt"
sh "$REPORT" -f "$WORK/bare.txt" > "$out"
has "no controller: said so" "$out" 'No SD or SDIO controller found'
has "no controller: empty table row" "$out" '| none found |'
has "no controller: interrupt not comparable" "$out" 'not comparable'

{ cat "$WORK/bare.txt"; echo "  Node 0x100: mmc@1fff000"
  strprop "    " compatible "brcm,bcm2712-sdhci"; } > "$WORK/other.txt"
sh "$REPORT" -f "$WORK/other.txt" > "$out"
has "other controller: sdiob route" "$out" 'bus `sdiob`'
has "other controller: sdiobOnly" "$out" 'true,	/* sdiobOnly */'

# 5. Refusals.
: > "$WORK/empty.txt"
status "empty input refused" 1 sh "$REPORT" -f "$WORK/empty.txt"
status "missing file refused" 66 sh "$REPORT" -f "$WORK/nothing-here"
status "unknown option refused" 64 sh "$REPORT" -x
status "stray argument refused" 64 sh "$REPORT" stray

# 6. On the board: stub commands stand for the running system.
bin=$WORK/bin; mkdir "$bin"
stub() { printf '#!/bin/sh\n%s\n' "$2" > "$bin/$1"; chmod +x "$bin/$1"; }
stub ofwdump "cat '$REPO/tests/fixtures/zero2w-device-tree.txt'"
stub uname "echo 'FreeBSD 15.0-RELEASE arm64'"
stub devinfo "echo '      sdhci_bcm0 <Arasan> pnpinfo name=mmc@7e300000'; echo '        mmc0 <MMC/SD bus>'; echo '      uart0 <PL011>'"
stub vmstat "echo 'intc0,70: sdhci_bcm0  12  0'; echo 'cpu0:timer 99 9'"
stub sysctl 'case "$*" in *pin.41.function) echo output ;; *pin.*) echo alt3 ;; *) exit 1 ;; esac'
PATH=$bin:$PATH sh "$REPORT" > "$out"
has "live: running system part" "$out" '## Running system'
has "live: system line" "$out" 'FreeBSD 15.0-RELEASE arm64'
has "live: controller from devinfo" "$out" 'sdhci_bcm0 <Arasan>'
hasnot "live: other devices left out" "$out" 'uart0'
has "live: interrupt line" "$out" 'intc0,70: sdhci_bcm0'
has "live: pin function" "$out" 'GPIO 41: output'
has "live: module not loaded" "$out" 'cywfm: not loaded'
stub sysctl 'case "$*" in *hw.cywfm*) echo "hw.cywfm.stage: net80211" ;; *) exit 1 ;; esac'
PATH=$bin:$PATH sh "$REPORT" > "$out"
has "live: module state when loaded" "$out" 'hw.cywfm.stage: net80211'
stub ofwdump "exit 1"
stub id "echo 1001"
PATH=$bin:$PATH status "live: failing ofwdump, not root: refused" 77 sh "$REPORT"
PATH=$bin:$PATH sh "$REPORT" 2> "$WORK/err.txt" > /dev/null
has "live: not root: says why" "$WORK/err.txt" 'run as root'

# 7. A board without a device tree (ACPI, the Pi 5): ofwdump fails as root.
stub id "echo 0"
stub kenv 'case "$2" in
smbios.system.product) echo "Raspberry Pi 5 Model B" ;;
smbios.bios.vendor) echo "worproject" ;;
smbios.bios.version) echo "v0.3" ;;
smbios.system.sku) echo "Raspberry Pi 5 Model B Rev 1.0" ;;
smbios.system.serial) echo "SECRETSERIAL" ;;
*) exit 1 ;;
esac'
stub devinfo "echo '      sdhci_acpi1 <Arasan> pnpinfo _HID=BRCME88C at handle=\\_SB_.SDC1'; echo '        mmc1 <MMC/SD bus>'; echo '      uart0 <PL011>'"
stub sysctl 'case "$*" in "-n hw.cywfm.board") echo raspberrypi,5-model-b ;; *hw.cywfm*) echo "hw.cywfm.stage: net80211" ;; *) exit 1 ;; esac'
PATH=$bin:$PATH sh "$REPORT" > "$out" 2> "$WORK/err.txt"
status "acpi: a report is a success" 0 env PATH="$bin:$PATH" sh "$REPORT"
has "acpi: title" "$out" '# cywfm board report: Raspberry Pi 5 Model B (no device tree)'
has "acpi: says so plainly" "$out" '**No device tree on this system.**'
has "acpi: profile found by product" "$out" '**yes**, board `raspberrypi,5-model-b`'
has "acpi: SMBIOS product" "$out" 'smbios.system.product=Raspberry Pi 5 Model B'
has "acpi: SMBIOS firmware" "$out" 'smbios.bios.version=v0.3'
has "acpi: SMBIOS sku" "$out" 'smbios.system.sku=Raspberry Pi 5 Model B Rev 1.0'
hasnot "acpi: no serial number" "$out" 'SECRETSERIAL'
has "acpi: controller from devinfo" "$out" 'sdhci_acpi1 <Arasan>'
hasnot "acpi: addresses and other devices left out" "$out" 'handle='
hasnot "acpi: other devices left out" "$out" 'uart0'
has "acpi: module recognised the board" "$out" 'names the board: `raspberrypi,5-model-b`'
has "acpi: running system part" "$out" '## Running system'
hasnot "acpi: no GPIO pins read" "$out" 'GPIO 41'
hasnot "acpi: no ofwdump message" "$WORK/err.txt" 'ofwdump'
stub kenv 'case "$2" in smbios.system.product) echo "Example Board" ;; *) exit 1 ;; esac'
stub sysctl 'exit 1'
PATH=$bin:$PATH sh "$REPORT" > "$out"
has "acpi: unknown product: no profile" "$out" 'Do not load the module before a profile exists'
has "acpi: module not loaded" "$out" 'The module is not loaded, or it names no board'

# Without ofwdump at all: a PATH that holds only what the script needs.
if ! command -v ofwdump >/dev/null 2>&1; then
	status "no ofwdump refused" 69 sh "$REPORT"
else
	echo "skip no ofwdump refused (this host has ofwdump)"
fi

echo
if [ "$fails" -eq 0 ]; then
	echo "all passed"
else
	echo "$fails failed"
	exit 1
fi
