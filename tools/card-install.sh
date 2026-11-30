#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Install the cywfm module, the chip's firmware files and the Wi-Fi
# settings from the directory this script is in.  That directory is the
# cywfm/ folder which tools/prepare-card.sh or tools/prepare-card.ps1 put
# on the FAT partition of the card, where this script is called
# install.sh (docs/install-card.md).
#
#   sh /boot/efi/cywfm/install.sh        on the board, as root
#   DESTDIR=/mnt/root sh install.sh      on a FreeBSD host, root file
#                                        system of the card mounted there
#
# Reads wifi.conf next to it (lines ssid=, psk=, country=), checks the
# files against SHA256, copies the module to /boot/modules and the
# firmware to /boot/firmware, adds the boot lines to /etc/rc.conf and
# the network to /etc/wpa_supplicant.conf, then deletes wifi.conf, which
# holds the passphrase in clear text.  The first change to rc.conf is
# preceded by a copy, rc.conf.cywfm-bak.  Needs sysrc(8) and sha256(1),
# so it runs on FreeBSD only.

set -eu

SRC=$(cd "$(dirname "$0")" && pwd)
DESTDIR=${DESTDIR:-}
CONF=$SRC/wifi.conf
RC=$DESTDIR/etc/rc.conf
WPA=$DESTDIR/etc/wpa_supplicant.conf

die() {
	echo "install.sh: $*" >&2
	exit 1
}

# One value of wifi.conf.  The file may come from a Windows editor:
# carriage returns and a byte order mark are dropped.
setting() {
	tr -d '\r' < "$CONF" | sed "1s/^$(printf '\357\273\277')//" |
	    sed -n "s/^$1=//p" | head -n 1
}

command -v sysrc >/dev/null 2>&1 || die "needs FreeBSD (sysrc not found)"
[ -n "$DESTDIR" ] || [ "$(id -u)" = 0 ] || die "run as root"
[ -d "$DESTDIR/etc" ] || die "no $DESTDIR/etc: not a root file system"
[ -f "$SRC/cywfm.ko" ] || die "no cywfm.ko in $SRC"
[ -f "$SRC/SHA256" ] || die "no SHA256 in $SRC"
[ -f "$CONF" ] || die "no wifi.conf in $SRC"

ssid=$(setting ssid)
psk=$(setting psk)
country=$(setting country)

[ -n "$ssid" ] || die "wifi.conf: ssid is empty"
[ "$(printf '%s' "$ssid" | wc -c)" -le 32 ] || die "wifi.conf: ssid is longer than 32 bytes"
pskLen=$(printf '%s' "$psk" | wc -c)
if [ "$pskLen" -lt 8 ] || [ "$pskLen" -gt 64 ]; then
	die "wifi.conf: psk must be a passphrase of 8 to 63 characters or 64 hex digits"
fi
pskQuote='"'
if [ "$pskLen" -eq 64 ]; then
	case $psk in
	*[!0-9a-fA-F]*) die "wifi.conf: psk of 64 characters must be hex digits" ;;
	esac
	pskQuote=
fi
case $country in
"" | [A-Z][A-Z]) ;;
*) die "wifi.conf: country must be two capital letters, as in GB" ;;
esac

tr -d '\r' < "$SRC/SHA256" | while read -r sum name; do
	[ -n "$sum" ] || continue
	[ -f "$SRC/$name" ] || die "missing file: $name"
	[ "$(sha256 -q "$SRC/$name")" = "$sum" ] || die "checksum mismatch: $name"
done

install -d -m 0755 "$DESTDIR/boot/modules" "$DESTDIR/boot/firmware"
install -m 0555 "$SRC/cywfm.ko" "$DESTDIR/boot/modules/cywfm.ko"
for f in "$SRC"/firmware/*; do
	install -m 0444 "$f" "$DESTDIR/boot/firmware/"
done
# On the board only: a host may be another architecture.  Without the
# hints entry kldload still finds cywfm.ko by its file name.
[ -n "$DESTDIR" ] || kldxref /boot/modules

if [ -f "$RC" ] && [ ! -f "$RC.cywfm-bak" ]; then
	cp -p "$RC" "$RC.cywfm-bak"
fi
sysrc -f "$RC" kld_list+="cywfm" wlans_cywfm0="wlan0" \
    ifconfig_wlan0="WPA DHCP" >/dev/null
[ -z "$country" ] || sysrc -f "$RC" create_args_wlan0="country $country" >/dev/null

if [ -f "$WPA" ] && grep -qF "ssid=\"$ssid\"" "$WPA"; then
	echo "kept $WPA: it already has a network named $ssid"
else
	(
		umask 077
		printf 'network={\n\tssid="%s"\n\tpsk=%s%s%s\n}\n' \
		    "$ssid" "$pskQuote" "$psk" "$pskQuote" >> "$WPA"
	)
	chmod 0600 "$WPA"
fi
rm -f "$CONF"

echo "installed: module, firmware, rc.conf lines, network $ssid"
if [ -z "$DESTDIR" ]; then
	echo "Now change the passwords of root and freebsd (passwd), then: shutdown -r now"
fi
