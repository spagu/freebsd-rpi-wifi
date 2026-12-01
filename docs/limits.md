# Limits

What the module cannot do, what is not written and what has not passed on a board. What ran on which board is in the [test matrix](test-matrix.md).

## Known limits

- **WPA3-SAE:** FreeBSD has no SAE for this kind of driver ([net80211-design.md](net80211-design.md), section 9).
- **P2P (Wi-Fi Direct):** FreeBSD has no interface for it ([p2p.md](p2p.md)).
- **Scheduled scans and wake on wireless:** not available on FreeBSD on these boards ([fw-offloads.md](fw-offloads.md)).
- **Kernels with `options MMCCAM`:** the second bus layer does not start the firmware yet ([pi5.md](pi5.md)).
- **5 GHz on the Zero 2 W:** the chip has no 5 GHz radio.
- **Monitor interface:** `tcpdump` needs `-y IEEE802_11_RADIO`; 40 and 80 MHz need `hw.cywfm.ap_wide`, and on the Zero 2 W frames come without FCS and duration ([monitor-mode.md](monitor-mode.md)).
- **Pi 4, data held by the firmware:** rare at 2.4 GHz; the module rejoins after `hw.cywfm.fc_stall_ms` ([net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard)).
- **Zero 2 W next to a Pi 5:** 6 to 20% of frames it transmits are lost at very short range ([boards.md](boards.md)).
- **Zero 2 W, large ping floods:** only part of pings of 1000 bytes or more are answered ([boards.md](boards.md)).
- **Access point, mixed WPA/WPA2:** both elements must name the same single cipher ([test plan](hostap-test-plan.md)).
- **Access point, hidden SSID:** `hidessid` on a running network restarts it unless `hw.cywfm.ap_hide_live` is 1 ([sysctl.md](sysctl.md)).
- **Access point, switching security off:** needs `ifconfig wlan0 down up` ([hostap-net80211.md](hostap-net80211.md), section 1.5).
- **Access point, first WPA2 join of a `cywfm` station:** `hostapd` without WMM refuses it once and the retry joins after about 16 s; `wmm_enabled=1` avoids it, and with `hw.cywfm.join_ie_rejoin` 1 it joins in about 5 s in 8 of 10 loads, the rest take longer ([net80211-design.md](net80211-design.md), section 8).
- **Pi 4, first join after a load:** it often times out and a retry joins, in 5 of 10 loads on a home network that starts at 5 GHz; `hw.cywfm.join_wait_ms` does not help ([boards.md](boards.md#pi-4-first-join-and-join_wait_ms-0225-t82)).

## Untested

The code compiles; none of these has passed on a board. 

- **Access point on the Pi 4 with a client:** it started and stopped its networks, nothing joined ([boards.md](boards.md)).
- **Access point on 40 and 80 MHz** at 5 GHz, behind `hw.cywfm.ap_wide` ([hostap-wide-dfs.md](hostap-wide-dfs.md)).
- **Access point on DFS channels** ([hostap-dfs.md](hostap-dfs.md)).
- **A second interface on one chip:** an access point beside the station ([multi-vap.md](multi-vap.md)).
- **`hw.cywfm.ap_up_retry` with a client attached** ([hostap-net80211.md](hostap-net80211.md), section 1.6).
- **Error recovery:** a real trap and its record, the real `bus`, `frames` and `stall` faults, the Pi 4, and on the Pi 5 the series per class, the restart limit and the unload during a restart; the rest ran on the Zero 2 W and, as a smoke run, the Pi 5 ([error-recovery.md](error-recovery.md)).
- **`hw.cywfm.join_ie_rejoin` on the Pi 4 and the Zero 2 W** as stations against an access point without WMM, and against another access point than `hostapd` on the Zero 2 W; it ran on the Pi 5 ([net80211-design.md](net80211-design.md), section 8).
- **`hw.cywfm.card_intr` as the Pi 4 default:** compiled and host-tested; the 20 loads on the current module that a default needs have not run ([board-defaults.md](board-defaults.md)).
- **WEP and WPA-PSK (TKIP) as a station** on the Pi 4 and Zero 2 W; joined on the Pi 5 ([test plan](hostap-test-plan.md)).

## Not implemented

- **Aggregated transmit frames:** the computed gain is small, so measurements come first ([glom.md](glom.md), section 4).
