#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Put the cywfm module, the chip's firmware files and the Wi-Fi settings
# on an SD card that already holds a FreeBSD image (docs/install-card.md).
# For FreeBSD and Linux hosts; tools/prepare-card.ps1 is the same for
# Windows.
#
#   tools/prepare-card.sh -b board -m fat -s ssid [-c country] [-r root]
#                         [-f dir] [-k module]
#
#   -b board    pi4 or zero2w
#   -m fat      mount point of the card's FAT partition (label EFI)
#   -s ssid     name of the WPA2-PSK network
#   -c country  two-letter country code, as in GB
#   -r root     mount point of the card's root file system (FreeBSD
#               hosts): install there as well, so that the board joins
#               the network on its first boot
#   -f dir      take the firmware files from dir instead of fetching
#               them with tools/fetch-firmware.sh
#   -k module   cywfm.ko to use instead of the one in release/
#
# The passphrase is read from the terminal, or from the environment
# variable CYWFM_PSK.  Without -r the files go to cywfm/ on the FAT
# partition, with the passphrase in clear text in cywfm/wifi.conf until
# install.sh has run on the board and deleted it.

set -eu

TOOLS=$(cd "$(dirname "$0")" && pwd)
REPO=$(dirname "$TOOLS")
RELEASE=$REPO/release/freebsd-15.0-arm64
BOARD=; FAT=; SSID=; COUNTRY=; ROOT=; FWDIR=; KO=

die() {
	echo "prepare-card.sh: $*" >&2
	exit 1
}

usage() {
	sed -n '9,21p' "$0" | sed 's/^# \{0,1\}//' >&2
	exit 2
}

sha256of() {
	if command -v sha256 >/dev/null 2>&1; then
		sha256 -q "$1"
	else
		sha256sum "$1" | cut -d' ' -f1
	fi
}

while getopts "b:c:f:k:m:r:s:" opt; do
	case $opt in
	b) BOARD=$OPTARG ;;
	c) COUNTRY=$OPTARG ;;
	f) FWDIR=$OPTARG ;;
	k) KO=$OPTARG ;;
	m) FAT=$OPTARG ;;
	r) ROOT=$OPTARG ;;
	s) SSID=$OPTARG ;;
	*) usage ;;
	esac
done

case $BOARD in
pi4) chip=43455 ;;
zero2w) chip=43436s ;;
*) usage ;;
esac
[ -n "$FAT" ] && [ -n "$SSID" ] || usage
[ -f "$FAT/config.txt" ] || die "no config.txt in $FAT: not the FAT partition of the card"
case $COUNTRY in
"" | [A-Z][A-Z]) ;;
*) die "country must be two capital letters, as in GB" ;;
esac
if [ -n "$ROOT" ]; then
	[ -d "$ROOT/etc" ] || die "no etc in $ROOT: not the root file system of the card"
	command -v sysrc >/dev/null 2>&1 || die "-r needs a FreeBSD host (sysrc not found)"
fi

if [ -z "$KO" ]; then
	KO=$RELEASE/cywfm.ko
	[ -f "$KO" ] || die "no module in $RELEASE"
	read -r want _ < "$RELEASE/SHA256"
	[ "$(sha256of "$KO")" = "$want" ] || die "checksum mismatch: $KO"
fi
[ -f "$KO" ] || die "no module: $KO"

psk=${CYWFM_PSK:-}
if [ -z "$psk" ]; then
	[ -t 0 ] || die "no passphrase: set CYWFM_PSK or run on a terminal"
	trap 'stty echo' EXIT
	printf 'Passphrase of %s: ' "$SSID" >&2
	stty -echo
	IFS= read -r psk
	stty echo
	trap - EXIT
	echo >&2
fi
pskLen=$(printf '%s' "$psk" | wc -c)
if [ "$pskLen" -lt 8 ] || [ "$pskLen" -gt 64 ]; then
	die "the passphrase must have 8 to 63 characters (or be 64 hex digits)"
fi

if [ -z "$FWDIR" ]; then
	FWDIR=$REPO/firmware
	"$TOOLS/fetch-firmware.sh" -c "$chip" -d "$FWDIR"
fi

stage=$FAT/cywfm
"$TOOLS/stage-card.sh" -k "$KO" -f "$FWDIR" -c "$chip" "$stage"
printf 'ssid=%s\npsk=%s\ncountry=%s\n' "$SSID" "$psk" "$COUNTRY" > "$stage/wifi.conf"
echo "wrote $stage"

# Zero 2 W: the stock line puts the SD card on the only controller that
# reaches the Wi-Fi chip (docs/boards.md).
cfg=$FAT/config.txt
if [ "$BOARD" = zero2w ] && grep -q '^dtoverlay=mmc[[:space:]]*$' "$cfg"; then
	[ -f "$cfg.cywfm-bak" ] || cp "$cfg" "$cfg.cywfm-bak"
	grep -v '^dtoverlay=mmc[[:space:]]*$' "$cfg" > "$stage/config.new"
	mv "$stage/config.new" "$cfg"
	echo "removed dtoverlay=mmc from $cfg (copy: config.txt.cywfm-bak)"
fi

if [ -n "$ROOT" ]; then
	DESTDIR=$ROOT sh "$stage/install.sh"
	echo "Unmount both partitions; the board joins $SSID on its first boot."
else
	echo "Unmount the card, boot the board, log in as root and run:"
	echo "  sh /boot/efi/cywfm/install.sh"
fi
