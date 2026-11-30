# SPDX-License-Identifier: BSD-2-Clause
#
# Install part of tests/test_card.sh, sourced by it on FreeBSD: runs
# tools/card-install.sh (as install.sh of a staged card) with DESTDIR on
# directories that stand for the card's root file system.  Uses check,
# refuses, card, PREPARE, WORK, fw and CYWFM_PSK of the caller.

root() {	# root name: a root stand-in with the image's rc.conf
	mkdir -p "$WORK/$1/etc"
	printf 'hostname="generic"\nsshd_enable="YES"\n' > "$WORK/$1/etc/rc.conf"
}

# Through prepare-card.sh -r, as on a FreeBSD host.
card host; root hostroot
r=$WORK/hostroot
check "install: prepare -r runs" "$PREPARE" -b pi4 -m "$WORK/host" -r "$r" -s 'My Net' -c GB -f "$fw"
check "install: module" cmp "$r/boot/modules/cywfm.ko" "$WORK/host/cywfm/cywfm.ko"
check "install: three firmware files" test "$(ls "$r/boot/firmware" | wc -l)" -eq 3
check "install: kld_list" test "$(sysrc -f "$r/etc/rc.conf" -n kld_list)" = cywfm
check "install: wlans" test "$(sysrc -f "$r/etc/rc.conf" -n wlans_cywfm0)" = wlan0
check "install: ifconfig" test "$(sysrc -f "$r/etc/rc.conf" -n ifconfig_wlan0)" = "WPA DHCP"
check "install: country" test "$(sysrc -f "$r/etc/rc.conf" -n create_args_wlan0)" = "country GB"
check "install: rc.conf lines kept" grep -qx 'sshd_enable="YES"' "$r/etc/rc.conf"
check "install: rc.conf copy is the stock file" test "$(wc -l < "$r/etc/rc.conf.cywfm-bak")" -eq 2
check "install: ssid" grep -qx '	ssid="My Net"' "$r/etc/wpa_supplicant.conf"
check "install: passphrase as typed" grep -qxF "	psk=\"$CYWFM_PSK\"" "$r/etc/wpa_supplicant.conf"
check "install: wpa_supplicant.conf mode" test "$(stat -f %Lp "$r/etc/wpa_supplicant.conf")" = 600
check "install: wifi.conf deleted" test ! -e "$WORK/host/cywfm/wifi.conf"

# A second card for the same root: one network block, one kld_list entry.
check "install: second run" "$PREPARE" -b pi4 -m "$WORK/host" -r "$r" -s 'My Net' -c GB -f "$fw"
check "install: network once" test "$(grep -c 'ssid=' "$r/etc/wpa_supplicant.conf")" -eq 1
check "install: kld_list once" test "$(sysrc -f "$r/etc/rc.conf" -n kld_list)" = cywfm

# wifi.conf as a Windows editor leaves it, a 64-digit key, no country.
card win; root winroot
"$PREPARE" -b zero2w -m "$WORK/win" -s Net -f "$fw" >/dev/null
hex=0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF
printf '\357\273\277ssid=Net\r\npsk=%s\r\ncountry=\r\n' "$hex" > "$WORK/win/cywfm/wifi.conf"
check "install: Windows wifi.conf" env DESTDIR="$WORK/winroot" sh "$WORK/win/cywfm/install.sh"
check "install: hex key unquoted" grep -qx "	psk=$hex" "$WORK/winroot/etc/wpa_supplicant.conf"
check "install: no country line" test -z "$(sysrc -f "$WORK/winroot/etc/rc.conf" -qn create_args_wlan0)"

# Refusals: each leaves the root without a module.
stageBad() {	# stageBad name ssid psk country
	card "$1"; root "$1root"
	"$PREPARE" -b pi4 -m "$WORK/$1" -s Net -f "$fw" >/dev/null
	printf 'ssid=%s\npsk=%s\ncountry=%s\n' "$2" "$3" "$4" > "$WORK/$1/cywfm/wifi.conf"
}
runBad() { env DESTDIR="$WORK/$1root" sh "$WORK/$1/cywfm/install.sh"; }

stageBad b1 '' 'long enough' GB;	refuses "install: empty ssid" runBad b1
stageBad b2 "$hex" 'long enough' GB;	refuses "install: ssid over 32 bytes" runBad b2
stageBad b3 Net short GB;		refuses "install: short passphrase" runBad b3
stageBad b4 Net "${hex%F}z" GB;		refuses "install: 64 characters, not hex" runBad b4
stageBad b5 Net 'long enough' gbr;	refuses "install: bad country" runBad b5
stageBad b6 Net 'long enough' GB
echo damaged >> "$WORK/b6/cywfm/cywfm.ko";	refuses "install: damaged module" runBad b6
stageBad b7 Net 'long enough' GB
rm "$WORK/b7/cywfm/firmware/"*.txt;	refuses "install: missing firmware file" runBad b7
stageBad b8 Net 'long enough' GB
rm "$WORK/b8/cywfm/wifi.conf";		refuses "install: no wifi.conf" runBad b8
stageBad b9 Net 'long enough' GB
rm "$WORK/b9/cywfm/SHA256";		refuses "install: no SHA256" runBad b9
stageBad b10 Net 'long enough' GB
rm "$WORK/b10/cywfm/cywfm.ko";		refuses "install: no module" runBad b10
stageBad b11 Net 'long enough' GB
refuses "install: no etc in DESTDIR" env DESTDIR="$WORK/fw" sh "$WORK/b11/cywfm/install.sh"
for n in 1 2 3 4 5 6 7 8 9 10; do
	check "install: refusal b$n installed nothing" test ! -e "$WORK/b${n}root/boot/modules/cywfm.ko"
done
