# Test matrix

Every feature of `cywfm` against every board and kernel it is tested on. The tree is module version `0.22.13-t90` (README badge). The main tables are for FreeBSD 15.1, RELEASE, arm64: each column is one board on that release, and another release gets its own column or replaces these. FreeBSD 15.0 results are in the legacy section at the bottom. Measured: the tree was built on the Pi 4, the Zero 2 W and the Pi 5 for `mmcbr` (15.1-RELEASE-p7), `-Werror`, 0 warnings, the same `cywfm.ko` on all three (SHA-256 starting `f4bbd475`), and run on each (runs b22, d29 and e19). The Pi 5 `sdiob` build was compiled against the 15.1 headers and not loaded. The error recovery and board default cells of the Pi 4 and the Zero 2 W come from runs of `0.22.8-t85` (b19, d25). Cells not named below are from earlier runs, named in the run key.

Runs behind the tables, by module version:

- b16 and b17, the Pi 4 (`0.22.3-t79`, `0.22.4-t81`): country claim, channel table, access point starts with and without `ap_up_retry`, monitor channel and width, station joins with `join_ie_rejoin` 1 and a matching element.
- d22, the Zero 2 W as access point and station (`0.22.3-t79`, `0.22.4-t81`): country claim, monitor first channel, `ap_up_retry`.
- b18 and d23 (`0.22.5-t82`): the Pi 4 first join with and without `join_wait_ms` 1000; the Zero 2 W as access point with `ap_up_retry` as the default.
- d24 (`0.22.6-t83`): the Zero 2 W, module built on the board, start from `rc.conf` after one reboot.
- b19 and d25 (`0.22.8-t85`): error recovery by injection on the Pi 4 and the Zero 2 W (full series on each), the real trap on the Pi 4, the first load and 20-load reloads with the board defaults, the card interrupt default on the Pi 4, the TCP measurements of the settings on the Zero 2 W.
- b20 and d27 (`0.22.9-t86`, `0.22.10-t87`, `0.22.11-t88`): first join after a load on the Pi 4 and the Zero 2 W, with a capture of the Pi 4's first join; the receive order tracker (`glom_rx`) on the Pi 4; the debug-on load time; reloads with the network; on the Zero 2 W the three board-default candidates together and the monitor run.
- b21 and d28 (`0.22.11-t88`): on the Pi 4 the unload against concurrent reads, `mgmt_frame` by length and interface state, the stall count on channel 11 and a second capture of the first join; the Zero 2 W as monitor in that capture.
- e18, the Pi 5 (`0.22.11-t88`): three boots from `rc.conf` with the board profile, firmware start, WPA2-PSK join and DHCP.
- b22, d29 and e19 (`0.22.13-t90`, the Pi 4, the Zero 2 W, the Pi 5): 20 reload cycles with the network, the teardown race in three modes (20 loads each), `btc_mode` after each bring-up step; on the Pi 4 and the Pi 5 30 first joins at fixed delays with the scan counts; on the Pi 4 TCP towards the board with the drop classes.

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

Three combinations are tested, all on FreeBSD 15.1.

| Column | Board | FreeBSD | Kernel |
| --- | --- | --- | --- |
| P4 15.1 | Pi 4 Model B | 15.1 (p7) | GENERIC |
| Z 15.1 | Pi Zero 2 W | 15.1 (p7) | GENERIC |
| P5 15.1 | Pi 5 Model B | 15.1 (p7) | GENERIC |

The `sdiob` route on the Pi 5 (a kernel with `options MMCCAM`) has not been run; see [pi5.md](pi5.md). Its results on 15.0 are in the legacy section.

No column for a patched kernel on the Pi 4. `patches/bcm2835_sdhci-shared-irq.diff` was compiled only; a kernel built with it was never booted. One `GENERIC` + `INVARIANTS` kernel was booted once on the Pi 4 with the stand-alone reproducer, without `cywfm` ([freebsd-bug-shared-irq.md](freebsd-bug-shared-irq.md)). Every cell of such a column would be `·`.

## Station, bring-up and diagnostics

| Feature | P4 15.1 | Z 15.1 | P5 15.1 |
| --- | --- | --- | --- |
| **Bring-up** | | | |
| Module load, card and chip ID read | ✓ | ✓ | ✓ |
| Firmware start | ✓ | ✓ | ✓ |
| Reload without restart | ✓ | ✓ | ✓ |
| Boot from `rc.conf` | ✓ | ✓ | ✓ |
| Card-install script (`prepare-card`, `card-install.sh`) | · | · | · |
| Released binary from `release/` | · | · | · |
| **Station** | | | |
| Scan | ✓ | ✓ | · |
| Scan lists TKIP-only, WEP and mixed-TKIP networks | · | · | · |
| Association at 2.4 GHz | ✓ | ✓ | · |
| Association at 5 GHz | ◐ | n/a | · |
| WPA2-PSK | ✓ | ✓ | ✓ |
| WPA-PSK (TKIP) | · | · | · |
| WEP | · | ◐ | · |
| Open network | · | · | · |
| DHCP | ✓ | ✓ | ✓ |
| Traffic: ping flood and TCP | ✓ | ✓ | ◐ |
| TCP rate script (`tools/tcp-throughput.sh`, host side `tools/tcp-throughput-host.py`) | ✓ | · | · |
| Queue-full drops by class (`tx_drop.queue_full_credit`, `_flow`, `_round`) | ◐ | · | · |
| First join at a fixed delay after `wlan0` is created (`tools/first-join-delay.sh`) | ✓ | · | ✓ |
| No scan refused during a join (`scan_busy`, cancel at join start `scan_join_cancels`) | ◐ | · | ◐ |
| Probe burst before the first join (`join_seq_burst`) | · | · | · |
| Destroy `wlan0` while ioctls run, three modes (`tools/teardown-race-test.sh`) | ✓ | ✓ | ✓ |
| Reassociation after an access point restart | · | · | · |
| Regulatory country | ✓ | ✓ | · |
| Firmware country claimed at attach (`country_claim`) | ✓ | ◐ | · |
| Request element check (`join_ie_differs`) | ◐ | ◐ | · |
| Rejoin on a differing element (`join_ie_rejoin`) | ◐ | ◐ | · |
| 802.11w (`mfp=1`) | ◐ | ◐ | · |
| Power save (`pm`) | ◐ | ◐ | · |
| **Diagnostics** | | | |
| `fw_get` probes | ✓ | ✓ | · |
| Counters and stage under `sysctl hw.cywfm` | ✓ | ✓ | · |
| Board report (`board-report.sh`) | ✓ | ✓ | · |
| Self-test (`self-test.sh`) | ◐ | ✓ | · |
| Chip state and unload reset (`chip_state`, `unload_reset`) | ◐ | ◐ | · |
| Unload against concurrent reads, errno counted (`tools/unload-gate-test.sh`, `tools/sysctl-read.c`) | · | · | · |
| `btc_mode` read, command count, listing, non-root, no poll thread (`tools/btc-mode-test.sh`) | ✓ | ✓ | ✓ |
| Monitor probe (`mon_probe`, `mon_set`) | · | ✓ | · |
| Monitor interface (`hw.cywfm.monitor`) | ◐ | ◐ | · |
| Pi 5 `WL_ON` from the module (`pi5_wl_on`) | n/a | n/a | · |

## Access point, bus and power, offloads

| Feature | P4 15.1 | Z 15.1 | P5 15.1 |
| --- | --- | --- | --- |
| **Access point** | | | |
| `hostap`, open | ◐ | ◐ | · |
| `hostap`, WPA2-PSK (`hostapd`) | ◐ | ◐ | · |
| `hostap`, static WEP | · | ◐ | · |
| `hostap`, WPA/WPA2 mixed, CCMP in both elements | ◐ | ✓ | · |
| `hostap`, WPA-PSK (TKIP) only, and mixed with TKIP in both elements | · | ◐ | · |
| `hostap`, hidden SSID (`hidessid`): client returns after a kick and a vap re-create | · | ✓ | · |
| `hostap`, hidden SSID on a running BSS without a restart (`ap_hide_live`) | ◐ | ◐ | · |
| `hostap`, no open BSS after `hostapd` stops | ✓ | ✓ | · |
| `hostap`, interface-up started again (`ap_up_retry`) | ◐ | ◐ | · |
| 40 and 80 MHz (`ap_wide`) | · | n/a | · |
| DFS channels | · | n/a | · |
| Second interface, station and access point | · | · | · |
| `hostap`, remove a station (`ap_kicks`) | · | ✓ | · |
| `hostap`, stop and start of the access point, client returns | · | ✓ | · |
| `hostap`, vap destroy and create, client returns | · | ✓ | · |
| Unload with the access point vap up | · | ✓ | · |
| **Bus and power** | | | |
| Shared-interrupt filter (`irq_fix`) | ✓ | n/a | n/a |
| Start with `irq_fix=0` | ✓ | ✓ | · |
| `card_guard=1` | ✓ | ✓ | · |
| High-speed bus (`bus_hs`) | ✓ | ✓ | · |
| Aggregated receive (`glom_rx`) | ✓ | ✓ | · |
| CMD53 in block mode on function 2 (`f2_block`) | ✓ | ✓ | · |
| Card interrupt (`card_intr`) | ✓ | ✓ | · |
| Board defaults (`card_intr` on the Pi 4 from the profile; `f2_block`, `bus_hs` and the other boards off) | ◐ | ◐ | · |
| Bus sleep (`bus_sleep`) | ✓ | n/a | · |
| Error recovery (`recover`, `fault`, `fault_inject`) | ◐ | ◐ | · |
| Flow control stall guard (`fc_stall_ms`) | ✓ | · | · |
| Poll pacing while the firmware holds the data | ◐ | · | · |
| `sdiob` bus layer stages | n/a | n/a | n/a |
| **Firmware offloads** | | | |
| ARP offload | ✓ | ✓ | · |
| ND offload | n/a | ✓ | · |
| Packet filter | ◐ | ◐ | · |
| Keep-alive | ◐ | ◐ | · |

## Not implemented and known limits

There is no code; the cell would be `—` in every column. The grouping is the one of the [limits](limits.md#known-limits): a known limit has its cause outside the module, "not implemented" only lacks the code.

| Feature | Group | Reason | Doc |
| --- | --- | --- | --- |
| WPA3-SAE | known limit: FreeBSD | base `wpa_supplicant` has no SAE in its BSD back end; neither firmware has SAE inside | [net80211-design.md](net80211-design.md) section 9 |
| Monitor mode (firmware variables) | known limit: firmware | firmware answers "unsupported" to `monitor` and `rtap`; the Zero 2 W's firmware accepted the monitor command and frames reached a probe (run d15). The interface behind `hw.cywfm.monitor` is the matrix row "Monitor interface" above: ◐ on the Zero 2 W and the Pi 4 (and on the Pi 5 under 15.0, legacy section) | [monitor-mode.md](monitor-mode.md) |
| P2P (Wi-Fi Direct) | known limit: FreeBSD | net80211 and `wpa_supplicant` of 15.1 have no interface for it | [p2p.md](p2p.md) |
| Scheduled scan, wake on wireless | known limit: FreeBSD | no request in FreeBSD 15.1; the boards cannot suspend | [fw-offloads.md](fw-offloads.md) |
| Aggregated transmit | not implemented | looked into, not written: the computed gain is small, two measurements come first; the block-mode step is the `f2_block` row above | [glom.md](glom.md) section 4 |
| Card interrupt under MMCCAM | known limit: FreeBSD | `sys/dev/sdio` has no interrupt method (15.0, 15.1, `main`) | [card-interrupt.md](card-interrupt.md), [freebsd-gap-sdio-card-interrupt.md](freebsd-gap-sdio-card-interrupt.md) |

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
- Z 15.1 access point (d20 `0.22.1-t77`, 57 min; d21 `0.22.2-t78`). The client was the Pi 5 under 15.0; its side is in the legacy section. Neither board restarted.
  - No open BSS after `hostapd` stops ✓ on the Zero 2 W (d20): first starts 4 of 5 and 5 of 5, repeat starts 5 of 5 and 5 of 5; an open BSS after the stop 0 of 10 in both; `ap_bss_failed` 0 to 0. The one missed first start never started the BSS: the radio went down 54 ms after it came up, then silence until the kit restarted `hostapd`. Read in the source: net80211 ignores an interface-up while the vap's queued stop to INIT has not run. `ap_up_retry` 1 (d22, `0.22.4-t81`): first and repeat starts 60 of 60 over 10 loads, no open BSS after a stop, no double BSS start, the driver started a vap again about once per load from both paths; with 0, 2 of 20 starts lost. Not run: a client attached.
  - WPA2 stays ◐ (d20): the AP line says WPA2; ping 17 of 20 and 7 of 20; 3 kicks 3 of 3.
  - Mixed TKIP in both elements (d20): the RSN client joined (17 of 20, 18 of 20) and the WPA client in 3 s (17 of 20, 19 of 20); the row stays ◐ (TKIP only was not rerun).
  - Static WEP stays ◐: WEP-104 with an open key joined, 18 of 20 (d20); WEP-40 with a shared key joined, 20 of 20 (d20); WEP-104 with a shared key joined (d21).
  - Key tests K1 to K5, K7, K8 pass as defined (d20; K5: 223 of 250 and 199 of 215 pings in 5 min, longest lost run 5 s, 5 group keys installed, MIC errors 0).
  - `ap_hide_live` stays ◐ (d28 with the Pi 5 under 15.0 as client, run e17 in the legacy section; the access point on `0.22.6-t83`): with 1 the client kept its association in 8 of 8 hides and unhides; with 0 it disconnected in 8 of 8 (2.7 to 5.0 s at a hide, 0.3 s at an unhide, `ap_gen` 1 to 9). A hidden BSS beacons an SSID element of the name's length filled with zero bytes, answers a directed probe and no broadcast probe. Partial because the ping across the transitions is incomplete and the 20 loads a default needs did not run ([boards.md](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)).
  - The AP join lines were whole: 0 of 24 cut (d21).
- P4 15.1 and Z 15.1 error recovery ◐ and board defaults ◐ (b19 and d25, `0.22.8-t85`; [Pi 4](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85), [Zero 2 W](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)); 0 panics, hangs and board restarts on both:
  - Pi 4, measured (`mmcbr`): injected faults 1 to 5 with `recover` 0, 25 of 25 `down`; with `recover` 1, 25 of 25 restarted, `bus` and `frames` included (the chip is power-cycled on this board); restart limit 3 of 3; `stop_after=ram` 10 of 10; unload within 1 s of the injection 20 of 20 at the first attempt; range checks 3 of 3. `ctl_timeout_ms` 1 with 20 `fw_get=ver`: `fault` `none` 20 of 20, `ctl_timeouts` 0 with the card interrupt on and 0 to 20 with `card_intr=0`. A real trap: the 4-byte zero write to `mgmt_frame` did not halt the firmware, 0 of 10; the 32-byte write did, `recover` 0 5 of 5 `down`, `recover` 1 5 of 5 restarted, the trap record read 10 of 10. `fc_stall_ms` 5 under TCP from the board: 3 of 3 runs with `fault` `none`.
  - Pi 4, board defaults, measured: no tunables left `card_intr_active` 1, `bus_hs_set` 0, `f2_block_max` 0 and no `speed` stage, ping 20 of 20. 20 reload cycles with the network on the default, 20 of 20, `rx_errors` 0, `ctl_timeouts` 0; with `card_intr=0` 20 of 20 to `net80211`, an address in 19 of 20. `tools/irqfix-test.sh`, 20 cycles with the SD card writer, 20 of 20.
  - Zero 2 W, measured: injected faults 1 to 5 with `recover` 0, 5 loads each, 25 of 25 `down` with one fault line and a clean unload; with `recover` 1, 25 of 25 `restarted 1 of 1` with a scan after `wlan0` was created again; restart limit 3 of 3; `stop_after=ram` 10 of 10; unload 0 to 1 s after the injection 20 of 20 at the first attempt; range checks 3 of 3; `ctl_timeout_ms` 1 with 20 `fw_get=ver` left `fault` at `none` 20 of 20; reloads with the network 20 of 20, ping 20 of 20 on the first load. Unload with `wlan0` up and associated, 20 of 20 clean (5 during a ping flood, 5 during TCP to the board, 10 idle). `0.22.9-t86`: 10 of 10 reload cycles, ping 150 of 150.
  - Zero 2 W, board defaults, measured: no tunables left `card_intr_active` 0, `f2_block_max` 0, `bus_hs_set` 0, no `speed` stage. 20 reload cycles each with the defaults, `card_intr=1`, `f2_block=1` and `bus_hs=1`, 80 of 80, `rx_errors` and `ctl_timeouts` 0. TCP, measured with `nc` and `dd`, medians from the board 24.23, 33.37, 29.02 and 27.57 Mbit/s, towards the board 21.52, 23.61, 23.13 and 23.10. The three together: see d27 below.
  - Partial because the real `bus`, `frames` and `stall` faults did not run, a real trap did not run on the Zero 2 W (its firmware refuses `mgmt_frame`), and the `f2_block` and `bus_hs` defaults on the Pi 4 have no control run or TCP rate on the current module.
- P4 15.1 and Z 15.1 first join after a load, aggregated receive and debug-on load (b20, d27, `0.22.9-t86` to `0.22.11-t88`; [first join](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)); 0 panics, hangs and board restarts:
  - First join, measured: the Zero 2 W joined at the first attempt 19 of 20 straight after a load and 10 of 10 after two scans, 10 of 10 on `0.22.10-t87`, with no authentication or association timeout. The Pi 4 first attempt on channel 11 only 12 of 20, channel 36 only 3 of 20, unrestricted 7 of 20. A capture of 28 Pi 4 first joins on channel 11 (Zero 2 W as monitor) shows the firmware's sequence counter restarting at each load and 11 of 13 captured failures with authentication number 38 acknowledged and not answered. Association at 5 GHz on the Pi 4 is ◐: it joined on earlier runs (b16), and in a later run 0 of 5 loads got onto channel 36 within 120 s.
  - Aggregated receive `glom_rx` 1, measured on `0.22.11-t88`: Pi 4 channel 11, `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` 0 in 12 of 12 transfers (before the change 9 of 12 had lost and back counts). The cell stays ✓. Open: 5 GHz on the Pi 4.
  - Debug-on load, measured: `kldload` 75.0 s to 4.2 s on the Zero 2 W; the Pi 4 4.4 s on the new module.
  - Z 15.1 board defaults ◐ (d27): `card_intr=1`, `f2_block=1` and `bus_hs=1` together, 20 of 20 loads, from the board a median of 35.1 Mbit/s against 23.5 for the defaults, to the board 20.8 against 19.8 (ranges overlap). No default changed, so the cell stays ◐.
  - Z 15.1 monitor interface ◐ (d27, `0.22.9-t86`): 800 of 800 requested frames on channel 11, ACK and CTS 10 bytes, radiotap flags 0 in 800 of 800, a signal in 774 of 800, a join after teardown. Not run: mode 3 again, repeated create and destroy (one cycle).
- P4 15.1 and Z 15.1 on `0.22.11-t88` (b21, d28, `0.22.11-t88`; [Pi 4](boards.md#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88)); 0 panics, hangs and board restarts:
  - Pi 4, measured (b21): unload against concurrent `chip_state` and `fw_get=ver` reads, 60 of 60 unloads returned 0; `fw_get` answered `ENXIO` in the unload window in 20 of 20 cycles, `chip_state` normally or "unknown oid". `mgmt_frame`: with no `wlan0` created since the load, zeros of 12 to 32 bytes halted the firmware in 15 of 15 tries and 4 to 9 bytes got -27; with `wlan0` created, 1 halt in 72 tries. Monitor `channel 6 up` after create 20 of 20, chanspec `0x1006`, 40 frames in all on a nearly empty channel. 30 loads on channel 11 with 60 s of ping: 0 stalls, ping 8991 of 9000. The chip state row stays ◐ (the reset values did not rerun).
  - Pi 4 first join, second capture (b21 with d28 as monitor, 40 loads): the access point stayed silent in 12 of 15 loads whose first authentication number equalled the last one it had answered, and in 2 of 25 otherwise. An experimental second join from the driver 1 s after the timeout was answered by the access point 8 of 8 and received by the board 2 of 8; the first-join rate did not move (14 of 20 against 11 of 20). The change is not in the tree ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)).
- P4 15.1, Z 15.1 and P5 15.1 on `0.22.13-t90` (b22, d29, e19; [Pi 4](boards.md#pi-4-teardown-join-scans-and-tcp-02213-t90), [Zero 2 W](boards.md#zero-2-w-teardown-and-reload-02213-t90), [Pi 5](boards.md#pi-5-teardown-and-join-scans-02213-t90)); 0 panics, hangs and board restarts on all three:
  - Destroy while ioctls run ✓ (measured): modes R, W and S, 20 loads each per board, 60 of 60 joined and 60 of 60 destroys returned 0 on every board, 0 `Fatal` or `panic` lines, 0 restarts. The destroy waited for an ioctl in progress in 15 of 20 S loads on the Pi 4, 14 of 20 on the Zero 2 W and 8 of 20 on the Pi 5 (and in 1 of 20 R loads on the Pi 5), the longest wait 69 ms. The Pi 5 ran with a dump device set.
  - No scan refused during a join ◐ (Pi 4, Pi 5): 20 reload cycles and 30 first joins per board, `busy=0` and 0 `scan N not started: errno 16` lines every time. Partial because `scan_join_cancels` was 0 in every load: the cancel itself was not seen on a board. The Zero 2 W did not count refused scans.
  - First join at a fixed delay ✓ (Pi 4, Pi 5): 30 loads each. First attempt joined 13 of 30 on the Pi 4 and 27 of 30 on the Pi 5; `COMPLETED` in a median of 4.5 to 6 s on the Pi 4 and 3 s on the Pi 5.
  - TCP rate and drop classes (Pi 4 only): towards the board on channel 36 a median of 38.62 Mbit/s over 3 runs; `tx_drop.queue_full` and its three classes 0, `flow_stops` 0. The classes are ◐ because no drop occurred for them to classify.
  - `btc_mode` ✓: 3 of 3 loads per board. The value was 0 after the load, 1 after the country was set on the Pi 4 and the Pi 5, and 1 already after the create on the Zero 2 W.
  - Reload without restart on the Pi 5 ✓: 20 of 20 cycles with the network, ping 150 of 150 in the last.
- Code of `0.22.0` and later that did not run:
  - `0.22.13-t90` (with the `0.22.12-t90` changes): host-tested (100% of lines and branches in `driver/cywfm_wlgate.c`, `driver/cywfm_wlscan.c` and `driver/cywfm_data.c`); built and run on all three boards for `mmcbr`; the Pi 5 `sdiob` build compiled only. Not run: `join_seq_burst`, the delayed first join on the Zero 2 W, the unload against readers (`tools/unload-gate-test.sh`), TCP on the Zero 2 W and the Pi 5, the old module against the race on a board, `join_ie_rejoin` as default on the Pi 4 and the Zero 2 W against an access point without WMM, `sdiob`.
  - `0.22.11-t88`: host-tested (100% of lines and branches in `driver/cywfm_sdpcmseq.c` and `driver/cywfm_seqring.c`); built on the Pi 4 for `mmcbr` and `sdiob` and on the Pi 5 against the 15.1 sources, 0 warnings; run on the Pi 4 (`mmcbr`, b20 and b21) and on the Pi 5 at boot only (e18). Not built at this version on the Zero 2 W. Not run: on the Pi 5 under 15.1 everything beyond the boot, the join and three pings; aggregated receive at 5 GHz on the Pi 4, the tracker's overflow path on a board (`rx_seq_overflow` never rose; host tests only), `sdiob`.
  - `0.22.10-t87`: built on the Zero 2 W, 0 warnings, and run on the Zero 2 W (d27); `mmcbr` and `sdiob` built on the Pi 4, 0 warnings (`sdiob` compiled only), with the Pi 4's debug-on load measured on the build of `0.22.11-t88`. The `CYWFM_RESTORE_BOOT=1` of `tools/reload-test.sh` ran on all three boards, the Pi 5 under 15.0 (3 of 3: boot module loaded, kenv restored, network up after the normal end) and on the Zero 2 W after a TERM in the middle of a cycle (1 of 1). Host-tested (`tests/test_reload_test.sh`), not run on a board: with `CYWFM_NET=1` the script waits `CYWFM_NET_WAIT` seconds (default 120) for an address after the restore, then logs what it waited for and exits 1 without restarting the board; with `CYWFM_NET_REBOOT=1` it restarts the board instead.
  - `0.22.9-t86`: no code change over `0.22.8-t85`; its runs are b20 and d27 (first join counts, the Zero 2 W board defaults together and monitor run).
  - `0.22.8-t85`: built on all three boards and run on all three (b19, d25; the Pi 5, e15, under 15.0); `sdiob` compiled only; host-tested (100% of lines and branches in `cywfm_fault.c`, `cywfm_fcstall.c`, `cywfm_fw.c`). Not run: the real `bus`, `frames` and `stall` faults, a real trap on the Zero 2 W and the Pi 5, `sdiob`, the `f2_block` and `bus_hs` defaults against a control on the Pi 4. It holds error recovery (row "Error recovery": the six fault classes, `recover`, `fault_inject`, the trap record, the `stall` class of the flow control guard), the clean state at `cywfmInit()`, and `tools/kenv-keep.sh` for the two test scripts (host-tested with stub commands).
  - `0.22.7-t84`: compiled on the Pi 4 for `mmcbr` and `sdiob` and host-tested. It holds the board profile defaults (the card interrupt on by default on the Pi 4 Model B, row "Board defaults"), the checks of the chip core table and of chanspec bounds, the limits on repeated log lines, and the changes to `tools/reload-test.sh` and `tools/irqfix-test.sh`. Its code ran as part of `0.22.8-t85` (b19, d25; e15 under 15.0).
  - `0.22.6-t83`: ran as station on the Pi 5 under 15.0 against the Zero 2 W's access point (e14); compiled on the Pi 4 for `mmcbr` and `sdiob`, not loaded. Not run: the Pi 4 on this version; the rejoin against an access point other than `hostapd` on the Zero 2 W; the rejoin as a station on the Pi 4 and the Zero 2 W against an access point without WMM; `ap_up_retry` with a client attached; `sdiob`.
  - `0.22.6-t83` also started the Zero 2 W from `rc.conf` after one reboot (d24).
  - `0.22.5-t82`: ran on the Pi 4 (b18, first join), the Zero 2 W (d23) and, under 15.0, the Pi 5 (e14).
  - `0.22.4-t81`: ran on the Pi 4 and the Zero 2 W (b17, d22) and, under 15.0, the Pi 5 (e13).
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
| d13 | Z 15.1 | `0.21.19-t72` | access point with the Pi 5 as client: open, WPA2, TKIP only, mixed, WEP, stop and start, unload |
| d14 | Z 15.1 | `0.21.20-t73` | access point retest: station removal, leave, mixed, hidden SSID, vap destroy and create, roles swapped |
| d15 | Z 15.1 | `0.21.21-t74` | `unload_reset` with `keep_power=1`, bus clock, firmware counters, card interrupt, monitor probe |
| d16 | Z 15.1 | `0.21.22-t75` | `hostapd` starts, kicks, `ap_hide_live`, `fw_get=counters/x` |
| d17 | Z 15.1 | scan fix on the `0.21.22-t75` sources | access point with TKIP only, WEP-40 open, mixed TKIP |
| d18 | Z 15.1 | `0.22.0-t76` | monitor: [boards.md](boards.md#zero-2-w-monitor-interface-0229-t86) (default refusal, mode 1, channels, cycles, mode 3, CPU) |
| d19 | Z 15.1 | build that reports `0.22.0-t76` | monitor: [boards.md](boards.md#zero-2-w-monitor-interface-0229-t86) (signal in dBm, FCS check of the captures) |
| d20 | Z 15.1 | `0.22.1-t77` | [boards.md](boards.md#zero-2-w-as-access-point-pi-5-as-station-0224-t81): start gate, WPA2 join and kicks, mixed TKIP, WEP, key tests, `ap_hide_live` 0; 2.4 GHz |
| d21 | Z 15.1 | `0.22.2-t78` | the same pair: first WPA2 join, TKIP then WEP, WEP-104 shared key, AP join lines; monitor without FCS ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)) |
| d22 | Z 15.1 | `0.22.3-t79`, `0.22.4-t81` | [boards.md](boards.md#zero-2-w-as-access-point-pi-5-as-station-0224-t81): country claim, `ap_up_retry` 0 and 1, first WPA2 join with the Pi 5 as station; monitor first channel and `tcpdump -y` ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)) |
| d23 | Z 15.1 | `0.22.5-t82` | access point, `ap_up_retry` as the default: `hostapd` starts and restarts 10 of 10 ([boards.md](boards.md#zero-2-w-as-access-point-start-retry-0225-t82)); station on the home network, ping 20 of 20 |
| d24 | Z 15.1 | `0.22.6-t83` | boot module built on the board from the tagged sources (0 errors, 0 warnings); one reboot, joined the WPA2 network from `rc.conf` on channel 11, ping to the gateway 20 of 20, no module error lines ([boards.md](boards.md#zero-2-w-release-build-and-start-at-boot-0226-t83)) |
| b19 | P4 15.1 | `0.22.8-t85` (`mmcbr`) | [boards.md](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85): first load with the card interrupt default, 20 reload cycles with the defaults and with `card_intr=0`, 20 cycles under the SD card writer, error recovery by injection (all classes, `recover` 0 and 1, restart limit, `stop_after=ram`, unload during the restart, range checks), `ctl_timeout_ms` 1, the real trap with a 4-byte and a 32-byte write, `fc_stall_ms` 5 under TCP |
| b20 | P4 15.1 | `0.22.9-t86`, `0.22.10-t87`, `0.22.11-t88` (`mmcbr`) | first join after a load, 20 loads per block on channel 11, channel 36 and unrestricted, and a capture of 28 first joins from the Zero 2 W as monitor ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)); `glom_rx` 1 and 0 under TCP, 12 transfers, 10 reload cycles with the network, TCP firmware counters, the 4-byte write to `mgmt_frame`, debug-on load ([boards.md](boards.md#pi-4-aggregated-receive-reload-and-tcp-counters-02211-t88)) |
| d25 | Z 15.1 | `0.22.8-t85` | error recovery by injection (all classes, `recover` 0 and 1, restart limit, `stop_after=ram`, unload during the restart, range checks), first load with the board defaults, 20 reload cycles; 20 reload cycles each with the defaults, `card_intr=1`, `f2_block=1` and `bus_hs=1`, TCP with `nc` and `dd`; unload with `wlan0` up ([boards.md](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)) |
| d26 | Z 15.1 | `0.22.9-t86` | first join straight after the load (20 loads) and after two scans (10 loads) ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)) |
| d27 | Z 15.1 | `0.22.9-t86`, `0.22.10-t87` | `card_intr=1`, `f2_block=1` and `bus_hs=1` together, 20 loads, TCP ([boards.md](boards.md#zero-2-w-board-defaults-together-0229-t86)); monitor run on channel 11 ([boards.md](boards.md#zero-2-w-monitor-interface-0229-t86)); the Zero 2 W as monitor in the capture of the Pi 4's first joins; debug-on load, 3 loads each of `0.22.9-t86` and `0.22.10-t87` ([boards.md](boards.md#all-boards-debug-on-load-time-02210-t87)); 10 reload cycles on `0.22.10-t87`, first join at the first attempt 10 of 10 |
| b21 | P4 15.1 | `0.22.11-t88` (`mmcbr`), and an experimental build on its sources | [boards.md](boards.md#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88): unload against concurrent reads (60 unloads), `mgmt_frame` by length and interface state, monitor `channel 6 up` in 20 loads, 30 loads on channel 11 for the stall count, `btc_mode` read and written; a second capture of 40 first joins with a second join from the driver in half of them ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)) |
| d28 | Z 15.1 | `0.22.9-t86` (monitor), `0.22.6-t83` (access point) | the Zero 2 W as monitor in the second capture of the Pi 4's first joins; as access point for e17: `hostapd` with WPA2 and without WMM, `ap_hide_live` 1 and 0 ([boards.md](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)) |
| e18 | P5 15.1 | `0.22.11-t88` | module built on the board against the 15.1 sources (0 warnings); 3 boots from `rc.conf` (two restarts and one cold start): board profile `raspberrypi,5-model-b`, firmware start, WPA2-PSK join and DHCP at each; 3 pings to the gateway answered after the cold start; one of 2 `shutdown -r` did not come back until power was cut (normal shutdown in the log, no following boot, seen on 15.0 too: a board or firmware restart fault, not a module result) |
| b22 | P4 15.1 | `0.22.13-t90` (`mmcbr`) | [boards.md](boards.md#pi-4-teardown-join-scans-and-tcp-02213-t90): 20 reload cycles with the network, 30 first joins at delays of 2, 8 and 30 s, teardown race R, W and S (20 loads each), `btc_mode` in 3 loads, TCP towards the board on channel 36 in 3 runs |
| d29 | Z 15.1 | `0.22.13-t90` | [boards.md](boards.md#zero-2-w-teardown-and-reload-02213-t90): 20 reload cycles with the network and a scan, teardown race R, W and S, `btc_mode` in 3 loads |
| e19 | P5 15.1 | `0.22.13-t90` (`mmcbr`) | [boards.md](boards.md#pi-5-teardown-and-join-scans-02213-t90): dump device set, 20 reload cycles with the network, 30 first joins at delays of 2, 8 and 30 s, teardown race R, W and S, `btc_mode` in 3 loads |

## Evidence by feature

Newest runs per feature, by key. Runs below `0.22` are named without results.

- **Module load, firmware start, reload:** P4 15.1 b1, b7, b22; Z 15.1 d1, d5, d29; P5 15.1 e18, e19.
- **Boot from `rc.conf`:** b1, b7, d1, d5, d24, e18.
- **Released binary:** no run of the release file at this version on 15.1. b1 and d1 ran an earlier file.
- **Card-install script:** host tests only (`tests/test_card.sh`, `test_card_install.sh`, the Windows script on folders). Never run on a card or a board ([install-card.md](install-card.md)).
- **Scan, 2.4 GHz, WPA2-PSK, DHCP, 5 GHz, traffic, country:** b1, b7; d1, d5. On the Pi 5, e18 covers the WPA2-PSK join and DHCP (3 of 3 boots) and 3 pings after the cold start; the other rows have no run on 15.1.
- **`irq_fix`, `card_guard`, `irq_fix=0` start:** b1, b2; d1, d5; d8.
- **`fw_get`:** b10, d9, d16, b21.
- **Stall guard, poll pacing:** b10, b11 (Pi 4 only); b21 (30 loads on channel 11, no stall).
- **Aggregated receive, bus sleep, ND offload:** b10 on the Pi 4; d12 on the Zero 2 W. **Aggregated receive on `0.22.11-t88`:** b20 (Pi 4).
- **Block mode, card interrupt, board report:** b8, d8, d15; b19, d25 (the settings on `0.22.8-t85`).
- **High-speed bus:** b6, b8 (Pi 4); d7, d15, d25 (Zero 2 W).
- **Chip state, unload reset:** b9, d15; b21 (`chip_state` read during unloads).
- **Monitor probe:** d15 (Zero 2 W only). **Monitor interface:** d18, d19, d21, d22, d27 (Zero 2 W); b14, b15, b16, b21 (Pi 4).
- **Country claim, channel table, `ap_up_retry`:** b16, b17 (Pi 4); d22, d23 (Zero 2 W).
- **Request element check, `join_ie_rejoin`:** b17, d22 with a matching element; the rejoin itself ran with the Pi 5 as station under 15.0 (legacy section). **First join and `join_wait_ms`:** b18 (Pi 4). **First join after a load, with a capture:** b20, b21 (Pi 4), d26, d27, d28 (Zero 2 W).
- **Self-test:** b7, d5.
- **Destroy while ioctls run, `btc_mode` steps:** b22, d29, e19. **No scan during a join, first join at a fixed delay:** b22 and e19 (Pi 4 and Pi 5). **TCP rate script and drop classes:** b22 (Pi 4).
- **Error recovery:** b19 (Pi 4), d25 (Zero 2 W). **Board defaults:** b19 (the card interrupt default, 20 loads against `card_intr=0`), d25 (four settings, TCP), d27 (three together).
- **Access point:** d13, d14, d16, d17, d20 on the Zero 2 W with the client side in the legacy section (Pi 5 under 15.0); the Pi 4 as access point (b13, b16): the BSS started and stopped, no client joined; d21 for the later joins. [hostap-test-plan.md](hostap-test-plan.md) sections 9 and 10.
- **`ap_hide_live`, no open BSS after `hostapd` stops:** d16, b12, b13, d20, b16; d28 (`ap_hide_live` 1 and 0 with the Pi 5 under 15.0 as client).
- **Pi 5 on 15.1:** e18 (boot from `rc.conf`, board profile, firmware start, WPA2-PSK join, DHCP, 3 pings) and e19 (reload, delayed first joins, the teardown race, `btc_mode`). Every other cell of the column is `·`, ◐ or n/a.
- **Never run (`·`):** 40 and 80 MHz and DFS channels as an access point, the second interface ([hostap-wide-dfs.md](hostap-wide-dfs.md), [hostap-dfs.md](hostap-dfs.md), [multi-vap.md](multi-vap.md)); WEP and TKIP join as a station on the Pi 4 and the Zero 2 W; scan of TKIP-only, WEP and mixed-TKIP networks and an open-network join on all three boards under 15.1; any client of the Pi 4 as access point; the card-install script; `pi5_wl_on`; `join_seq_burst`; a real trap on the Zero 2 W, the real `bus`, `frames` and `stall` faults.

## What the table shows

The two tables hold 72 feature rows and 3 configurations: 216 cells. The six rows without code (five known limits and one not implemented) are not counted.

| Result | Cells |
| --- | --- |
| ✓ run and passed | 70 |
| ◐ partly run | 40 |
| ✗ run and failed | 0 |
| · code in the module, never run there | 94 |
| n/a | 12 |

Per configuration, ✓ / ◐ / ✗ / ·: P4 15.1 29 / 20 / 0 / 20; Z 15.1 32 / 18 / 0 / 15; P5 15.1 9 / 2 / 0 / 59. The n/a cells per configuration: 3, 7 and 2.

110 cells have a run behind them. Of the 72 rows, 13 have no ✓ or ◐ in any column. The Pi 5 column has the boot, the WPA2-PSK join, DHCP, three pings, the reload, the delayed first joins, the teardown race and `btc_mode`; everything else on it is still to run. Counted from the tables by script.

## FreeBSD 15.0 (legacy)

FreeBSD 15.0 is no longer a test target. The following worked on it when it was. The Pi 4 and the Zero 2 W ran the station features on 15.0 with earlier module versions before they moved to 15.1; the [CHANGELOG](../CHANGELOG.md) holds those records, and this page does not repeat them.

Both columns are the Pi 5 Model B, arm64, FreeBSD 15.0-RELEASE.

| Column | Kernel |
| --- | --- |
| P5 15.0 | GENERIC, started through UEFI firmware |
| P5 MMC | `GENERIC-MMCCAM` built on the board, plus `patches/test-kernel-mountroot-noask.diff`, `sdiob` bus layer |

The marks are the ones of the legend. A row appears only when at least one of the two columns has a result. The 64 rows hold 128 cells; counted from the tables by script, ✓ / ◐ / ✗ / · / n/a / —: P5 15.0 26 / 13 / 0 / 21 / 4 / 0; P5 MMC 1 / 3 / 1 / 54 / 4 / 1. 44 cells have a run behind them.

| Feature | P5 15.0 | P5 MMC |
| --- | --- | --- |
| **Bring-up** | | |
| Module load, card and chip ID read | ✓ | ✓ |
| Firmware start | ✓ | ✗ |
| Reload without restart | ✓ | ◐ |
| Boot from `rc.conf` | ✓ | · |
| Released binary from `release/` | ✓ | n/a |
| **Station** | | |
| Scan | ✓ | · |
| Scan lists TKIP-only, WEP and mixed-TKIP networks | ✓ | · |
| Association at 2.4 GHz | ✓ | · |
| Association at 5 GHz | ✓ | · |
| WPA2-PSK | ✓ | · |
| WPA-PSK (TKIP) | ◐ | · |
| WEP | ◐ | · |
| Open network | ✓ | · |
| DHCP | ✓ | · |
| Traffic: ping flood and TCP | ✓ | · |
| Regulatory country | ✓ | · |
| Firmware country claimed at attach (`country_claim`) | ✓ | · |
| Request element check (`join_ie_differs`) | ✓ | · |
| Rejoin on a differing element (`join_ie_rejoin`) | ◐ | · |
| 802.11w (`mfp=1`) | ◐ | · |
| Power save (`pm`) | ◐ | · |
| **Diagnostics** | | |
| `fw_get` probes | ✓ | · |
| Counters and stage under `sysctl hw.cywfm` | ✓ | ◐ |
| Board report (`board-report.sh`) | ✓ | · |
| Self-test (`self-test.sh`) | ✓ | · |
| Chip state and unload reset (`chip_state`, `unload_reset`) | ◐ | · |
| Monitor interface (`hw.cywfm.monitor`) | ◐ | · |
| **Access point** | | |
| `hostap`, open | ◐ | · |
| **Bus and power** | | |
| Start with `irq_fix=0` | ✓ | n/a |
| `card_guard=1` | ✓ | · |
| High-speed bus (`bus_hs`) | ◐ | · |
| Aggregated receive (`glom_rx`) | ✓ | · |
| CMD53 in block mode on function 2 (`f2_block`) | ✓ | · |
| Board defaults (`card_intr` on the Pi 4 from the profile; `f2_block`, `bus_hs` and the other boards off) | ◐ | · |
| Bus sleep (`bus_sleep`) | ✓ | · |
| Error recovery (`recover`, `fault`, `fault_inject`) | ◐ | · |
| `sdiob` bus layer stages | n/a | ◐ |
| **Firmware offloads** | | |
| ARP offload | ✓ | · |
| Packet filter | ◐ | · |
| Keep-alive | ◐ | · |

### Notes on the legacy cells

- P5 15.0 monitor interface ◐ (e17, `0.22.11-t88`; e13, `0.22.3-t79`): the 64-byte header format; 800 of 800 requested frames on channel 11 and on channel 36, ACK and CTS 14 bytes, the radiotap FCS flag and a right CRC on all 1600, signal on all; a station join after the destroy, ping 10 of 10 (e17). The first channel set after create lands on the requested channel, 10 of 10 (e13). Partial because a station beside the interface, mode 3, repeated create and destroy and the monitor probe were not run.
- P5 15.0 country and station (e13, `0.22.3-t79`, `0.22.4-t81`): `country_claim` 2, `create` without a country wrote the channel table 0 times; station joins with and without `country GB`, ping 20 of 20. The rejoin ◐ (e14, `0.22.5-t82`): against the Zero 2 W's access point without WMM it rejoined once in 10 of 10 loads of the first series; 5 connected in 4 s and 5 in 11 to 28 s, against 16 s with the switch at 0 (3 loads). A second series of 26 loads, one tunable changed per group, did not separate the settings; `leave_disassoc` 0 was worse. Every timed-out authentication ended 764 to 767 ms after the join; the cause is not known. With a matching element on the home network (2 loads, `0.22.4-t81`) 0 rejoins. WPA-TKIP, WEP and open joins to the Zero 2 W's access point: no rejoin.
- P5 15.0 station, `join_ie_rejoin` 1 (e14, `0.22.5-t82`, `0.22.6-t83`) ◐: on `0.22.6-t83` 8 of 10 loads without a timeout against 3 of 10 on `0.22.5-t82`, the rejoin's join timed out in 2 of 10 against 7 of 10, the rejoin fired once in 20 of 20, the access point removed the station 0 times in 23 runs; `join_wait_ms` 1000 on `0.22.5-t82` over 20 loads each: 14 of 20 loads without a timeout against 7 of 20 ([boards.md](boards.md#pi-5-as-station-first-join-and-rejoin-0226-t83)). Partial because 10 loads do not prove the difference alone (Fisher 0.07), and the rejoin ran against `hostapd` on the Zero 2 W only.
- P5 15.0 station against the Zero 2 W's access point (e11 `0.22.1-t77`, e12 `0.22.2-t78`, e13 `0.22.4-t81`):
  - Scans of the Pi 5 from a fresh vap listed the SSID 10 of 10 with the BSS up and 0 of 4 inside the stop windows (e11).
  - The first WPA2 join after each load of the station's module was refused once and joined on the retry, 15 of 15 loads over four runs (d21, d22, e12, e13), 15 to 21 s to connected: the first request carries RSN capabilities 0x000c, wpa_supplicant's element and the retry 0x0000. With `wmm_enabled=1` in `hostapd` the first attempt joined.
  - Station TKIP and WEP stay ◐: a TKIP join then a WEP join in the same loaded module worked, the WEP request 24 bytes shorter with no WPA element (e12); no TCP.
  - `ap_hide_live` client side (e17): see the Z 15.1 access point note in the main part.
- P5 15.0 error recovery ◐ and board defaults ◐ (e15, `0.22.8-t85`; [Pi 5](boards.md#pi-5-error-recovery-and-board-defaults-0228-t85)); 0 panics, hangs and board restarts:
  - Pi 5, full series: `recover` 0 25 of 25 `down`; `recover` 1 25 of 25, `bus` and `frames` 10 of 10 `down` ("chip not power-cycled"), `trap`, `silent` and `stall` 15 of 15 restarted with a scan after; restart limit 3 of 3; partial restart 10 of 10; unload 0.1 to 0.9 s after the injection 20 of 20; `ctl_timeout_ms` 1 with 20 `fw_get=ver`, `ctl_timeouts` 0 to 20, `fault` `none`; range checks 3 of 3; first load, ping 20 of 20; reloads with the network 10 of 10. Board defaults: 20 reload cycles each with `f2_block=1` (block mode, `f2_block_max` 64) and `bus_hs=1` (50 MHz, `bus_hs_fallbacks` 0), 40 of 40, `rx_errors`, `ctl_timeouts` and `flow_stops` 0; no control run and no TCP rate.
  - Partial because the real `bus`, `frames` and `stall` faults and a real trap did not run.
- P5 15.0 first join after a load, aggregated receive and debug-on load (e16, `0.22.9-t86` to `0.22.11-t88`; [first join](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)); 0 panics, hangs and board restarts:
  - First join, measured: the Pi 5 straight after `wlan0` 6 of 20, after two scans 13 of 20, 2.4 GHz only 5 of 10, channel 36 only 3 of 10. Not captured: 5 GHz.
  - Aggregated receive `glom_rx` 1, measured on `0.22.11-t88`: 0 for `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` in 3 of 3 loads (9 transfers).
  - Debug-on load, measured: `kldload` 103.2 s to 4.3 s.
- P5 15.0 on `0.22.11-t88` (e17; [Pi 5](boards.md#pi-5-control-run-tcp-at-5-ghz-monitor-and-devctl-02211-t88), [the pair](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)); 0 panics, hangs and board restarts:
  - Pi 5 board defaults ◐ and `bus_hs` ◐ (e17): no tunable set, 20 of 20 reload cycles with 0 errors, the first join at the first attempt in 3 of 20, channel 36 in 14 of 20. TCP on channel 36, medians towards the board: 46.88 (control), 50.44 (`f2_block=1`), 72.21 (`bus_hs=1`) and 81.98 Mbit/s (both); from the board 45 to 48 for all four. Download 147 to 150 ms with `bus_hs=1` against 216. Transmit step 0: -2 to -3%, the gate is not met. Partial because `bus_hs=1` has 11 loads on this module and not 20, nothing separates at 2.4 GHz, and no default changed.
  - Pi 5 error recovery, `devctl` (e17): `devd` saw the events of 2 of 2 injected faults, `RESTARTED` with `class=trap` and `DOWN` with `class=bus`.
  - P5 15.0 rejoin ◐ (e17 against d28): 30 loads, 30 of 30 connected, a median of 4.9 s with `join_ie_rejoin` 1 against 15.55 s with 0, 19 of 20 against 0 of 10 loads within 8 s. Partial because it ran against `hostapd` on the Zero 2 W only.
  - Open, seen in e17: the Pi 5 stopped transmitting 70 to 90 s after an association to the Zero 2 W's access point in 3 of 3 long pings, with no `hidessid` in one of them. Which board causes it is not located, and no cell is changed by it.
- Code that did not run on the Pi 5 under 15.0: the module of the 15.0 archive was built on the board, 0 errors, 0 warnings, and not loaded. The `sdiob` layer of the same tree was compiled on the Pi 5 against 15.0 `GENERIC-MMCCAM`, 0 warnings, and not loaded; so was its start thread on `kldload`. The Pi 5 power line option `pi5_wl_on` (`mmcbr`) was compiled on the Pi 5 against 15.0 GENERIC, 0 warnings, and not loaded. `patches/bcm2835_sdhci-shared-irq.diff` compiles against the 15.0 headers (compiled only; no kernel with it was booted).

### Legacy run key

| Id | Configuration | Module version | What ran |
| --- | --- | --- | --- |
| e1 | P5 15.0 | `0.17.1-t30` | first run: start, scan, WPA2, DHCP |
| e2 | P5 15.0 | `0.17.2-t31` | reloads, `rc.conf` boot, 5 GHz, TCP |
| e3 | P5 15.0 | `0.17.4-t45`, `0.20.1-t45`, `0.21.2-t45` | in-place reloads, `chip_state`, `unload_reset` 1 and 2 |
| e4 | P5 15.0 | `0.21.13-t29i` | regression, self-test, `irq_fix=0`, `card_guard=1`, `fw_get`, `bus_hs`, `glom_rx`, `f2_block`, `card_intr`, released binary |
| e5 | P5 15.0 | `0.21.15-t68` | `pm`, offloads, bus sleep, `mfp=1` |
| e6 | P5 15.0 | `0.21.18-t71` | board report and self-test without a device tree, `card_intr` message, ND offload, `glom_rx` |
| e7 | P5 15.0 | `0.21.19-t72` | client side of d13 |
| e8 | P5 15.0 | `0.21.20-t73` (and `0.20.1-t45`) | client side of d14; the Pi 5 as access point |
| e10 | P5 15.0 | scan fix on the `0.21.22-t75` sources | observer: TKIP, WEP and mixed networks listed, joins to TKIP and WEP-40 |
| e11 | P5 15.0 | `0.22.1-t77` | station side of d20: scans from a fresh vap, WPA2 joins, mixed TKIP, WEP joins, key test pings |
| e12 | P5 15.0 | `0.22.2-t78` | station side of d21; monitor interface, first run ([boards.md](boards.md#raspberry-pi-5)) |
| e13 | P5 15.0 | `0.22.3-t79`, `0.22.4-t81` | station side of d22: country claim, first WPA2 join and `join_ie_rejoin` 1; monitor first channel ([boards.md](boards.md#raspberry-pi-5)) |
| e14 | P5 15.0 | `0.22.5-t82`, `0.22.6-t83` | station side of d23: first WPA2 join with `join_ie_rejoin` 1, tunables, `join_wait_ms` 1000 over 20 loads, `0.22.6-t83` against `0.22.5-t82` over 10 loads each ([boards.md](boards.md#pi-5-as-station-first-join-and-rejoin-0226-t83)) |
| e15 | P5 15.0 | `0.22.8-t85` | full series: first load with the board defaults, 10 reload cycles, range checks, injected faults with `recover` 0 and 1 (5 loads per class), restart limit, partial restart, unload during the restart, `ctl_timeout_ms` 1; 20 reload cycles each with `f2_block=1` and `bus_hs=1` ([boards.md](boards.md#pi-5-error-recovery-and-board-defaults-0228-t85)) |
| e16 | P5 15.0 | `0.22.9-t86`, `0.22.10-t87`, `0.22.11-t88` | first join after a load, 60 loads ([boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87)); `glom_rx` 1 and 0 under TCP, 3 loads, 10 reload cycles with the network ([boards.md](boards.md#pi-5-aggregated-receive-and-reload-02211-t88)); debug-on load, 2 loads each ([boards.md](boards.md#all-boards-debug-on-load-time-02210-t87)) |
| e17 | P5 15.0 | `0.22.11-t88` | [boards.md](boards.md#pi-5-control-run-tcp-at-5-ghz-monitor-and-devctl-02211-t88): 20 reload cycles with nothing set, TCP on channel 36 for four settings, transmit step 0, monitor on channel 11 and 36, devctl by injection; as station against d28: `join_ie_rejoin` 1 and 0 over 30 loads, `ap_hide_live`, a hidden BSS on the air, long pings ([boards.md](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)) |
| g1 | P5 MMC | `0.17.5-t29b` | `sdiob` on an MMCCAM kernel, to the chip ID |
| g2 | P5 MMC | `0.20.0-t54` | `sdiob` stage by stage |

### Legacy evidence by feature

- **Module load, firmware start, reload:** P5 15.0 e1, e2, e3; P5 MMC g1 (load and chip ID only), g2.
- **Boot from `rc.conf`:** e2.
- **Released binary:** the file was the Pi 5's boot module, `0.22.11-t88` (SHA-256 compared with the board's `/boot/modules`). e4 ran an earlier file.
- **Scan, 2.4 GHz, WPA2-PSK, DHCP, 5 GHz, traffic, country:** e1, e2.
- **`irq_fix=0` start, `card_guard`:** e4. **`fw_get`:** e5. **Self-test:** e6.
- **Aggregated receive, bus sleep, ND offload:** e5, e6. **Aggregated receive on `0.22.11-t88`:** e16.
- **Block mode, board report:** e4, e6.
- **High-speed bus:** e4, e15, e17 (e17 with TCP at 5 GHz).
- **Chip state, unload reset:** e3.
- **Monitor interface:** e13, e17.
- **Country claim:** e13 (country only).
- **Request element check, `join_ie_rejoin`:** e13, e14 against the Zero 2 W (d22, d23); e13 with a matching element. **First join and `join_wait_ms`:** e14. **First join after a load:** e16. **`join_ie_rejoin` on the current module:** e17 against d28.
- **Error recovery:** e15. **Board defaults:** e15 (`f2_block` and `bus_hs`, 20 loads each, no control), e17 (the Pi 5 control and TCP on channel 36). **`devctl` notifications:** e17.
- **Access point, station side:** e7, e8, e10, e11 against the Zero 2 W (d13, d14, d16, d17, d20); the Pi 5 as access point (open) e8; e12 for the later joins.
- **Scan of TKIP-only, WEP and mixed-TKIP networks, station TKIP and WEP, open network:** e10, e7, e11, e12.
- **`ap_hide_live`, client side:** e17 with d28.
