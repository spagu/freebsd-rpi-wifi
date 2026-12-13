# Boards and Wi-Fi chips

Which Raspberry Pi boards carry which Wi-Fi chip, and on which of them `cywfm` has been run. One row counts as tested only with a run on that board; everything else is open. Features and run keys are in [test-matrix.md](test-matrix.md). The driver is built and tested on FreeBSD 15.1, on all three boards.

On every board the chip is wired to the SoC over SDIO. "Kernel" is the kernel configuration the module runs on: GENERIC means the stock kernel, with no rebuild and no patch.

The chip of every board other than the Pi 4 Model B, the Pi Zero 2 W and the Pi 5 Model B is listed from public descriptions and is **unverified** here: it was not read from a chip ID register by this project. Remove the mark only together with the evidence (`sysctl hw.cywfm.chipid_reg` from that board).

| Board | Wi-Fi chip | Bands | Kernel | FreeBSD 15 | Tested |
| --- | --- | --- | --- | --- | --- |
| Pi 4 Model B Rev 1.4 | CYW43455 (`0x4345` rev 6, read from the chip) | 2.4 and 5 GHz | GENERIC | arm64, 15.1 | **yes**; newest run `0.22.21-t98`. See [Raspberry Pi 4 Model B](#raspberry-pi-4-model-b) |
| Pi 4 Model B Rev 1.2 | CYW43455 (rev 6, firmware 7.45.286, from a user's self-test report) | 2.4 and 5 GHz | GENERIC | arm64, 15.1 | by a user, `0.22.19-t96`: bring-up to `net80211`, a WPA2-PSK join on channel 6 with country JP, an IPv4 address and 18 of 20 pings to the router; error counters 0. Not run here; 5 GHz and the other modes are not in the report. [Report](https://github.com/spagu/freebsd-rpi-wifi/issues/3) |
| Pi 4 Model B, other revisions | CYW43455 **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Compute Module 4 (wireless variants) | CYW43455 or CYW43456 by variant (the firmware repository carries files for both) **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Pi 400 | CYW43456 (`0x4345` rev 9) **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no; chip selection and firmware fetch are in the module, never run |
| Pi 3 Model B+, 3 Model A+ | CYW43455 **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Pi 3 Model B Rev 1.2 | 43430 family (`0xa9a6` rev 1, read from the chip; runs the 43436s code file, which the firmware repository links for this board) | 2.4 GHz | GENERIC | arm64, 15.1 | **yes**; newest run `0.22.18-t95`. See [Raspberry Pi 3 Model B](#raspberry-pi-3-model-b) |
| Pi Zero 2 W Rev 1.0 | 43430 family (`0xa9a6` rev 1, read from the chip; the board's device tree names the firmware `brcmfmac43436s-sdio` for it) | 2.4 GHz | GENERIC | arm64, 15.1 | **yes**; newest run `0.22.13-t90`. Needs `dtoverlay=mmc` removed from `config.txt`. See [Raspberry Pi Zero 2 W](#raspberry-pi-zero-2-w) |
| Pi Zero 2 W, other revisions | 43436 or 43430, by board revision **unverified** | 2.4 GHz | GENERIC | arm64 | no |
| Pi 5 Model B | CYW43455 (`0x4345` rev 6, read from the chip) | 2.4 and 5 GHz | GENERIC, started through UEFI firmware (the controller is driven by `sdhci_acpi`) | arm64, boots through UEFI firmware (ACPI) | **yes**, stock GENERIC; newest run `0.22.13-t90`. See [Raspberry Pi 5](#raspberry-pi-5) |
| Compute Module 5, Pi 500 | CYW43455 **unverified** | 2.4 and 5 GHz | not tried | arm64, not checked | no |

Facts below that come from runs of modules older than `0.22` are stated as properties of the board, the firmware or FreeBSD. They were measured on those older modules and not repeated on the current one; the run records are in the git history.

## What a new board needs

The module knows boards by the first `compatible` string of the device tree root (`driver/cywfm_board.c`): the Pi Zero 2 W, the Pi 5 family (only the Pi 5 Model B has run), and the Pi 4 Model B, whose profile every other board gets. What another board is expected to need, none of it tried:

- **Same chip, same SoC family (Pi 3 B+, 3 A+, CM4, other Pi 4 revisions):** the NVRAM file named after the board, and a check of the controller pins and the chip's power line, which the module switches itself (`hw.cywfm.manage_pins`). The shared interrupt of Finding 4 ([hardware.md](hardware.md)) was established on the Pi 4 only.
- **CYW43456 (Pi 400, some Compute Module 4 variants):** chip ID `0x4345` at revision 9, against revision 6 on the Pi 4; OpenBSD `bwfm(4)` and Linux `brcmfmac` tell the two apart the same way (read in source). The module selects by revision (`driver/cywfm_chip.c`), names the chip `CYW43456` in `hw.cywfm.chip_name`, asks for `brcmfmac43456-sdio` files and logs that the chip is untested. `tools/fetch-firmware.sh -c 43456` fetches the three files (firmware 7.45.96.252) with checked SHA-256 sums. **Not tested:** no such chip has been run, the files have never been loaded, and its card ID is not known here. RAM base and start path are the same in both reference drivers. Still open: pins, power line and NVRAM of the board.
- **43430 family (the Pi 3 Model B and the Zero 2 W run, see below):** the start path for a chip with an ARM Cortex-M3 and a separate memory core is in the module (`driver/cywfm_cm3.c`). Chip `0xa9a6` rev 1 on a board the module does not know gets the Pi 4's pin handling and the file names `brcmfmac43430-sdio`. The Pi 4's pin handling sets GPIO 48 to 53 to inputs, which is wrong for a board whose SD card is on those pins: measured on the Pi 3 Model B before it had a profile, where the SD card timed out and the kernel panicked. From `0.22.19-t96` a board without a profile has those six pins freed only when all of them read the function `alt3`, the one that puts the Arasan controller on them; otherwise the module logs `unlisted board: GPIO 48-53 not on alt3, left alone` and does not touch them (`driver/cywfm_cardpins.c`, host-tested; not run on a board without a profile). Such a board still needs a profile in `driver/cywfm_board.c` (power line, order of the power-up, firmware files). Frames, commands, events and the data path are the same protocol.
- **Pi 5 family:** the Pi 5 Model B runs, see below. The Compute Module 5 and the Pi 500 have the same SoC, but nothing was read from such a board: their SMBIOS product names are not in the table, so without a device tree they get the default profile and stop at the controller lookup. `hw.cywfm.board="raspberrypi,5-model-b"` makes the module treat one as a Pi 5 (**not tested**).

## Boards that are not Raspberry Pis

The same chip families are sold as ready-made SDIO modules and sit on single-board computers with other SoCs. **Unverified:** no such board has been looked at here, and which board carries which chip has to be read from the chip (card ID, chip ID register), not from a product page.

What decides whether such a board is a candidate is the SDIO host controller, not the chip. The route on GENERIC has run on two controllers: the BCM283x/BCM2711 Arasan controller (Pi 4, Zero 2 W) and the Pi 5's controller as the stock kernel drives it (`sdhci_acpi`). On another SoC it has not been tried; it needs FreeBSD's own driver for that SoC's controller and a board profile, plus the board's NVRAM file. The other way, the kernel's SDIO bus (`sdiob`, kernels with `options MMCCAM`), is in the sources, compiled for 15.1 and not run on 15.1 ([pi5.md](pi5.md)). `tools/board-report.sh` reports such a board as "another controller type".

## Raspberry Pi 4 Model B

Pi 4 Model B Rev 1.4, FreeBSD 15.1-RELEASE-p7, GENERIC arm64, firmware 7.45.286. The module profile (`driver/cywfm_board.c`) is the default one: Arasan controller on GPIO 48 to 53 in the device tree, the SD card on EMMC2, `WL_ON` on the firmware expander, the card pins freed by the module (`freeCardPins`).

- **Shared interrupt (measured on older modules, read in source).** The Wi-Fi controller and the SD card controller share one interrupt line (`gic0,s126` in `vmstat -i`; `tools/board-report.sh` reports `sharedIrq`). The module installs a status filter (`hw.cywfm.irq_fix`, default 1) and it hid data bits in every load tested: 96 to 114 reads filtered right after a load, 130 to 914 per load cycle, with the SD card writer of `tools/irqfix-test.sh` running and never stalling. With `irq_fix=0` the module stops at stage `func2` by design: the poll thread refuses to start without the filter. `sys/dev/sdhci/sdhci.c` and `sys/arm/broadcom/bcm2835/bcm2835_sdhci.c` were read in 15.1.
- **Card interrupt as the default.** On this board `hw.cywfm.card_intr` is on from the board profile (`hw.cywfm.card_intr=0` in `loader.conf` turns it off); `f2_block` and `bus_hs` stay off. The 20-load check on the current module held (measured, [below](#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85)). With `irq_fix=0` nothing changes: polling is refused before the card interrupt is considered. Numbers and the gate: [board-defaults.md](board-defaults.md).
- **Bus clock.** The controller's base clock is 250 MHz. `hw.cywfm.bus_hs=1` runs the bus at 41.67 MHz (250 MHz divided by 6); at 5 GHz TCP rose from 34 to 39 Mbit/s to 47 to 49 towards the board and from 40 to 44 to 53 to 57 from it, at 2.4 GHz nothing changed. The tunable stays off by default ([bus-high-speed.md](bus-high-speed.md), section 10).
- **First join after a load (open).** The first join after a load often fails at the first attempt (an authentication timeout, or an authentication frame the access point does not acknowledge), and a retry joins. The Zero 2 W does not fail that way, and the Pi 5 joined at the first attempt in 27 of 30 loads of the delayed-join loop ([Pi 5](#pi-5-teardown-and-join-scans-02213-t90)) and in 10 of 20 cycles of the reload gate ([Pi 5](#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)); the Pi 4 joined at the first attempt in 6 of 20 cycles of that gate ([Pi 4](#pi-4-reload-gate-monitor-signal-survey-and-wi-fi-address-02221-t98)). A capture on the air, the counts per band and what was ruled out: [Pi 4: first join after a load](#pi-4-first-join-after-a-load-02210-t87).
- **Data stopped by the firmware (open, README known limit).** Rarely, at 2.4 GHz, a few seconds to half a minute after the keys are installed, the firmware sets the flow control mask to `0xff` and never releases it: no frame in either direction, the control path still answers, and the link stays "associated". It was seen on a module without a guard in 4 of 4 joins at 2.4 GHz channel 11 on one day and never at 5 GHz. The stall guard (`hw.cywfm.fc_stall_ms`, default 10000) ends it: in one real stall the guard fired 10009 ms after the first queued packet and the link was back 36 s after the stop. With `fc_stall_ms` 5 (a test value) it fired on ordinary millisecond stops of TCP, so 5 is not a setting to keep. The guard recovers and does not prevent; the cause in the firmware is not known ([net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard)). A 70 minute passive hold on a module with the guard saw no stall (839 of 840 pings). On `0.22.11-t88`, 30 loads with the join held on channel 11 and 60 s of ping each showed none either (measured, [below](#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88)); whether it is gone or rarer than one in 30 loads is not known.
- **Scans during a join.** While a firmware join runs, the firmware answers a scan request with error -16 (busy). On `0.22.12-t90` the Pi 5 logged `scan N not started: errno 16` 29 times in one join (measured). The requests came from net80211's own scan restart and not from `wpa_supplicant` (read in source: [teardown-and-scan-findings.md](teardown-and-scan-findings.md), section 2). The module now cancels net80211's scan when a join starts, sends no scan while the join runs and counts the cancels in `scan_join_cancels`. On `0.22.13-t90` no such line appeared in 20 reload cycles and 30 delayed first joins on the Pi 4, nor on the Pi 5 (measured, [Pi 4](#pi-4-teardown-join-scans-and-tcp-02213-t90), [Pi 5](#pi-5-teardown-and-join-scans-02213-t90)). `tools/self-test.sh` still judges `ctl_fw_errors` only for a module it loaded itself.
- **Stale routes after a FIB move (FreeBSD).** An IPv4 address set while an interface is in routing table 0 leaves its routes there when the interface moves to FIB 1 (`ifconfig wlan0 fib 1`); the next interface gets the lease and cannot set the address (`SIOCAIFADDR: File exists`). Reproduced without the module on a `lo1` interface. The test kit removes the address first; the kernel behaviour is written up in [freebsd-bug-fib-stale-routes.md](freebsd-bug-fib-stale-routes.md).
- **Firmware counters.** `rxerror` and `rxnobuf` rose by the same amount in every TCP run towards the board (read with `fw_get=counters/x`, [sysctl.md](sysctl.md#the-counters-answer)), while the module's `rx_errors` stayed 0. What the firmware counts there is not decided. The firmware has no ND offload: it answers `nd_hostip_clear` with -23 (unsupported) and the module asks once per load (`offload_nd_absent`).
- **Chip reset at unload.** With `keep_power=1`, `unload_reset` 1 (error 60 at the reset write) and 2 (watchdog, error 0) were followed by a load that the chip answered, unlike the Pi 5. With the default `manage_pins` the reset code is not reached because the load power-cycles the chip.

### Pi 4: country, access point and monitor (`0.22.4-t81`)

Pi 4 (FreeBSD 15.1 GENERIC), `mmcbr`. Built on the board for `mmcbr` and `sdiob`, 0 errors and 0 warnings. No panic, hang or restart. Not run: a client station (nothing joined the Pi 4's access point), `ap_up_retry` with a client, SD card writes, `sdiob`, the rejoin against an access point without WMM. Items with another version were not repeated.

- **Country.** Load without tunables: attach says the regdomain comes from the firmware's country US, `country_claim` 2. `create` without a country: 0 channel table writes, 0 moves, regdomain US. `create ... country GB`: 1 write, 1 move, the command took 79 ms, regdomain ETSI/GB. Station join at 5 GHz, ping 20 of 20.
- **Access point vap cycles.** Create, WPA2-PSK start, destroy, 20 times with no client: BSS started 20 of 20, channel set retries 0, `ap_bss_failed` 0.
- **`hostapd` with WPA2-PSK, no client, `ap_up_retry` 0.** On 5 fresh vaps a first start, its stop, a repeat start and its stop: first 5 of 5, repeat 5 of 5, an open BSS after the stop 0 of 10. In later runs 1 of 5 starts was lost in one and 0 of 20 in another.
- **`ap_up_retry` 1.** First and repeat starts 40 of 40 over 8 fresh loads (`0.22.3-t79` and `0.22.4-t81`), an open BSS after a stop 0, no double BSS start. `ap_up_retries` rose 3 + 1 times; each `started again` line was followed by exactly one BSS start. Open access point `down` and `up` 20 of 20 with the counter unchanged. Destroy and unload right after an up: no hang ([hostap-net80211.md](hostap-net80211.md), section 1.6).
- **Station.** With `join_ie_rejoin` 1 and a matching request element, joins to the home network on 3 loads: 0 rejoins, ping 20 of 20 (one run 19 of 20). Holds of 15 minutes: 899 of 900 and 887 of 900 pings, no stall.
- **Kit.** A second join after a `-D` join works; the guard leaves no process behind after a `-g` run.
- **Monitor, `channel 6 up` right after create.** On channel 6 in 20 of 20 loads without a country and 20 of 20 with `country GB`, `chan_errors` 0. Plain `tcpdump -i wlan0` on a monitor interface captures 0 frames, because the default link type of a net80211 interface is Ethernet; `-y IEEE802_11_RADIO` captures.
- **Monitor widths, `ap_wide` 1.** `36:ht/40+` sets chanspec 0xd826, `40:ht/40-` 0xd926, `36:vht/80` 0xe02a, `36:ht/20` 0xd024; frames captured on each (404, 248, 379 and 462 in 10 s).
- **Monitor, channels switched.** Channel 1 and 11 every 2 s for 30 s: 1014 frames, 0 with a frequency other than the two set.
- **Monitor, frame format (`0.22.2-t78` monitor code).** Channel 11, 20 s: 1006 frames, 373 beacons decoded, `[|802.11]` 0, signal on 1006, FCS right on 1006 of 1006. Channel 36, 15 s: 2587 frames, 138 beacons, FCS right on 2587 of 2587. `tcpdump -v` printed no `bad-fcs`; `hdr_*`, `no_signal`, `ctl_fw_errors` and `fc_stalls` stayed 0 ([monitor-mode.md](monitor-mode.md), section 8.11).
- **Monitor, other channels and teardown (`0.22.1-t77`).** `hw.cywfm.monitor` 0: `wlanmode monitor` refused 1 of 1. Channels 36, 100, 52 and 120 accepted, frames on 36 only; 149 refused. 5 create, capture, destroy cycles clean; mode 3 equal to mode 1; a 900 s hold with ping 900 of 900, `fc_stalls` 0.
- **Access point features (`0.22.0-t76`).** 5 GHz channel 36 with WPA2-PSK started 2 of 2 (chanspec 0xd024, 20 MHz); mixed WPA/WPA2 with CCMP in both elements 2 of 2; a hidden SSID with the firmware's `closednet` 1 (patched kit copy) 1 of 1; `ap_hide_live` 1: 3 hides and 3 unhides on the running BSS, `ap_hide_live_sent` 0 to 6, failed 0, no BSS restart, the beacon not checked.

### Pi 4: first join and `join_wait_ms` (`0.22.5-t82`)

Pi 4 (FreeBSD 15.1 GENERIC), `mmcbr`, station on the home network, the first join on 5 GHz channel 36. 20 loads, alternating between the defaults and `join_wait_ms` 1000, 10 each. All 20 loads connected (the retry often on 2.4 GHz channel 11); 0 panics or hangs. Not run: `0.22.6-t83` on the Pi 4 (compiled for `mmcbr` and `sdiob`, not loaded).

| setting | loads | first join timed out | timeouts | mean time to connect | ping |
| --- | --- | --- | --- | --- | --- |
| defaults | 10 | 5 | 7 | 4.9 s | 50 of 50 |
| `join_wait_ms` 1000 | 10 | 7 | 17 | 13.0 s | 48 of 50 |

The pause does not help the Pi 4's first join, so `join_wait_ms` stays 0 and diagnostic ([sysctl.md](sysctl.md)). The cause of the timeouts is not known.

### Pi 4: error recovery and the card interrupt default (`0.22.8-t85`)

Pi 4 (FreeBSD 15.1 GENERIC), `mmcbr`, module built on the board for `mmcbr` and `sdiob`, 0 warnings (`sdiob` compiled only). Measured: 0 panics, 0 hangs, 0 board restarts, 0 `mmcsd0` or `sdhci_bcm1` lines. Design and the checks: [error-recovery.md](error-recovery.md), section 12.

- **First load, no tunables.** Load line "handled as Raspberry Pi 4 Model B"; `card_intr` -1, `card_intr_active` 1, `card_intrs` equal to `card_intr_wakes` (389 after 20 pings), "card interrupt on, poll_ms is the fallback", at unload "card interrupt off, 404 taken, 404 rounds woken". `bus_hs_set` 0, `f2_block_max` 0, no `speed` stage, ping 20 of 20. An explicit `card_intr=-1` gave the same.
- **Reload with the network, 20 cycles, defaults.** 20 of 20 with an address, `rx_errors` 0, `ctl_timeouts` 0, ping 995 of 1000. With `card_intr=0`: 20 of 20 to `net80211`, an address in 19 of 20 (one cycle did not associate in 60 s, no module error), ping 950 of 950. First join at the first attempt: 11 of 20 against 10 of 20.
- **Card writer** (`tools/irqfix-test.sh`, 20 cycles, a writer fsyncing to the SD card). 20 of 20, the writer never stalled, `rx_errors` 0. With `card_intr=0` no card interrupt lines and `card_intr_active` 0. With `irq_fix=0` the module stopped at stage `func2` with "polling needs the interrupt status filter (hw.cywfm.irq_fix=1)" and unloaded clean.
- **`ctl_timeout_ms` 1, 20 `fw_get=ver`.** `fault` stayed `none` 20 of 20. `ctl_timeouts` stayed 0 with the card interrupt on (the answer comes in under 1 ms) and rose from 0 to 20 with `card_intr=0`, so the late answers are counted only without the card interrupt.
- **Range checks.** `recover=11`, `recover=-1` and `fault_inject=6` refused with `EINVAL`, 3 of 3.
- **Injected faults 1 to 5, `recover` 0.** 25 of 25: one fault line ending in `down`, stage `loaded`, `wlan0` gone, clean unload, the next load to `net80211`.
- **Injected faults 1 to 5, `recover` 1.** 25 of 25 restarted (`restarted 1 of 1`, stage `net80211`, `restarts` 1); a scan listed networks after `wlan0` was created again. All five classes restart, `bus` and `frames` included, because this board power-cycles the chip.
- **Restart limit** (`recover` 2, `trap` three times). 3 of 3: `restarted 1 of 2`, `2 of 2`, then `down`.
- **Partial restart** (`stop_after=ram`). 10 of 10.
- **Unload during the restart** (`kldunload` within 1 s of the injection, `recover` 1). 20 of 20 at the first attempt, no `EBUSY`.
- **`wlan0` going away.** `wpa_supplicant` logs `CTRL-EVENT-DISCONNECTED` with `reason=3 locally_generated=1`, then "Device not configured", "Error reading packet, has device disappeared?" and `CTRL-EVENT-TERMINATING`; `dhclient` logs "receive_packet failed on wlan0: Device not configured" and exits.
- **Real trap.** A 32-byte write to `mgmt_frame` with no `wlan0` created (variant B of [net80211-design.md](net80211-design.md), section 9) halted the firmware every time: `recover` 0 5 of 5 `trap: mailbox 0x40012, type 0x4 epc 0x1c115a pc 0x1c115a; down`; `recover` 1 5 of 5 `...; restarted 1 of 1`, a scan worked after. The trap record arrived 10 of 10. Which lengths and interface states halt it: [below](#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88).
- **`fc_stall_ms` 5 under TCP from the board.** 3 of 3 runs with `fault` `none`; `fc_stalls` 5, 4 and 1, `rx_errors` 0, `ctl_timeouts` 0. Throughput at this test value was low and bursty (1.5 to 2.6 Mbit/s); the cause is not separated.

Not run: the real `bus`, `frames` and `stall` faults, `sdiob`, `devctl` notifications.

### Pi 4: first join after a load (`0.22.10-t87`)

The first attempt is the first join after `kldload`. Counts are from `0.22.9-t86`; the capture ran against the Pi 4 on `0.22.10-t87`. Measured, with `wpa_supplicant` restricted by frequency where a block says so. Loads of different settings alternated in blocks of 5, so that drift hits every block.

- **Zero 2 W (43436, 2.4 GHz only), the board without the fault.** The first attempt joined in 19 of 20 loads straight after the load and 10 of 10 after two scans; there was no authentication or association timeout, and the authentication result came 39 to 66 ms after the join. The one miss was an aborted join, not a timeout. On `0.22.10-t87` 10 of 10.
- **Pi 4 (43455), 20 loads per block.**

  | Block | first attempt ok | authentication timeout | authentication not acknowledged | association failed | not associated in 40 s | median time to associated |
  | --- | --- | --- | --- | --- | --- | --- |
  | channel 11 only | 12 of 20 | 6 | 0 | 2 | 0 | 3.1 s |
  | channel 36 only | 3 of 20 | 5 | 11 | 1 | 15 | 5.7 s (5 loads) |
  | unrestricted | 7 of 20 | 5 | 5 | 2 | 2 | 5.7 s |

  Firmware counters of the first attempt (`counters` deltas). Succeeding on channel 11: frames sent 8 to 11, acknowledgements sent 3, management frames received 3, acknowledgements received 3 to 4. Authentication timeout on channel 11: sent 5 to 7, acknowledgements sent 1, received 1, acknowledgements received 1 to 2, so the access point acknowledges the request and does not answer. Not acknowledged on channel 36: sent 10 to 12, nothing received or acknowledged, 7 response timeouts.
- **Capture.** The Zero 2 W as a monitor on channel 11, filtered to the Pi 4's frames, during 28 Pi 4 loads. The monitor saw 99% of the access point's beacons. Not captured on 5 GHz.
  - The firmware's 802.11 sequence counter restarts at every load. The first wildcard probe request is number 27 in every load. The first authentication request is number 38 in 25 of 27 captured loads, with the Retry bit set in all failing and in 14 of 16 succeeding first attempts.
  - 11 of 13 captured failures: authentication number 38, acknowledged by the access point, no response from it. The retry about 3.3 s later has a higher number (72, 74, 111), is acknowledged and answered, and the board associates.
  - Every failing load follows a load whose answered authentication was number 38. Every succeeding load with a known predecessor (12 of 12) follows a load whose last authentication had another number. In the 16-load run the results alternate strictly: ok, fail, ok, fail (8 of 16).
  - Two failures fall outside the pattern: one with number 36, where the access point answered seven times and the board did not hear it, and one with no acknowledgement seen.
- **Second capture, 40 Pi 4 loads on channel 11** (`0.22.11-t88` sources, the Zero 2 W as monitor on `0.22.9-t86`, 8854 frames of the Pi 4 kept, none dropped by the kernel). The first authentication request was number 38 in 29 of 40 loads, 37 in 9, 72 in 1 and 36 in 1, with the Retry bit set in 38 of 40. When that number equalled the last one the access point had answered in the load before, the access point stayed silent in 12 of 15 loads; otherwise in 2 of 25. Of 17 failed first attempts, 14 were a silent access point and in 3 the access point answered, 7 times, and the board never acknowledged the answer.
- **A second join from the driver does not help (experiment, not in the tree).** A build that sends the join once more about 1 s after the first authentication timeout ran for 20 loads against 20 loads without it, in alternating blocks of 5, during the second capture.
  - The second request has a number 2 higher and the Retry bit set. The access point answered it in 8 of 8 loads and the board received the answer in 2 of 8. In 5 of the other 6 the access point sent its answer 7 times with no acknowledgement; in 1 the authentication was answered and the association timed out.
  - The next attempt of `wpa_supplicant`, about 3.3 s after the one before it, joined 6 of 6. Without the second join, 3 loads needed 4 such attempts (26 s), the access point answering each time.
  - Loads that connected without a retry from `wpa_supplicant`: 14 of 20 against 11 of 20 (Fisher exact test 0.51). Median time from `wlan0` up to an address: 3.04 s against 4.72 s.
  - With the second join on, `wpa_cli reassociate`, `ifconfig wlan0 down`, `ifconfig wlan0 destroy` and `kldunload` issued within 1 s of the timeout ended clean in 5 of 5 loads each.
  - Inferred from the capture, not measured on the board: after a failed first attempt the board does not receive for a few seconds.
- **What is inferred.** The access point's inside cannot be observed. The reading that fits the capture: the access point discards, as a duplicate, a retransmit-flagged authentication whose number equals the one it last answered for this station. Nothing here shows this directly.
- **What was ruled out.**
  - The disassociation at unload: it is on the air in 26 of 26 unloads and acknowledged in 25, and the access point sent no deauthentication or disassociation to the board.
  - `leave_wait_ms` 0 against 500 on the Pi 4: the first attempt joined in 4 of 10 against 5 of 10 loads, no effect.
  - The fields of our `join` request (read in both sources, against Linux `brcmfmac`): the scan type, 16 probes, 320 ms active and 400 ms passive time and the single chanspec are the same; the only difference is the BSSID (ours is the access point's, Linux usually sends the broadcast address). `assoc_retry_max` 0 and `mpc` 1 on both the Pi 4 and the Zero 2 W.
- **5 GHz from the Pi 4's position is a separate matter.** 0 of 5 loads got onto channel 36 within 120 s in a later run. At the moment of a failed join the firmware's chanspec was the target channel in 1 of 6 reads: the radio was on a scan channel. The scan saw the 5 GHz network at -78 dBm against -69 dBm on channel 11. No capture on 5 GHz, so what stops the 5 GHz join is not known.
- **Message `authentication status 6`** (`join_unsolicited`): 0 in every run of this series on the Pi 4, over 200 joins.

### Pi 4: aggregated receive, reload and TCP counters (`0.22.11-t88`)

Pi 4 (FreeBSD 15.1 GENERIC), module built on the board for `mmcbr` and `sdiob`, 0 warnings (`sdiob` compiled only). Measured: 0 panics, 0 hangs, 0 board restarts, 0 SD card error lines. Design: [glom.md](glom.md), section 2.

- **Before the change (`0.22.9-t86`, `glom_rx` 1, TCP to the board on channel 11).** `rx_seq_lost` and `rx_seq_back` were nonzero after 9 of 12 transfers (17 to 62 per load) and 0 of 3 with `glom_rx` 0; `rx_glom_errors` 0. In the trace of one event control frames 231, 233, 235, 237 and 239 arrived before the aggregate numbered 228, and the fifth did not fit in a table of four.
- **After, `glom_rx` 1, channel 11.** `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` 0 in 12 of 12 transfers (4 loads). `rx_seq_early` 87 to 112 and `rx_seq_shared` 64 to 82 per load, `rx_glom_errors` 0. 23.8 to 30.1 Mbit/s; with `glom_rx` 0, 3 of 3 transfers all zero, 25.9 to 26.4 Mbit/s. `rx_seq_overflow` never rose, so the overflow path ran only in host tests. Aggregated receive on 5 GHz is not measured: the board did not get onto channel 36.
- **Reload with the network (`tools/reload-test.sh`, 10 cycles).** 10 of 10 to `net80211` with an address; pings 150 of 150 in 8 cycles and 148 in 2; first join at the first attempt in 3 of 10.
- **Firmware counters around TCP** (`0.22.9-t86`, channel 11, about -66 dBm, 6 runs per direction, 15 s). The board sends 40.4 to 41.5 Mbit/s with `flow_stops` 313 to 409 per run and `rxnobuf` 590 to 1144; it receives 24.9 to 29.5 Mbit/s with `flow_stops` 0 and `rxnobuf` 1 to 2738 (median about 36). `rxf0ovfl` 0 in 12 of 12 runs, `txnobuf` 0; all dumps in the flat form, version 10.
- **Debug-on load.** `kldload` took 4.4 s and the download 273 ms in 2 of 2 loads with `hw.cywfm.debug` 1 (module built from `0.22.11-t88`); the version and board line were in `dmesg` 2 of 2. Table: [all boards](#all-boards-debug-on-load-time-02210-t87).

### Pi 4: unload against reads, `mgmt_frame`, monitor and the stall count (`0.22.11-t88`)

Pi 4 (FreeBSD 15.1 GENERIC), `mmcbr`, module built on the board, 0 warnings. Measured: 0 panics, 0 hangs, 0 board restarts. No SD card writer ran.

- **Unload against concurrent reads.** Per cycle a load to `net80211`, then two loops of `sysctl hw.cywfm.chip_state` and two of `sysctl hw.cywfm.fw_get=ver`, from before the `kldunload` until after it. 60 of 60 unloads returned 0, the longest in 0.12 s (three passes of 20; the counts are from the third). `fw_get=ver` answered `ENXIO` 306 times inside the unload window, in 20 of 20 cycles, and "unknown oid" once the sysctl was gone. `chip_state` answered normally (351 times in the window) or "unknown oid" (31 times), and `ENXIO` in none of 382 reads. The driver returned no other error. An unload is too short for a read to be seen in flight, so that it waits for a running handler is read in source (`cywfmLifeEnter()`) and not measured.
- **`mgmt_frame` and the firmware halt.** Each try is a fresh load, a state, the write, 6 s, then `fault` and an unload. The value goes out at the length given, after the name and a NUL (read in source: `cywfmBcdcVar()`, `driver/cywfm_bcdc.c` 260-275). "Header" is the 32-byte structure of [net80211-design.md](net80211-design.md), section 9, cut to the length. Halts per tries:

  | Value bytes | no `wlan0` since the load, zeros | same, header | `wlan0` created and down, zeros / header | `wlan0` up, zeros / header |
  | --- | --- | --- | --- | --- |
  | 4 | 0 of 3 | 0 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |
  | 8 | 0 of 3 | 0 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |
  | 9 | 0 of 3 | not run | not run | not run |
  | 10 | 1 of 3 | not run | not run | not run |
  | 11 | 1 of 3 | not run | not run | not run |
  | 12 | 6 of 6 | 2 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |
  | 16 | 3 of 3 | not run | 0 of 3 / 0 of 3 | 1 of 3 / 0 of 3 |
  | 24 | 3 of 3 | not run | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |
  | 32 | 3 of 3 | 3 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |

  - With no `wlan0` created since the load, zeros of 12 bytes and more halted the firmware in 15 of 15 tries. Up to 9 bytes it answered -27 (no memory, errno 12) and `fault` stayed `none`.
  - After `ifconfig wlan0 create wlandev cywfm0 country GB` the same writes halted it once in 72 tries. That try had `wlan0` up while `wpa_supplicant` retried a join that never succeeded; no try on an associated interface halted.
  - The halt with no `wlan0` reads `trap: mailbox 0x40012, type 0x4 epc 0x1c115a pc 0x1c115a; down` every time. The write returns errno 6, and so does `fw_get=ver` after it. With `recover` 1, 3 of 3 halts restarted (`restarted 1 of 1`) and `fw_get=ver` answered again.
  - A second run asked what decides the halt, 3 tries per cell. No `wlan0` with one header field nonzero at a time (version, dwell, body length, frame control, channel, first destination byte; 12 and 16 bytes): 36 of 36 halted. `wlan0` created with `country GB` and destroyed before the write: 0 of 6. `wlan0` created without `country` and left down: 6 of 6. `hw.cywfm.country=GB` set before the load, no `wlan0`: 0 of 6. `wlan0` created without `country`, then `ifconfig wlan0 country GB`: 0 of 3. The halt follows the missing `country` write since the load; whether `wlan0` exists makes no difference.
  - No 4-byte write halted the firmware in this run, in any state. The one halt after a 4-byte write on an older module stays unexplained.
  - A write of `extauth_enable` before the try, or leaving out the `ver` read, changed nothing. After every halt the next load was normal.
- **Monitor, `channel 6 up` right after create.** 20 of 20 loads: chanspec `0x1006`, `chan_table_writes` 1 and `chan_table_moves` 1, `mon.chan_sets` 2, `mon.chan_errors` 0, clean destroy and unload. 6 s of `tcpdump -y IEEE802_11_RADIO` per load caught 40 frames in all, at least one in 9 of 20 loads, and no beacon. Channel 6 is nearly empty at this place, so the run checks the interface, the channel and the counters and says little about reception.
- **Stall count on channel 11.** 30 loads with the join held on 2462 MHz, default tunables, 60 s of ping each. 30 of 30 associated on channel 11 with an address; `fc_stalls` 0 and `flow_stops` 0 in every load; the flow control mask 0 in each of 2176 one-second samples; ping 8991 of 9000 with no gap; about 110 polls per second. The time to associated was 3 s in 16 loads and 6, 10 or 25 to 26 s in others, with more `leave: disassociation` lines in the slower ones (seen with `debug` 0; the cause was not read).
- **`btc_mode`.** In one load, with `wlan0` created and down, `fw_get=btc_mode/x` read 1 before any write, while `hw.cywfm.btc_mode` read 0 and stayed 0. A write of 0 read back 0 and a write of 1 read back 1, and the value survived `wlan0 up` and a down and up. `btc_params` index 8 read `0x4e20`, `obss_coex` 0, `bcn_timeout` 8. Why the read at load gives 0 is not established ([bt-coex.md](bt-coex.md)).
- **Message `authentication status 6`** (`join_unsolicited`): 0 in the 30 loads above, in the 41 loads of the second capture and in the 36 joins of the `mgmt_frame` tries.

Not run: the reads of a stalled chip (no stall occurred), 5 GHz, `sdiob`, a monitor capture on a busy channel.

### Pi 4: teardown, join scans and TCP (`0.22.13-t90`)

Pi 4 (FreeBSD 15.1-RELEASE-p7, GENERIC), module built on the board for `mmcbr`, `-Werror`, 0 warnings. No serial console: every run went detached and was read from its log. Measured: 0 panics, 0 hangs, 0 board restarts. Design: [vap-teardown-and-scan-design.md](vap-teardown-and-scan-design.md); steps: [teardown-scan-test-plan.md](teardown-scan-test-plan.md).

- **First join at a fixed delay (`tools/first-join-delay.sh`, 30 loads: 10 each at 2, 8 and 30 s after the create, DHCP).** `busy=0` in 30 of 30 and `scan_busy` equal to the refused-scan lines of the load in 30 of 30 (both 0). `wpa_supplicant` reached `COMPLETED` in a median of 4.5, 6 and 6 s; on `0.22.12-t90` it took 6 s at the 2 s delay. The first attempt joined in 13 of 30 loads, often after an authentication timeout. `scan_join_cancels` was 0 in every load: no net80211 scan was running when a join started, so these loads show that no scan was refused and not the cancel itself.
- **Teardown race (`tools/teardown-race-test.sh`, 20 loads per mode).** Mode R kills `wpa_supplicant` without waiting and starts `ifconfig wlan0 down` and `destroy` together, mode W waits for the exit and destroys alone, mode S runs readers during the destroy. 60 of 60 loads joined, 60 of 60 destroys returned 0, 0 hangs, 0 `Fatal` or `panic` lines, 0 restarts. `vap_delete_waits` rose in 0 of 20 loads in R, 0 of 20 in W and 15 of 20 in S, the longest wait 30 ms; `ioctl_refused` totals R 60, W 60, S 985.
- **`btc_mode` (`tools/btc-mode-test.sh`, 3 loads).** All checks passed in 3 of 3 loads. The firmware's value was 0 after the load and after the create without a country, 1 after the country was set and 1 after `up`.
- **TCP towards the board, 5 GHz channel 36 (`tools/tcp-throughput.sh -s 1`, 3 runs).** 39.00, 38.57 and 38.62 Mbit/s, median 38.62, about 5% below the 40.3 to 40.7 of `0.22.12-t90` with the same transmit queue. `tx_drop.queue_full` 0, `queue_full_credit`, `queue_full_flow` and `queue_full_round` 0 and `flow_stops` 0 in all three. The roughly 118 thousand drops of the earlier run did not recur, so the classes have not yet classified a drop; what bounded that run is still open ([teardown-and-scan-findings.md](teardown-and-scan-findings.md), section 3).
- **`hw.cywfm.scans`** reads "Scan numbers taken: escan requests made, refused ones and probe bursts included" (`sysctl -d`).

Not run: `join_seq_burst`, the unload against readers (`tools/unload-gate-test.sh`), `sdiob`.

### Pi 4: IPv6 as a station (`0.22.11-t88`)

Pi 4 (FreeBSD 15.1-RELEASE-p7, GENERIC, `mmcbr`), the module `0.22.11-t88` that the card loads at boot, station on the home network with IPv6 on. All results are measured.

- **Addresses.** `wlan0` had a link-local, a global and a ULA address, from the router's advertisements.
- **`ping6`.** 20 of 20 to the router, 20 of 20 to an address outside the LAN, and 20 of 20 to the Pi 3 Model B (link-local and global address).

### Pi 4: reload gate, monitor, signal survey and Wi-Fi address (`0.22.21-t98`)

Pi 4 Model B Rev 1.4 (FreeBSD 15.1-RELEASE-p7, GENERIC, `mmcbr`), module `0.22.21-t98` built on the board (SHA-256 `eaf1720baf9fdb3e8c03faa4558a2dbebc7fe7ec5a55b79caf0c2471772bc189`, the same as the build on the Pi 5), country GB; the boot module on the card is `0.22.11-t88`. All results are measured unless marked inferred or not found; 0 panics.

- **Reload with the network (`tools/reload-test.sh`, 20 loads).** 20 of 20 reached `net80211`, took the board's own address from the firmware and got the usual DHCP address; 20 of 20 unloads. The first join succeeded at the first attempt in 6 of 20 loads. The other 14 had 12 authentication timeouts, 1 authentication frame the access point did not acknowledge and 1 association timeout; all 20 joined within 1 to 6 attempts, the slowest after 47 s. Ping 50 of 50 in 18 loads and 49 of 50 in 2. `scan_noise_odd` was 0 in 20 of 20 `counters:` lines.
- **Unsolicited authentication event.** In one join of this gate an authentication event with status 6 arrived. The module ignored it and the join went on. It is the first time that path ran on a board ([net80211-design.md](net80211-design.md#join-events)).
- **`tools/rf-survey.sh scan`.** The script read the real `ifconfig -v wlan0 list scan` with 3 BSS in range, 1 of them on channel 36 (the 5 GHz row). With `wlan0` associated the list is read once without a scan. With `CYWFM_SCAN_FORCE=1` 8 of 8 scans ran and the link stayed (ping 3 of 3 after each). `CYWFM_SCAN_WAIT` 0 against 4 s gave 2, 3, 3 and 3, 3, 2 rows. The script's default wait is 0 because `ifconfig wlan0 up scan` returns after the scan with the list current (read at 0 to 4 s on the Pi 3 Model B; 0 against 4 s gave the same rows on the Pi 4 and the Pi 5).
- **`tools/rf-survey.sh monitor`.** Channels 1 6 11 36 40 44 48, 5 s dwell: 7 of 7 channels visited, 5874 frames (277, 3, 23, 1165, 780, 2351 and 1275 per channel), every one with a signal field, exit 0. The board came back on the network with its own address.
- **Monitor interface (`hw.cywfm.monitor` 1, 10 loads, 20 s radiotap capture per channel).** Frames in 10 of 10 loads on both channels. Channel 11: 100 to 328 frames, 31 to 173 beacons. Channel 36: 2455 to 15368 frames, 40 to 195 beacons (187 or 188 in 7 of 10). Every frame had a signal field. In one load `tcpdump` on channel 36 ended after about 6 s with "The interface disappeared"; the cause was not found.
- **The board's Wi-Fi address.** On a normal start `perm_etheraddr` and `cur_etheraddr` both read the board's own address, which is not the NVRAM default. In each of three series of loads with `hw.cywfm.monitor` 1 the firmware came up with the NVRAM default instead, at load 2, 3 and 8 of the series, and never in the 20 loads with the network. In that state `perm_etheraddr` reads the NVRAM default too, so the firmware did not find its own address at all. The chip state registers read as usual (`sleepcsr` 0x3, `clkcsr` 0xd2, CPU not in reset). Two more unload and load cycles did not clear it, nor did a load with `keep_power` 1 and `unload_reset` 2; a restart of the board did, 3 of 3. That monitor loads cause it is not shown (inferred from 3 of 3 series against 0 of 20; one `rf-survey.sh monitor` session was followed by a load with the own address). While the default was in use no network was started on the Pi 4, so no collision with another board happened. Facts and open questions: [mac-address.md](mac-address.md).

Not run: the access point on the Pi 4 with a client, the Pi 4 alone as a 2.4 GHz station of the Pi 5's access point, 40 and 80 MHz, DFS, `sdiob`.

## Raspberry Pi Zero 2 W

Zero 2 W Rev 1.0, FreeBSD 15.1-RELEASE-p7 GENERIC arm64, over the serial console.

**The system.** The FreeBSD 15 arm64 image boots with the firmware's `bcm2710-rpi-zero-2-w.dtb` through U-Boot. 438 MB of memory are visible to the kernel. The board has no network interface until Wi-Fi works; runs go over the serial console (PL011, 115200), which also carries the files typed into the board (`tools/serial-run.py put` sends a file as base64 text and compares SHA-256).

**The controllers.** The SoC has one controller that reaches the Wi-Fi chip (Arasan SDHCI at `0x7e300000`, GPIO 34 to 39) and one more for the card slot (SDHOST at `0x7e202000`, GPIO 48 to 53).

| Boot configuration | SD card | Wi-Fi slot | Module |
| --- | --- | --- | --- |
| stock image, `dtoverlay=mmc` | Arasan, `sdhci_bcm0`/`mmc0`, GPIO 48 to 53 `alt3` | no controller: SDHOST and `mmcnr@7e300000` are `disabled`, GPIO 34 to 39 inputs | refuses at the first step: `mmc0 has a card attached, refusing`, then a line naming `dtoverlay=mmc` |
| `dtoverlay=mmc` removed | SDHOST, `sdhost_bcm0`/`mmc0`, GPIO 48 to 53 `alt0`, card at 50 MHz, 4 bit | Arasan, `sdhci_bcm0`/`mmc1` (`No compatible cards found on bus`), GPIO 34 to 39 `alt3` | runs |

So this board needs a change of `config.txt` and a reboot, which the Pi 4 does not: there the Arasan controller is idle in the stock configuration. The SDHOST driver is part of GENERIC. The module finds the Wi-Fi controller by its device tree node, not by a fixed unit; `hw.cywfm.mmc_unit` (default -1) still forces a unit. The two controllers have separate interrupt lines (`intc0,64` and `intc0,70` in `vmstat -i`), so the shared interrupt of the Pi 4 does not exist here; the board profile carries this (`sharedIrq` in `driver/cywfm_board.c`) and only boards whose controllers share the line need the filter before the poll thread may start.

**Pins and power.** The module never touches GPIO 48 to 53 on this board: they are the pins of the card with the root file system. The power line `WL_ON` is SoC GPIO 41 (device tree line names), not a pin of the firmware expander, which this board does not have. GPIO 43 (`WIFI_CLK`, `alt0`) toggles when read: the firmware leaves the chip's slow clock running.

The order of the power-up matters. With GPIO 34 to 39 already on the controller, data line 2 reads 0, and a chip switched on in that state does not answer CMD5 (`no answer to CMD5 (error 60)`, stage `powered`). Switched on with the six lines as inputs with pull-ups, and the lines handed to the controller (`alt3`) afterwards, it answers every time. The cause is **unverified**; public descriptions of the family say the chip picks its host interface from that line at power-up. The module's sequence: `WL_ON` low, GPIO 34 to 39 to inputs (35 to 39 with pull-up), 100 ms, `WL_ON` high, 250 ms, GPIO 34 to 39 to `alt3`; unload switches the chip off and leaves 34 to 39 on `alt3`.

**The chip, read from it (measured).** CMD5 shows an SDIO card with 2 functions (the Pi 4 chip has 3), voltage window `0xffff00`. Card ID vendor `0x02d0`, device `0xa9a6` (43430 decimal), the same card ID as the Pi 4's CYW43455. Chip ID register `0x1541a9a6`: chip `0xa9a6` rev 1, package 4, 5 cores, backplane type 1. EROM at `0x18108000`, 66 words: chip common `0x800` rev 49, 802.11 `0x812` rev 39, SDIO device `0x829` rev 21, ARM Cortex-M3 `0x82a` rev 9, SOCRAM `0x80e` rev 22 (registers `0x18000000` + `0x1000` per core, wrappers `0x18100000` + `0x1000`), and two ARM interconnect parts. The EROM is a test fixture (`tests/fixtures/bcm43430-erom.inc`, parsed by `tests/test_erom.c`). The device tree's own firmware table agrees with the chip ID: card ID `0xa9a6` with revision mask 2 (revision 1) is `brcm/brcmfmac43436s-sdio`, mask 4 (revision 2) `brcm/brcmfmac43436-sdio`.

**Firmware and start (measured on older modules).** The module loads `brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.bin` and `.txt` (`tools/fetch-firmware.sh -c 43436s`; no regulatory file exists for it): 442211 bytes written in 228 ms and read back equal, NVRAM 43 entries, 704 bytes at `0x7fd40`. The Cortex-M3 is held in reset (no halt bit), the 802.11 and memory cores are reset, the RAM remap of bank 3 is switched off; RAM is 512 KB in 4 banks, base 0. No reset vector is written: the CPU starts at the RAM base. The HT clock came after 24 ms and function 2 was ready 91 ms after the start. Firmware version `7.45.96.s1` (2023-06-14), regulatory data built in (`clmver` answers), country `XY` until one is set, 13 channels at 2.4 GHz and none at 5 GHz.

**Firmware properties that code depends on (measured on older modules).**

- The firmware grants about 6 transmit credits at a time. A poll thread that sleeps the whole `poll_ms` (10 ms) after finding the gate closed sends 6 frames per 11 ms, 545 packets per second, with the bus idle nine tenths of the time. A poll that ends with packets waiting behind a closed gate therefore sleeps `hw.cywfm.poll_tx_ms` (default 1) instead; `poll_tx_ms=0` gives the old rule. Flood of 20 000 pings with 8 in flight: 541 against 2007 frames per second, 17 156 against 19 498 answered, round trip 230 ms against 10.8 ms; TCP from the board 5.6 against 28.4 Mbit/s. Idle polling is unchanged (100 polls per second, 0.00% in `top`). The Pi 4 never met this: the credit window of its firmware did not close during a flood.
- The firmware numbers frames when it queues them and lets a control frame (the answer to a command, 32 or 37 bytes) pass the data frames waiting in front of it: a control frame arrives with a number 1 to 3 ahead, the data frames with the numbers in between follow at once, and every number arrives exactly once. A naive "number is not the one after the last" counter counted each such event three times. The module keeps one early number in mind and steps over it when its turn comes (`cywfmSdpcmSeqNote()` in `driver/cywfm_sdpcm.c`, tested on the host); `rx_seq_early` counts frames ahead of their turn, `rx_seq_lost` numbers that never came, `rx_seq_back` numbers seen twice.
- The chip has no save/restore engine (`bus_sleep_sr` 0, log line `save/restore engine not used: probe 2, register 0 (error 0)`), so `bus_sleep` keeps the HT clock forced and the chip never sleeps. The Pi 4 and the Pi 5 chip have one.
- The chip's ROM has ARP offload, ND offload, the packet filter and keep-alive; wake on wireless has no capability variable. The ARP and ND tables follow address events (alias added and removed). That unwanted frames are dropped and that keep-alive frames go out was not observed from a host behind NAT.
- `unload_reset` 1 and 2 with `keep_power=1` were followed by a load that the chip answered (2 of 2 each), unlike the Pi 5. Value 1 still logs error 60 at the reset write, so the error is not a sign of a silent chip on this board.
- With `bus_hs=1` (50 MHz) TCP from the board was 31.05 against 26.85 Mbit/s (+15.6%, 6 runs per setting) while flow control stops per run rose from 26 to 79 to 187 to 387; `bus_hs` stays off by default. `card_intr=1` answered pings in 3.06 ms against 8.02 ms without it.
- `fw_get=counters/x` works: flat form, version 10, length 848 (a 448-byte read is refused with errno 55, 896 succeeds); `wme_counters/x` fits the first buffer. Around TCP towards the board `rxnobuf` equals `rxerror` and `rxbadfcs` is 5 to 10% of `rxframe`. Layouts: [sysctl.md](sysctl.md#the-counters-answer).
- The firmware accepts `SET_MONITOR` 1 and 3 and delivers frames of other stations behind a 4-byte BCDC header ([monitor-mode.md](monitor-mode.md), section 7.3).
- Command 201 (remove a station) with the 12-byte structure answered status 0 in 10 of 10; with 10 bytes it answered -14 in 6 of 6 ([hostap-firmware.md](hostap-firmware.md)).

**Notes for runs on this board.**

- Reading device registers through `/dev/mem` with `dd` reset the board at once, with nothing in the log. Do not.
- With the services of a general-purpose installation started at boot, the kernel killed processes for lack of memory (`failed to reclaim memory`). With them off, about 280 MB are free. The loaded module takes 332 KB of kernel address space; a full build of the module on the board takes about 74 s.

**Transmit loss towards a close receiver (open, README known limit).** With the Zero 2 W as access point and the Pi 5 beside it (-28 dBm), 18 to 20% of the frames the Zero sent to the Pi 5 were lost (pings from the access point 246 and 243 of 300 answered, from the client 241 of 300, none lost the other way); the firmware's entry of the client counted 171 transmit failures in one phase and the module's counters stayed clean. With the roles swapped the lost frames were again the Zero's (273 and 282 of 300). As a station at about -80 dBm on the home network the loss did not appear: 1800 of 1800 pings with the router, 1199 of 1200 with a Pi 4, one firmware transmit failure in all. The data fit a problem of that pair at close range (an overloaded receiver is the likely one) better than a transmitter that loses frames everywhere. Not measured: close range to a receiver other than the Pi 5, because the boards are not moved.

**Large ping floods (open, README known limit).** From the Zero 2 W to the access point, pings of 1000 to 1472 bytes lose 59 to 72% in a flood; 56-byte pings lose about 3%. The board sends every request (IP and `tx_frames` agree) and passes up every frame the firmware gives it, and the same sizes at the same rates cross the radio in both directions without loss when the far end is another machine (UDP echo 500 of 500 up to 500 per second and 1464 bytes). The firmware's counters show the access point acknowledged nearly all requests (1.5 to 3.7% sent again) and that 1198 to 1282 answers per run never reached the board's receiver. The loss therefore sits on the access point's side, tied to its own address and to large packets: about 50 to 100 large pings per second are answered whatever is sent. Whether it drops the requests or its answers never go on air was not separated; that needs a capture on the air or the access point's own counters. The kernel's `net.inet.icmp.icmplim` of 200 explains separately why the board answers only about 1400 of 2000 pings at 300 per second. Nothing in the module to fix.

### Zero 2 W: monitor interface (`0.22.9-t86`)

Zero 2 W, FreeBSD 15.1 GENERIC, `mmcbr`, no station during the monitor phases. Items marked with another version ran on that version and were not repeated.

- **Current module, channel 11 (`0.22.9-t86`).** `hw.cywfm.monitor` 1: `SET_MONITOR` accepted; 800 of 800 requested frames captured in 13 s. Frames come without the FCS: ACK 10 bytes in 128 of 128 and CTS 10 bytes in 66 of 66, radiotap flags 0 in 800 of 800, no `bad-fcs`; a signal in 774 of 800. `mon.ctl14` 262 and `mon.ctl10` 0: these count the frames as the chip delivers them, with the FCS, so `ctl10` 0 is not a failure. A change to channel 1 and back read back correctly. After the teardown a station join succeeded 1 of 1, ping 10 of 10. Not done: mode 3 and repeated create and destroy (one cycle).
- **`tcpdump`.** Plain `tcpdump -i wlan0` on the monitor interface captures 0 frames, because the default link type of a net80211 interface is Ethernet. `-y IEEE802_11_RADIO` captures: 20 of 20 requested frames, twice.
- **First channel.** `ifconfig wlan0 channel 6 up` right after the create lands on the requested channel, 10 of 10 (`0.22.3-t79`).
- **Default (`0.22.0-t76`).** `hw.cywfm.monitor` 0, `wlanmode monitor`, then a station join: refused 1 of 1 (net80211's `cywfm0: MONITOR mode not supported`); the station joined, ping 20 of 20.
- **Mode 1 (`0.22.0-t76`).** Channel 6 for 30 s delivered 46 frames; channel 11 for 15 s, 640 frames with 141 beacons, all decoded. Every error counter and `ctl_fw_errors` 0; `beacon_odd` 0 of 198.
- **Signal in dBm (`0.22.0-t76`).** 20 s on channel 11: 981 frames, 206 beacons, no `[|802.11]` line, a signal on 981 of 981 (-100 to -39).
- **Channel while up (`0.22.0-t76`).** Channels 6, 1, 11: chanspec read back 0x1006, 0x1001, 0x100b; `chan_errors` 0.
- **Teardown (`0.22.0-t76`).** Create, capture, destroy, unload: clean, 5 of 5 cycles. Mode 3 accepted, no difference in frames or counters. The station pinged 20 of 20 afterwards. The poll thread took 0.30% of a CPU.

The firmware writes the signal over bytes 2 and 3 of each frame, the duration field, so the driver puts 0 there and passes the frames without the FCS, which covers those bytes. Measured on the captures of `0.22.0-t76` (3280 frames, [monitor-mode.md](monitor-mode.md) 8.3): every frame verifies with exactly one value in bytes 2 and 3, each class with its real duration; frames whose bytes arrived as 0 had real durations of 48 or 84 µs. A trap: `ifconfig wlan0 create wlandev cywfm0 country GB wlanmode monitor` creates a station interface and prints `wlanmode: bad value`; `wlanmode monitor` must come right after `wlandev`. Not run: a station beside the monitor interface.

### Zero 2 W as access point (`0.22.4-t81`)

`mmcbr`, built clean, 2.4 GHz, country GB. Access point: Zero 2 W (FreeBSD 15.1, GENERIC), with a station as client. The board did not restart. Items marked `0.22.1-t77` ran on that version and were not repeated.

- **Start gate, WPA2-PSK, runs a1 and a2 (`0.22.1-t77`).** On each fresh vap a first `hostapd` start, its stop, a repeat start and its stop; 5 vaps per run. a1: first starts 4 of 5, repeat 5 of 5; a2: 5 of 5 and 5 of 5. An open BSS after `hostapd` stopped: 0 of 10 in both. `ap_bss_failed` 0 to 0. Gate lines in a2: not up 10, to INIT 10, not restarted open 0.
- **WPA2 join, ping and kicks (`0.22.1-t77`).** The AP line says WPA2; ping 17 of 20 and 7 of 20 (the loss at close range, see the Zero 2 W section); 3 kicks, 3 removal lines, `ap_kicks` 1 to 4.
- **RSN capabilities in the first join request (open).** The firmware's own request carries RSN capabilities 0x000c, written by the station's firmware; `wpa_supplicant`'s element has 0x0000. The driver's check logs the difference and counts `join_ie_differs`. The firmware refuses a write of `wpa_cap`, and sending the element earlier changes nothing ([net80211-design.md](net80211-design.md), section 8).
- **Mixed TKIP in both elements (`0.22.1-t77`).** The RSN client joined (ping 17 of 20, 18 of 20) and the WPA client joined in 3 s (17 of 20, 19 of 20).
- **WEP.** WEP-104 with an open key joined, ping 18 of 20, AP label WEP (`0.22.1-t77`). WEP-40 with a shared key joined, ping 20 of 20 (`0.22.1-t77`). WEP-104 with a shared key joined.
- **K1 to K5, K7, K8 (`0.22.1-t77`).** Pass as defined. K5: 223 of 250 and 199 of 215 pings in 5 min, longest lost run 5 s, 5 group keys installed, MIC errors 0. Loss bursts near the first two rekeys cannot be told from the 7 to 17% baseline loss of this link.
- **`ap_hide_live`.** A hidden BSS beacons an SSID element of the name's length filled with zero bytes, answers a directed probe and no broadcast probe (measured on the air).
- **Country.** The firmware's code has no number in net80211 (`country_claim` 3), so `ifconfig` applies its default at create. Station joins to the home network with and without `country GB`: ping 20 of 20; `join_ie_rejoin` 1 with a matching element, 1 load, 0 rejoins.
- **AP join line.** Whole in 24 of 24 (the arm64 kernel prints in pieces of 128 bytes, and the line is split in two; 0 of 24 cut).

Not run: TCP, 5 GHz, 40 and 80 MHz, DFS, a second interface, the rejoin with the Pi 4 or the Zero 2 W as station against an access point without WMM.

### Zero 2 W as access point: start retry (`0.22.5-t82`)

Zero 2 W (FreeBSD 15.1, GENERIC) as access point with `hostapd`, WPA2, channel 1, no WMM. Built on the board, loaded, no panic or restart. Not run: a client attached to the access point while the retry works.

- **`ap_up_retry` as the default.** With no sysctl set it reads 1. `hostapd` first starts 10 of 10 and restarts 10 of 10, an open BSS after a stop 0 of 20, 3 retries, no double BSS start. With `ap_up_retry` 0 the retry is off ([hostap-net80211.md](hostap-net80211.md), section 1.6).

### Zero 2 W: release build and start at boot (`0.22.6-t83`)

Zero 2 W (FreeBSD 15.1-RELEASE-p7, GENERIC). The module that loads at boot was built on the board from the tagged sources: 0 errors, 0 warnings.

- **Start from `rc.conf`.** After one reboot the board joined the WPA2 network without help (channel 11, authentication and association status 0). `hw.cywfm.version` read `0.22.6-t83`, ping to the gateway 20 of 20, no module error lines in `dmesg`.

### Zero 2 W: error recovery and board defaults (`0.22.8-t85`)

Zero 2 W (FreeBSD 15.1, GENERIC), module built on the board, 0 warnings. Measured: 0 panics, 0 hangs, 0 board restarts. Design and the checks: [error-recovery.md](error-recovery.md), section 12.

- **First load with no tunables.** Stage `net80211`; `card_intr` -1 resolves to off (`card_intr_active` 0), no `speed` stage, `f2_block_max` 0, `bus_hs_set` 0, `fault` `none`; WPA2 join, DHCP, ping 20 of 20. An explicit `card_intr=-1` gave the same.
- **Reload with the network up** (`tools/reload-test.sh`). 20 of 20 cycles to `net80211` with an address and a clean unload. In one cycle the first join timed out at authentication and the retry about 1 s later succeeded; one cycle lost 1 ping of 50.
- **`ctl_timeout_ms` 1, 20 `fw_get=ver`.** `ctl_timeouts` rose by 20 and `fault` stayed `none` 20 of 20: the late answers are frames, not a fault.
- **Range checks.** `recover=11`, `recover=-1` and `fault_inject=6` refused with `EINVAL`, 3 of 3.
- **Injected faults 1 to 5, `recover` 0, 5 loads each.** 25 of 25: one fault line, `fault` `<class>; down`, stage `loaded`, `wlan0` gone, clean `kldunload`, and the next load reached `net80211`. The texts: `bus: 10 failed polls, error 0; down`, `frames: 10 polls with refused frames and none valid; down`, `trap: firmware halted; down`, `silent: 3 commands without an answer; down`, `stall: held 0 ms after a re-join, no frame since; down`.
- **Injected faults 1 to 5, `recover` 1, 5 loads each.** 25 of 25: `...; restarted 1 of 1`, stage `net80211`, `restarts` 1, `wlan0` gone; once created again, a scan listed networks 25 of 25.
- **Restart limit** (`recover` 2, `trap` three times). 3 of 3 loads: `restarted 1 of 2`, `restarted 2 of 2`, then `down`.
- **Partial restart** (`stop_after=ram`, `trap`, `recover` 1). 10 of 10: `trap: firmware halted; restart 1 of 1 stopped after ram`, stage `ram`, clean `kldunload`.
- **Unload during the restart** (`kldunload` 0 to 1 s after the injection). 20 of 20 succeeded at the first attempt; `EBUSY` never appeared.
- **What the userland does when `wlan0` goes away.** `wpa_supplicant` logs that the device disappeared and terminates; `dhclient` logs that the interface is no longer valid and exits. Both end on their own.

- **Reload on `0.22.10-t87`.** 10 of 10 cycles, first join at the first attempt 10 of 10. Built with 0 warnings; `0.22.11-t88` was not built here.
- **Unload with `wlan0` up and associated.** 20 of 20 clean: 5 during a ping flood, 5 during TCP to the board, 10 idle but associated. The log says "net80211 device detached", no error lines.

Board defaults, 20 reloads per setting with the network up (measured, all four settings 20 of 20, `rx_errors` 0, `ctl_timeouts` 0):

| Setting | Firmware download, ms (mean, range) | `kldload` to `net80211`, ms (mean, range) |
| --- | --- | --- |
| defaults | 237.6 (234 to 240) | 1728 (1710 to 1738) |
| `card_intr=1` | 237.8 (234 to 240) | 1653 (1631 to 1713) |
| `f2_block=1` | 236.4 (234 to 239) | 1738 (1727 to 1744) |
| `bus_hs=1` | 197.4 (195 to 201) | 1665 (1643 to 1736) |

`bus_hs=1` shortens the firmware download by about 17%. TCP, 15 s per direction, 3 runs per cell taken in turns between the settings, measured with `nc` and `dd` on the board and a byte-counting client on the host (not `iperf3`):

| Setting | From the board, Mbit/s (runs, median) | To the board, Mbit/s (runs, median) | `flow_stops` per run, from / to | Signal, dBm |
| --- | --- | --- | --- | --- |
| defaults | 23.22, 25.09, 24.23 (24.23) | 21.52, 22.80, 21.49 (21.52) | 183, 127, 152 / 53, 0, 0 | -65 to -69 |
| `card_intr=1` | 33.37, 33.21, 34.39 (33.37) | 23.61, 23.36, 25.71 (23.61) | 780, 728, 654 / 0, 0, 0 | -65 to -68 |
| `f2_block=1` | 28.48, 29.13, 29.02 (29.02) | 23.13, 22.99, 24.44 (23.13) | 328, 319, 336 / 0, 42, 35 | -66 to -70 |
| `bus_hs=1` | 27.31, 27.57, 28.33 (27.57) | 21.13, 23.15, 23.10 (23.10) | 370, 368, 308 / 39, 37, 34 | -65 to -68 |

From the board every run of each setting lies above every default run (medians +38%, +20% and +14%); towards the board the ranges touch and no gain is shown. `rx_errors`, `ctl_timeouts` and `tx_drop.bus` stayed 0 and module memory stayed constant. The three switches together are in [the next section](#zero-2-w-board-defaults-together-0229-t86). No default changes on this board.

Not run: a real trap (the firmware refuses `mgmt_frame`, so which pointer word holds the trap record is not checked on this board), the real `bus` test.

### Zero 2 W: board defaults together (`0.22.9-t86`)

Zero 2 W (FreeBSD 15.1 GENERIC). `card_intr=1`, `f2_block=1` and `bus_hs=1` set together (measured, no default changed):

- 20 of 20 loads; `rx_errors`, `ctl_timeouts` and `bus_hs_fallbacks` 0; firmware download 195 to 202 ms; first join at the first attempt in 18 of 20 loads.
- TCP, 15 s, 4 runs per setting in turns, measured with `nc` and `dd` (not `iperf3`). From the board the median is 35.1 Mbit/s (34.3 to 35.5) against 23.5 for the defaults (16.7 to 24.0). To the board 20.8 against 19.8, ranges overlapping. `flow_stops` per run from the board about 4150 against 180; `tx_waits` about 16500 against 6700.
- 10 of 10 unloads under TCP clean.

### Zero 2 W: teardown and reload (`0.22.13-t90`)

Zero 2 W (FreeBSD 15.1-RELEASE-p7, GENERIC), module built on the board, `-Werror`, 0 warnings, over the serial console. Measured: 0 panics, 0 hangs, 0 board restarts. No dump device was set.

- **Reload with the network and a scan (`tools/reload-test.sh`, 20 cycles, `CYWFM_NET=1`, `CYWFM_SCAN=1`).** 20 of 20 reached `net80211`, an address in 20 of 20, a scan listed networks in 20 of 20, ping 150 of 150 in each cycle.
- **Teardown race (20 loads per mode, modes as on the [Pi 4](#pi-4-teardown-join-scans-and-tcp-02213-t90)).** 60 of 60 loads joined, 60 of 60 destroys returned 0, 0 hangs, 0 `Fatal` or `panic` lines, 0 restarts. `vap_delete_waits` rose in 0 of 20 loads in R, 0 of 20 in W and 14 of 20 in S, the longest wait 69 ms; `ioctl_refused` totals R 60, W 60, S 1072.
- **`btc_mode` (3 loads).** All checks passed in 3 of 3 loads. The firmware's value was 0 after the load and 1 after the create without a country, so on this board the create moves it; 1 after the country and after `up`.

Not run: the delayed first join (`tools/first-join-delay.sh`) and `join_seq_burst`.

### Zero 2 W: external SAE, steps B1 and B2 (`0.22.14-t91`)

Zero 2 W (FreeBSD 15.1, GENERIC), module for `mmcbr`, country GB, `tools/sae-test.sh` steps B1 and B2.

- **B1, `sae=0` (20 cycles).** 20 of 20. Measured.
- **B2, `sae=1` and `mfp=1` (20 cycles).** 20 of 20, with `sae_cap` 0 and one `no firmware route` line per load: the firmware has no `sae_ext` word in `cap`. Measured.

Not run: B3 to B5 (the firmware has no route and no WPA3 access point was available).

## Raspberry Pi 3 Model B

Pi 3 Model B Rev 1.2 (BCM2837, FreeBSD 15.1-RELEASE-p7, GENERIC), module `0.22.18-t95` built on the board for `mmcbr`, `-Werror`, 0 warnings, country GB.

**Hardware, from the board's device tree (`tools/board-report.sh -f` on its `ofwdump -ap` output).** The SD card is on the SDHOST controller (`/soc/mmc@7e202000`, GPIO 48 to 53, interrupt 2 24). The Wi-Fi chip is on the Arasan controller (`/soc/mmcnr@7e300000`, GPIO 34 to 39, interrupt 2 30, 4 bits). `WL_ON` is line 1 of the firmware GPIO expander and the chip's slow clock is SoC GPIO 43. The device tree has no firmware table. The profile follows from that: card pins left alone, no shared interrupt, `WL_ON` on the expander, files named by the chip table.

**Chip and firmware, measured.** Card ID `0xa9a6`, chip ID register `0x1541a9a6` (43430, revision 1, 5 cores, ARM Cortex-M3, 512 KB RAM). The firmware repository links this board's code file to the 43436s file and gives it the 43430 regulatory and NVRAM files; `tools/fetch-firmware.sh -i -c 43430` installs that set. With it the firmware reports 7.45.96.s1, takes the regulatory file (4733 bytes) and gives 11 channels at 2.4 GHz with its own country and 13 with GB. The code file `cypress/cyfmac43430-sdio.bin` of the same repository was not tried.

**First runs.** 0 panics, 0 hangs, 0 board restarts.

- **Load stopped at `chipid` (`hw.cywfm.stop_after`).** 1 of 1: the profile was taken, the chip ID was read and the SD card kept answering (a raw read of the card straight after the load).
- **Reload with the network and a scan (`tools/reload-test.sh`, 20 cycles, `CYWFM_NET=1`, `CYWFM_SCAN=1`).** 20 of 20 reached `net80211`, a scan listed networks in 20 of 20 (2 to 5 networks), a WPA2-PSK join at the first attempt and an address in 20 of 20, ping 50 of 50 in each cycle, `silent 0` in 20 of 20.

**More runs of `0.22.18-t95`** (the same module file, SHA-256 starting `e4139b4b`). 0 panics, 0 hangs; the only restarts were the three of the boot test.

- **Self-test and board report.** `tools/self-test.sh -c GB` passed 9 of 9 rows (association on channel 1 at -70 dBm, 20 of 20 pings, all error counters 0). `tools/board-report.sh` on the board ended with 0 and named the profile.
- **Load and join (`tools/irqfix-test.sh`, WPA2 and DHCP).** 20 of 20 loads to `net80211` with 20 of 20 pings in each, and the same with `irq_fix` 0. The first join succeeded in 19 of 20 loads in both runs; the other load had one authentication timeout and joined at the second attempt.
- **Reload with a flood.** 20 of 20 cycles with a 2000-packet flood still running at the unload, `silent 0`, 150 of 150 router pings per cycle, 1916 to 1952 flood replies of 2000.
- **Card interrupt, block mode on function 2, high-speed bus.** All three on (50 MHz bus, `f2_block_max` 64): 20 of 20 loads, `rx_errors`, `ctl_timeouts` and `bus_hs_fallbacks` 0. All three off (25 MHz): 20 of 20, the same counters 0. The profile leaves them off.
- **Teardown race (`tools/teardown-race-test.sh`).** 60 of 60 loads in modes R, W and S: the destroy returned 0 each time, no hang, no `Fatal` line. `vap_delete_waits` rose in 13 of 20 S loads and in no R or W load.
- **Unload gate and `btc_mode`.** `tools/unload-gate-test.sh`: 20 of 20 cycles, ENXIO inside the unload window in 20 of 20, longest unload 0.02 s. `tools/btc-mode-test.sh`: every check 3 of 3; the value is 0 until the country is set and 1 after.
- **TCP (`tools/tcp-throughput.sh`, 256 MiB per run).** Towards the board 29.1 to 29.7 Mbit/s (median 29.5, 3 of 3 runs), from the board 25.2 to 26.8 Mbit/s (median 26.7, 3 of 3). The runs from the board hit the poll round limit (`tx_drop.queue_full_round` 64 to 81 per run), not credit or flow control.
- **Monitor interface.** With `hw.cywfm.monitor` 0 the vap was refused, 1 of 1. Modes 1 and 3 on channel 1: 800 of 800 requested frames each, signal on 800 and 797 of them, no bad FCS, all at 2412 MHz. Channel changes to 6, 11 and 1 were read back. 5 of 5 create, capture, destroy cycles were clean and a station join after the teardown succeeded 1 of 1.
- **Access point without a client (`tools/hostap-test.sh`, channel 6).** Open and WPA2-PSK with `hostapd`: the firmware started the BSS (chanspec 0x1006) within 1 s, 3 of 3 first starts and 3 of 3 repeat starts, an open BSS after a stop in 0 of 6. No client joined and no second radio looked for the beacon, so the beacon is inferred from the BSS start.
- **Boot from `rc.conf`.** 3 of 3 boots loaded the module, joined WPA2-PSK, got a lease and answered 3 of 3 pings. The radio was up about 14 s after the kernel start and the join was sent about 1 s later.

**`0.22.19-t96` and a kernel panic at teardown.** `0.22.19-t96` was built on the board (`mmcbr`, `-Werror`, 0 warnings) and loaded 31 times in three runs of `tools/reload-test.sh` with `CYWFM_NET=1`. The board has a profile, so the new check for boards without one did not run here. 29 cycles were complete, each with a first-attempt join and 50 of 50 pings. Two loads ended in a kernel panic while `wlan0` was being removed, straight after the module's `radio down` line: `Fatal data abort`, a read of address 0 in the kernel's `ip6_output()`, reached from `handleevents()` (read from the console; the address was resolved with `nm` on the board's kernel). A control run of `0.22.18-t95` with the same script panicked at the same kernel address by its sixth load. The earlier runs of `0.22.18-t95` with this script, about 80 cycles, did not show it.

**Cause of that panic: the FreeBSD 15.1 kernel, not the module.** The faulting instruction is `ip6_output.c:807`, `in6_ifstat_inc(ifp, ifs6_out_request)`, and the pointer that is 0 is `ifp->if_afdata[AF_INET6]` (disassembly of the board's kernel and `addr2line` on its debug file). The registers of every panic show a socket send (`inp` set, flags `IP_NODEFAULTFLOWID`, which `udp6_send()` passes) whose route came from `fib6_lookup()` at line 757. Read in the source of `releng/15.1`:

- `if_detach_internal()` (`sys/net/if.c`) removes the interface's routes with `rt_flushifroutes()` and then zeroes `ifp->if_afdata`; its own comment says threads may then see a NULL `if_afdata[AF_INET6]`.
- The default IPv6 lookup algorithm, `radix6_lockless`, is a copy of the routing table that is rebuilt after every change (`lradix6_change_cb()` in `sys/netinet6/in6_fib_algo.c` returns `FLM_REBUILD`), and the rebuild runs later from a callout (`sys/net/route/fib_algo.c`, 50 ms buckets, up to 1000 ms). Until then `fib6_lookup()` still returns the nexthop of the removed route, and its interface has no IPv6 data any more.
- A socket bound to an address of the interface keeps sending after the address is gone and reaches line 807. A socket without a bound address did not get that far in the runs below; that it stops at source address selection is inferred, not traced.

Measured on the board, serial console listening:

- With `dtrace` on `ip6_output()` during six removals of `wlan0`, the IPv6 senders were `ntpd` (UDP, 7 of its 13 peers were IPv6) and the kernel's own timers. `ntpd` had six IPv6 sockets on port 123, five of them bound to an address.
- A test program that binds a UDP socket to the IPv6 address of `wlan0` and sends to an address behind the default route, one datagram every 300 µs, while `service netif stop wlan0` and `ifconfig wlan0 destroy` run: panic at the same address in the first removal, 2 of 2 runs.
- The same with `sysctl net.route.algo.inet6.algo=radix6`, the algorithm that reads the routing table itself: 12 of 12 removals, no panic.
- Without a bound socket nothing panicked: 300 create and destroy cycles of a `tap` interface under a stream from an unbound socket, and 19 removals of `wlan0` under such a stream.

So any interface removed on FreeBSD 15.1 while a bound IPv6 UDP socket still sends can end this way; `cywfm` is only the interface that was being removed. Why the first 80 cycles did not show it was not established; they ran before the card started the module at boot. `sysctl net.route.algo.inet6.algo=radix6` avoided it in the 12 removals above and was not tried under `tools/reload-test.sh`. The card has `ipv6_enable="YES"` in `rc.conf`.

On FreeBSD `main` the per-interface IPv6 data has since moved from `if_afdata` to an `if_inet6` pointer, and `in6_ifstat_inc()` there still uses it without a check (read in `sys/netinet6/in6_var.h` on `main`; not run). FreeBSD bug 279653, a page fault in `in6_selecthlim()`, is a report of the same kind; a report for this path was not found.

**Before the profile (`0.22.11-t88`).** The board got the fallback profile. 3 of 3 boots that loaded the module ended in `sdhost_bcm0-slot0: Controller timeout` and a panic on the root file system within a minute.

Not run: a client on the access point, error recovery, WEP, WPA3-SAE, `sdiob`. The board's on-board USB hub with the Ethernet port detached during every boot of this card, with and without the module; the cause was not looked for and the runs used the serial console and Wi-Fi.

## A report from a board the module does not know

`tools/board-report.sh` answers, from the device tree, what a profile in `driver/cywfm_board.c` needs. It loads no module, changes no pin and reads no device register.

```
sh tools/board-report.sh > report.md              # on the board, FreeBSD, as root
sh tools/board-report.sh -d dump.txt > report.md  # also saves the device tree dump, serial numbers and MAC addresses removed
sh tools/board-report.sh -f dump.txt              # on any computer, from a saved `ofwdump -ap`
```

| Profile field | Where the report takes it from |
| --- | --- |
| board name | first `compatible` string of the device tree root |
| the controllers | nodes of the Arasan, SDHOST and EMMC2 controllers with status, interrupt and pin group; which of them carries the Wi-Fi node |
| `freeCardPins` | true only when the Arasan controller sits on GPIO 48 to 53, the SD card is on another enabled controller and GPIO 48 is not named as a card line |
| `sharedIrq` | the `interrupts` properties of the Wi-Fi controller and of the SD card's controller, compared |
| `wlOnSocPin` | the line called `WL_ON` in the line names of the SoC GPIO controller, or of the firmware expander (then -1) |
| firmware table | the `firmwares` nodes below the Wi-Fi node, when the device tree has them |
| `sdiobOnly` | no BCM283x/BCM2711 controller, but one of another type |

It also says when the boot configuration has to change first (`dtoverlay=mmc`, as on the Zero 2 W) and ends with a numbered list of what to do. On the board it adds the running system: `config.txt` overlays, the controllers and buses that attached, their interrupt lines, the function of GPIO 34 to 39, 41, 43 and 48 to 53, and the module's state when it is loaded.

**A board without a device tree** (started through ACPI, the Pi 5): `ofwdump(8)` is absent, fails as root or prints nothing. The report then says "no device tree" and gives what such a board offers: the SMBIOS strings the module's board match reads (`smbios.system.product`, `bios.vendor`, `bios.version`, `system.sku`; never the serial number), whether a profile lists that product name, the `sdhci_acpi` controller from `devinfo`, and the board name the module reports (`hw.cywfm.board`) when it is loaded. Exit status 0. A failure for lack of privilege is another case: `ofwdump -ap failed (run as root)`, status 77. `-d` saves nothing there (no dump exists).

**What it cannot tell:** the chip ID (read by the module only), `pullUpStart` (found by trying) and whether the board then works. A line it cannot find is printed as `NOT KNOWN`, never guessed.

**Checked against:** two captured device trees. For the Zero 2 W the report gives SoC GPIO 41, card pins left alone, separate interrupts and both firmware entries; for the Pi 4 the expander line, freed card pins and the shared interrupt: the values of the module's own profiles (`tests/test_board_report.sh`, made-up device trees for boards without a profile). It has run on the Pi 4, the Zero 2 W and the Pi 5 (the Pi 5 through SMBIOS; board-report cells in [test-matrix.md](test-matrix.md)). The Pi 3 Model B profile was made with `-f` from that board's device tree dump.

### Pi 3 Model B: signal survey (`0.22.20-t97`)

`tools/rf-survey.sh` on the Pi 3 Model B (15.1-RELEASE-p7, GENERIC, `mmcbr`), module `0.22.20-t97` built on the board, country GB, 2.4 GHz only (the board has no 5 GHz radio). The scripts were from a commit before the fixes to the restore signal handling in `tools/board-lib.sh` and to duplicate channels in the channel list. All results below are measured.

- **`scan`: 6 of 6 runs exit 0.** Five used the defaults with `wlan0` associated, which read the list once. One used `CYWFM_SCAN_FORCE=1 CYWFM_SCANS=5` with a CSV: 15 rows, 3 BSS, 2 channels, 23 s, the link survived, 3 of 3 pings answered. 0 rows reported as "bad" or "skipped": the parser reads the real `ifconfig -v wlan0 list scan`. In the `-v` format a network name appears twice, as the name column and as the `SSID<...>` element at the end of the row; the parser copes with both.
- **`ifconfig wlan0 up scan` returns after the scan, and the list is already current.** Reads at 0, 0.5, 1, 2 and 4 s were identical, so `CYWFM_SCAN_WAIT` was not needed on this board.
- **Rows of different scans are not independent.** The same BSS came back with values 0 to 1 dBm apart, and an identical signal:noise pair appeared in consecutive scans, as the script header warns.
- **List read before the first own scan: S:N `-23:-23`.** With `wlan0` associated, all 3 rows of the list read before the script's first scan showed `-23:-23` in the raw `ifconfig` output, while `hw.cywfm.link_rssi` read -70 and -71 dBm. After `up scan` the values were realistic (-76 to -92). It comes back at a cold start of the board with the boot module and not after a module reload; the measurements are in [the `0.22.21-t98` section](#pi-3-model-b-scan-counter-reload-gate-and-monitor-02221-t98). Read in source: scan records reach the list only through `cywfmScanAdd()`, so `-23:-23` needs a record with noise -23 and a signal clipped to 0; no path was found on which a firmware error reply is read as data. The cause is open. `hw.cywfm.scan_noise_odd` counts such records ([sysctl.md](sysctl.md)).
- **`monitor`: 22 of 22 runs exit 0.** One short run (channels 1, 6 and 11, 5 s dwell): 310 frames, 310 with a signal. One run with the list "6 36": `ifconfig` refused channel 36, the script skipped it and finished correctly. Twenty in a loop (channels 1, 6 and 11, 5 s dwell): 20 of 20 exit 0, network back after 0 s, boot module back, 0 panics, 0 hangs, 0 restarts, about 31 to 32 s per run. Without `CYWFM_LINK_LOSS_OK=1`: exit 2 and nothing changed (1 of 1).
- **`tcpdump -e` lines** carry `NNNN MHz` and `-NNdBm signal`, as the parser expects. `timeout -k 5 -s INT` returned 124 (1 of 1). The exit status after a kill by `-k` was not measured, because `tcpdump` did not hang.
- **Frames without a signal field:** in the loop, 56 of about 8940 frames (in 8 of 20 runs) had no signal field. All were QoS data frames on channel 1. The script counts them as "without a signal field" and leaves them out of the histogram. Whether the module or `tcpdump` is the cause is not investigated.
- **Not measured:** the cut of names to 14 characters without `-v` (no name long enough in range), 5 GHz (no radio), Ctrl-C during a dwell. The Zero 2 W and the Pi 4 have not run the script; the Pi 5 did ([Pi 5](#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)).

### Pi 3 Model B: scan counter, reload gate and monitor (`0.22.21-t98`)

Pi 3 Model B Rev 1.2 (15.1-RELEASE-p7, GENERIC, `mmcbr`), module `0.22.21-t98` built on the board from the tree's commit (0 warnings; the boot module on the board stayed `0.22.18-t95`), country GB, 2.4 GHz only. All results are measured unless marked inferred or read in source.

- **Counter and debug line.** After a load with `hw.cywfm.debug=1`, `hw.cywfm.scan_noise_odd` exists and reads 0; the join associated on channel 1 and ping answered 3 of 3. In 5 of 5 scans (`ifconfig wlan0 up scan`) the counter stayed 0, and all 27 "scan result" records had `raw_noise -92` and `net80211_nf -92`. The scan during the join had 7 records with `raw_noise 0`; for those `net80211_nf` was -95, so a 0 from the firmware becomes -95 in net80211, and the counter skips 0 by design. Column N of `ifconfig -v wlan0 list scan` agreed: 14 of 15 rows -92, and the one -95 row was a join-scan record still in the net80211 cache (inferred from the log times). Rows with `-23:-23` after a module reload: 0.
- **Gate.** `tools/reload-test.sh` with `CYWFM_NET=1 CYWFM_STAGE=net80211 CYWFM_HOLD=10 CYWFM_COUNTRY=GB CYWFM_RESTORE_BOOT=1`: 20 of 20 cycles reached net80211, 20 of 20 had an address after the join, 20 of 20 joined at the first attempt, ping 50 of 50 without loss in 20 of 20 cycles, unload 20 of 20; no panic, hang or restart. The `ip6_output()` panic on removing `wlan0` ([above](#raspberry-pi-3-model-b)) did not occur in about 33 removals over the whole run. The script's "counters:" line does not include `scan_noise_odd`; it was sampled outside the script every 2 s: 181 of 181 samples were 0.
- **`tools/rf-survey.sh monitor`.** `CYWFM_CHANNELS="7 1 07 2g" CYWFM_DWELL=2` gave the list "7 1 2 3 4 5 6 8 9 10 11 12 13" without duplicates, 13 of 13 channels visited, exit 0; 261 frames, 257 with a signal and 4 without. The restore brought back the boot module and the network.
- **Signals during the restore.** After a good `monitor` run, `procstat -i` showed that `wpa_supplicant` catches HUP, INT and TERM and that the 3 `dhclient` processes have the default disposition; none of the 4 processes ignores any of the three. TERM sent in the second the first `restore:` line appeared (always `restore: kldload /boot/modules/cywfm.ko`), with `CYWFM_CHANNELS="1" CYWFM_DWELL=3`: 3 of 3 restores ran to the end, the network came back, the boot module loaded, one `wpa_supplicant` and one `dhclient` remained, and the script exited 0 without an "interrupted" line (read in source: `blRestore` sets `trap ':'` for INT, TERM and HUP at that point). A signal at another point of the restore was not tested.
- **Frames without a signal.** A 60 s capture on channel 1 (the own access point's channel) with `tcpdump -y IEEE802_11_RADIO -w`: 7197 frames, 0 dropped by the kernel; 472 had no `dBm signal` and 6725 had one. `mon.no_signal` rose by 472, equal to the capture count; `mon.signal` rose by 6736 and `mon.delivered` by 7208 (11 more than the capture; frames before the capture start or unread at its end, inferred, not settled). All 472 frames are QoS data (type 2, subtype 8), unicast and protected: ToDS 48, FromDS 424, retry flag on 216 (46%). For comparison, 509 unicast QoS data frames with a signal: retry on 67 (13%), ToDS 248, FromDS 261. Bytes 2-3 of the 802.11 header were 0 in 7197 of 7197 frames, those with a signal included, because the driver zeroes them in the copy for net80211; the capture therefore cannot show what the firmware wrote there ([monitor-mode.md](monitor-mode.md), 8.3).
- **`-23:-23` at a cold start.** Three restarts of the board with the boot module `0.22.18-t95` (it has neither the counter nor the debug line); the list was read without an own scan right after `ssh` returned, at +300 s and at +900 s. In 9 of 9 reads every row of `ifconfig -v wlan0 list scan` had S:N `-23:-23` (3 rows, 5 rows after the second restart), with `hw.cywfm.scans` 1 (the join scan only), `link_noise` -92 and `link_rssi` -71 to -74. After a module reload it showed in 0 of 5 scans of this run. So it reproduces at every cold start with the boot module and not after a reload. The record behind it was not seen: that needs a module with the debug line loaded at boot, which was not run. The cause is open.
- **Not run:** 5 GHz, DFS and wide channels (the board has no 5 GHz radio), the `sdiob` build.

### Pi 3 Model B: IPv6 as a station (`0.22.18-t95`)

Pi 3 Model B (15.1-RELEASE-p7, GENERIC, `mmcbr`), the module `0.22.18-t95` that the card loads at boot, station on the home network with IPv6 on. All results are measured.

- **Addresses.** `wlan0` had a link-local, a global and a ULA address, from the router's advertisements.
- **`ping6`.** 20 of 20 to the router, 20 of 20 to an address outside the LAN, and 20 of 20 to the Pi 4.

## Raspberry Pi 5

Pi 5 Model B (8 GB), GENERIC arm64, module built on the board. Steps to repeat: [pi5.md](pi5.md). The facts below about the chip, the firmware and the controller were measured on the board with earlier modules and were not rerun on the current one; the runs on 15.1 are in the last section of this board.

**The system.** The `RPI` image has no boot files for this board (not checked on the 15.1 image). With the three files of the UEFI firmware release v0.3 for the Pi 5 (`RPI_EFI.fd`, `bcm2712-rpi-5-b.dtb`, `config.txt`) on the FAT partition it boots the image's own loader and kernel from the SD card. The kernel runs on ACPI; there is no device tree, so the module knows the board by its SMBIOS product name (`raspberrypi,5-model-b`).

| What | Found |
| --- | --- |
| SD card | `sdhci_acpi0` at `0x1000fff000`, `mmc0`, `mmcsd0` at 50 MHz, 4 bit |
| Wi-Fi slot | `sdhci_acpi1` at `0x1001100000`, `mmc1`: `No compatible cards found on bus`, an idle bus as on the Pi 4 |
| Interrupts | the two controllers have their own lines (3 and 4): no shared interrupt, no filter needed. The filter is never installed on this board (`irq_fix_active` 0); `card_guard=1` holds nothing because there is no other `sdhci_bcm` controller |
| Network | none: no driver for the on-board Ethernet. USB works |
| Chip power | on at boot; the module switches no pin and no power line on this board |
| Card | 3 functions, vendor `0x02d0`, card ID `0x4345` (the Pi 4's chip reports `0xa9a6` here only on the Zero 2 W); 4 bit, 25 MHz |
| Chip | `0x4345` rev 6, CYW43455, register `0x15264345`; 7 cores, Cortex-R4, RAM 800 KB at `0x198000`: as on the Pi 4 |
| Firmware | the Pi 4's three files under the name `raspberrypi,5-model-b`: 616 233 bytes written in 215 ms, read back equal; HT clock after 29 ms, function 2 ready 95 ms after the start; version 7.45.286. The firmware repository's NVRAM name for this board is a link to the same file as the Pi 4's |
| Controller | 200 MHz base clock, 8 bit capable, capability register `0x55eec832`; 50 MHz is 200/4 exactly, 25 MHz is 200/8. |
| net80211 | `cywfm0`, 11 channels at 2.4 GHz and 25 at 5 GHz before the country is set |

**Chip power across loads (measured on older modules).** The chip keeps its power between loads, and a module that left the firmware running at unload got `no answer to CMD5 (error 60)` on every later load until the board restarted. In that state the chip answers register reads with zeroes, ignores the I/O reset and does not wake through the sleep register. The module therefore halts the chip's CPU at unload; the next load finds a chip that answers, but the HT clock and "function 2 ready" of the firmware before are still set, so the module waits for the first interrupt of the new firmware before it sends anything (54 to 74 ms). After the halt the chip does not sleep: the sleep CSR reads `0x3`, the HT clock runs and the PMU keeps the same resources up as during operation.

**Resets end the chip's SDIO side (measured on older modules, read in source).** `hw.cywfm.unload_reset` 1 (SDIO core reset) and 2 (chip common watchdog) were each followed by a load with no answer to CMD5 until the board restarted (value 1: the reset write itself got no answer, error 60). After 1 only the halted CPU or the backplane behind the reset core could release it; after 2 the host sequence is the one that works after a boot. Linux resets this chip by a power cycle of the slot (`WL_ON`), never by a watchdog. Firmware v0.3 raises `WL_ON` (GIO pin 28) once at boot and gives the OS no handle on it: no power method, power resource, `_RST` or GPIO region for the Wi-Fi slot in the ACPI tables (measured), and no GPIO device in FreeBSD. The default 0 stays; the two values are useful only to look at what the chip does after a reset ([pi5.md](pi5.md#resets-and-the-power-line)).

**First join after a load.** On 15.1 the first attempt joined in 27 of 30 loads of the delayed-join loop ([below](#pi-5-teardown-and-join-scans-02213-t90)) and in 10 of 20 cycles of the reload gate ([below](#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)). The Pi 4 fails the first attempt in the delayed-join loop more often (13 of 30): [Pi 4: first join after a load](#pi-4-first-join-after-a-load-02210-t87).

**Country.** The firmware's country is US (`country_claim` 2), measured on the board.

**Card interrupt.** The host side exists for the `sdhci_bcm` controller only; with `card_intr=1` the module logs `card interrupt: controller sdhci_acpi1 has no status filter on this bus layer, polling only` and polls as with 0 (measured on an earlier module).

**Firmware offloads.** The firmware refuses `nd_hostip` and `nd_hostip_clear` (errno 45 / -23): this chip's firmware has no ND offload; the module notes it once per load (`offload_nd_absent`) and sends nothing more. `bus_sleep=1` finds the save/restore engine (chip common rev 51, PMU rev 27 in chip common).

**The other bus layer, `sdiob`.** On a kernel built from `GENERIC-MMCCAM` the module is compiled for 15.1 and not run on 15.1 ([pi5.md](pi5.md), [kernel-stacks.md](kernel-stacks.md)). What the kernel leaves undone that the module cannot do on this route (read in the sources):

- No power line: `sdio_if` has no call that switches the chip's `WL_REG_ON`, and on this board (ACPI, no device tree) there is no power sequence for the slot; the boot firmware powers the chip, and only a restart of the board resets it.
- 1 bit and 400 kHz for an SDIO-only card: `mmc_xpt` raises width and clock for memory cards only. The module can raise them itself through CAM (`sdiob_bus=1`, not run).
- No card interrupt: `sys/dev/sdio` has none; the module polls.
- No status of a command's answer: `sdiob` returns the data byte only.

**Notes for runs on this board.** The clock starts at the firmware's build date and the board has no clock battery, so the date can be far in the past after a restart; `make` then skips files that look older than the module, so set the date before a build. The SD card writer of `tools/irqfix-test.sh` stood still for 2 s now and then even with the module unloaded: the card or its controller driver, not the module; `CYWFM_STALL_GRACE=N` gives the writer N more seconds.

### Pi 5: teardown and join scans (`0.22.13-t90`)

Pi 5 (FreeBSD 15.1-RELEASE-p7, GENERIC), module built on the board for `mmcbr`, `-Werror`, 0 warnings. Measured: 0 panics, 0 hangs, 0 board restarts. Before the runs `dumpon -l` named a dump device and the scripts ran with `CYWFM_REQUIRE_DUMP=1`; `savecore -C` found no dump afterwards. `debug.debugger_on_panic` was 0 during the runs and restored.

- **Reload with the network (20 cycles, `CYWFM_NET=1`).** 20 of 20 reached `net80211`, `busy=0` on 20 of 20 `join-summary:` lines, 0 `scan N not started: errno 16` lines, ping 150 of 150 in the last cycle. Median time to a completed join (`ok_secs`) about 3 s.
- **First join at a fixed delay (30 loads: 10 each at 2, 8 and 30 s, DHCP).** `busy=0` in 30 of 30, `scan_busy` equal to the log in 30 of 30, `hw.cywfm.restarts` unchanged in 30 of 30. `COMPLETED` in 30 of 30 (median 3 s at each delay), an address in 30 of 30 (median 5.5, 5 and 5.5 s). The first attempt joined in 27 of 30 loads. `scan_join_cancels` 0 in every load. On `0.22.12-t90` the same loop logged 29 refused scans in one join.
- **Teardown race (20 loads per mode, [modes](#pi-4-teardown-join-scans-and-tcp-02213-t90)).** 60 of 60 loads joined, 60 of 60 destroys returned 0, 0 hangs, 0 `Fatal` or `panic` lines, 0 restarts. `vap_delete_waits` rose in 1 of 20 loads in R, 0 of 20 in W and 8 of 20 in S, the longest wait 67 ms; `ioctl_refused` totals R 61, W 60, S 1648. The module of `0.22.12-t90` aborted in the kernel (`Fatal data abort`) at the first `wlan0` destroy of the delayed-join loop on this board ([teardown-and-scan-findings.md](teardown-and-scan-findings.md), section 1).
- **`btc_mode` (3 loads).** All checks passed in 3 of 3 loads: 0 after the load and after the create without a country, 1 after the country and after `up`.
- **Silent at rest (open, not seen in this run).** On some occasions the Pi 5 stopped answering while idle, with `0.22.11-t88` loaded from `rc.conf` and nothing in the log. The cause is not known.

Not run: `sdiob` (the module compiles against the 15.1 headers), the old module against the race on a board, TCP.

### Pi 5: external SAE, steps B1 and B2 (`0.22.14-t91`)

Pi 5 (FreeBSD 15.1, GENERIC), module for `mmcbr`, country GB, `tools/sae-test.sh` steps B1 and B2 of [wpa3-sae-plan.md](wpa3-sae-plan.md). Two builds ran: the first (SHA-256 `0a10e0e725d566af656f9b9ca89a7c1c03cdcbbfb80cc8a09f0848e5f6bcab34`) and the one after the review fixes (SHA-256 `8bb250d46c53d90ee34f08cb6ef88488a6354cc6904db3fb46d63cafce0c9118`). The network was WPA2-PSK; no WPA3 access point was available.

- **B1, `sae=0` (20 cycles per build).** 20 of 20 on both builds. Measured.
- **B2, `sae=1` and `mfp=1`, first build.** 20 of 20 cycles. Measured.
- **B2, build after review.** 20 of 20 cycles joined, with `sae_cap` 1, `event_msgs_ext` written once per load, and a `TX` outside an exchange refused. Measured.
- **`sae_rx_dropped` 1 in 3 of the 20 cycles.** Each time the board was joining again after a flow control stall on the WPA2 network. The firmware sent event 187 or 188 with no exchange running, and the module dropped and counted it, as it does for an event outside an exchange (read in source, [wpa3-sae.md](wpa3-sae.md)). Which of the two events it was is not known, and neither is why the firmware sends one on a WPA2 network. Open.
- **One cycle without kernel log lines.** Address and ping were fine in that cycle. Cause, read on the board: `newsyslog` from cron turned `/var/log/messages` over at the full hour, in the middle of the cycle ("turned over due to size>1000K"). The module lines of the cycle, its successful join included, are in the rotated `messages.0.bz2`, and the line count taken before the load pointed past the end of the new file. `tools/join-summary.sh` now reads the rest of the rotated file in that case, and `tools/sae-test.sh` also counts a cycle as joined when it had an address.

Not run: B3 to B5 (they need a WPA3 access point), the exchange itself, `sdiob`.

### Pi 5: reload gate, monitor, signal survey and access point (`0.22.21-t98`)

Pi 5 (FreeBSD 15.1-RELEASE-p7, GENERIC, `mmcbr`), module `0.22.21-t98` built on the board (SHA-256 `eaf1720baf9fdb3e8c03faa4558a2dbebc7fe7ec5a55b79caf0c2471772bc189`, the same as the build on the Pi 4), country GB. The Pi 4 and the Pi 3 Model B ran `0.22.21-t98` as the stations of the access point. All results are measured unless marked inferred; 0 panics and 0 restarts on any of the three boards.

- **Reload with the network (`tools/reload-test.sh`, 20 cycles).** 20 of 20 reached `net80211`, got an address and were associated; 20 of 20 unloads. The first join succeeded at the first attempt in 10 of 20 cycles; in the other 10 it timed out at authentication and joined at attempt 2 or 3, after 3 to 9 s. Ping 50 of 50 in 18 cycles, 49 of 50 and 48 of 50 in two. `scan_noise_odd` was 0 in 20 of 20 `counters:` lines.
- **Monitor interface (`hw.cywfm.monitor` 1).** 5 of 5 create and destroy cycles. In 10 s radiotap captures channel 36 had frames in 5 of 5 cycles (593 to 2511), every one with a signal field. Channel 11 had frames in 3 of 5 cycles (0 to 10); the scan there lists 2 BSS, so a quiet channel is the likely reason (inferred). Against a known transmitter, the Pi 3 Model B as access point on channel 6, two 30 s captures held 273 and 287 of its beacons, against about 293 expected; on channel 1 the home access point's beacons were 282 of about 293, twice.
- **`tools/rf-survey.sh scan`.** The script parsed the real `ifconfig -v wlan0 list scan`, the 5 GHz row included, in 8 of 8 runs. An associated `wlan0` is read once without a new scan; `CYWFM_SCAN_FORCE=1` scans and the link stays. `CYWFM_SCAN_WAIT` 0 against 4 gave the same rows in 3 of 3 runs each; only 2 BSS are in range, so this is no evidence for changing the default.
- **`tools/rf-survey.sh monitor`.** Channels 1 6 11 36 40 44 48, 5 s dwell: 7 of 7 channels visited, 1260 frames, all with a signal. The board was back on the network 2 s after the restore.
- **Access point without a client (`tools/hostap-test.sh`).** Open on channel 6, WPA2-PSK on channel 1 (`hostapd`), open on channel 36, and 3 of 3 interface cycles: the BSS started and stopped cleanly in all four runs.
- **Access point, 5 GHz, channel 36, the Pi 4 as station.** Open 3 of 3 joins and WPA2-PSK (CCMP) 3 of 3 joins. Ping 100 of 100 in both directions in each of the six joins. Association after 3 to 5 s.
- **Access point, 2.4 GHz, channel 6, the Pi 3 Model B as station.** Open 5 of 5 joins, pings from the station 92 to 96 of 100 and from the access point 89 to 97 of 100. WPA2-PSK (CCMP) 4 of 4 joins, 96 to 97 and 94 to 95 of 100. The lost pings were not investigated; the pings ran in both directions at once.
- **Access point, two stations at once on channel 6 (the Pi 3 Model B and the Pi 4), one run each.** Open: 6 of 6 joins, pings 76 to 97 of 100 (Pi 3 Model B) and 50 to 92 of 100 (Pi 4). WPA2-PSK: the Pi 3 Model B joined 3 of 3 and answered 95 to 96 of 100. The Pi 4 joined 3 of 3 but had 0 of 20 pings in two of the three joins and 40 to 87 of 100 from the station to the access point. That link was unstable; the cause was not investigated ([limits.md](limits.md)).

Not run: the Pi 4 alone as a 2.4 GHz station of the Pi 5, 40 and 80 MHz, DFS, a second interface, `sdiob`.

### Pi 5: IPv6 as a station (`0.22.11-t88`)

Pi 5 (FreeBSD 15.1-RELEASE-p7, GENERIC, `mmcbr`), the module `0.22.11-t88` that the card loads at boot, station on the home network with IPv6 on. All results are measured unless marked inferred.

- **Addresses.** `wlan0` had a link-local, a global and a ULA address, from the router's advertisements.
- **`ping6`.** To the router 19 of 20 (link-local address) and 18 of 20 (global address); to an address outside the LAN 20 of 20.
- **Removing `wlan0` with IPv6 on.** `wlan0` was destroyed about 28 times in these runs and the `ip6_output()` panic ([Pi 3 Model B](#raspberry-pi-3-model-b)) did not occur. That IPv6 was active at each destroy is inferred from `rc.conf`, not logged.

### All boards: debug-on load time (`0.22.10-t87`)

With `hw.cywfm.debug` 1 the per-command debug lines (one per CMD52 or CMD53) are not printed while the firmware and NVRAM are written and read back. One summary line per image replaces them: `image of N bytes written in about M CMD53 writes; per-command lines are off during the download and the read-back`. A failed command still gets its line, on both bus layers. Cause (read in source, timing measured): the download sends one CMD53 per 64 bytes, about 7000 to 9700 commands, and each printed a line through the synchronous kernel console. Measured with debug on, `0.22.9-t86` against `0.22.10-t87`:

| Board | `kldload` wall time | "written in" | read-back | version and board line in `dmesg` |
| --- | --- | --- | --- | --- |
| Zero 2 W (3 + 3 loads) | 75.0 s to 4.2 s | 35683 ms to 237 ms | 35680 ms to 235 ms | 0 of 3 to 3 of 3 |
| Pi 4 (new module only, 2 loads, built from `0.22.11-t88`) | 4.4 s | 273 ms | not recorded | 2 of 2 |

The summary line appeared once per load with debug 1 on the Zero 2 W and the Pi 4 and not with debug 0. The download with debug 0 is unchanged on the Zero 2 W (234 ms). Builds: Zero 2 W 0 warnings; Pi 4 `mmcbr` and `sdiob` 0 warnings (`sdiob` compiled only).

## Reporting a run on another board

Read the warning in the [README](../README.md) first: load the module only on a machine you can reach physically and whose uptime does not matter. On a board without a profile, start with the report of `tools/board-report.sh` (section above) and put it into an issue (template "Board report") or into the description of a pull request that adds the profile.

On a board with a profile, `tools/self-test.sh` does one run and writes it up:

```
sh tools/self-test.sh > test.md                      # the module as it runs now
sh tools/self-test.sh -m driver/cywfm.ko -c GB > test.md   # load it first, country for a new wlan0
```

| Step | Passes when |
| --- | --- |
| Board profile | the module knows the board; without a profile nothing is loaded. On a board without a device tree the report of `board-report.sh` is the SMBIOS one; without a report the row says `skipped: no device tree; module reports board X` and passes when the module (already loaded) names the board |
| Module, bring-up | loaded (or loads), stage `net80211` |
| Scan | at least one network; counted per band. On a `wlan0` that is already associated no scan is started (the supplicant would leave the channel to look at the other band and the link would drop for seconds): the row counts the list net80211 holds, and reads `skip` when that is empty |
| Association, address, ping | only on a `wlan0` that is already associated: an IPv4 address, 20 of 20 pings to the default router |
| Error counters | every drop, error, timeout and lost-sequence counter of `hw.cywfm` is 0. `ctl_fw_errors` is judged only when the run loaded the module itself (`-m`); on a board that was already running it is shown with its change during the run and not judged, because the firmware answers the scans `wpa_supplicant` asks for during a join with "busy" (errno 16) and the module counts each answer |
| Unload | a module the run loaded unloads again (`-k` keeps it and the `wlan0` it created) |

The run joins no network by itself: start `wpa_supplicant` first, or run it on a board that associates at boot, to cover the last rows. The report holds no network name, passphrase, MAC or IP address; it ends with `sysctl hw.cywfm`, the module's kernel messages and the board report. Exit status 0 when no step failed. Host tests use stub commands (`tests/test_self_test.sh`); board runs are in [test-matrix.md](test-matrix.md).

Without the script, a report is useful with:

- `sysctl hw.fdt.model` and `uname -a`,
- `sysctl hw.cywfm` after `make load` (the stage reached, `chipid_reg`, `cores`),
- the module's lines from `dmesg`.

Remove serial numbers and mask MAC addresses.
