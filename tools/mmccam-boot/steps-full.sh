# SPDX-License-Identifier: BSD-2-Clause
# Boot 3: the sdiob module, all stages, scan; then WPA2, DHCP, ping;
# then unload and a reload on the warm chip with a second scan.
KO=/root/t29b/obj-sdiob/cywfm.ko
cw() {
	sysctl hw.cywfm.version hw.cywfm.bus hw.cywfm.stage hw.cywfm.vendor \
	    hw.cywfm.device hw.cywfm.functions hw.cywfm.bus_width_set \
	    hw.cywfm.bus_clock_set hw.cywfm.chipid_reg hw.cywfm.chip_name
	dmesg | grep -i -e cywfm -e sdiob | tail -60
}
scan() {
	ifconfig wlan0 create wlandev cywfm0 country GB || return 1
	ifconfig wlan0 up
	sleep 2
	ifconfig wlan0 scan
	sleep 3
	ifconfig wlan0 list scan
}
join() {
	wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf -P /var/run/t29b-wpa.pid
	i=0
	while [ $i -lt 30 ]; do
		wpa_cli -i wlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED' && break
		sleep 1
		i=$((i + 1))
	done
	echo "waited ${i}s"
	wpa_cli -i wlan0 status | grep -v -e '^ssid=' -e '^bssid=' -e '^address=' -e '^p2p' -e '^uuid'
	dhclient wlan0
	gw=$(route -n get default 2>/dev/null | awk '/gateway:/ {print $2}')
	echo "gateway found: ${gw:+yes}"
	[ -n "$gw" ] && ping -c 20 -i 0.5 "$gw" | tail -3
}
leave() {
	[ -f /var/run/t29b-wpa.pid ] && kill $(cat /var/run/t29b-wpa.pid)
	sleep 1
	pkill -f 'dhclient: wlan0'
	ifconfig wlan0 destroy
}
run kenv -u hw.cywfm.stop_after
run kldload $KO
run cw
run scan
run join
run sh -c 'sysctl hw.cywfm | grep -v -e mac -e addr'
run leave
run kldunload cywfm
run sh -c 'dmesg | tail -15'
run kldload $KO
run cw
run scan
run ifconfig wlan0 destroy
run kldunload cywfm
run sh -c 'dmesg | tail -15'
