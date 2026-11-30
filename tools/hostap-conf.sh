# SPDX-License-Identifier: BSD-2-Clause
#
# The files of the named variants (-W), read by tools/hostap-test.sh (not
# run alone).  The file holds the passphrase of CYWFM_PSK (8 to 63
# characters, no quote), so it is written with mode 600 into the run's
# files and removed at the end; the passphrase is not printed anywhere.
#
#   ap:  wpa2, tkip, mixedcc (both elements CCMP), mixedtt (both TKIP),
#        mixedrefused (TKIP in the WPA element, CCMP in the RSN element:
#        the module refuses that start)
#   sta: wpa2 (RSN, CCMP), wpa2hid (the same, probing for the name),
#        wpa2bad (wrong passphrase), tkip (WPA, TKIP), tkipbad (the same
#        with a wrong passphrase), rsntt (RSN, TKIP), wpacc (WPA, CCMP)

confWrite() {
	psk=${CYWFM_PSK:-}
	case $psk in ''|*\"*) echo "$0: CYWFM_PSK: 8 to 63 characters, no quote" >&2; return 1 ;; esac
	[ "${#psk}" -ge 8 ] && [ "${#psk}" -le 63 ] || { echo "$0: CYWFM_PSK: 8 to 63 characters" >&2; return 1; }
	[ -z "$file" ] || { echo "$0: -W and -f together" >&2; return 1; }
	genConf=$pre-$role-$variant.conf
	rm -f "$genConf"
	if [ "$role" = ap ]; then confAp; else confSta; fi || { rm -f "$genConf"; return 1; }
	file=$genConf; sec=wpa
}

confAp() {
	case $variant in
	wpa2) w='wpa=2
rsn_pairwise=CCMP' ;;
	tkip) w='wpa=1
wpa_pairwise=TKIP
wpa_group_rekey=60' ;;
	mixedrefused) w='wpa=3
wpa_pairwise=TKIP
rsn_pairwise=CCMP
wpa_group_rekey=60' ;;
	mixedtt) w='wpa=3
wpa_pairwise=TKIP
rsn_pairwise=TKIP
wpa_group_rekey=60' ;;
	mixedcc) w='wpa=3
wpa_pairwise=CCMP
rsn_pairwise=CCMP
wpa_group_rekey=60' ;;
	*) echo "$0: no access point variant $variant" >&2; return 1 ;;
	esac
	mode=g; [ "$chan" -le 14 ] || mode=a
	(
		umask 077
		printf '%s\n' interface=wlan0 driver=bsd ctrl_interface=/var/run/hostapd \
		    "ssid=$ssid" "hw_mode=$mode" "channel=$chan" wpa_key_mgmt=WPA-PSK \
		    "$w" "wpa_passphrase=$psk" > "$genConf"
	)
}

confSta() {
	pass=$psk; extra=
	case $variant in
	wpa2) c='RSN CCMP CCMP' ;;
	wpa2hid) c='RSN CCMP CCMP'; extra='scan_ssid=1' ;;
	wpa2bad) c='RSN CCMP CCMP'; pass="${psk}-wrong" ;;
	tkip) c='WPA TKIP TKIP' ;;
	tkipbad) c='WPA TKIP TKIP'; pass="${psk}-wrong" ;;
	rsntt) c='RSN TKIP TKIP' ;;
	wpacc) c='WPA CCMP CCMP' ;;
	*) echo "$0: no client variant $variant" >&2; return 1 ;;
	esac
	set -- $c
	(
		umask 077
		printf '%s\n' ctrl_interface=/var/run/wpa_supplicant 'network={' \
		    "	ssid=\"$ssid\"" '	key_mgmt=WPA-PSK' "	proto=$1" \
		    "	pairwise=$2" "	group=$3" "	psk=\"$pass\"" \
		    ${extra:+"	$extra"} '}' > "$genConf"
	)
}
