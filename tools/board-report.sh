#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# What does the cywfm module need to know about this board?  Reads the
# device tree and prints a report: the controllers, the pins, the chip's
# power line, the interrupt, the firmware table and a proposed entry for
# driver/cywfm_board.c, each with where it comes from.
#
#   tools/board-report.sh                on the board (FreeBSD, as root)
#   tools/board-report.sh -f dump.txt    from a saved `ofwdump -ap`, anywhere
#   tools/board-report.sh -d dump.txt    also save the dump for a report,
#                                        without serial numbers and MACs
#
# A board started through ACPI (the Raspberry Pi 5) has no device tree:
# there the report says so and gives what such a board offers and the
# module uses: the SMBIOS strings of its board match, the Wi-Fi
# controller device and what the module itself says (hw.cywfm.board).
# Exit status: 0 a report, 64 usage, 66 no such file, 69 not a FreeBSD
# system (and no -f), 77 not root (the device tree cannot be read).
#
# It only reads: no module is loaded, no pin is changed, no device
# register is touched.

set -u

usage() {
	echo "usage: $0 [-f dump-file] [-d save-dump-to]" >&2
	exit 64
}

HERE=$(cd "$(dirname "$0")" && pwd)
AWK=$HERE/board-report.awk
BOARDS=$HERE/../driver/cywfm_board.c
dumpIn=
dumpOut=

while getopts "f:d:" opt; do
	case $opt in
	f) dumpIn=$OPTARG ;;
	d) dumpOut=$OPTARG ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || usage

# Boards with a profile; the Pi 4 is the table's last entry, without a name.
known="raspberrypi,4-model-b"
if [ -r "$BOARDS" ]; then
	known="$known $(sed -n 's/^[[:space:]]*\.compatible = "\(raspberrypi,[^"]*\)".*/\1/p' \
	    "$BOARDS" | tr '\n' ' ')"
fi

work=$(mktemp) || exit 1
trap 'rm -f "$work"' EXIT

live=0
if [ -n "$dumpIn" ]; then
	[ -r "$dumpIn" ] || { echo "$0: cannot read $dumpIn" >&2; exit 66; }
	cat "$dumpIn" > "$work"
else
	# No device tree: no ofwdump(8), or it fails as root, or prints nothing.
	if command -v ofwdump >/dev/null 2>&1; then
		if ofwdump -ap > "$work" 2>/dev/null && [ -s "$work" ]; then
			live=1
		elif [ "$(id -u)" -ne 0 ]; then
			echo "$0: ofwdump -ap failed (run as root)" >&2
			exit 77
		fi
	fi
	if [ "$live" -eq 0 ]; then
		command -v kenv >/dev/null 2>&1 ||
		    { echo "$0: no ofwdump(8) and no kenv(1) here: run on the board or use -f" >&2
		      exit 69; }
		live=2
	fi
fi

# What only the running system knows.  Every command is a read.
runningSystem() {
	echo
	echo "## Running system"
	echo
	echo '```'
	uname -srm
	for f in /boot/efi/config.txt /boot/msdos/config.txt; do
		[ -r "$f" ] && grep -H '^dtoverlay' "$f"
	done
	devinfo -r 2>/dev/null | grep -E '^ *(sdhci|sdhost|mmc|mmcsd)[_a-z]*[0-9]' |
	    sed 's/ pnpinfo.*//'
	vmstat -i 2>/dev/null | grep -E 'sdh|mmc'
	if [ "$live" -eq 1 ]; then
		for pin in 34 35 36 37 38 39 41 43 48 49 50 51 52 53; do
			fn=$(sysctl -n "dev.gpio.0.pin.$pin.function" 2>/dev/null) &&
			    echo "GPIO $pin: $fn"
		done
	fi
	sysctl hw.cywfm.version hw.cywfm.board hw.cywfm.stage hw.cywfm.chipid_reg \
	    2>/dev/null || echo "cywfm: not loaded"
	echo '```'
}

# A board without a device tree: the SMBIOS strings that the module's
# board match reads (cywfm_firmware.c, cywfm_gio.c); no serial number.
acpiReport() {
	product=$(kenv -q smbios.system.product 2>/dev/null)
	# The profile that lists this SMBIOS product name.
	profile=$(sed -n \
	    -e 's/^[[:space:]]*\.compatible = "\([^"]*\)".*/c=\1/p' \
	    -e 's/^[[:space:]]*\.product = "\([^"]*\)".*/\1/p' "$BOARDS" 2>/dev/null |
	    awk -v p="$product" '/^c=/ { c = substr($0, 3); next }
		$0 == p && p != "" { print c; exit }')
	moduleBoard=$(sysctl -n hw.cywfm.board 2>/dev/null)
	echo "# cywfm board report: ${product:-unknown board} (no device tree)"
	echo
	echo "- **No device tree on this system.** It was started through ACPI, so \`ofwdump(8)\` has nothing to read; the board is told by its SMBIOS strings and the controller by its driver. The device tree analysis (pins, power line, interrupt, firmware table) does not apply."
	if [ -n "$profile" ]; then
		echo "- Profile in \`driver/cywfm_board.c\`: **yes**, board \`$profile\` (found by the SMBIOS product name)"
	else
		echo "- Profile in \`driver/cywfm_board.c\`: **no** for the SMBIOS product name below: a board that is not listed gets the Raspberry Pi 4 profile, which may be wrong here. Do not load the module before a profile exists"
	fi
	if [ -n "$moduleBoard" ]; then
		echo "- The module, if loaded, names the board: \`$moduleBoard\` (\`hw.cywfm.board\`)"
	else
		echo "- The module is not loaded, or it names no board (\`hw.cywfm.board\`)"
	fi
	echo
	echo "## SMBIOS strings the module reads"
	echo
	echo '```'
	for k in system.product bios.vendor bios.version system.sku; do
		echo "smbios.$k=$(kenv -q smbios.$k 2>/dev/null)"
	done
	echo '```'
	echo
	echo "## Wi-Fi controller"
	echo
	echo '```'
	devinfo -r 2>/dev/null | grep -E '^ *sdhci_acpi[0-9]' | sed 's/ pnpinfo.*//'
	echo '```'
	echo
	echo "The module finds the controller by driver and register address, not by a device tree node (docs/pi5.md)."
}

if [ "$live" -eq 2 ]; then
	[ -z "$dumpOut" ] || echo "$0: no device tree here, so no dump is saved to $dumpOut" >&2
	acpiReport
	runningSystem
	exit 0
fi

if [ -n "$dumpOut" ]; then
	awk -v mode=mask -f "$AWK" "$work" > "$dumpOut" || exit 1
fi

awk -v known="$known" -f "$AWK" "$work" || exit 1

[ "$live" -eq 1 ] || exit 0
runningSystem
