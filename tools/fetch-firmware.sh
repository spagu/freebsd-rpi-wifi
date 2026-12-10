#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Get the firmware files of the chip (code, NVRAM and, where one
# exists, regulatory data) and verify their SHA-256 sums.  The files are
# taken from firmware/ in this repository (firmware/README.md has their
# licences); a file missing there is fetched from the original
# repository at a fixed commit.
#
#   tools/fetch-firmware.sh [-i] [-d dir] [-b board] [-c chip]
#
#   -d dir    download into dir (default: firmware/ in the repository)
#   -i        also install into /boot/firmware under the names the
#             module asks for (FreeBSD, root)
#   -b board  board name in the installed file names (default:
#             raspberrypi,4-model-b; raspberrypi,400 with -c 43456;
#             raspberrypi,model-zero-2-w with -c 43436s;
#             raspberrypi,3-model-b with -c 43430)
#   -c chip   43455 (default), 43456, 43436s or 43430.  The CYW43456 is chip
#             0x4345 at revision 9 (hw.cywfm.chip_rev); the module has
#             not been run on one.  43436s is the Raspberry Pi Zero 2 W
#             with chip 0xa9a6 at revision 1; it has no regulatory
#             file.  43430 is the Raspberry Pi 3 Model B.
#
# Needs sha256(1) or sha256sum; fetch(1) or curl only for a missing file.

set -eu

LIST=$(dirname "$0")/firmware.list	# chips, files and SHA-256 sums
COMMIT=$(awk '$1 == "commit" { print $2 }' "$LIST")
BASEURL=https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/$COMMIT/debian/added-firmware
CHIP=43455
BOARD=
DEST=$(dirname "$0")/../firmware
LOCAL=$(dirname "$0")/../firmware	# upstream names, kept in git
INSTALL=0
FWDIR=/boot/firmware

usage() {
	sed -n '10,24p' "$0" | sed 's/^# \{0,1\}//'
	exit 2
}

while getopts "b:c:d:i" opt; do
	case $opt in
	b) BOARD=$OPTARG ;;
	c) CHIP=$OPTARG ;;
	d) DEST=$OPTARG ;;
	i) INSTALL=1 ;;
	*) usage ;;
	esac
done

case $CHIP in
*[!0-9a-z]* | "" | commit) FILES= ;;
*) FILES=$(awk -v c="$CHIP" '$1 == c { print $3, $4, $5 }' "$LIST") ;;
esac
if [ -z "$FILES" ]; then
	echo "chip not known: $CHIP (43455, 43456, 43436s or 43430)" >&2
	exit 2
fi
: "${BOARD:=$(awk -v c="$CHIP" '$1 == c { print $2; exit }' "$LIST")}"
FWBASE=brcmfmac$CHIP-sdio

case $BOARD in
*/* | *" "* | "") echo "board name not usable: $BOARD" >&2; exit 2 ;;
esac

download() {
	if command -v fetch >/dev/null 2>&1; then
		fetch -q -o "$2" "$1"
	else
		curl -fsSL -o "$2" "$1"
	fi
}

sha256of() {
	if command -v sha256 >/dev/null 2>&1; then
		sha256 -q "$1"
	else
		sha256sum "$1" | cut -d' ' -f1
	fi
}

mkdir -p "$DEST"
echo "$FILES" | while read -r src suffix sum; do
	[ -n "$src" ] || continue
	name=$FWBASE.$BOARD.$suffix
	tmp=$DEST/.$name.part
	if [ -f "$LOCAL/$src" ]; then
		cp "$LOCAL/$src" "$tmp"
	else
		download "$BASEURL/$src" "$tmp"
	fi
	got=$(sha256of "$tmp")
	if [ "$got" != "$sum" ]; then
		rm -f "$tmp"
		echo "checksum mismatch for $src: $got, expected $sum" >&2
		exit 1
	fi
	mv "$tmp" "$DEST/$name"
	echo "ok $DEST/$name"
	if [ "$INSTALL" = 1 ]; then
		install -m 0444 "$DEST/$name" "$FWDIR/$name"
		echo "installed $FWDIR/$name"
	fi
done
