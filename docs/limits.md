# Limits

What the module cannot do, what is not written and what has not passed on a board. What ran on which board is in the [test matrix](test-matrix.md).

## Known limits

- **WPA3-SAE:** FreeBSD has no SAE for this kind of driver ([net80211-design.md](net80211-design.md), section 9).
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
- **Access point, first WPA2 join of a `cywfm` station:** `hostapd` without WMM refuses it once and the retry joins after about 16 s; `wmm_enabled=1` avoids it, and with `hw.cywfm.join_ie_rejoin` (on by default) it joins in about 5 s in 8 of 10 loads, the rest take longer ([net80211-design.md](net80211-design.md), section 8).
- **Pi 4 and Pi 5, first join after a load:** the first attempt often fails and a retry joins (13 of 30 first attempts joined on the Pi 4 and 27 of 30 on the Pi 5 in the delayed-join loop); from the Pi 4's position channel 36 mostly does not join within 40 s; the Zero 2 W does not show it ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)).
- **Pi 5, silence:** as a station against the Zero 2 W's access point the Pi 5 stopped transmitting 70 to 90 s after the association in 3 of 3 long pings, and it has stopped answering at rest; the cause is open ([boards.md](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)).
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
- **Error recovery:** the real `bus`, `frames` and `stall` faults, a real trap on the Pi 5, `devctl` notifications on the Pi 5, and the `sdiob` route; the rest ran on all three boards ([error-recovery.md](error-recovery.md)).
- **`hw.cywfm.join_ie_rejoin` on the Pi 4 and the Zero 2 W** as stations against an access point without WMM, and against another access point than `hostapd` on the Zero 2 W; it ran on the Pi 5 ([net80211-design.md](net80211-design.md), section 8).
- **WEP and WPA-PSK (TKIP) as a station** on the Pi 4 and Zero 2 W; joined on the Pi 5 ([test plan](hostap-test-plan.md)).

## Not implemented

- **Aggregated transmit frames:** the computed gain is small, so measurements come first ([glom.md](glom.md), section 4).
