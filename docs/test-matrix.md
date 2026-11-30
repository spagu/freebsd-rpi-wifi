# Test matrix

Every feature of `cywfm` against every board, FreeBSD version and kernel it has been booted with. The tree is module version `0.22.2-t78` (README badge): compiled for `mmcbr` and `sdiob` on the Pi 4 and loaded on no board from this commit. Every cell is from an earlier version, named in the run key.

The newest runs:

- mon3 and mon4, the monitor interface on the Pi 4 (b14, b15): mon3 `0.22.1-t77`, mon4 commit 419733a, whose monitor code for the CYW43455 is that of `0.22.2-t78`.
- ap6, the Zero 2 W as access point and the Pi 5 as station, `0.22.1-t77` (d20, e11).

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

Seven combinations have been booted with the module. All FreeBSD versions are RELEASE, arm64.

| Column | Board | FreeBSD | Kernel |
| --- | --- | --- | --- |
| P4 15.0 | Pi 4 Model B | 15.0 (p13) | GENERIC |
| P4 15.1 | Pi 4 Model B | 15.1 (p7) | GENERIC |
| Z 15.0 | Pi Zero 2 W | 15.0 (p13) | GENERIC |
| Z 15.1 | Pi Zero 2 W | 15.1 (p7) | GENERIC |
| P5 15.0 | Pi 5 Model B | 15.0 | GENERIC, started through UEFI firmware |
| P5 15.1 | Pi 5 Model B | 15.1 | GENERIC: never booted with the module |
| P5 MMC | Pi 5 Model B | 15.0 | `GENERIC-MMCCAM` built on the board, plus `patches/test-kernel-mountroot-noask.diff`, `sdiob` bus layer |

No column for a patched kernel on the Pi 4. `patches/bcm2835_sdhci-shared-irq.diff` compiles against the 15.0 headers; a kernel built with it was never booted. One `GENERIC` + `INVARIANTS` kernel was booted once on the Pi 4 with the stand-alone reproducer, without `cywfm` ([freebsd-bug-shared-irq.md](freebsd-bug-shared-irq.md)). Every cell of such a column would be `·`.

## Station, bring-up and diagnostics

| Feature | P4 15.0 | P4 15.1 | Z 15.0 | Z 15.1 | P5 15.0 | P5 15.1 | P5 MMC |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **Bring-up** | | | | | | | |
| Module load, card and chip ID read | ✓ | ✓ | ✓ | ✓ | ✓ | · | ✓ |
| Firmware start | ✓ | ✓ | ✓ | ✓ | ✓ | · | ✗ |
| Reload without restart | ✓ | ✓ | ✓ | ✓ | ✓ | · | ◐ |
| Boot from `rc.conf` | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| Card-install script (`prepare-card`, `card-install.sh`) | · | · | · | · | · | · | · |
| Released binary from `release/` | · | ✓ | ✓ | ✓ | ✗ | · | n/a |
| **Station** | | | | | | | |
| Scan | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| Scan lists TKIP-only, WEP and mixed-TKIP networks | · | · | · | · | ✓ | · | · |
| Association at 2.4 GHz | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| Association at 5 GHz | ✓ | ✓ | n/a | n/a | ✓ | · | · |
| WPA2-PSK | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| WPA-PSK (TKIP) | · | · | · | · | ◐ | · | · |
| WEP | · | · | · | ◐ | ◐ | · | · |
| Open network | · | · | · | · | ✓ | · | · |
| DHCP | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| Traffic: ping flood and TCP | ◐ | ✓ | ✓ | ✓ | ✓ | · | · |
| Reassociation after an access point restart | ✓ | · | ✓ | · | · | · | · |
| Regulatory country | ✓ | ✓ | ✓ | ✓ | ✓ | · | · |
| 802.11w (`mfp=1`) | · | ◐ | · | ◐ | ◐ | · | · |
| Power save (`pm`) | · | ◐ | · | ◐ | ◐ | · | · |
| **Diagnostics** | | | | | | | |
| `fw_get` probes | ✓ | ✓ | · | ✓ | ✓ | · | · |
| Counters and stage under `sysctl hw.cywfm` | ✓ | ✓ | ✓ | ✓ | ✓ | · | ◐ |
| Board report (`board-report.sh`) | · | ✓ | · | ✓ | ✓ | · | · |
| Self-test (`self-test.sh`) | · | ◐ | · | ✓ | ✓ | · | · |
| Chip state and unload reset (`chip_state`, `unload_reset`) | · | ◐ | · | ◐ | ◐ | · | · |
| Monitor probe (`mon_probe`, `mon_set`) | · | · | · | ✓ | · | · | · |
| Monitor interface (`hw.cywfm.monitor`) | · | ◐ | · | ◐ | · | · | · |
| Pi 5 `WL_ON` from the module (`pi5_wl_on`) | n/a | n/a | n/a | n/a | · | · | n/a |

## Access point, bus and power, offloads

| Feature | P4 15.0 | P4 15.1 | Z 15.0 | Z 15.1 | P5 15.0 | P5 15.1 | P5 MMC |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **Access point** | | | | | | | |
| `hostap`, open | · | ◐ | · | ◐ | ◐ | · | · |
| `hostap`, WPA2-PSK (`hostapd`) | · | ◐ | · | ◐ | · | · | · |
| `hostap`, static WEP | · | · | · | ◐ | · | · | · |
| `hostap`, WPA/WPA2 mixed, CCMP in both elements | · | ◐ | · | ✓ | · | · | · |
| `hostap`, WPA-PSK (TKIP) only, and mixed with TKIP in both elements | · | · | · | ◐ | · | · | · |
| `hostap`, hidden SSID (`hidessid`): client returns after a kick and a vap re-create | · | · | · | ✓ | · | · | · |
| `hostap`, hidden SSID on a running BSS without a restart (`ap_hide_live`) | · | ◐ | · | ◐ | · | · | · |
| `hostap`, no open BSS after `hostapd` stops | · | ✓ | · | ✓ | · | · | · |
| 40 and 80 MHz (`ap_wide`) | · | · | n/a | n/a | · | · | · |
| DFS channels | · | · | n/a | n/a | · | · | · |
| Second interface, station and access point | · | · | · | · | · | · | · |
| `hostap`, remove a station (`ap_kicks`) | · | · | · | ✓ | · | · | · |
| `hostap`, stop and start of the access point, client returns | · | · | · | ✓ | · | · | · |
| `hostap`, vap destroy and create, client returns | · | · | · | ✓ | · | · | · |
| Unload with the access point vap up | · | · | · | ✓ | · | · | · |
| **Bus and power** | | | | | | | |
| Shared-interrupt filter (`irq_fix`) | ✓ | ✓ | n/a | n/a | n/a | n/a | n/a |
| Start with `irq_fix=0` | ✓ | ✓ | ✓ | ✓ | ✓ | · | n/a |
| `card_guard=1` | ✓ | ✓ | · | ✓ | ✓ | · | · |
| High-speed bus (`bus_hs`) | · | ✓ | · | ✓ | ◐ | · | · |
| Aggregated receive (`glom_rx`) | · | ✓ | · | ✓ | ✓ | · | · |
| CMD53 in block mode on function 2 (`f2_block`) | · | ✓ | · | ✓ | ✓ | · | · |
| Card interrupt (`card_intr`) | · | ✓ | · | ✓ | n/a | · | — |
| Bus sleep (`bus_sleep`) | · | ✓ | · | n/a | ✓ | · | · |
| Flow control stall guard (`fc_stall_ms`) | · | ✓ | · | · | · | · | · |
| Poll pacing while the firmware holds the data | · | ◐ | · | · | · | · | · |
| `sdiob` bus layer stages | n/a | n/a | n/a | n/a | n/a | n/a | ◐ |
| **Firmware offloads** | | | | | | | |
| ARP offload | · | ✓ | · | ✓ | ✓ | · | · |
| ND offload | · | n/a | · | ✓ | n/a | · | · |
| Packet filter | · | ◐ | · | ◐ | ◐ | · | · |
| Keep-alive | · | ◐ | · | ◐ | ◐ | · | · |

## Not implemented and known limits

There is no code; the cell would be `—` in every column. The grouping is the one of the [README](../README.md#known-limits): a known limit has its cause outside the module, "not implemented" only lacks the code.

| Feature | Group | Reason | Doc |
| --- | --- | --- | --- |
| WPA3-SAE | known limit: FreeBSD | base `wpa_supplicant` has no SAE in its BSD back end; neither firmware has SAE inside | [net80211-design.md](net80211-design.md) section 9 |
| Monitor mode (firmware variables) | known limit: firmware | firmware answers "unsupported" to `monitor` and `rtap`; the Zero 2 W's firmware accepted the monitor command and frames reached a probe (run d15). The interface behind `hw.cywfm.monitor` is the matrix row "Monitor interface" above: ◐ on the Zero 2 W (runs zm1 and zm2) and on the Pi 4 (runs mon3 and mon4), never run on the Pi 5 | [monitor-mode.md](monitor-mode.md) |
| P2P (Wi-Fi Direct) | known limit: FreeBSD | net80211 and `wpa_supplicant` of 15.1 have no interface for it | [p2p.md](p2p.md) |
| Scheduled scan, wake on wireless | known limit: FreeBSD | no request in FreeBSD 15.1; the boards cannot suspend | [fw-offloads.md](fw-offloads.md) |
| Aggregated transmit | not implemented | looked into, not written: the computed gain is small, two measurements come first; the block-mode step is the `f2_block` row above | [glom.md](glom.md) section 4 |
| Card interrupt under MMCCAM | known limit: FreeBSD | `sys/dev/sdio` has no interrupt method (15.0, 15.1, `main`) | [card-interrupt.md](card-interrupt.md), [freebsd-gap-sdio-card-interrupt.md](freebsd-gap-sdio-card-interrupt.md) |

## Notes on partial and failed cells

Cells whose newest run is below `0.22` carry no note: the records of those runs are in the git history, and the facts that still hold for the hardware, the firmware and FreeBSD are in [boards.md](boards.md). Notes below cover runs of `0.22.0` and later.

- Z 15.1 monitor interface ◐ (runs zm1 and zm2, `hw.cywfm.monitor`): zm1 ran `0.22.0-t76` (commit eae88ca), zm2 commit 6d3a834, which reports `0.22.0-t76` and whose monitor code is that of `0.22.1-t77`. No station during the monitor phases.
  - Measured, zm1: with the tunable at 0 `wlanmode monitor` is refused 1 of 1 and the station joins, ping 20 of 20.
  - zm1, mode 1: 30 s on channel 6 delivered 46 frames; 15 s on channel 11 gave 640 frames, 141 beacons all decoded. Over the run 923 delivered (mgmt 405, ctrl 233, data 285), every error counter and `ctl_fw_errors` 0, `beacon_odd` 0 of 198.
  - zm1, channel: it could be set while up: 6, 1 and 11 read back as chanspec 0x1006, 0x1001, 0x100b, `chan_errors` 0.
  - zm1, ending: down, destroy and unload clean, 5 of 5 create, capture, destroy cycles. The station pinged 20 of 20 after mode 1 and after mode 3. The poll thread took 0.30% of a CPU.
  - zm2, with the radiotap FCS flag and the signal in dBm: 20 s on channel 11, 981 frames, 206 beacons, no `[|802.11]` line, a signal on 981 of 981 (-100 to -39 dBm).
  - Partial because the FCS flag is wrong for part of the frames: the firmware writes the signal over the duration, so the driver puts 0 there, and a reader that verifies the FCS marks every frame whose real duration was not 0 as bad. `0.22.2-t78` passes these frames without the FCS and clears the flag (host-tested and compiled, not run on the Zero 2 W).
  - Not run: the Pi 5, a station beside the monitor interface, a second interface, 40 MHz and wider channels ([monitor-mode.md](monitor-mode.md), 8.10).
- Z 15.1 monitor FCS, analysis of the zm1 and zm2 captures (3280 frames, measured on the captures): every frame verifies its FCS with exactly one value in bytes 2 and 3, so the 43430 firmware changes only those two bytes. RTS, CTS, null data, probe responses and QoS data verify with their real duration; frames whose bytes arrived as 0 had real durations of 48 or 84 µs.
- P4 15.1 access point without a client, run ap5 (`0.22.0-t76`, `mmcbr`, 40 min): the Pi 4 as access point for the first time. No client station was on air, so no join and no traffic ran, and the open, WPA2-PSK, mixed and `ap_hide_live` cells are ◐: the BSS started and stopped as the module's log says, nothing joined it.
  - WPA2-PSK under `hostapd` with `debug` 0: first starts 5 of 5 and the repeat 5 of 5; vap cycles 14 of 15 (the failed one: a race between create and the channel table, not decided); 5 GHz channel 36 2 of 2; mixed with CCMP in both elements 2 of 2; `ap_hide_live` 1: 3 hides and 3 unhides, no BSS restart, the beacon not checked.
  - No open BSS after `hostapd` stops ✓ (Pi 4): 0 of 10 stops left an open BSS, and at each stop the log has `BSS stopped`, `BSS not started: wlan0 is not up and running (net80211 dropped its stop)` and `BSS not started: wlan0 to INIT`. The run did not show the defect itself on the Pi 4; it was seen on the Zero 2 W, where the gate ran in ap6.
  - Over the run `fc_stalls` 0, `ctl_fw_errors` 0, no SDHCI error, no panic.
  - Not run: a client of any kind, 40 and 80 MHz, DFS, a second interface.
- P4 15.1 monitor interface ◐, runs mon3 and mon4: mon3 ran `0.22.1-t77`, mon4 commit 419733a, which reports `0.22.1-t77` and holds the monitor code of `0.22.2-t78` for the CYW43455.
  - Measured, mon3: `wlanmode monitor` refused 1 of 1 with the default and the station joined on channel 11, ping 20 of 20. Frames were delivered but not decoded, because the chip's 64-byte receive status header was taken for the frame (1317 of 1317 undecoded).
  - mon3, channels: `channel 6 up` landed on channel 1 in 2 of 6 loads. Channels 36, 100, 52 and 120 were accepted at 5 GHz, frames came on 36 only, 149 was refused; `36/40` and `36/80` were accepted by `ifconfig` and the chanspec stayed 0xd024. 5 create and destroy cycles clean, mode 3 equal to mode 1, a 900 s hold with ping 900 of 900.
  - Measured, mon4: channel 11, 20 s, 1006 frames, 373 beacons decoded, FCS right on 1006 of 1006; channel 36, 15 s, 2587 frames, 138 beacons, FCS right on 2587 of 2587; no `bad-fcs`; counters clean, ping 20 of 20 on the way back.
  - Partial because `channel 6 up` read 0x1006 on 3 of 3 loads of mon4, which does not show the landing on channel 1 gone; widths wider than 20 MHz are not honoured; channels 100, 52 and 120 gave no frames; a torn radiotap channel field between the channel task and the poll thread is possible and was not seen.
  - Not run: the Pi 5, a station beside the monitor interface, a second interface. The monitor probe row stays `·` on the Pi 4.
- Z 15.1 access point and P5 15.0 station, run ap6 (d20, e11; `0.22.1-t77`, 57 min). Neither board restarted.
  - No open BSS after `hostapd` stops ✓ on the Zero 2 W: first starts 4 of 5 and 5 of 5, repeat starts 5 of 5 and 5 of 5; an open BSS after the stop 0 of 10 in both; `ap_bss_failed` 0 to 0.
  - The one missed first start never started the BSS: the radio went down 54 ms after it came up, then silence until the kit restarted `hostapd`. Cause read in the source: net80211 ignores an interface-up while the vap's queued stop to INIT has not run; a finding, not fixed.
  - Scans of the Pi 5 from a fresh vap listed the SSID 10 of 10 with the BSS up and 0 of 4 inside the stop windows.
  - WPA2 stays ◐: the AP line says WPA2; ping 17 of 20 and 7 of 20; 3 kicks 3 of 3.
  - Every first RSN join failed once (5 of 5; `hostapd`: `WPA IE from (Re)AssocReq did not match with msg 2/4`, deauthentication reason 2) and the second attempt 12 to 15 s later joined. The request's RSN capabilities are 0x000c, message 2 has 0x0000; WPA-element and WEP joins associated in 3 s (7 of 7). Read in the source: `wpa_supplicant` on FreeBSD never receives the request's elements, so no change in the driver alone; the check of `0.22.2-t78` will show whether the station firmware writes 0x000c (compiled, not run).
  - Mixed TKIP in both elements: the RSN client joined (17 of 20, 18 of 20) and the WPA client in 3 s (17 of 20, 19 of 20); the row stays ◐ (TKIP only was not rerun).
  - Static WEP stays ◐: WEP-104 with an open key joined, 18 of 20; WEP-40 with a shared key joined, 20 of 20; WEP-104 with a shared key not run. Station TKIP and WEP on the Pi 5 stay ◐ (no TCP, no sequence TKIP join then WEP join without a reload).
  - Key tests K1 to K5, K7, K8 pass as defined (K5: 223 of 250 and 199 of 215 pings in 5 min, longest lost run 5 s, 5 group keys installed, MIC errors 0).
  - `ap_hide_live` stays ◐: with the setting at 0 `hidessid` restarted the BSS (`ap_gen` 1 to 3) and the client was gone for 4 s and 3.5 s; beacon and probe response are still not told apart.
  - The AP join line was cut by another line in 14 of 14 (fixed in `0.22.2-t78`, compiled, not run).
- Code of `0.22.0` and later that did not run, by version (all compiled for `mmcbr` and `sdiob` on the Pi 4, 0 errors, 0 warnings, host tests green):
  - `0.22.0-t76`: the `rxf0ovfl` decoder did not run on a board. The monitor interface ran on the Zero 2 W (zm1, zm2) and the start gate on the Pi 4 (ap5).
  - `0.22.1-t77`: ran in mon3 (Pi 4) and ap6 (Zero 2 W and Pi 5), where the join line named the BSS security.
  - `0.22.2-t78`: loaded on no board from this commit. The monitor code for the CYW43455 ran as commit 419733a in mon4; the rest did not run, and the FCS change for the BCM43430 family did not run on the Zero 2 W.
  - Also in the `·` rows: DFS and wide channels ([hostap-wide-dfs.md](hostap-wide-dfs.md)), offloads beside an access point, the card interrupt as a wake for bus sleep.
  - The `sdiob` layer of the same tree was compiled on the Pi 5 against 15.0 `GENERIC-MMCCAM`, 0 warnings, and not loaded; so was its start thread on `kldload`. The Pi 5 power line option `pi5_wl_on` (`mmcbr`) was compiled on the Pi 5 against 15.0 GENERIC, 0 warnings, and not loaded.

## Run key

Marks with a run key below `0.22` were set by earlier runs whose records are in the git history; a rerun on a current module replaces the key. Runs of `0.22` and later link to their section in [boards.md](boards.md).

| Id | Configuration | Module version | What ran |
| --- | --- | --- | --- |
| a1 | P4 15.0 | `0.2.x` to `0.9.0-iter8` | stages, firmware, `card_guard`, `irq_fix`, reload, flood |
| a2 | P4 15.0 | `0.10.0-iter9b` | scan on both bands |
| a3 | P4 15.0 | `0.11.0-iter10a` to `0.13.0-iter11` | WPA2, DHCP, flood, rekey, 5 GHz |
| a4 | P4 15.0 | `0.13.1` to `0.14.1` | country, 5 GHz, boot from `rc.conf`, access point restart |
| a5 | P4 15.0 | `0.16.1-t36` | both bands, flood, `irq_fix=0` refusal, `card_guard=1` |
| b1 | P4 15.1 | `0.16.1-t36` | load cycles, 5 GHz, release file, TCP, boot from `rc.conf`, `irq_fix=0` |
| b2 | P4 15.1 | `0.17.0-t29` | load cycles, flood, `irq_fix=0` |
| b6 | P4 15.1 | `0.21.8-t62b` | 41.67 MHz bus clock: loads, reload cycles, TCP on both bands |
| b7 | P4 15.1 | `0.21.11-t63` | station regression: self-test, load and scan cycles, WPA2 and DHCP under the card writer, flood, `rc.conf` start, TCP |
| b8 | P4 15.1 | `0.21.13-t29i` | `glom_rx`, `f2_block`, `bus_hs` against transmit, `card_intr`, board report |
| b9 | P4 15.1 | `0.21.14-t67` | joins, `pm`, offloads, bus sleep, `card_intr`, `mfp=1`, `unload_reset` with `keep_power=1` |
| b10 | P4 15.1 | `0.21.19-t72` | stall guard, poll pacing, `glom_rx`, ND offload, `fw_get` colon names, bus sleep |
| b11 | P4 15.1 | `0.21.19-t72` (boot module) | observer scans, passive hold of 70 minutes |
| b12 | P4 15.1 | `0.21.19-t72` (boot module) | passive scans while `ap_hide_live` switched the Zero's BSS |
| b13 | P4 15.1 | `0.22.0-t76` (`mmcbr`) | run ap5: [boards.md](boards.md#pi-4-access-point-without-a-client-run-ap5-0220-t76) (open and WPA2-PSK starts, the start gate, vap cycles, 5 GHz, mixed, hidden SSID, `ap_hide_live`; no client) |
| b14 | P4 15.1 | `0.22.1-t77` (`mmcbr`) | run mon3: [boards.md](boards.md#pi-4-monitor-interface-runs-mon3-and-mon4-0221-t77) (default refusal, channels, widths, cycles, mode 3, hold) |
| b15 | P4 15.1 | commit 419733a (reports `0.22.1-t77`) | run mon4: [boards.md](boards.md#pi-4-monitor-interface-runs-mon3-and-mon4-0221-t77) (channel 11 and 36 captures decoded, counters, channel 6) |
| c1 | Z 15.0 | `0.15.0-t33` | start path, scan |
| c2 | Z 15.0 | `0.15.0-t33`, `0.15.1-t34` | WPA2, DHCP, flood, `irq_fix=0`, reloads |
| c3 | Z 15.0 | `0.16.0-t35` | boot from `rc.conf`, TCP, flood |
| c4 | Z 15.0 | `0.16.0-t35` | access point restart, long association |
| c5 | Z 15.0 | `0.16.1-t36` | TCP, boots, the `release/` file |
| d1 | Z 15.1 | `0.16.1-t36` | the 15.0 runs repeated, release file, self-test |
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
| d17 | Z 15.1 | commit 13d4bd7 on the `0.21.22-t75` sources | access point with TKIP only, WEP-40 open, mixed TKIP |
| d18 | Z 15.1 | `0.22.0-t76` (commit eae88ca) | run zm1: [boards.md](boards.md#zero-2-w-monitor-interface-runs-zm1-and-zm2-0220-t76) (default refusal, mode 1, channels, cycles, mode 3, CPU) |
| d19 | Z 15.1 | commit 6d3a834 (reports `0.22.0-t76`) | run zm2: [boards.md](boards.md#zero-2-w-monitor-interface-runs-zm1-and-zm2-0220-t76) (radiotap FCS flag and signal, FCS check of the captures) |
| d20 | Z 15.1 | `0.22.1-t77` | run ap6: [boards.md](boards.md#zero-2-w-as-access-point-pi-5-as-station-run-ap6-0221-t77) (start gate, WPA2 join and kicks, mixed TKIP, WEP, key tests, `ap_hide_live` 0; 2.4 GHz) |
| e1 | P5 15.0 | `0.17.1-t30` | first run: start, scan, WPA2, DHCP |
| e2 | P5 15.0 | `0.17.2-t31` | reloads, `rc.conf` boot, 5 GHz, TCP |
| e3 | P5 15.0 | `0.17.4-t45`, `0.20.1-t45`, `0.21.2-t45` | in-place reloads, `chip_state`, `unload_reset` 1 and 2 |
| e4 | P5 15.0 | `0.21.13-t29i` | regression, self-test, `irq_fix=0`, `card_guard=1`, `fw_get`, `bus_hs`, `glom_rx`, `f2_block`, `card_intr`, released binary |
| e5 | P5 15.0 | `0.21.15-t68` | `pm`, offloads, bus sleep, `mfp=1` |
| e6 | P5 15.0 | `0.21.18-t71` | board report and self-test without a device tree, `card_intr` message, ND offload, `glom_rx` |
| e7 | P5 15.0 | `0.21.19-t72` | client side of d13 |
| e8 | P5 15.0 | `0.21.20-t73` (and `0.20.1-t45`) | client side of d14; the Pi 5 as access point |
| e10 | P5 15.0 | commit 13d4bd7 on the `0.21.22-t75` sources | observer: TKIP, WEP and mixed networks listed, joins to TKIP and WEP-40 |
| e11 | P5 15.0 | `0.22.1-t77` | run ap6: [boards.md](boards.md#zero-2-w-as-access-point-pi-5-as-station-run-ap6-0221-t77) (station: scans from a fresh vap, WPA2 joins, mixed TKIP, WEP joins, key test pings) |
| g1 | P5 MMC | `0.17.5-t29b` | `sdiob` on an MMCCAM kernel, to the chip ID |
| g2 | P5 MMC | `0.20.0-t54` | `sdiob` stage by stage |

## Evidence by feature

Newest runs per feature, by key. Runs below `0.22` are named without results.

- **Module load, firmware start, reload:** P4 15.0 a1, a5; P4 15.1 b1, b7; Z 15.0 c1, c2; Z 15.1 d1, d5; P5 15.0 e1, e2, e3; P5 MMC g1 (load and chip ID only), g2.
- **Boot from `rc.conf`:** a4, b1, b7, c3, d1, d5, e2.
- **Released binary:** b1, c5, d1; e4 (does not start on the Pi 5).
- **Card-install script:** host tests only (`tests/test_card.sh`, `test_card_install.sh`, the Windows script on folders). Never run on a card or a board ([install-card.md](install-card.md)).
- **Scan, 2.4 GHz, WPA2-PSK, DHCP, 5 GHz, traffic, country:** a2 to a5; b1, b7; c1 to c3, c5; d1, d5; e1, e2.
- **Reassociation:** a4, c4.
- **`irq_fix`, `card_guard`, `irq_fix=0` start:** a1, a5, b1, b2; c2, d1, d5; d8; e4.
- **`fw_get`:** a1, b10, d9, d16, e5.
- **Stall guard, poll pacing:** b10, b11 (Pi 4 only).
- **Aggregated receive, bus sleep, ND offload:** b10 on the Pi 4; d12 on the Zero 2 W; e5, e6 on the Pi 5.
- **Block mode, card interrupt, board report:** b8, d8, d15, e4, e6.
- **High-speed bus:** b6, b8 (Pi 4); d7, d15 (Zero 2 W); e4 (Pi 5).
- **Chip state, unload reset:** b9, d15, e3.
- **Monitor probe:** d15 (Zero 2 W only). **Monitor interface:** d18, d19 (Zero 2 W); b14, b15 (Pi 4). Not run on the Pi 5.
- **Self-test:** b7, d5, e6.
- **Access point:** d13, d14, d16, d17, d20 on the Zero 2 W (15.1) with the client side e7, e8, e10, e11 (Pi 5, 15.0); the Pi 5 as access point (open) e8; the Pi 4 as access point (b13, ap5): the BSS started and stopped, no client joined. [hostap-test-plan.md](hostap-test-plan.md) sections 9 and 10.
- **Scan of TKIP-only, WEP and mixed-TKIP networks, station TKIP and WEP, open network:** e10, e7, e11 (Pi 5).
- **`ap_hide_live`, no open BSS after `hostapd` stops:** d16, b12, b13, d20.
- **Never run (`·`):** 40 and 80 MHz and DFS channels as an access point, the second interface ([hostap-wide-dfs.md](hostap-wide-dfs.md), [hostap-dfs.md](hostap-dfs.md), [multi-vap.md](multi-vap.md)); WEP and TKIP join as a station on the Pi 4 and the Zero 2 W; the monitor interface on the Pi 5; any client of the Pi 4 as access point; the card-install script; `pi5_wl_on`.

## What the table shows

The two tables hold 58 feature rows and 7 configurations: 406 cells. The six rows without code (five known limits and one not implemented) are not counted.

| Result | Cells |
| --- | --- |
| ✓ run and passed | 111 |
| ◐ partly run | 37 |
| ✗ run and failed | 2 |
| · code in the module, never run there | 227 |
| n/a | 28 |
| — no code | 1 |

Per configuration, ✓ / ◐ / ✗ / ·: P4 15.0 16 / 1 / 0 / 39; P4 15.1 26 / 12 / 0 / 17; Z 15.0 14 / 0 / 0 / 38; Z 15.1 31 / 12 / 0 / 8; P5 15.0 23 / 9 / 1 / 21; P5 15.1 0 / 0 / 0 / 56; P5 MMC 1 / 3 / 1 / 48. The n/a cells per configuration: 2, 3, 6, 7, 4, 2 and 4; the one `—` is on P5 MMC.

150 cells have a run behind them. Of the 58 rows, 5 have no ✓ or ◐ in any column. No run exists for the Pi 5 on 15.1. Counted from the tables by script.
