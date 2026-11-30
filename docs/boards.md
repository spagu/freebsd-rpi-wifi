# Boards and Wi-Fi chips

Which Raspberry Pi boards carry which Wi-Fi chip, and on which of them `cywfm` has been run. One row counts as tested only with a run on that board; everything else is open. Features and run keys are in [test-matrix.md](test-matrix.md).

On every board the chip is wired to the SoC over SDIO. "Kernel" is the kernel configuration the module runs on: GENERIC means the stock kernel, with no rebuild and no patch.

The chip of every board other than the Pi 4 Model B, the Pi Zero 2 W and the Pi 5 Model B is listed from public descriptions and is **unverified** here: it was not read from a chip ID register by this project. Remove the mark only together with the evidence (`sysctl hw.cywfm.chipid_reg` from that board).

| Board | Wi-Fi chip | Bands | Kernel | FreeBSD 15 | Tested |
| --- | --- | --- | --- | --- | --- |
| Pi 4 Model B Rev 1.4 | CYW43455 (`0x4345` rev 6, read from the chip) | 2.4 and 5 GHz | GENERIC | arm64, 15.0 and 15.1 | **yes**, 15.0 and 15.1; newest run `0.22.1-t77`. See [Raspberry Pi 4 Model B](#raspberry-pi-4-model-b) |
| Pi 4 Model B, other revisions | CYW43455 **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Compute Module 4 (wireless variants) | CYW43455 or CYW43456 by variant (the firmware repository carries files for both) **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Pi 400 | CYW43456 (`0x4345` rev 9) **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no; chip selection and firmware fetch are in the module, never run |
| Pi 3 Model B+, 3 Model A+ | CYW43455 **unverified** | 2.4 and 5 GHz | GENERIC | arm64 | no |
| Pi 3 Model B | CYW43438 (43430 family) **unverified** | 2.4 GHz | GENERIC | arm64 | no |
| Pi Zero 2 W Rev 1.0 | 43430 family (`0xa9a6` rev 1, read from the chip; the board's device tree names the firmware `brcmfmac43436s-sdio` for it) | 2.4 GHz | GENERIC | arm64, 15.0 and 15.1 | **yes**, 15.0 and 15.1; newest run `0.22.1-t77`. Needs `dtoverlay=mmc` removed from `config.txt`. See [Raspberry Pi Zero 2 W](#raspberry-pi-zero-2-w) |
| Pi Zero 2 W, other revisions | 43436 or 43430, by board revision **unverified** | 2.4 GHz | GENERIC | arm64 | no |
| Pi 5 Model B | CYW43455 (`0x4345` rev 6, read from the chip) | 2.4 and 5 GHz | GENERIC, started through UEFI firmware (the controller is driven by `sdhci_acpi`) | arm64, 15.0 boots through UEFI firmware (ACPI) | **yes**, 15.0, stock GENERIC; newest run `0.22.1-t77`. See [Raspberry Pi 5](#raspberry-pi-5) |
| Compute Module 5, Pi 500 | CYW43455 **unverified** | 2.4 and 5 GHz | not tried | arm64, not checked | no |

Facts below that come from runs of modules older than `0.22` are stated as properties of the board, the firmware or FreeBSD. They were measured on those older modules and not repeated on the current one; the run records are in the git history.

## What a new board needs

The module knows boards by the first `compatible` string of the device tree root (`driver/cywfm_board.c`): the Pi Zero 2 W, the Pi 5 family (not run), and the Pi 4 Model B, whose profile every other board gets. What another board is expected to need, none of it tried:

- **Same chip, same SoC family (Pi 3 B+, 3 A+, CM4, other Pi 4 revisions):** the NVRAM file named after the board, and a check of the controller pins and the chip's power line, which the module switches itself (`hw.cywfm.manage_pins`). The shared interrupt of Finding 4 ([hardware.md](hardware.md)) was established on the Pi 4 only.
- **CYW43456 (Pi 400, some Compute Module 4 variants):** chip ID `0x4345` at revision 9, against revision 6 on the Pi 4; OpenBSD `bwfm(4)` and Linux `brcmfmac` tell the two apart the same way (read in source). The module selects by revision (`driver/cywfm_chip.c`), names the chip `CYW43456` in `hw.cywfm.chip_name`, asks for `brcmfmac43456-sdio` files and logs that the chip is untested. `tools/fetch-firmware.sh -c 43456` fetches the three files (firmware 7.45.96.252) with checked SHA-256 sums. **Not tested:** no such chip has been run, the files have never been loaded, and its card ID is not known here. RAM base and start path are the same in both reference drivers. Still open: pins, power line and NVRAM of the board.
- **43430 family (Pi 3 B; the Zero 2 W runs, see below):** the start path for a chip with an ARM Cortex-M3 and a separate memory core is in the module (`driver/cywfm_cm3.c`) and has run on the Zero 2 W. Chip `0xa9a6` rev 1 on a board the module does not know gets the Pi 4's pin handling and the file names `brcmfmac43430-sdio`: both are **not tested**, and the Pi 4's pin handling sets GPIO 48 to 53 to inputs, which is wrong for a board whose SD card is on those pins. Such a board needs a profile in `driver/cywfm_board.c` (pins, power line, order of the power-up, firmware files) before a load. Frames, commands, events and the data path are the same protocol.
- **Pi 5 family:** the Pi 5 Model B runs, see below. The Compute Module 5 and the Pi 500 have the same SoC, but nothing was read from such a board: their SMBIOS product names are not in the table, so without a device tree they get the default profile and stop at the controller lookup. `hw.cywfm.board="raspberrypi,5-model-b"` makes the module treat one as a Pi 5 (**not tested**).

## Boards that are not Raspberry Pis

The same chip families are sold as ready-made SDIO modules and sit on single-board computers with other SoCs. **Unverified:** no such board has been looked at here, and which board carries which chip has to be read from the chip (card ID, chip ID register), not from a product page.

What decides whether such a board is a candidate is the SDIO host controller, not the chip. The route on GENERIC has run on two controllers: the BCM283x/BCM2711 Arasan controller (Pi 4, Zero 2 W) and the Pi 5's controller as the stock kernel drives it (`sdhci_acpi`). On another SoC it has not been tried; it needs FreeBSD's own driver for that SoC's controller and a board profile, plus the board's NVRAM file. The other way, the kernel's SDIO bus (`sdiob`, kernels with `options MMCCAM`), is in the sources and has run on the Pi 5 up to the chip ID only ([pi5.md](pi5.md)). `tools/board-report.sh` reports such a board as "another controller type".

## Raspberry Pi 4 Model B

Pi 4 Model B Rev 1.4, FreeBSD 15.0-RELEASE-p13 and 15.1-RELEASE-p7, GENERIC arm64, firmware 7.45.286. The module profile (`driver/cywfm_board.c`) is the default one: Arasan controller on GPIO 48 to 53 in the device tree, the SD card on EMMC2, `WL_ON` on the firmware expander, the card pins freed by the module (`freeCardPins`).

- **Shared interrupt (measured on older modules, read in source).** The Wi-Fi controller and the SD card controller share one interrupt line (`gic0,s126` in `vmstat -i`; `tools/board-report.sh` reports `sharedIrq`). The module installs a status filter (`hw.cywfm.irq_fix`, default 1) and it hid data bits in every load tested: 96 to 114 reads filtered right after a load, 130 to 914 per load cycle, with the SD card writer of `tools/irqfix-test.sh` running and never stalling. With `irq_fix=0` the module stops at stage `func2` by design: the poll thread refuses to start without the filter. `sys/dev/sdhci/sdhci.c` and `sys/arm/broadcom/bcm2835/bcm2835_sdhci.c` are identical in 15.0 and 15.1 (compared on the board).
- **Bus clock.** The controller's base clock is 250 MHz. `hw.cywfm.bus_hs=1` runs the bus at 41.67 MHz (250 MHz divided by 6); at 5 GHz TCP rose from 34 to 39 Mbit/s to 47 to 49 towards the board and from 40 to 44 to 53 to 57 from it, at 2.4 GHz nothing changed. The tunable stays off by default ([bus-high-speed.md](bus-high-speed.md), section 10).
- **First join after a load (open, measured on older modules).** The first join after a module load ends in an authentication timeout of about 775 ms in about half of the loads at 2.4 GHz (38 of 80 loads, 48%); later joins of the same load fail about 20%, and a booted module without a reload about 10%. At 5 GHz most joins fail with no acknowledgement of the authentication frame. In every failed first join the firmware's counters show the access point acknowledged the request at the MAC layer and sent no authentication response. Neither the settings that `brcmfmac` and `bwfm(4)` send at start, nor a join without the radio down and up, nor sending or withholding a disassociation at unload, nor 30 s between unload and load changed the rate; three `wpa_cli` disconnect and reconnect rounds before the unload did (5 of 37 failed). The Pi 5 shows the same event ([Raspberry Pi 5](#raspberry-pi-5)); the Zero 2 W did not. No cause is known; nothing became a default.
- **Data stopped by the firmware (open, README known limit).** Rarely, at 2.4 GHz, a few seconds to half a minute after the keys are installed, the firmware sets the flow control mask to `0xff` and never releases it: no frame in either direction, the control path still answers, and the link stays "associated". It was seen on a module without a guard in 4 of 4 joins at 2.4 GHz channel 11 on one day and never at 5 GHz. The stall guard (`hw.cywfm.fc_stall_ms`, default 10000) ends it: in one real stall the guard fired 10009 ms after the first queued packet and the link was back 36 s after the stop. With `fc_stall_ms` 5 (a test value) it fired on ordinary millisecond stops of TCP, so 5 is not a setting to keep. The guard recovers and does not prevent; the cause in the firmware is not known ([net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard-2026-11-29)). A 70 minute passive hold on a module with the guard saw no stall (839 of 840 pings).
- **Busy answers to scans.** While a join runs, `wpa_supplicant` asks for scans and the firmware refuses each with error -16 (busy). The module logs `scan N not started: errno 16` and counts `scan_busy`; this happens at the network start of `rc.conf` and is why `tools/self-test.sh` does not judge `ctl_fw_errors` on a running board.
- **Stale routes after a FIB move (FreeBSD).** An IPv4 address set while an interface is in routing table 0 leaves its routes there when the interface moves to FIB 1 (`ifconfig wlan0 fib 1`); the next interface gets the lease and cannot set the address (`SIOCAIFADDR: File exists`). Reproduced without the module on a `lo1` interface. The test kit removes the address first; the kernel behaviour is written up in [freebsd-bug-fib-stale-routes.md](freebsd-bug-fib-stale-routes.md).
- **Firmware counters.** `rxerror` and `rxnobuf` rose by the same amount in every TCP run towards the board (read with `fw_get=counters/x`, [sysctl.md](sysctl.md#the-counters-answer)), while the module's `rx_errors` stayed 0. What the firmware counts there is not decided. The firmware has no ND offload: it answers `nd_hostip_clear` with -23 (unsupported) and the module asks once per load (`offload_nd_absent`).
- **Chip reset at unload.** With `keep_power=1`, `unload_reset` 1 (error 60 at the reset write) and 2 (watchdog, error 0) were followed by a load that the chip answered, unlike the Pi 5. With the default `manage_pins` the reset code is not reached because the load power-cycles the chip.

### Pi 4: access point without a client, run ap5 (`0.22.0-t76`)

Pi 4 (FreeBSD 15.1, GENERIC), `mmcbr`, as access point for the first time, 40 minutes, country GB. No client station was on air, so no join, no traffic and no scan from another board ran. Runs on the boot module by the tester's mistake are not results of this version.

- **Open BSS.** `ifconfig` alone: start 1 of 1, stop clean.
- **Start gate, `hostapd` with WPA2-PSK, `debug` 0.** 5 fresh vaps, on each a first `hostapd` start, its stop, a repeat start and its stop. First starts 5 of 5, repeat 5 of 5; an open BSS after `hostapd` stopped 0 of 10; `ap_bss_failed` 0 to 0. At each of the 10 stops the log has `BSS stopped`, `BSS not started: wlan0 is not up and running (net80211 dropped its stop)` and `BSS not started: wlan0 to INIT`; `BSS not restarted open` 0 of 10.
- **The same with `debug` 1.** 6 and 7 WPA2-PSK starts in two runs, 0 open. The kit's counts are unusable: the starts took 24 s and 39 s, longer than its 20 s window; the cause of the delay is not measured.
- **Open BSS twice on one vap.** 2 of 2.
- **Vap cycles.** Create, WPA2-PSK start, destroy, 15 times (patched kit copy): 14 of 15 started. The 15th logged `ifconfig: unknown/undefined channel number 6` right after create, then `ap: no fixed channel: automatic channel selection is not supported`, `ap_bss_failed` 0 to 1. A race between create and the channel table, in the kit or in the driver: not decided.
- **5 GHz.** Channel 36, WPA2-PSK: started 2 of 2, chanspec 0xd024, 20 MHz.
- **Mixed WPA/WPA2.** CCMP in both elements: started 2 of 2.
- **Hidden SSID.** Start with the firmware's `closednet` 1 (patched kit copy; the kit's `-H` did nothing for plain `ap`): 1 of 1.
- **`ap_hide_live` 1.** 3 hides and 3 unhides on the running BSS: `ap_hide_live_sent` 0 to 6, failed 0, no BSS restart; the beacon was not checked.
- **Whole run.** `fc_stalls` 0 and `ctl_fw_errors` 0 throughout, no SDHCI error, no panic, the board never restarted.

The start gate is measured on the Pi 4, but this run did not show the defect it answers: the log lines show the gate stopping the start, not what the module would have done without it. Not run: a client of any kind (stop and start with a client, vap cycles with a client, TCP, unload with the vap up), 40 and 80 MHz, DFS, a second interface.

### Pi 4: monitor interface, runs mon3 and mon4 (`0.22.1-t77`)

Pi 4 (FreeBSD 15.1 GENERIC), `mmcbr`, `hw.cywfm.monitor` 1 unless noted. Run mon3 used the module `0.22.1-t77`; run mon4 used a later commit (419733a) that reports `0.22.1-t77` and holds the monitor code of `0.22.2-t78` for the CYW43455. The chip prefixes every received frame with a 64-byte receive status header; mon3 took it for the frame (1317 of 1317 frames undecoded), mon4 parses it ([monitor-mode.md](monitor-mode.md), section 8.11).

- **Default (mon3).** `hw.cywfm.monitor` 0, `wlanmode monitor`: refused 1 of 1; the station joined on channel 11, ping 20 of 20.
- **Channel 11, 20 s, mon4.** `tcpdump` on the monitor interface: 1006 frames, 373 beacons decoded, `[|802.11]` 0, a signal on 1006 (-82 to -41 dBm), a rate on 1002, 2462 MHz on all, FCS right on 1006 of 1006.
- **Channel 36, 15 s, mon4.** 2587 frames, 138 beacons, a signal on 2587 (-85 to -40), a rate on 2585, 5180 MHz, FCS right on 2587 of 2587. `tcpdump -v` printed no `bad-fcs`.
- **Counters, mon4.** Delivered 3701, `no_signal` 0, `ctl14` 883, `ctl10` 0, all `hdr_*` 0, `ctl_fw_errors` 0, `fc_stalls` 0.
- **`channel 6 up`.** mon3: the channel landed on 1 in 2 of 6 loads, `chan_errors` 0. mon4: 0x1006 read on 3 of 3 loads, each with 2 channel table writes and 2 moves. That does not show the landing on channel 1 gone.
- **5 GHz channels (mon3).** Channels 36, 100, 52, 120 accepted (chanspec 0xd024, 0xd064, 0xd034, 0xd078), frames on channel 36 only; 149 refused.
- **Widths (mon3).** `36/40` and `36/80` accepted by `ifconfig`; the chanspec stays 0xd024 (20 MHz).
- **Cycles and mode 3 (mon3).** 5 create, capture, destroy cycles clean; mode 3 equal to mode 1; the station was back, ping 20 of 20.
- **Hold (mon3).** 900 s on channel 11: ping 900 of 900, `fc_stalls` 0, `flow_stops` 0.
- **Join log of the first step (mon3).** `join failed: authentication status 2 (timeout)` twice per BSSID and `set escan: firmware error -16 (busy)` 54 times; the join still worked.
- **Way back (mon4).** Down, destroy, station join: clean, ping 20 of 20.

No panic and no restart. Open: a torn radiotap channel field between the channel task and the poll thread (not seen); the Pi 5 was not run.

### Pi 4: build (`0.22.2-t78`)

Built on the Pi 4 against the FreeBSD 15.1 tree for `mmcbr` and `sdiob`: 0 errors, 0 warnings. Not loaded from this commit on any board; `make test` is green. Compiled only: the monitor frame format per chip for the BCM43430 family (frames without the FCS), the channel table writer, `wpaie` on every join, the join element check and the two AP join lines. The monitor code for the CYW43455 ran as commit 419733a (run mon4).

## Raspberry Pi Zero 2 W

Zero 2 W Rev 1.0, FreeBSD 15.0-RELEASE-p13 and 15.1-RELEASE-p7 GENERIC arm64, over the serial console.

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

### Zero 2 W: monitor interface, runs zm1 and zm2 (`0.22.0-t76`)

Zero 2 W, FreeBSD 15.1 GENERIC, `mmcbr`. zm1 ran `0.22.0-t76` (commit eae88ca), built on the board with 0 warnings. zm2 ran commit 6d3a834, which still reports `0.22.0-t76`; its monitor code is that of `0.22.1-t77`. No station during the monitor phases.

- **Default (zm1).** `hw.cywfm.monitor` 0, `wlanmode monitor`, then a station join: refused 1 of 1 (net80211's `cywfm0: MONITOR mode not supported`); the station joined, ping 20 of 20.
- **Mode 1 (zm1).** Channel 6 for 30 s delivered 46 frames; channel 11 for 15 s, 640 frames with 141 beacons, all decoded. Over the run 923 delivered (mgmt 405, ctrl 233, data 285); every error counter and `ctl_fw_errors` 0; `ctl14` 192, `ctl10` 0; `beacon_odd` 0 of 198; `len_max` 630.
- **Channel while up (zm1).** Channels 6, 1, 11: chanspec read back 0x1006, 0x1001, 0x100b; `chan_errors` 0, `chan_same` 216, `chan_other` 0.
- **Teardown (zm1).** Create, capture, destroy, unload: clean, 5 of 5 cycles. Mode 3 accepted, no difference in frames or counters. The station pinged 20 of 20 after mode 1 and after mode 3. The poll thread took 0.30% of a CPU; no per-frame log lines.
- **Radiotap FCS flag and signal, 20 s, channel 11 (zm2).** 981 frames, 206 beacons, no `[|802.11]` line, `dBm signal` on 981 of 981 (-100 to -39). With `-v` for 10 s: 1212 frames, a signal on 1198; the other 14 were protected QoS data frames with bytes 2 and 3 at 0.
- **Counters at down (zm2).** Delivered 3145, `signal` 3108, `no_signal` 37, `ctl14` 761, `ctl10` 0, `beacon_bcast` 393, `beacon_odd` 0, `chan_other` 0, `len_max` 1546, `mon_rx.refused` 1; `trunc`, `too_long`, `no_mbuf`, `ctl_fw_errors` 0. The way back (down, destroy, station join) was clean, ping 20 of 20.
- **FCS check of the zm2 captures.** Each frame's last 4 bytes against a CRC-32 of the rest: right on beacons 302 of 302, probe requests 10 of 10, ACKs 434 of 464, block acks 43 of 72, data 150 of 164; wrong on probe responses 0 of 117, RTS 0 of 404, CTS 0 of 143, null data 0 of 269, QoS data 0 of 137.

The firmware writes the signal over the duration field, so the driver puts 0 there, and the FCS of a frame whose real duration was not 0 does not match. The later analysis of the four captures (3280 frames of zm1 and zm2, measured on the captures, [monitor-mode.md](monitor-mode.md) 8.3) shows it: every frame verifies with exactly one value in bytes 2 and 3, each class with its real duration; frames whose bytes arrived as 0 had real durations of 48 or 84 µs. The zm1 line "QoS data 69 of 73" counted plain group-addressed data frames, a label error in the checker. With the radiotap FCS flag set, a reader that verifies the FCS marks those frames bad, though `tcpdump -v` printed no `bad-fcs` in these captures. `0.22.2-t78` passes the frames without the FCS and clears the flag (host-tested and compiled, not run on the Zero 2 W). A trap: `ifconfig wlan0 create wlandev cywfm0 country GB wlanmode monitor` creates a station interface and prints `wlanmode: bad value`; `wlanmode monitor` must come right after `wlandev`. Not run: the Pi 5, a station beside the monitor interface.

### Zero 2 W as access point, Pi 5 as station: run ap6 (`0.22.1-t77`)

Module `0.22.1-t77` (`mmcbr`), built clean on both boards, 57 minutes, 2.4 GHz, country GB. Access point: Zero 2 W (FreeBSD 15.1, GENERIC). Station: Pi 5 (FreeBSD 15.0, GENERIC). Neither board restarted.

- **Start gate, WPA2-PSK, runs a1 and a2.** On each fresh vap a first `hostapd` start, its stop, a repeat start and its stop; 5 vaps per run. a1: first starts 4 of 5, repeat 5 of 5; a2: 5 of 5 and 5 of 5. An open BSS after `hostapd` stopped: 0 of 10 in both. `ap_bss_failed` 0 to 0. Gate lines in a2: not up 10, to INIT 10, not restarted open 0.
- **The missed first start (a1).** The BSS never started on that attempt: the radio went down 54 ms after it came up, the gate line was logged, and nothing ran until the kit restarted `hostapd` after its 8 s limit. Cause read in the source: net80211 ignores an interface-up while the vap's queued stop to INIT has not run ([hostap-net80211.md](hostap-net80211.md), section 1.6). A finding; not fixed.
- **Scans of the Pi 5 from a fresh vap.** The SSID was listed 10 of 10 with the BSS up and 0 of 4 inside the stop windows. `BSS start waits` lines: 2 per first start in 7 of 8 (SSID not set yet, then element not delivered yet), 1 per repeat.
- **WPA2 join, ping and kicks.** The AP line says WPA2; ping 17 of 20 and 7 of 20 (the loss between these two boards, see the Zero 2 W section); 3 kicks, 3 removal lines, `ap_kicks` 1 to 4.
- **First RSN join (open).** Every first join failed once, 5 of 5: `hostapd` logged `WPA IE from (Re)AssocReq did not match with msg 2/4` and sent deauthentication with reason 2; the second attempt 12 to 15 s later joined. The request's RSN capabilities are 0x000c, message 2 has 0x0000. WPA-element and WEP joins associated in 3 s, 7 of 7. Cause read in the source: `wpa_supplicant` on FreeBSD never receives the request's elements (`driver_bsd.c` sends `EVENT_ASSOC` without data), so no change in the driver alone fixes it. That the station's firmware writes 0x000c is inferred, not proven; the join element check of `0.22.2-t78` (`join_ie_differs`) will show it (compiled, not run; [net80211-design.md](net80211-design.md)).
- **Mixed TKIP in both elements.** The RSN client joined (ping 17 of 20, 18 of 20) and the WPA client joined in 3 s (17 of 20, 19 of 20).
- **WEP.** WEP-104 with an open key joined, ping 18 of 20, AP label WEP, no WPA or RSN element in the request. WEP-40 with a shared key joined, ping 20 of 20. WEP-104 with a shared key was not run.
- **K1 to K5, K7, K8.** Pass as defined. K5: 223 of 250 and 199 of 215 pings in 5 min, longest lost run 5 s, 5 group keys installed, MIC errors 0. Loss bursts near the first two rekeys cannot be told from the 7 to 17% baseline loss of this link.
- **`ap_hide_live` 0.** `hidessid` on the running BSS restarted it (`ap_gen` 1 to 3); the client was gone for 4 s and 3.5 s.
- **AP join line.** Cut by another line in 14 of 14 (the arm64 kernel prints in pieces of 128 bytes); split in `0.22.2-t78` (compiled, not run).

Not run: WEP-104 with a shared key, the sequence TKIP join then WEP join without a reload, TCP, 5 GHz, 40 and 80 MHz, DFS, a second interface.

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

**Checked against:** two captured device trees. For the Zero 2 W the report gives SoC GPIO 41, card pins left alone, separate interrupts and both firmware entries; for the Pi 4 the expander line, freed card pins and the shared interrupt: the values of the module's own profiles (`tests/test_board_report.sh`, made-up device trees for boards without a profile). It has run on the Pi 4, the Zero 2 W and the Pi 5 (the Pi 5 through SMBIOS; board-report cells in [test-matrix.md](test-matrix.md)); the Pi 3 Model B row above is still from public descriptions.

## Raspberry Pi 5

Pi 5 Model B (8 GB), FreeBSD 15.0-RELEASE GENERIC arm64, module built on the board. Steps to repeat: [pi5.md](pi5.md).

**The system.** The 15.0 `RPI` image has no boot files for this board. With the three files of the UEFI firmware release v0.3 for the Pi 5 (`RPI_EFI.fd`, `bcm2712-rpi-5-b.dtb`, `config.txt`) on the FAT partition it boots the image's own loader and kernel from the SD card. The kernel runs on ACPI; there is no device tree, so the module knows the board by its SMBIOS product name (`raspberrypi,5-model-b`).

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
| Controller | 200 MHz base clock, 8 bit capable, capability register `0x55eec832`; 50 MHz is 200/4 exactly, 25 MHz is 200/8. At 50 MHz the firmware download takes 149 to 151 ms against 216 (31% less) |
| net80211 | `cywfm0`, 11 channels at 2.4 GHz and 25 at 5 GHz before the country is set |

**Chip power across loads (measured on older modules).** The chip keeps its power between loads, and a module that left the firmware running at unload got `no answer to CMD5 (error 60)` on every later load until the board restarted. In that state the chip answers register reads with zeroes, ignores the I/O reset and does not wake through the sleep register. The module therefore halts the chip's CPU at unload; the next load finds a chip that answers, but the HT clock and "function 2 ready" of the firmware before are still set, so the module waits for the first interrupt of the new firmware before it sends anything (54 to 74 ms). After the halt the chip does not sleep: the sleep CSR reads `0x3`, the HT clock runs and the PMU keeps the same resources up as during operation.

**Resets end the chip's SDIO side (measured on older modules, read in source).** `hw.cywfm.unload_reset` 1 (SDIO core reset) and 2 (chip common watchdog) were each followed by a load with no answer to CMD5 until the board restarted (value 1: the reset write itself got no answer, error 60). After 1 only the halted CPU or the backplane behind the reset core could release it; after 2 the host sequence is the one that works after a boot. Linux resets this chip by a power cycle of the slot (`WL_ON`), never by a watchdog. Firmware v0.3 raises `WL_ON` (GIO pin 28) once at boot and gives the OS no handle on it: no power method, power resource, `_RST` or GPIO region for the Wi-Fi slot in the ACPI tables (measured), and no GPIO device in FreeBSD. The default 0 stays; the two values are useful only to look at what the chip does after a reset ([pi5.md](pi5.md#resets-and-the-power-line)).

**Silent firmware after a reload (open, not seen since).** On early modules, a few seconds after the keys were installed the flow control mask went from 0 to `0xff` and stayed there, in 3 loads that followed the unload of the booted module. It was not seen in 23 in-place reload cycles and 0 of 6 restarts of the same case with a module that reads the chip state (`hw.cywfm.chip_state`), so it is looked for and not seen; whether it is gone or only rarer than one in six is not known. One restart of the board on that day did not come back at all, with no line of the new boot reaching the card.

**First join after a load.** The first join of a load failed in 60 of 97 loads at 2.4 GHz, every one an authentication timeout of 0.76 to 0.92 s (78% of the loads started by `rc.conf` at boot, 57% of reloads), and a join on the next channel succeeded almost every time. It is the event described for the Pi 4, at a similar or higher rate; nothing separates boot from reload, and the cause is open ([Raspberry Pi 4 Model B](#raspberry-pi-4-model-b)).

**5 GHz.** On some days the access point's 5 GHz network could not be joined from this board's place: 21 of 21 authentications without an acknowledgement at -81 dBm on channel 36 against -63 dBm on channel 11. That is a property of the position, not a result of the module.

**Card interrupt.** The host side exists for the `sdhci_bcm` controller only; with `card_intr=1` the module logs `card interrupt: controller sdhci_acpi1 has no status filter on this bus layer, polling only` and polls as with 0.

**Firmware offloads.** The firmware refuses `nd_hostip` and `nd_hostip_clear` (errno 45 / -23): this chip's firmware has no ND offload; the module notes it once per load (`offload_nd_absent`) and sends nothing more. `bus_sleep=1` finds the save/restore engine (chip common rev 51, PMU rev 27 in chip common); in a 30 min idle hold the chip slept 15 171 times and woke 15 170 times, with no wake timeout.

**The released binary.** `release/freebsd-15.0-arm64/cywfm.ko` predates the Pi 5 profile: it loads on this kernel and stops at stage `loaded` (`board unknown, handled as Raspberry Pi 4 Model B`, `no mmc bus on the Wi-Fi controller`).

**The other bus layer, `sdiob`.** On a kernel built from `GENERIC-MMCCAM` the module attaches as `cywfm0` on `sdiob0` and reads the chip ID (`0x15264345`, as on GENERIC) with two clean unloads; beyond that the board did not come back in two boots (stages `chipid` then `cores`, and all stages), with no trace on the card, so the stage that stops it is not known (README known limit, [kernel-stacks.md](kernel-stacks.md)). A restart that hangs by itself, as seen once with GENERIC, is a second explanation beside a hang in the module. What the kernel leaves undone that the module cannot do on this route (read in the sources):

- No power line: `sdio_if` has no call that switches the chip's `WL_REG_ON`, and on this board (ACPI, no device tree) there is no power sequence for the slot; the boot firmware powers the chip, and only a restart of the board resets it.
- 1 bit and 400 kHz for an SDIO-only card: `mmc_xpt` raises width and clock for memory cards only. The module can raise them itself through CAM (`sdiob_bus=1`, not run).
- No card interrupt: `sys/dev/sdio` has none; the module polls.
- No status of a command's answer: `sdiob` returns the data byte only.

**Notes for runs on this board.** The USB devices on the board disconnected and came back several times in one session; the power supply was not checked. The clock starts at the firmware's build date. The board has no clock battery: after some restarts the date was in 2024, and `make` then skips files that look older than the module, so set the date before a build. The SD card writer of `tools/irqfix-test.sh` stood still for 2 s now and then even with the module unloaded (5 pauses of about 2 s in 240 s): the card or its controller driver, not the module; `CYWFM_STALL_GRACE=N` gives the writer N more seconds.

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
