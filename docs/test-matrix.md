# Test matrix

Every feature of `cywfm` against every board and kernel it is tested on. The tree is module version `0.22.21-t98` (README badge); `0.22.21-t98` adds only the counter `hw.cywfm.scan_noise_odd` and four fields at the end of the scan record debug line (host-tested; built on the Pi 3 Model B for `mmcbr` with `-Werror`, 0 warnings, and run there: run g2; built on the Pi 4 and the Pi 5 with the same SHA-256 (starting `eaf1720b`) and run on both: runs b24 and e21; not compiled for `sdiob`); `0.22.20-t97` adds a second route to `WL_ON` on the Pi 5 through a gpio(4) controller that names the pin (compiled on the Pi 5 for `mmcbr` and `sdiob` and on the Pi 3 Model B for `mmcbr`, 0 warnings; host-tested; no controller driver exists in 15.1, so neither route has run); `0.22.19-t96` changes only what a board without a profile gets (GPIO 48 to 53 are freed only when all six read `alt3`): host-tested, built on the Pi 3 Model B for `mmcbr` with `-Werror` and 0 warnings and loaded there 31 times, where the board's own profile keeps the new check from running (run f3); `0.22.18-t95` adds the Raspberry Pi 3 Model B profile and its firmware list entry and was built and run on that board alone (runs f1 and f2); `0.22.17-t94` changes only when the flow control stall guard forgets its re-join (host-tested, not compiled on a board); `0.22.16-t93` changes only source comments, not compiled on a board; `0.22.15-t92` adds only the split SAE drop counters and their debug line, compiled for `mmcbr` and `sdiob` on the Pi 4 and not run. The main tables are for FreeBSD 15.1, RELEASE, arm64: each column is one board on that release, and another release gets its own column or replaces these. Measured at `0.22.13-t90`: the tree was built on the Pi 4, the Zero 2 W and the Pi 5 for `mmcbr` (15.1-RELEASE-p7), `-Werror`, 0 warnings, the same `cywfm.ko` on all three (SHA-256 starting `f4bbd475`), and run on each (runs b22, d29 and e19). The Pi 5 `sdiob` build was compiled against the 15.1 headers and not loaded. The runs of `0.22.14-t91` are the external SAE steps B1 and B2 on the Pi 5 and the Zero 2 W (runs e20 and d30); every other cell is from the runs named in the run key. The error recovery and board default cells of the Pi 4 and the Zero 2 W come from runs of `0.22.8-t85` (b19, d25). Cells not named below are from earlier runs, named in the run key.

Runs behind the tables, by module version:

- b16 and b17, the Pi 4 (`0.22.3-t79`, `0.22.4-t81`): country claim, channel table, access point starts with and without `ap_up_retry`, monitor channel and width, station joins with `join_ie_rejoin` 1 and a matching element.
- d22, the Zero 2 W as access point and station (`0.22.3-t79`, `0.22.4-t81`): country claim, monitor first channel, `ap_up_retry`.
- b18 and d23 (`0.22.5-t82`): the Pi 4 first join with and without `join_wait_ms` 1000; the Zero 2 W as access point with `ap_up_retry` as the default.
- d24 (`0.22.6-t83`): the Zero 2 W, module built on the board, start from `rc.conf` after one reboot.
- b19 and d25 (`0.22.8-t85`): error recovery by injection on the Pi 4 and the Zero 2 W (full series on each), the real trap on the Pi 4, the first load and 20-load reloads with the board defaults, the card interrupt default on the Pi 4, the TCP measurements of the settings on the Zero 2 W.
- b20 and d27 (`0.22.9-t86`, `0.22.10-t87`, `0.22.11-t88`): first join after a load on the Pi 4 and the Zero 2 W, with a capture of the Pi 4's first join; the receive order tracker (`glom_rx`) on the Pi 4; the debug-on load time; reloads with the network; on the Zero 2 W the three board-default candidates together and the monitor run.
- b21 and d28 (`0.22.11-t88`): on the Pi 4 the unload against concurrent reads, `mgmt_frame` by length and interface state, the stall count on channel 11 and a second capture of the first join; the Zero 2 W as monitor in that capture.
- e18, the Pi 5 (`0.22.11-t88`): three boots from `rc.conf` with the board profile, firmware start, WPA2-PSK join and DHCP.
- b22, d29 and e19 (`0.22.13-t90`, the Pi 4, the Zero 2 W, the Pi 5): 20 reload cycles with the network on the Zero 2 W and the Pi 5, the teardown race in three modes (20 loads each), `btc_mode` after each bring-up step; on the Pi 4 and the Pi 5 30 first joins at fixed delays with the scan counts; on the Pi 4 TCP towards the board with the drop classes.
- f1, the Pi 3 Model B (`0.22.18-t95`): the board profile, firmware start, 20 reload cycles with a scan, a WPA2-PSK join, DHCP and pings.
- f2, the Pi 3 Model B (`0.22.18-t95`): self-test and board report on the board, 20 loads each with `irq_fix` 1 and 0, the teardown race in three modes, the unload gate, `btc_mode`, reloads with a ping flood and with the board defaults on and off, TCP both ways, the monitor interface, the access point without a client, three boots from `rc.conf`.
- f3, the Pi 3 Model B (`0.22.19-t96` and `0.22.18-t95`): reloads with the network; the kernel panicked in `ip6_output()` while `wlan0` was removed, with both versions.
- g1, the Pi 3 Model B (`0.22.20-t97`): `tools/rf-survey.sh` `scan` and `monitor` at 2.4 GHz.
- g2, the Pi 3 Model B (`0.22.21-t98`): the scan counter and the scan record debug line, 20 reload cycles with the network, `tools/rf-survey.sh monitor`, the restore under a TERM signal, a 60 s monitor capture on channel 1, the scan list at cold starts.
- e21, the Pi 5 (`0.22.21-t98`): 20 reload cycles with the network, the monitor interface, `tools/rf-survey.sh`, the access point with clients (the Pi 4 and the Pi 3 Model B as stations, also on `0.22.21-t98`).
- b24, the Pi 4 (`0.22.21-t98`): 20 reload cycles with the network, `tools/rf-survey.sh` `scan` and `monitor` at 2.4 and 5 GHz, the monitor interface on channels 11 and 36, the board's Wi-Fi address in the loads of all three.
- b23, e22 and g3, IPv6 as a station on the Pi 4, the Pi 5 and the Pi 3 Model B, with the boot modules of the cards (`0.22.11-t88`, `0.22.11-t88`, `0.22.18-t95`).

A ✓ is a result from a run named in the run key; nothing is inferred from another board, version or kernel. The module version of that run is in the run key below.

## Legend

| Mark | Meaning |
| --- | --- |
| ✓ | run and passed (module version of the run in the run key) |
| ✗ | run and failed, or known not to work |
| ◐ | partly: the cell's note under the table says which part, when the run is `0.22` or later |
| · | the code is in the module and was never run in this combination |
| n/a | cannot apply: no 5 GHz radio on the Zero 2 W; the feature belongs to the other bus layer (classic `mmcbr` or `sdiob`); no shared interrupt on that board; no save/restore engine in that chip; no ND offload in that chip's firmware; a feature of another board |
| — | no code |

## Configurations

Four combinations are tested, all on FreeBSD 15.1.

| Column | Board | FreeBSD | Kernel |
| --- | --- | --- | --- |
| P4 15.1 | Pi 4 Model B | 15.1 (p7) | GENERIC |
| Z 15.1 | Pi Zero 2 W | 15.1 (p7) | GENERIC |
| P5 15.1 | Pi 5 Model B | 15.1 (p7) | GENERIC |
| P3 15.1 | Pi 3 Model B | 15.1 (p7) | GENERIC |

The `sdiob` route on the Pi 5 (a kernel with `options MMCCAM`) is compiled for 15.1 and not run on 15.1; see [pi5.md](pi5.md).

No column for a patched kernel on the Pi 4. `patches/bcm2835_sdhci-shared-irq.diff` was compiled only; a kernel built with it was never booted. One `GENERIC` + `INVARIANTS` kernel was booted once on the Pi 4 with the stand-alone reproducer, without `cywfm` ([freebsd-bug-shared-irq.md](freebsd-bug-shared-irq.md)). Every cell of such a column would be `·`.

## Station, bring-up and diagnostics

| Feature | P4 15.1 | Z 15.1 | P5 15.1 | P3 15.1 |
| --- | --- | --- | --- | --- |
| **Bring-up** | | | | |
| Module load, card and chip ID read | ✓ | ✓ | ✓ | ✓ |
| Firmware start | ✓ | ✓ | ✓ | ✓ |
| Reload without restart | ✓ | ✓ | ✓ | ✓ |
| Boot from `rc.conf` | ✓ | ✓ | ✓ | ✓ |
| Card-install script (`prepare-card`, `card-install.sh`) | · | · | · | · |
| Released binary from `release/` | · | · | · | · |
| **Station** | | | | |
| Scan | ✓ | ✓ | ✓ | ✓ |
| Scan lists TKIP-only, WEP and mixed-TKIP networks | · | · | · | · |
| Association at 2.4 GHz | ✓ | ✓ | · | ✓ |
| Association at 5 GHz | ◐ | n/a | · | n/a |
| WPA2-PSK | ✓ | ✓ | ✓ | ✓ |
| WPA-PSK (TKIP) | · | · | · | · |
| WEP | · | ◐ | · | · |
| Open network | · | · | · | · |
| DHCP | ✓ | ✓ | ✓ | ✓ |
| Traffic: ping flood and TCP | ✓ | ✓ | ◐ | ✓ |
| TCP rate script (`tools/tcp-throughput.sh`, host side `tools/tcp-throughput-host.py`) | ✓ | · | · | ✓ |
| Queue-full drops by class (`tx_drop.queue_full_credit`, `_flow`, `_round`) | ◐ | · | · | ✓ |
| First join at a fixed delay after `wlan0` is created (`tools/first-join-delay.sh`) | ✓ | · | ✓ | · |
| No scan refused during a join (`scan_busy`, cancel at join start `scan_join_cancels`) | ◐ | · | ◐ | · |
| Probe burst before the first join (`join_seq_burst`) | · | · | · | · |
| Destroy `wlan0` while ioctls run, three modes (`tools/teardown-race-test.sh`) | ✓ | ✓ | ✓ | ✓ |
| Reassociation after an access point restart | · | · | · | · |
| IPv6 as a station: link-local, global and ULA addresses from router advertisements, `ping6` | ✓ | · | ✓ | ✓ |
| Regulatory country | ✓ | ✓ | · | ✓ |
| Firmware country claimed at attach (`country_claim`) | ✓ | ◐ | · | · |
| Request element check (`join_ie_differs`) | ◐ | ◐ | · | · |
| Rejoin on a differing element (`join_ie_rejoin`) | ◐ | ◐ | · | · |
| 802.11w (`mfp=1`) | ◐ | ◐ | · | · |
| WPA3-SAE probes: `sae_ext` in `cap`, `event_msgs_ext`, `wpa_auth` 0x40000 (`tools/sae-test.sh` P1 to P3) | · | · | · | · |
| WPA3-SAE driver side, off by default: `sae=0` regression, `sae=1` without a WPA3 network, refused `TX`; on the Zero 2 W the result "no firmware route" (`tools/sae-test.sh` B1, B2) | · | ✓ | ◐ | · |
| WPA3-SAE request event, `mgmt_frame` and teardown inside an external authentication (`tools/sae-test.sh` B3 to B5; needs a WPA3 access point) | · | · | · | · |
| Power save (`pm`) | ◐ | ◐ | · | · |
| **Diagnostics** | | | | |
| `fw_get` probes | ✓ | ✓ | · | · |
| Counters and stage under `sysctl hw.cywfm` | ✓ | ✓ | · | · |
| Board report (`board-report.sh`) | ✓ | ✓ | · | ✓ |
| Self-test (`self-test.sh`) | ◐ | ✓ | · | ✓ |
| Chip state and unload reset (`chip_state`, `unload_reset`) | ◐ | ◐ | · | · |
| Unload against concurrent reads, errno counted (`tools/unload-gate-test.sh`, `tools/sysctl-read.c`) | · | · | · | ✓ |
| `btc_mode` read, command count, listing, non-root, no poll thread (`tools/btc-mode-test.sh`) | ✓ | ✓ | ✓ | ✓ |
| Monitor probe (`mon_probe`, `mon_set`) | · | ✓ | · | · |
| Monitor interface (`hw.cywfm.monitor`) | ◐ | ◐ | ◐ | ◐ |
| Signal survey at 2.4 GHz: scan table and monitor histogram (`tools/rf-survey.sh`) | ◐ | · | ◐ | ◐ |
| Signal survey at 5 GHz (`tools/rf-survey.sh`, `CYWFM_CHANNELS=5g`) | ◐ | n/a | ◐ | n/a |
| Pi 5 `WL_ON` from the module (`pi5_wl_on`, own mapping and gpio(4) route) | n/a | n/a | · | n/a |

## Access point, bus and power, offloads

| Feature | P4 15.1 | Z 15.1 | P5 15.1 | P3 15.1 |
| --- | --- | --- | --- | --- |
| **Access point** | | | | |
| `hostap`, open | ◐ | ◐ | ✓ | ◐ |
| `hostap`, WPA2-PSK (`hostapd`) | ◐ | ◐ | ◐ | ◐ |
| `hostap`, static WEP | · | ◐ | · | · |
| `hostap`, WPA/WPA2 mixed, CCMP in both elements | ◐ | ✓ | · | · |
| `hostap`, WPA-PSK (TKIP) only, and mixed with TKIP in both elements | · | ◐ | · | · |
| `hostap`, hidden SSID (`hidessid`): client returns after a kick and a vap re-create | · | ✓ | · | · |
| `hostap`, hidden SSID on a running BSS without a restart (`ap_hide_live`) | ◐ | ◐ | · | · |
| `hostap`, no open BSS after `hostapd` stops | ✓ | ✓ | · | ✓ |
| `hostap`, interface-up started again (`ap_up_retry`) | ◐ | ◐ | · | · |
| 40 and 80 MHz (`ap_wide`) | · | n/a | · | n/a |
| DFS channels | · | n/a | · | n/a |
| Second interface, station and access point | · | · | · | · |
| `hostap`, remove a station (`ap_kicks`) | · | ✓ | · | · |
| `hostap`, stop and start of the access point, client returns | · | ✓ | · | · |
| `hostap`, vap destroy and create, client returns | · | ✓ | · | · |
| Unload with the access point vap up | · | ✓ | · | · |
| **Bus and power** | | | | |
| Shared-interrupt filter (`irq_fix`) | ✓ | n/a | n/a | n/a |
| Start with `irq_fix=0` | ✓ | ✓ | · | ✓ |
| `card_guard=1` | ✓ | ✓ | · | · |
| High-speed bus (`bus_hs`) | ✓ | ✓ | · | ✓ |
| Aggregated receive (`glom_rx`) | ✓ | ✓ | · | · |
| CMD53 in block mode on function 2 (`f2_block`) | ✓ | ✓ | · | ✓ |
| Card interrupt (`card_intr`) | ✓ | ✓ | · | ✓ |
| Board defaults (`card_intr` on the Pi 4 from the profile; `f2_block`, `bus_hs` and the other boards off) | ◐ | ◐ | · | ✓ |
| Bus sleep (`bus_sleep`) | ✓ | n/a | · | n/a |
| Error recovery (`recover`, `fault`, `fault_inject`) | ◐ | ◐ | · | · |
| Flow control stall guard (`fc_stall_ms`) | ✓ | · | · | · |
| Poll pacing while the firmware holds the data | ◐ | · | · | · |
| `sdiob` bus layer stages | n/a | n/a | n/a | n/a |
| **Firmware offloads** | | | | |
| ARP offload | ✓ | ✓ | · | · |
| ND offload | n/a | ✓ | · | · |
| Packet filter | ◐ | ◐ | · | · |
| Keep-alive | ◐ | ◐ | · | · |

## Not implemented and known limits

There is no code; the cell would be `—` in every column. The grouping is the one of the [limits](limits.md#known-limits): a known limit has its cause outside the module, "not implemented" only lacks the code.

| Feature | Group | Reason | Doc |
| --- | --- | --- | --- |
| WPA3-SAE | known limit: FreeBSD | base `wpa_supplicant` has no SAE in its BSD back end; neither firmware has SAE inside | [net80211-design.md](net80211-design.md) section 9 |
| Monitor mode (firmware variables) | known limit: firmware | firmware answers "unsupported" to `monitor` and `rtap`; the Zero 2 W's firmware accepted the monitor command and frames reached a probe (run d15). The interface behind `hw.cywfm.monitor` is the matrix row "Monitor interface" above: ◐ on the Zero 2 W, the Pi 4, the Pi 3 Model B and the Pi 5 | [monitor-mode.md](monitor-mode.md) |
| P2P (Wi-Fi Direct) | known limit: FreeBSD | net80211 and `wpa_supplicant` of 15.1 have no interface for it | [p2p.md](p2p.md) |
| Scheduled scan, wake on wireless | known limit: FreeBSD | no request in FreeBSD 15.1; the boards cannot suspend | [fw-offloads.md](fw-offloads.md) |
| Aggregated transmit | not implemented | looked into, not written: the computed gain is small, two measurements come first; the block-mode step is the `f2_block` row above | [glom.md](glom.md) section 4 |
| Card interrupt under MMCCAM | known limit: FreeBSD | `sys/dev/sdio` has no interrupt method (15.1, `main`) | [card-interrupt.md](card-interrupt.md), [freebsd-gap-sdio-card-interrupt.md](freebsd-gap-sdio-card-interrupt.md) |

## Notes on partial and failed cells

Cells whose newest run is below `0.22` carry no note: the records of those runs are in the git history, and the facts that still hold for the hardware, the firmware and FreeBSD are in [boards.md](boards.md). Notes below cover runs of `0.22.0` and later.

- P4 15.1 country, access point, station and monitor, runs b16 and b17 (`0.22.3-t79`, `0.22.4-t81`, `mmcbr`; no client, so nothing joined the Pi 4's access point and its open, WPA2-PSK, mixed, retry and `ap_hide_live` cells are ◐):
  - Country ✓: load without tunables, `country_claim` 2; `create` without a country made 0 table writes and 0 moves, `create ... country GB` wrote 1, moved 1 and took 79 ms; station join at 5 GHz, ping 20 of 20.
  - WPA2 under `hostapd` with `ap_up_retry` 0: first starts 5 of 5, repeat 5 of 5, an open BSS after the stop 0 of 10 (the defect itself was seen on the Zero 2 W only). Vap cycles with no client: BSS started 20 of 20, channel set retries 0, `ap_bss_failed` 0.
  - `ap_up_retry` ◐: with 1, first and repeat starts 40 of 40 over 8 fresh loads, an open BSS 0, 3 + 1 retries, each followed by one BSS start; with 0, 1 of 5 lost in one run and 0 of 20 in another. Open access point `down` and `up` 20 of 20; destroy and unload right after an up clean. Not run: a client attached.
  - Station, `join_ie_rejoin` 1 with a matching element ◐ (`join_ie_differs` and the rejoin rows): 3 loads on the home network, 0 rejoins, ping 20 of 20 (one run 19 of 20). Holds of 15 minutes 899 of 900 and 887 of 900 pings. The rejoin itself was not run on the Pi 4.
  - Monitor ◐: `channel 6 up` right after create on channel 6 in 20 of 20 loads without a country and 20 of 20 with `country GB`; widths with `ap_wide` 1 gave chanspec 0xd826, 0xd926, 0xe02a and 0xd024 with frames on each; channels 1 and 11 switched every 2 s for 30 s: 1014 frames, 0 with another frequency. Carried from earlier runs: the frame format decoded (channel 11 1006 frames and channel 36 2587 frames, FCS right on all), `wlanmode monitor` refused with the default, 5 cycles clean, a 900 s hold with ping 900 of 900.
  - Partial because channels 100, 52 and 120 gave no frames, and no station ran beside the monitor interface. The monitor probe row stays `·` on the Pi 4.
  - Not run: a client of any kind, 40 and 80 MHz as access point, DFS, a second interface, SD card writes.
- Z 15.1 monitor interface ◐ (`hw.cywfm.monitor`; d18 and d19 `0.22.0-t76`, d21 `0.22.2-t78`, d22 `0.22.3-t79`, d27 `0.22.9-t86`; no station during the monitor phases):
  - Measured, d21: frames without the FCS, 539 frames in 20 s, 181 beacons, ACK and CTS 10 bytes, radiotap flags 0. Measured, d22: the first channel set after create lands on the requested channel, 10 of 10; `tcpdump -y IEEE802_11_RADIO` captured 20 of 20 requested frames, twice, and a plain `tcpdump -i wlan0` 0 frames.
  - Measured, d18 and d19: with the tunable at 0 `wlanmode monitor` refused 1 of 1 and the station joined, ping 20 of 20. Channel 11, 15 s: 640 frames, 141 beacons decoded; 20 s: 981 frames, signal on 981 (-100 to -39 dBm). Channels 6, 1, 11 read back as chanspec 0x1006, 0x1001, 0x100b, `chan_errors` 0. 5 of 5 create, capture, destroy cycles clean; ping 20 of 20 afterwards.
  - The firmware writes the signal over bytes 2 and 3 of each frame: on the captures (3280 frames) every frame verifies its FCS with exactly one value there ([monitor-mode.md](monitor-mode.md), 8.3).
  - Not run: a station beside the monitor interface, a second interface, 40 MHz and wider channels.
- Z 15.1 country and station (d22, `0.22.3-t79`, `0.22.4-t81`; d23, `0.22.5-t82`): `country_claim` 3, the firmware's code has no number in net80211, so nothing is claimed and `ifconfig` applies its default, joins with and without `country GB`, ping 20 of 20 (◐). With a matching element on the home network (1 load, `0.22.4-t81`) 0 rejoins. The Zero 2 W as access point (d23, `0.22.5-t82`) with `ap_up_retry` at its default 1: `hostapd` first starts 10 of 10, restarts 10 of 10, an open BSS 0 of 20, 3 retries (◐: no client attached).
- P4 15.1 first join (b18, `0.22.5-t82`): the first join timed out in 5 of 10 loads with the defaults and 7 of 10 with `join_wait_ms` 1000; all 20 loads connected.
- Z 15.1 access point (d20 `0.22.1-t77`, 57 min; d21 `0.22.2-t78`). Neither board restarted.
  - No open BSS after `hostapd` stops ✓ on the Zero 2 W (d20): first starts 4 of 5 and 5 of 5, repeat starts 5 of 5 and 5 of 5; an open BSS after the stop 0 of 10 in both; `ap_bss_failed` 0 to 0. The one missed first start never started the BSS: the radio went down 54 ms after it came up, then silence until the kit restarted `hostapd`. Read in the source: net80211 ignores an interface-up while the vap's queued stop to INIT has not run. `ap_up_retry` 1 (d22, `0.22.4-t81`): first and repeat starts 60 of 60 over 10 loads, no open BSS after a stop, no double BSS start, the driver started a vap again about once per load from both paths; with 0, 2 of 20 starts lost. Not run: a client attached.
  - WPA2 stays ◐ (d20): the AP line says WPA2; ping 17 of 20 and 7 of 20; 3 kicks 3 of 3.
  - Mixed TKIP in both elements (d20): the RSN client joined (17 of 20, 18 of 20) and the WPA client in 3 s (17 of 20, 19 of 20); the row stays ◐ (TKIP only was not rerun).
  - Static WEP stays ◐: WEP-104 with an open key joined, 18 of 20 (d20); WEP-40 with a shared key joined, 20 of 20 (d20); WEP-104 with a shared key joined (d21).
  - Key tests K1 to K5, K7, K8 pass as defined (d20; K5: 223 of 250 and 199 of 215 pings in 5 min, longest lost run 5 s, 5 group keys installed, MIC errors 0).
  - `ap_hide_live` stays ◐ (the access point on `0.22.6-t83`): a hidden BSS beacons an SSID element of the name's length filled with zero bytes, answers a directed probe and no broadcast probe. Partial because no client result on 15.1 backs the live hide, and the 20 loads a default needs did not run.
  - The AP join lines were whole: 0 of 24 cut (d21).
- P4 15.1 and Z 15.1 error recovery ◐ and board defaults ◐ (b19 and d25, `0.22.8-t85`; [Pi 4](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85), [Zero 2 W](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)); 0 panics, hangs and board restarts on both:
  - Pi 4, measured (`mmcbr`): injected faults 1 to 5 with `recover` 0, 25 of 25 `down`; with `recover` 1, 25 of 25 restarted, `bus` and `frames` included (the chip is power-cycled on this board); restart limit 3 of 3; `stop_after=ram` 10 of 10; unload within 1 s of the injection 20 of 20 at the first attempt; range checks 3 of 3. `ctl_timeout_ms` 1 with 20 `fw_get=ver`: `fault` `none` 20 of 20, `ctl_timeouts` 0 with the card interrupt on and 0 to 20 with `card_intr=0`. A real trap: the 4-byte zero write to `mgmt_frame` did not halt the firmware, 0 of 10; the 32-byte write did, `recover` 0 5 of 5 `down`, `recover` 1 5 of 5 restarted, the trap record read 10 of 10. `fc_stall_ms` 5 under TCP from the board: 3 of 3 runs with `fault` `none`.
  - Pi 4, board defaults, measured: no tunables left `card_intr_active` 1, `bus_hs_set` 0, `f2_block_max` 0 and no `speed` stage, ping 20 of 20. 20 reload cycles with the network on the default, 20 of 20, `rx_errors` 0, `ctl_timeouts` 0; with `card_intr=0` 20 of 20 to `net80211`, an address in 19 of 20. `tools/irqfix-test.sh`, 20 cycles with the SD card writer, 20 of 20.
  - Zero 2 W, measured: injected faults 1 to 5 with `recover` 0, 5 loads each, 25 of 25 `down` with one fault line and a clean unload; with `recover` 1, 25 of 25 `restarted 1 of 1` with a scan after `wlan0` was created again; restart limit 3 of 3; `stop_after=ram` 10 of 10; unload 0 to 1 s after the injection 20 of 20 at the first attempt; range checks 3 of 3; `ctl_timeout_ms` 1 with 20 `fw_get=ver` left `fault` at `none` 20 of 20; reloads with the network 20 of 20, ping 20 of 20 on the first load. Unload with `wlan0` up and associated, 20 of 20 clean (5 during a ping flood, 5 during TCP to the board, 10 idle). `0.22.9-t86`: 10 of 10 reload cycles, ping 150 of 150.
  - Zero 2 W, board defaults, measured: no tunables left `card_intr_active` 0, `f2_block_max` 0, `bus_hs_set` 0, no `speed` stage. 20 reload cycles each with the defaults, `card_intr=1`, `f2_block=1` and `bus_hs=1`, 80 of 80, `rx_errors` and `ctl_timeouts` 0. TCP, measured with `nc` and `dd`, medians from the board 24.23, 33.37, 29.02 and 27.57 Mbit/s, towards the board 21.52, 23.61, 23.13 and 23.10. The three together: see d27 below.
  - Partial because the real `bus`, `frames` and `stall` faults did not run, a real trap did not run on the Zero 2 W (its firmware refuses `mgmt_frame`), and the `f2_block` and `bus_hs` defaults on the Pi 4 have no control run or TCP rate on the current module.
- P4 15.1 and Z 15.1 first join after a load, aggregated receive and debug-on load (b20, d27, `0.22.9-t86` to `0.22.11-t88`; [first join](boards.md#pi-4-first-join-after-a-load-02210-t87)); 0 panics, hangs and board restarts:
  - First join, measured: the Zero 2 W joined at the first attempt 19 of 20 straight after a load and 10 of 10 after two scans, 10 of 10 on `0.22.10-t87`, with no authentication or association timeout. The Pi 4 first attempt on channel 11 only 12 of 20, channel 36 only 3 of 20, unrestricted 7 of 20. A capture of 28 Pi 4 first joins on channel 11 (Zero 2 W as monitor) shows the firmware's sequence counter restarting at each load and 11 of 13 captured failures with authentication number 38 acknowledged and not answered. Association at 5 GHz on the Pi 4 is ◐: it joined on earlier runs (b16), and in a later run 0 of 5 loads got onto channel 36 within 120 s.
  - Aggregated receive `glom_rx` 1, measured on `0.22.11-t88`: Pi 4 channel 11, `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` 0 in 12 of 12 transfers (before the change 9 of 12 had lost and back counts). The cell stays ✓. Open: 5 GHz on the Pi 4.
  - Debug-on load, measured: `kldload` 75.0 s to 4.2 s on the Zero 2 W; the Pi 4 4.4 s on the new module.
  - Z 15.1 board defaults ◐ (d27): `card_intr=1`, `f2_block=1` and `bus_hs=1` together, 20 of 20 loads, from the board a median of 35.1 Mbit/s against 23.5 for the defaults, to the board 20.8 against 19.8 (ranges overlap). No default changed, so the cell stays ◐.
  - Z 15.1 monitor interface ◐ (d27, `0.22.9-t86`): 800 of 800 requested frames on channel 11, ACK and CTS 10 bytes, radiotap flags 0 in 800 of 800, a signal in 774 of 800, a join after teardown. Not run: mode 3 again, repeated create and destroy (one cycle).
- P4 15.1 and Z 15.1 on `0.22.11-t88` (b21, d28, `0.22.11-t88`; [Pi 4](boards.md#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88)); 0 panics, hangs and board restarts:
  - Pi 4, measured (b21): unload against concurrent `chip_state` and `fw_get=ver` reads, 60 of 60 unloads returned 0; `fw_get` answered `ENXIO` in the unload window in 20 of 20 cycles, `chip_state` normally or "unknown oid". `mgmt_frame`: with no `wlan0` created since the load, zeros of 12 to 32 bytes halted the firmware in 15 of 15 tries and 4 to 9 bytes got -27; with `wlan0` created, 1 halt in 72 tries. Monitor `channel 6 up` after create 20 of 20, chanspec `0x1006`, 40 frames in all on a nearly empty channel. 30 loads on channel 11 with 60 s of ping: 0 stalls, ping 8991 of 9000. The chip state row stays ◐ (the reset values did not rerun).
  - Pi 4 first join, second capture (b21 with d28 as monitor, 40 loads): the access point stayed silent in 12 of 15 loads whose first authentication number equalled the last one it had answered, and in 2 of 25 otherwise. An experimental second join from the driver 1 s after the timeout was answered by the access point 8 of 8 and received by the board 2 of 8; the first-join rate did not move (14 of 20 against 11 of 20). The change is not in the tree ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)).
- P4 15.1, Z 15.1 and P5 15.1 on `0.22.13-t90` (b22, d29, e19; [Pi 4](boards.md#pi-4-teardown-join-scans-and-tcp-02213-t90), [Zero 2 W](boards.md#zero-2-w-teardown-and-reload-02213-t90), [Pi 5](boards.md#pi-5-teardown-and-join-scans-02213-t90)); 0 panics, hangs and board restarts on all three:
  - Destroy while ioctls run ✓ (measured): modes R, W and S, 20 loads each per board, 60 of 60 joined and 60 of 60 destroys returned 0 on every board, 0 `Fatal` or `panic` lines, 0 restarts. The destroy waited for an ioctl in progress in 15 of 20 S loads on the Pi 4, 14 of 20 on the Zero 2 W and 8 of 20 on the Pi 5 (and in 1 of 20 R loads on the Pi 5), the longest wait 69 ms. The Pi 5 ran with a dump device set.
  - No scan refused during a join ◐ (Pi 4, Pi 5): 20 reload cycles on the Pi 5 and 30 first joins per board, `busy=0` and 0 `scan N not started: errno 16` lines every time. Partial because `scan_join_cancels` was 0 in every load: the cancel itself was not seen on a board. The Zero 2 W did not count refused scans.
  - First join at a fixed delay ✓ (Pi 4, Pi 5): 30 loads each. First attempt joined 13 of 30 on the Pi 4 and 27 of 30 on the Pi 5; `COMPLETED` in a median of 4.5 to 6 s on the Pi 4 and 3 s on the Pi 5.
  - TCP rate and drop classes (Pi 4 only): towards the board on channel 36 a median of 38.62 Mbit/s over 3 runs; `tx_drop.queue_full` and its three classes 0, `flow_stops` 0. The classes are ◐ because no drop occurred for them to classify.
  - `btc_mode` ✓: 3 of 3 loads per board. The value was 0 after the load, 1 after the country was set on the Pi 4 and the Pi 5, and 1 already after the create on the Zero 2 W.
  - Reload without restart on the Pi 5 ✓: 20 of 20 cycles with the network, ping 150 of 150 in the last.
- P5 15.1 and Z 15.1 WPA3-SAE driver side (e20 and d30, `0.22.14-t91`, `mmcbr`; [Pi 5](boards.md#pi-5-external-sae-steps-b1-and-b2-02214-t91), [Zero 2 W](boards.md#zero-2-w-external-sae-steps-b1-and-b2-02214-t91)); 0 panics, hangs and board restarts on both. The row is steps B1 and B2 of `tools/sae-test.sh` without a WPA3 network:
  - Zero 2 W ✓, measured: `sae=0` 20 of 20 cycles; `sae=1` with `mfp=1` 20 of 20, `sae_cap` 0 and the `no firmware route` line, which is the expected result on that firmware.
  - Pi 5 ◐, measured: `sae=0` 20 of 20 on two builds; `sae=1` 20 of 20 on the first build. On the build after review 20 of 20 with `sae_cap` 1, `event_msgs_ext` written once per load and a `TX` outside an exchange refused. Partial because `sae_rx_dropped` rose to 1 in 3 of those 20 cycles, each during a re-join after a flow control stall on the WPA2 network (the firmware sent event 187 or 188 with no exchange running; the module dropped and counted it). One cycle had no kernel log lines in the test log because `newsyslog` turned the syslog over during it; the lines and the join are in the rotated file.
  - Pi 4 `·`: no serial console during this work, so no run. The probe row (P1 to P3) is `·` on all three boards, and so is the row for B3 to B5: no WPA3 access point was available.
- P5 15.1 on `0.22.21-t98` (e21, `mmcbr`; [Pi 5](boards.md#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)); all measured; no panic and no restart on any of the three boards (the Pi 4 and the Pi 3 Model B were the stations):
  - Reload without restart on the Pi 5 ✓: 20 of 20 cycles reached `net80211`, got an address and were associated, 20 of 20 unloads, `scan_noise_odd` 0 in 20 of 20 `counters:` lines. The first join succeeded at the first attempt in 10 of 20; the other 10 timed out at authentication and joined at attempt 2 or 3, after 3 to 9 s. Pings 50 of 50 in 18 cycles, 49 and 48 in two.
  - Scan ✓: the survey's scans listed the 2 BSS in range, and the 5 GHz row of `ifconfig -v wlan0 list scan` was parsed in 8 of 8 runs.
  - Monitor interface ◐: 5 of 5 create and destroy cycles with `hw.cywfm.monitor` 1. In 10 s captures channel 36 had frames in 5 of 5 cycles (593 to 2511), each with a signal field; channel 11 had frames in 3 of 5 (0 to 10; the scan there sees 2 BSS, so a quiet channel is the likely reason, inferred). Against a known transmitter, the Pi 3 Model B as access point on channel 6, two 30 s captures held 273 and 287 of its beacons against about 293 expected; on channel 1 the home access point's beacons 282 of about 293, twice. Partial because no 40 or 80 MHz channel and no station beside the monitor interface ran.
  - Signal survey ◐ (2.4 and 5 GHz): `scan` ran 8 of 8. A list read with `wlan0` associated needs no new scan; `CYWFM_SCAN_FORCE=1` scans and the link stays; `CYWFM_SCAN_WAIT` 0 against 4 gave the same rows in 3 of 3 runs each (2 BSS in range, so no evidence for another default). `monitor` on channels 1 6 11 36 40 44 48 with a 5 s dwell visited 7 of 7 channels and read 1260 frames, each with a signal; the board was back on the network 2 s after the restore. Partial because the 5 GHz channels were named one by one and not given as `5g`.
  - Access point, open ✓ and WPA2-PSK ◐ (`tools/hostap-test.sh`, both sides on `0.22.21-t98`):
    - Without a client: open on channel 6, WPA2-PSK on channel 1 (`hostapd`), open on channel 36, and 3 of 3 interface cycles; the BSS started and stopped cleanly in all four runs.
    - 5 GHz, channel 36, the Pi 4 as station: open 3 of 3 joins and WPA2-PSK (CCMP) 3 of 3 joins; ping 100 of 100 both ways in each of the six joins; association after 3 to 5 s.
    - 2.4 GHz, channel 6, the Pi 3 Model B as station: open 5 of 5 joins, pings station to access point 92 to 96 of 100 and access point to station 89 to 97 of 100; WPA2-PSK (CCMP) 4 of 4 joins, 96 to 97 and 94 to 95 of 100. The lost pings were not investigated; the pings ran in both directions at once.
    - Two stations at once on channel 6 (the Pi 3 Model B and the Pi 4), one run each: open 6 of 6 joins, pings 76 to 97 of 100 (Pi 3 Model B) and 50 to 92 of 100 (Pi 4); WPA2-PSK: the Pi 3 Model B 3 of 3 joins and 95 to 96 of 100, the Pi 4 3 of 3 joins but 0 of 20 pings in two of the three and 40 to 87 of 100 station to access point. That link was unstable; the cause was not investigated, and it is why WPA2-PSK stays ◐. The Pi 4 alone as a 2.4 GHz station of the Pi 5 was not run.
- P4 15.1 on `0.22.21-t98` (b24, `mmcbr`; [Pi 4](boards.md#pi-4-reload-gate-monitor-signal-survey-and-wi-fi-address-02221-t98)); all measured; 0 panics:
  - Reload without restart ✓: 20 of 20 cycles reached `net80211`, took the board's own address and got a DHCP address, 20 of 20 unloads, `scan_noise_odd` 0 in 20 of 20 `counters:` lines. The first join succeeded at the first attempt in 6 of 20; all 20 joined in 1 to 6 attempts, the slowest after 47 s. Pings 50 of 50 in 18 cycles, 49 in two. One authentication event with status 6 came during a join; the module ignored it and the join went on (the `join_unsolicited` path, first run on a board).
  - Signal survey ◐ (2.4 and 5 GHz): `scan` read the real list with a 5 GHz row (3 BSS, 1 on channel 36); an associated `wlan0` is read once; `CYWFM_SCAN_FORCE=1` ran 8 of 8 scans and the link stayed; `CYWFM_SCAN_WAIT` 0 against 4 s gave 2, 3, 3 and 3, 3, 2 rows. `monitor` on channels 1 6 11 36 40 44 48 with a 5 s dwell visited 7 of 7 channels and read 5874 frames, each with a signal, exit 0; the board was back on the network with its own address. Partial because the 5 GHz channels were named one by one and not given as `5g`, and the cut of names without `-v`, Ctrl-C during a dwell and a signal during the restore were not run on the Pi 4.
  - Monitor interface ◐: 10 of 10 loads with `hw.cywfm.monitor` 1 had frames on channel 11 (100 to 328, with 31 to 173 beacons) and on channel 36 (2455 to 15368, with 40 to 195 beacons), every frame with a signal field. In one load `tcpdump` on channel 36 ended after about 6 s with "The interface disappeared" (cause not found). Partial because no 40 or 80 MHz channel and no station beside the monitor interface ran on this module version.
  - The board's Wi-Fi address (no cell): the firmware came up with the NVRAM default in each of 3 series of loads with `hw.cywfm.monitor` 1 (at load 2, 3 and 8) and in none of the 20 loads with the network; a restart cleared it 3 of 3, more loads and `keep_power` 1 with `unload_reset` 2 did not ([mac-address.md](mac-address.md), [limits.md](limits.md)).
- IPv6 as a station ✓ (b23, e22, g3; module of the card's boot, `0.22.11-t88` on the Pi 4 and the Pi 5, `0.22.18-t95` on the Pi 3 Model B; [Pi 4](boards.md#pi-4-ipv6-as-a-station-02211-t88), [Pi 5](boards.md#pi-5-ipv6-as-a-station-02211-t88), [Pi 3 Model B](boards.md#pi-3-model-b-ipv6-as-a-station-02218-t95)); measured. Each board got a link-local, a global and a ULA address from the router's advertisements. `ping6`: the Pi 4 20 of 20 to the router, 20 of 20 to an address outside the LAN and 20 of 20 to the Pi 3 Model B (link-local and global); the Pi 3 Model B 20 of 20 to the router, outside the LAN and to the Pi 4; the Pi 5 19 of 20 (link-local) and 18 of 20 (global) to the router and 20 of 20 outside the LAN. On the Pi 5 `wlan0` was destroyed about 28 times in these runs with IPv6 configured and the `ip6_output()` panic did not occur (that IPv6 was active at each destroy is inferred from `rc.conf`, not logged). Not run: the Zero 2 W.
- Code of `0.22.0` and later that did not run:
  - `0.22.14-t91`: host-tested; compiled for `mmcbr` on the three boards and for `sdiob`. Run: steps B1 and B2 on the Pi 5 and the Zero 2 W. Not run: the Pi 4, steps P1 to P3 and B3 to B5, the exchange with a WPA3 access point, `sdiob`.
  - `0.22.13-t90` (with the `0.22.12-t90` changes): host-tested (100% of lines and branches in `driver/cywfm_wlgate.c`, `driver/cywfm_wlscan.c` and `driver/cywfm_data.c`); built and run on all three boards for `mmcbr`; the Pi 5 `sdiob` build compiled only. Not run: `join_seq_burst`, the delayed first join on the Zero 2 W, the unload against readers (`tools/unload-gate-test.sh`), TCP on the Zero 2 W and the Pi 5, the old module against the race on a board, `join_ie_rejoin` as default on the Pi 4 and the Zero 2 W against an access point without WMM, `sdiob`.
  - `0.22.11-t88`: host-tested (100% of lines and branches in `driver/cywfm_sdpcmseq.c` and `driver/cywfm_seqring.c`); built on the Pi 4 for `mmcbr` and `sdiob` and on the Pi 5 against the 15.1 sources, 0 warnings; run on the Pi 4 (`mmcbr`, b20 and b21) and on the Pi 5 at boot only (e18). Not built at this version on the Zero 2 W. Not run: on the Pi 5 under 15.1 everything beyond the boot, the join and three pings; aggregated receive at 5 GHz on the Pi 4, the tracker's overflow path on a board (`rx_seq_overflow` never rose; host tests only), `sdiob`.
  - `0.22.10-t87`: built on the Zero 2 W, 0 warnings, and run on the Zero 2 W (d27); `mmcbr` and `sdiob` built on the Pi 4, 0 warnings (`sdiob` compiled only), with the Pi 4's debug-on load measured on the build of `0.22.11-t88`. The `CYWFM_RESTORE_BOOT=1` of `tools/reload-test.sh` ran on the Zero 2 W after a TERM in the middle of a cycle (1 of 1). Host-tested (`tests/test_reload_test.sh`), not run on a board: with `CYWFM_NET=1` the script waits `CYWFM_NET_WAIT` seconds (default 120) for an address after the restore, then logs what it waited for and exits 1 without restarting the board; with `CYWFM_NET_REBOOT=1` it restarts the board instead.
  - `0.22.9-t86`: no code change over `0.22.8-t85`; its runs are b20 and d27 (first join counts, the Zero 2 W board defaults together and monitor run).
  - `0.22.8-t85`: built and run on the Pi 4 and the Zero 2 W (b19, d25); `sdiob` compiled only; host-tested (100% of lines and branches in `cywfm_fault.c`, `cywfm_fcstall.c`, `cywfm_fw.c`). Not run: the real `bus`, `frames` and `stall` faults, a real trap on the Zero 2 W and the Pi 5, `sdiob`, the `f2_block` and `bus_hs` defaults against a control on the Pi 4. It holds error recovery (row "Error recovery": the six fault classes, `recover`, `fault_inject`, the trap record, the `stall` class of the flow control guard), the clean state at `cywfmInit()`, and `tools/kenv-keep.sh` for the two test scripts (host-tested with stub commands).
  - `0.22.7-t84`: compiled on the Pi 4 for `mmcbr` and `sdiob` and host-tested. It holds the board profile defaults (the card interrupt on by default on the Pi 4 Model B, row "Board defaults"), the checks of the chip core table and of chanspec bounds, the limits on repeated log lines, and the changes to `tools/reload-test.sh` and `tools/irqfix-test.sh`. Its code ran as part of `0.22.8-t85` (b19, d25).
  - `0.22.6-t83`: compiled on the Pi 4 for `mmcbr` and `sdiob`, not loaded. Not run: the Pi 4 on this version; the rejoin against an access point other than `hostapd` on the Zero 2 W; the rejoin as a station on the Pi 4 and the Zero 2 W against an access point without WMM; `ap_up_retry` with a client attached; `sdiob`.
  - `0.22.6-t83` also started the Zero 2 W from `rc.conf` after one reboot (d24).
  - `0.22.5-t82`: ran on the Pi 4 (b18, first join) and the Zero 2 W (d23).
  - `0.22.4-t81`: ran on the Pi 4 and the Zero 2 W (b17, d22).
  - `0.22.3-t79`: the monitor width and channel writer ran on the Pi 4 only.
  - Also in the `·` rows: DFS and wide channels as an access point ([hostap-wide-dfs.md](hostap-wide-dfs.md)), offloads beside an access point, the card interrupt as a wake for bus sleep.

## Run key

Marks with a run key below `0.22` were set by earlier runs whose records are in the git history; a rerun on a newer module replaces the key. Runs of `0.22` and later link to their section in [boards.md](boards.md).

| Id | Configuration | Module version | What ran |
| --- | --- | --- | --- |
| b1 | P4 15.1 | `0.16.1-t36` | load cycles, 5 GHz, release file, TCP, boot from `rc.conf`, `irq_fix=0` |
| b2 | P4 15.1 | `0.17.0-t29` | load cycles, flood, `irq_fix=0` |
| b6 | P4 15.1 | `0.21.8-t62b` | 41.67 MHz bus clock: loads, reload cycles, TCP on both bands |
| b7 | P4 15.1 | `0.21.11-t63` | station regression: self-test, load and scan cycles, WPA2 and DHCP under the card writer, flood, `rc.conf` start, TCP |
| b8 | P4 15.1 | `0.21.13-t29i` | `glom_rx`, `f2_block`, `bus_hs` against transmit, `card_intr`, board report |
| b9 | P4 15.1 | `0.21.14-t67` | joins, `pm`, offloads, bus sleep, `card_intr`, `mfp=1`, `unload_reset` with `keep_power=1` |
| b10 | P4 15.1 | `0.21.19-t72` | stall guard, poll pacing, `glom_rx`, ND offload, `fw_get` colon names, bus sleep |
| b11 | P4 15.1 | `0.21.19-t72` (boot module) | observer scans, passive hold of 70 minutes |
| b12 | P4 15.1 | `0.21.19-t72` (boot module) | passive scans while `ap_hide_live` switched the Zero's BSS |
| b13 | P4 15.1 | `0.22.0-t76` (`mmcbr`) | access point without a client: 5 GHz, mixed, hidden SSID, `ap_hide_live` ([boards.md](boards.md#pi-4-country-access-point-and-monitor-0224-t81)) |
| b14 | P4 15.1 | `0.22.1-t77` (`mmcbr`) | monitor: default refusal, 5 GHz channels, cycles, mode 3, hold ([boards.md](boards.md#pi-4-country-access-point-and-monitor-0224-t81)) |
| b15 | P4 15.1 | monitor code of `0.22.2-t78` | monitor: channel 11 and 36 captures decoded ([boards.md](boards.md#pi-4-country-access-point-and-monitor-0224-t81)) |
| b16 | P4 15.1 | `0.22.3-t79` (`mmcbr`) | [boards.md](boards.md#pi-4-country-access-point-and-monitor-0224-t81): country claim, channel table, vap cycles, `hostapd` starts with `ap_up_retry` 0 and 1, monitor channel 6, widths and channel switching; no client |
| b17 | P4 15.1 | `0.22.4-t81` (`mmcbr`) | [boards.md](boards.md#pi-4-country-access-point-and-monitor-0224-t81): `hostapd` starts with `ap_up_retry` 1, station joins with `join_ie_rejoin` 1, 15 minute holds; no client |
| b18 | P4 15.1 | `0.22.5-t82` (`mmcbr`) | [boards.md](boards.md#pi-4-first-join-and-join_wait_ms-0225-t82): first join on 5 GHz channel 36 with the defaults and `join_wait_ms` 1000, 10 loads each, ping |
| d1 | Z 15.1 | `0.16.1-t36` | the earlier runs repeated, release file, self-test |
| d2 | Z 15.1 | `0.17.1-t30` branch with WEP | WEP negative side, `cap`, `mfp=0` regression |
| d3 | Z 15.1 | `0.16.1-t36` | ping floods |
| d4 | Z 15.1 | `0.17.5-t43d` | `counters`, TCP |
| d5 | Z 15.1 | `0.21.0-t61` | station regression: load and scan cycles, WPA2 and DHCP under the card writer, flood, `irq_fix=0`, `rc.conf` start, self-test, TCP |
| d7 | Z 15.1 | `0.21.6-t62` | 50 MHz bus clock: loads, reload cycles, TCP |
| d8 | Z 15.1 | `0.21.13-t29i` | `glom_rx`, `f2_block`, `card_intr`, `card_guard=1`, board report, buffer alignment |
| d9 | Z 15.1 | `0.21.15-t68` | `pm`, offloads, `bus_sleep`, `mfp=1`, `card_intr` and `f2_block` alternated, firmware counters |
| d10 | Z 15.1 | `0.21.16-t69` | `glom_rx` loads, holds with and without `mfp=1` |
| d12 | Z 15.1 | `0.21.18-t71` | `glom_rx` loads and a control, ND offload |
| d13 | Z 15.1 | `0.21.19-t72` | access point with a client: open, WPA2, TKIP only, mixed, WEP, stop and start, unload |
| d14 | Z 15.1 | `0.21.20-t73` | access point retest: station removal, leave, mixed, hidden SSID, vap destroy and create, roles swapped |
| d15 | Z 15.1 | `0.21.21-t74` | `unload_reset` with `keep_power=1`, bus clock, firmware counters, card interrupt, monitor probe |
| d16 | Z 15.1 | `0.21.22-t75` | `hostapd` starts, kicks, `ap_hide_live`, `fw_get=counters/x` |
| d17 | Z 15.1 | scan fix on the `0.21.22-t75` sources | access point with TKIP only, WEP-40 open, mixed TKIP |
| d18 | Z 15.1 | `0.22.0-t76` | monitor: [boards.md](boards.md#zero-2-w-monitor-interface-0229-t86) (default refusal, mode 1, channels, cycles, mode 3, CPU) |
| d19 | Z 15.1 | build that reports `0.22.0-t76` | monitor: [boards.md](boards.md#zero-2-w-monitor-interface-0229-t86) (signal in dBm, FCS check of the captures) |
| d20 | Z 15.1 | `0.22.1-t77` | [boards.md](boards.md#zero-2-w-as-access-point-0224-t81): start gate, WPA2 join and kicks, mixed TKIP, WEP, key tests, `ap_hide_live` 0; 2.4 GHz |
| d21 | Z 15.1 | `0.22.2-t78` | the same pair: first WPA2 join, TKIP then WEP, WEP-104 shared key, AP join lines; monitor without FCS ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)) |
| d22 | Z 15.1 | `0.22.3-t79`, `0.22.4-t81` | [boards.md](boards.md#zero-2-w-as-access-point-0224-t81): country claim, `ap_up_retry` 0 and 1, first WPA2 join of a station; monitor first channel and `tcpdump -y` ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)) |
| d23 | Z 15.1 | `0.22.5-t82` | access point, `ap_up_retry` as the default: `hostapd` starts and restarts 10 of 10 ([boards.md](boards.md#zero-2-w-as-access-point-start-retry-0225-t82)); station on the home network, ping 20 of 20 |
| d24 | Z 15.1 | `0.22.6-t83` | boot module built on the board from the tagged sources (0 errors, 0 warnings); one reboot, joined the WPA2 network from `rc.conf` on channel 11, ping to the gateway 20 of 20, no module error lines ([boards.md](boards.md#zero-2-w-release-build-and-start-at-boot-0226-t83)) |
| b19 | P4 15.1 | `0.22.8-t85` (`mmcbr`) | [boards.md](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85): first load with the card interrupt default, 20 reload cycles with the defaults and with `card_intr=0`, 20 cycles under the SD card writer, error recovery by injection (all classes, `recover` 0 and 1, restart limit, `stop_after=ram`, unload during the restart, range checks), `ctl_timeout_ms` 1, the real trap with a 4-byte and a 32-byte write, `fc_stall_ms` 5 under TCP |
| b20 | P4 15.1 | `0.22.9-t86`, `0.22.10-t87`, `0.22.11-t88` (`mmcbr`) | first join after a load, 20 loads per block on channel 11, channel 36 and unrestricted, and a capture of 28 first joins from the Zero 2 W as monitor ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)); `glom_rx` 1 and 0 under TCP, 12 transfers, 10 reload cycles with the network, TCP firmware counters, the 4-byte write to `mgmt_frame`, debug-on load ([boards.md](boards.md#pi-4-aggregated-receive-reload-and-tcp-counters-02211-t88)) |
| d25 | Z 15.1 | `0.22.8-t85` | error recovery by injection (all classes, `recover` 0 and 1, restart limit, `stop_after=ram`, unload during the restart, range checks), first load with the board defaults, 20 reload cycles; 20 reload cycles each with the defaults, `card_intr=1`, `f2_block=1` and `bus_hs=1`, TCP with `nc` and `dd`; unload with `wlan0` up ([boards.md](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)) |
| d26 | Z 15.1 | `0.22.9-t86` | first join straight after the load (20 loads) and after two scans (10 loads) ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)) |
| d27 | Z 15.1 | `0.22.9-t86`, `0.22.10-t87` | `card_intr=1`, `f2_block=1` and `bus_hs=1` together, 20 loads, TCP ([boards.md](boards.md#zero-2-w-board-defaults-together-0229-t86)); monitor run on channel 11 ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)); the Zero 2 W as monitor in the capture of the Pi 4's first joins; debug-on load, 3 loads each of `0.22.9-t86` and `0.22.10-t87` ([boards.md](boards.md#all-boards-debug-on-load-time-02210-t87)); 10 reload cycles on `0.22.10-t87`, first join at the first attempt 10 of 10 |
| b21 | P4 15.1 | `0.22.11-t88` (`mmcbr`), and an experimental build on its sources | [boards.md](boards.md#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88): unload against concurrent reads (60 unloads), `mgmt_frame` by length and interface state, monitor `channel 6 up` in 20 loads, 30 loads on channel 11 for the stall count, `btc_mode` read and written; a second capture of 40 first joins with a second join from the driver in half of them ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)) |
| d28 | Z 15.1 | `0.22.9-t86` (monitor), `0.22.6-t83` (access point) | the Zero 2 W as monitor in the second capture of the Pi 4's first joins; as access point (`0.22.6-t83`): `hostapd` with WPA2 and without WMM |
| e18 | P5 15.1 | `0.22.11-t88` | module built on the board against the 15.1 sources (0 warnings); 3 boots from `rc.conf` (two restarts and one cold start): board profile `raspberrypi,5-model-b`, firmware start, WPA2-PSK join and DHCP at each; 3 pings to the gateway answered after the cold start; one of 2 `shutdown -r` did not come back until power was cut (normal shutdown in the log, no following boot: a board or firmware restart fault, not a module result) |
| b22 | P4 15.1 | `0.22.13-t90` (`mmcbr`) | [boards.md](boards.md#pi-4-teardown-join-scans-and-tcp-02213-t90): 30 first joins at delays of 2, 8 and 30 s, teardown race R, W and S (20 loads each), `btc_mode` in 3 loads, TCP towards the board on channel 36 in 3 runs |
| d29 | Z 15.1 | `0.22.13-t90` | [boards.md](boards.md#zero-2-w-teardown-and-reload-02213-t90): 20 reload cycles with the network and a scan, teardown race R, W and S, `btc_mode` in 3 loads |
| e19 | P5 15.1 | `0.22.13-t90` (`mmcbr`) | [boards.md](boards.md#pi-5-teardown-and-join-scans-02213-t90): dump device set, 20 reload cycles with the network, 30 first joins at delays of 2, 8 and 30 s, teardown race R, W and S, `btc_mode` in 3 loads |
| f1 | P3 15.1 | `0.22.18-t95` (`mmcbr`) | [boards.md](boards.md#raspberry-pi-3-model-b): load stopped at `chipid`, full start, 20 reload cycles with the network and a scan; board report from the board's saved device tree |
| f2 | P3 15.1 | `0.22.18-t95` (`mmcbr`) | [boards.md](boards.md#raspberry-pi-3-model-b): self-test 9 of 9 rows and the board report on the board; 20 of 20 loads with `irq_fix` 1 and 20 of 20 with 0; teardown race R, W and S, 60 of 60; unload gate 20 of 20; `btc_mode` in 3 loads; 20 reload cycles with a 2000-packet flood; 20 with card interrupt, block mode and high speed on and 20 with them off; TCP both ways, 3 runs each; monitor modes 1 and 3; access point open and WPA2-PSK started without a client; 3 of 3 boots from `rc.conf` |
| f3 | P3 15.1 | `0.22.19-t96` and `0.22.18-t95` (`mmcbr`) | [boards.md](boards.md#raspberry-pi-3-model-b): `0.22.19-t96` built on the board, 31 loads in three runs of `tools/reload-test.sh` with the network, 29 full cycles; 2 kernel panics in `ip6_output()` while `wlan0` was removed; the same panic with `0.22.18-t95` by its sixth load |
| g1 | P3 15.1 | `0.22.20-t97` (`mmcbr`), scripts of an earlier commit | [boards.md](boards.md#pi-3-model-b-signal-survey-02220-t97): `tools/rf-survey.sh` `scan` 6 of 6 and `monitor` 22 of 22 runs ended with exit 0, 20 of 20 monitor loop runs restored the network and the boot module; 0 panics, hangs or restarts |
| g2 | P3 15.1 | `0.22.21-t98` (`mmcbr`), the boot module `0.22.18-t95` for the cold starts | [boards.md](boards.md#pi-3-model-b-scan-counter-reload-gate-and-monitor-02221-t98): `scan_noise_odd` 0 after 5 of 5 scans and in 181 of 181 samples; 27 of 27 scan records with noise -92; `tools/reload-test.sh` 20 of 20 cycles, ping 50 of 50 in each; `tools/rf-survey.sh monitor` 13 of 13 channels, exit 0; TERM during the restore 3 of 3 survived; monitor capture of 7197 frames, 472 without a signal, `mon.no_signal` +472; the `-23:-23` list at 9 of 9 reads after 3 cold starts with the boot module; 0 panics, hangs or restarts |
| e21 | P5 15.1 | `0.22.21-t98` (`mmcbr`), built on the board | [boards.md](boards.md#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98): 20 of 20 reload cycles with the network, ping 50 of 50 in 18; monitor 5 of 5 cycles; `tools/rf-survey.sh` `scan` 8 of 8 and `monitor` 7 of 7 channels; access point open and WPA2-PSK on channels 1, 6 and 36 with the Pi 4 and the Pi 3 Model B as stations; 0 panics and restarts |
| e22 | P5 15.1 | `0.22.11-t88` (boot module) | [boards.md](boards.md#pi-5-ipv6-as-a-station-02211-t88): link-local, global and ULA addresses, `ping6` to the router 19 of 20 and 18 of 20, outside the LAN 20 of 20 |
| b23 | P4 15.1 | `0.22.11-t88` (boot module) | [boards.md](boards.md#pi-4-ipv6-as-a-station-02211-t88): the three address kinds, `ping6` 20 of 20 to the router, outside the LAN and to the Pi 3 Model B |
| b24 | P4 15.1 | `0.22.21-t98` (`mmcbr`), built on the board; the boot module `0.22.11-t88` | [boards.md](boards.md#pi-4-reload-gate-monitor-signal-survey-and-wi-fi-address-02221-t98): 20 of 20 reload cycles with the network, ping 50 of 50 in 18; `tools/rf-survey.sh` `scan` (8 of 8 forced scans) and `monitor` (7 of 7 channels, 5874 frames); monitor interface 10 of 10 loads on channels 11 and 36; the NVRAM default as the board's address in 3 of 3 series of loads with `hw.cywfm.monitor` 1 and in none of the 20 with the network; 0 panics |
| g3 | P3 15.1 | `0.22.18-t95` (boot module) | [boards.md](boards.md#pi-3-model-b-ipv6-as-a-station-02218-t95): the three address kinds, `ping6` 20 of 20 to the router, outside the LAN and to the Pi 4 |
| d30 | Z 15.1 | `0.22.14-t91` (`mmcbr`) | [boards.md](boards.md#zero-2-w-external-sae-steps-b1-and-b2-02214-t91): external SAE steps B1 and B2, 20 cycles each |
| e20 | P5 15.1 | `0.22.14-t91` (`mmcbr`, two builds) | [boards.md](boards.md#pi-5-external-sae-steps-b1-and-b2-02214-t91): external SAE steps B1 (20 cycles on each build) and B2 (20 cycles on each build) |

## Evidence by feature

Newest runs per feature, by key. Runs below `0.22` are named without results.

- **Module load, firmware start, reload:** P4 15.1 b1, b7, b24; Z 15.1 d1, d5, d29; P5 15.1 e18, e19, e21; P3 15.1 f1, f2, f3.
- **Pi 3 Model B:** f1 (scan, association at 2.4 GHz, WPA2-PSK, DHCP, country GB); f2 (everything else marked in the column). The access point cells are ◐: both kinds started 3 of 3 times and no open BSS stayed after a stop, but no client joined and no second radio looked for the beacon. The monitor cell is ◐: modes 1 and 3 captured on channel 1 and channel changes were read back, the chip has no 5 GHz. f3: a kernel panic in `ip6_output()` while `wlan0` is removed, 2 in 31 loads of `0.22.19-t96` and once in 6 loads of `0.22.18-t95`; the runs of f1 and f2 with the same script did not show it. The cause is in the FreeBSD kernel: a route lookup that still returns the removed interface to a bound IPv6 UDP socket ([boards.md](boards.md#raspberry-pi-3-model-b)).
- **Signal survey:** g1 and g2 on the Pi 3 Model B (2.4 GHz only), e21 on the Pi 5 and b24 on the Pi 4 (2.4 and 5 GHz). The cells are ◐: the table parser and the monitor histogram ran on real `ifconfig` and `tcpdump` output, and in g2 the channel list with duplicates (13 of 13 channels visited) and a TERM signal during the restore (3 of 3) ran, but the cut of names to 14 characters without `-v`, Ctrl-C during a dwell, a signal at another point of the restore and the exit status after `timeout -k` were not run on the Pi 3 Model B. Zero 2 W: not run.
- **Scan counter and scan record debug line, Pi 3 Model B:** g2 (`0.22.21-t98`). `hw.cywfm.scan_noise_odd` read 0 after 5 of 5 scans and in 181 of 181 samples during the gate; the debug line showed noise -92 in 27 of 27 records of those scans. The `-23:-23` list did not appear after a reload (0 of 5 scans) but appeared at every cold start with the boot module (9 of 9 reads in 3 restarts). The record behind it was not seen, so the counter has not yet counted one.
- **Monitor frames without a signal, Pi 3 Model B:** g2. `mon.no_signal` rose by 472 in a capture that held 472 frames without `dBm signal`; all were unicast protected QoS data ([monitor-mode.md](monitor-mode.md), 8.3).
- **IPv6 as a station:** b23 (Pi 4), e22 (Pi 5), g3 (Pi 3 Model B). The Zero 2 W has no run.
- **Boot from `rc.conf`:** b1, b7, d1, d5, d24, e18, f2.
- **Released binary:** no run of the release file at this version on 15.1. b1 and d1 ran an earlier file.
- **Card-install script:** host tests only (`tests/test_card.sh`, `test_card_install.sh`, the Windows script on folders). Never run on a card or a board ([install-card.md](install-card.md)).
- **Scan, 2.4 GHz, WPA2-PSK, DHCP, 5 GHz, traffic, country:** b1, b7; d1, d5. On the Pi 5, e18 covers the WPA2-PSK join and DHCP (3 of 3 boots) and 3 pings after the cold start, and the scans of e21 listed the BSS in range; the other rows have no run on 15.1.
- **`irq_fix`, `card_guard`, `irq_fix=0` start:** b1, b2; d1, d5; d8.
- **`fw_get`:** b10, d9, d16, b21.
- **Stall guard, poll pacing:** b10, b11 (Pi 4 only); b21 (30 loads on channel 11, no stall).
- **Aggregated receive, bus sleep, ND offload:** b10 on the Pi 4; d12 on the Zero 2 W. **Aggregated receive on `0.22.11-t88`:** b20 (Pi 4).
- **Block mode, card interrupt, board report:** b8, d8, d15; b19, d25 (the settings on `0.22.8-t85`).
- **High-speed bus:** b6, b8 (Pi 4); d7, d15, d25 (Zero 2 W).
- **Chip state, unload reset:** b9, d15; b21 (`chip_state` read during unloads).
- **Monitor probe:** d15 (Zero 2 W only). **Monitor interface:** d18, d19, d21, d22, d27 (Zero 2 W); b14, b15, b16, b21, b24 (Pi 4); e21 (Pi 5); f2 (Pi 3 Model B).
- **Country claim, channel table, `ap_up_retry`:** b16, b17 (Pi 4); d22, d23 (Zero 2 W).
- **Request element check, `join_ie_rejoin`:** b17, d22 with a matching element; the rejoin itself has no run on 15.1. **First join and `join_wait_ms`:** b18 (Pi 4). **First join after a load, with a capture:** b20, b21 (Pi 4), d26, d27, d28 (Zero 2 W).
- **Self-test:** b7, d5.
- **WPA3-SAE driver side, B1 and B2:** d30 (Zero 2 W), e20 (Pi 5). No run of the Pi 4 or of B3 to B5.
- **Destroy while ioctls run, `btc_mode` steps:** b22, d29, e19. **No scan during a join, first join at a fixed delay:** b22 and e19 (Pi 4 and Pi 5). **TCP rate script and drop classes:** b22 (Pi 4).
- **Error recovery:** b19 (Pi 4), d25 (Zero 2 W). **Board defaults:** b19 (the card interrupt default, 20 loads against `card_intr=0`), d25 (four settings, TCP), d27 (three together).
- **Access point:** d13, d14, d16, d17, d20 on the Zero 2 W (access point side only); the Pi 4 as access point (b13, b16): the BSS started and stopped, no client joined; d21 for the later joins; e21 on the Pi 5 with the Pi 4 and the Pi 3 Model B as clients (open, WPA2-PSK, 2.4 and 5 GHz). [hostap-test-plan.md](hostap-test-plan.md) sections 9 and 10.
- **`ap_hide_live`, no open BSS after `hostapd` stops:** d16, b12, b13, d20, b16.
- **Pi 5 on 15.1:** e18 (boot from `rc.conf`, board profile, firmware start, WPA2-PSK join, DHCP, 3 pings) and e19 (reload, delayed first joins, the teardown race, `btc_mode`) and e20 (external SAE steps B1 and B2) and e21 (reload, monitor interface, signal survey, access point with clients) and e22 (IPv6). Every other cell of the column is `·`, ◐ or n/a.
- **Never run (`·`):** 40 and 80 MHz and DFS channels as an access point, the second interface ([hostap-wide-dfs.md](hostap-wide-dfs.md), [hostap-dfs.md](hostap-dfs.md), [multi-vap.md](multi-vap.md)); WEP and TKIP join as a station on the Pi 4 and the Zero 2 W; scan of TKIP-only, WEP and mixed-TKIP networks and an open-network join on all three boards under 15.1; any client of the Pi 4 as access point; the card-install script; `pi5_wl_on`; `join_seq_burst`; a real trap on the Zero 2 W, the real `bus`, `frames` and `stall` faults.

## What the table shows

The two tables hold 78 feature rows and 4 configurations: 312 cells. The six rows without code (five known limits and one not implemented) are not counted.

| Result | Cells |
| --- | --- |
| ✓ run and passed | 99 |
| ◐ partly run | 51 |
| ✗ run and failed | 0 |
| · code in the module, never run there | 141 |
| n/a | 21 |

Per configuration, ✓ / ◐ / ✗ / ·: P4 15.1 30 / 22 / 0 / 23; Z 15.1 33 / 18 / 0 / 19; P5 15.1 12 / 7 / 0 / 57; P3 15.1 24 / 4 / 0 / 42. The n/a cells per configuration: 3, 8, 2 and 8.

150 cells have a run behind them. Of the 78 rows, 14 have no ✓ or ◐ in any column. The Pi 5 column has the boot, the scan, the WPA2-PSK join, DHCP, IPv6, the reload, the delayed first joins, the teardown race, `btc_mode`, the external SAE steps B1 and B2, the monitor interface, the signal survey and the access point with clients (open, and WPA2-PSK in part); everything else on it is still to run. Counted from the tables by script.
