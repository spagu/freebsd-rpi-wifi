# Limits

What the module cannot do, what is not written and what has not passed on a board. What ran on which board is in the [test matrix](test-matrix.md).

## Known limits

- **WPA3-SAE:** the driver side is present behind `hw.cywfm.sae` (Pi 4 and Pi 5 chips); the userland that would use it, a `wpa_supplicant` with external SAE, is missing on FreeBSD 15.1, and the Zero 2 W firmware has no route ([wpa3-sae.md](wpa3-sae.md), [net80211-design.md](net80211-design.md), section 9).
- **P2P (Wi-Fi Direct):** FreeBSD has no interface for it ([p2p.md](p2p.md)).
- **Scheduled scans and wake on wireless:** not available on FreeBSD on these boards ([fw-offloads.md](fw-offloads.md)).
- **Kernels with `options MMCCAM`:** the second bus layer does not start the firmware ([pi5.md](pi5.md)).
- **5 GHz on the Zero 2 W:** the chip has no 5 GHz radio.
- **Monitor interface:** `tcpdump` needs `-y IEEE802_11_RADIO`; 40 and 80 MHz need `hw.cywfm.ap_wide`, and on the Zero 2 W frames come without FCS and duration ([monitor-mode.md](monitor-mode.md)).
- **Pi 4, data held by the firmware:** rare at 2.4 GHz; the module rejoins after `hw.cywfm.fc_stall_ms` ([net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard)).
- **Zero 2 W next to a Pi 5:** 6 to 20% of frames it transmits are lost at very short range ([boards.md](boards.md)).
- **Zero 2 W, large ping floods:** only part of pings of 1000 bytes or more are answered ([boards.md](boards.md)).
- **Access point, mixed WPA/WPA2:** both elements must name the same single cipher ([test plan](hostap-test-plan.md)).
- **Access point, hidden SSID:** `hidessid` on a running network restarts it unless `hw.cywfm.ap_hide_live` is 1 ([sysctl.md](sysctl.md)).
- **Access point, switching security off:** needs `ifconfig wlan0 down up` ([hostap-net80211.md](hostap-net80211.md), section 1.5).
- **Access point, first WPA2 join of a `cywfm` station:** `hostapd` without WMM refuses it once and the retry joins; `wmm_enabled=1` avoids it, and `hw.cywfm.join_ie_rejoin` (on by default) shortens the wait ([net80211-design.md](net80211-design.md), section 8).
- **Pi 4 and Pi 5, first join after a load:** the first attempt often fails and a retry joins (13 of 30 first attempts joined on the Pi 4 and 27 of 30 on the Pi 5 in the delayed-join loop, and 6 of 20 on the Pi 4 and 10 of 20 on the Pi 5 in the reload gate); from the Pi 4's position channel 36 mostly does not join within 40 s; the Zero 2 W does not show it ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)).
- **Pi 5 as access point, two 2.4 GHz stations with WPA2-PSK:** the Pi 4 station's link was unstable in the one run made (0 of 20 pings in two of three joins); the cause is open ([boards.md](boards.md#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)).
- **Wi-Fi address shared by two boards:** the Pi 5 comes up with the address from the `macaddr=` line of its NVRAM file, the same in every copy of that file. A Pi 4, which normally reports its own address, came up with that default on 21 loads in a row once and in each of three series of loads with `hw.cywfm.monitor=1` (at load 2, 3 and 8), never in 20 loads with the network; more loads did not clear it and a restart of the board did, 3 of 3 (measured; the cause is not known). Two boards on the default take each other's link and DHCP lease; the module has no setting for the station's address yet ([mac-address.md](mac-address.md)).
- **Pi 5, silence:** the Pi 5 has stopped answering at rest; the cause is open ([boards.md](boards.md#pi-5-teardown-and-join-scans-02213-t90)).
- **Removing `wlan0` under IPv6 traffic, FreeBSD 15.1:** the kernel can panic in `ip6_output()` when a UDP socket bound to an IPv6 address of the interface still sends; the fault is in the kernel's route lookup, and `sysctl net.route.algo.inet6.algo=radix6` avoided it in a short test ([boards.md](boards.md#raspberry-pi-3-model-b)).
- **Pi 4, `tx_drop.queue_full` while receiving TCP:** one run counted about 118 thousand drops, mostly acknowledgements; a later run counted 0, and what bounded the first is open ([teardown-and-scan-findings.md](teardown-and-scan-findings.md), section 3).

## Untested

The code compiles; none of these has passed on a board. 

- **Access point on the Pi 4 with a client:** it started and stopped its networks, nothing joined ([boards.md](boards.md)).
- **Access point on 40 and 80 MHz** at 5 GHz, behind `hw.cywfm.ap_wide` ([hostap-wide-dfs.md](hostap-wide-dfs.md)).
- **Access point on DFS channels** ([hostap-dfs.md](hostap-dfs.md)).
- **A second interface on one chip:** an access point beside the station ([multi-vap.md](multi-vap.md)).
- **`hw.cywfm.glom_rx` at 5 GHz on the Pi 4:** the board did not get onto channel 36 ([glom.md](glom.md), section 6).
- **`hw.cywfm.join_seq_burst`:** the probe burst before the first join after a load, off by default ([sysctl.md](sysctl.md)).
- **`hw.cywfm.ap_up_retry` with a client attached** ([hostap-net80211.md](hostap-net80211.md), section 1.6).
- **Error recovery:** the real `bus`, `frames` and `stall` faults, a real trap on the Pi 5, the whole of it on the Pi 5 under 15.1, and the `sdiob` route; the rest ran on the Zero 2 W and the Pi 4 ([error-recovery.md](error-recovery.md)).
- **`hw.cywfm.join_ie_rejoin` on the Pi 5 under 15.1, and on the Pi 4 and the Zero 2 W** as stations against an access point without WMM, and against another access point than `hostapd` on the Zero 2 W ([net80211-design.md](net80211-design.md), section 8).
- **WEP and WPA-PSK (TKIP) as a station** on the Pi 4, the Zero 2 W and the Pi 5 ([test plan](hostap-test-plan.md)).

## Not implemented

- **Aggregated transmit frames:** the computed gain is small, so measurements come first ([glom.md](glom.md), section 4).
