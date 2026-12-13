# sysctl reference

Everything the module exposes under `hw.cywfm`. `make status` prints it all. The module is built and tested on FreeBSD 15.1.

## Bring-up stages

`hw.cywfm.stage` names the last bring-up step that completed. A step that fails leaves the module loaded at the stage before it; unloading undoes the steps in reverse order. A missing firmware file is named in the log with the paths tried.

On bus `sdiob` the attach returns at once and the bring-up runs in a thread of its own, after a `kldload` too (compiled, never run). `hw.cywfm.stage` then moves while `kldload` has already returned.

`hw.cywfm.start` (read-only, `sdiob` only) says where that thread is:

- `waiting for root`: attach at boot, before the root file system is mounted.
- `running`.
- `done`: stage `net80211`.
- `stopped after <stage>` (`stop_after`), `failed after <stage>` (the log names the step) or `cancelled after <stage>` (an unload came first): how it ended early, with the last completed stage. The device stays attached in every case.
- `none`: no thread (bus `mmcbr`, where the bring-up runs inside `kldload`).

An unload asks the thread to end at its next completed stage and waits up to 60 s for it. A thread still inside a command after that makes `kldunload` fail with `EBUSY` and the log line `the start thread is still in the stage after <stage> after 60 s; not detaching, try again`.

| Stage | Meaning | Iteration |
| --- | --- | --- |
| `loaded`, `host`, `pins`, `powered` | controller found, pins switched, slot and `WL_ON` powered. On the Pi 5 `pins` appears only with `pi5_wl_on` 1 or 2 (the line checked, or cycled) | 1 |
| `cmd5`, `selected`, `identified` | card answered CMD5, CMD3 and CMD7, CIS read | 1 |
| `bus`, `func1`, `alp`, `chipid` | 4-bit bus at 25 MHz, function 1 on, backplane clock, chip ID read | 2 |
| `cores`, `halted`, `ram` | cores listed from the EROM, CPU halted (Cortex-R4) or held in reset (Cortex-M3), RAM size read | 3 |
| `firmware` | three files loaded, NVRAM packed | 4a |
| `download`, `started`, `ht`, `func2` | code and NVRAM written (and compared with `fw_verify`), CPU released, HT clock on, function 2 ready | 4b |
| `poll` | poll thread running | 5 |
| `settings`, `version`, `clm` | first settings accepted, firmware version and MAC read, regulatory blob loaded | 6 |
| `events` | event mask set | 7 |
| `net80211` | net80211 device `cywfm0` attached (iteration 8 ended at `ifnet`) | 9b |

## Tunables

`hw.cywfm.bus` (read-only) names the bus layer of the build: `mmcbr`, the classic MMC stack, or `sdiob`, kernels with `options MMCCAM`. `mmc_unit`, `manage_pins`, `keep_power`, `card_guard`, `irq_fix` and `pi5_wl_on` exist on `mmcbr` only. The stages `host` to `selected` do not appear on `sdiob`, where they are the kernel's work.

Set with `kenv` before `kldload`, or in `/boot/loader.conf`. Those marked *live* can also be changed while the module is loaded.

| Tunable | Default | Meaning |
| --- | --- | --- |
| `stop_after` | empty | end the bring-up after this stage; `identified` runs the iteration 1 path alone, `chipid` iteration 2 |
| `bus_width` | 4 | data bus width after identification, 1 or 4 |
| `bus_clock` | 25000000 | default-speed bus clock in Hz, capped at 25 MHz and at the host's maximum |
| `sdiob_bus` | 0 | bus `sdiob` only: 1 sets width and clock through CAM, 0 leaves the kernel's |
| `sdiob_block` | 1 | bus `sdiob` only: 0 keeps every CMD53 in byte mode |
| `board` | empty | board name in the device tree's spelling, for a machine booted without a device tree |
| `mmc_unit` | -1 | MMC bus on the Wi-Fi controller; -1 finds it by its device tree node |
| `debug` | 0 | log every command and frame, except the per-command lines of the firmware download and read-back, and more detail in join and EAPOL lines |
| `manage_pins` | 1 | the module switches the controller pins and cycles `WL_ON` itself, and restores them on unload ([boards.md](boards.md)) |
| `keep_power` | 0 | diagnostic: leave the slot powered at unload |
| `unload_reset` | 0 | diagnostic: reset after the CPU halt at unload (1 SDIO core, 2 chip watchdog); *live* |
| `pi5_wl_on` | 0 | Raspberry Pi 5, bus `mmcbr`: the module drives `WL_ON` itself or through gpio(4) (0 off, 1 check, 2 cycle); compiled, not run; read at load |
| `fw_verify` | 1 | read firmware and NVRAM back after download and compare |
| `card_guard` | 0 | hold the SD card controller during load and unload |
| `irq_fix` | 1 | filter the interrupt status that the stock `sdhci_bcm` driver passes to the generic handler |
| `poll_ms` | 10 | poll thread interval, 1 to 1000 ms; *live* |
| `poll_tx_ms` | 1 | interval while packets wait for a transmit credit, 0 to 1000 ms; *live* |
| `fc_stall_ms` | 10000 | flow control stall guard, 0 off, 1 to 2147483647 ms; a stall that outlives the guard's own re-join, with no data frame received since the port opened and no release of the data lasting 1000 ms, is reported as fault `stall`; *live* |
| `ctl_timeout_ms` | 1000 | wait for a firmware command's answer, 1 to 10000 ms; *live* |
| `ev_dump` | 0 | dump the next N event frames in hex (up to 1024 bytes each); counts down; *live* |
| `assoc_info` | 1 | read `assoc_info` and the association elements after an association |
| `pm` | 0 | power save mode sent with each join (0 off, 1 max, 2 fast) |
| `roam_off` | 1 | sent with each join: keeps the firmware from roaming by itself |
| `join_down` | 1 | 1: radio DOWN and UP before each join; 0: only before the first join after load; *live* |
| `leave_disassoc` | 1 | 1: `DISASSOC` to the firmware when the network is left; 0: none (diagnostic; the link down comes about 2 s after the leave, so `join_ie_rejoin` stops waiting for it after 1000 ms and its join then fails, measured); *live* |
| `leave_wait_ms` | 0 | wait after that `DISASSOC` before the next command, 0 to 2000 ms; diagnostic; *live* |
| `join_wait_ms` | 0 | wait after a join's `UP` before the join is sent, 0 to 2000 ms; diagnostic; the join of the `join_ie_rejoin` rejoin waits at least 1000 ms, the larger of the two; no help for the first join on the Pi 4 (measured, 20 loads); *live* |
| `join_ie_rejoin` | 1 | 1: a WPA or WPA2 association whose request carried another RSN or WPA element than `wpa_supplicant`'s is not reported; the station leaves, waits for the link down of the association left (at most 1000 ms) and 500 ms more, and sends the same join once more, at least 1000 ms after the join's `UP`; the second association is reported whatever its request holds, and no second rejoin comes before an association is reported; never for open or WEP; needs `assoc_info` 1; *live*; not measured on 15.1 with the default 1: the Zero 2 W and the Pi 4 as stations; 0 in `loader.conf` or with `sysctl` restores the earlier behaviour |
| `join_seq_burst` | 0 | 1: a probe burst of 1 to 16 probe requests on the join's channel before the first join after a load, then the join; the sequence counter of the 43455 restarts at each load and the burst is meant to move it; read at load, writable later but the first join is used up by then; compiled and host-tested, never run on a board; design input: [join-seq-scan.md](join-seq-scan.md) |
| `join_counters` | 0 | 1: log the firmware's frame counters that changed during each join; diagnostic; *live* |
| `init_set` | 0 | diagnostic: a mask of settings other drivers send at start; read at load |
| `mfp` | 0 | 1: offer 802.11w (management frame protection); read at load |
| `sae` | 0 | 1: WPA3-SAE joins with external authentication, when the firmware has the route and `mfp` is 1; 0: refused; read at load; compiled for both buses; run with 1 on the Pi 5 and the Zero 2 W without a WPA3 network, the external authentication itself not run ([wpa3-sae.md](wpa3-sae.md)) |
| `country` | empty | two-letter country code sent at load, before the channel list is read; wins over the firmware's own country in net80211's regdomain |
| `link_ms` | 1000 | interval of the link statistics read in state `RUN` (0 off, at most 60000 ms); *live* |
| `recover` | 0 | automatic restarts allowed per load after a fatal fault, 0 to 10; 0: none, the interface goes down with one log line; a `sysctl` write outside 0 to 10 is refused with `EINVAL`, a loader tunable outside it is read as 0; *live*; measured on the Zero 2 W and the Pi 4 |
| `ap_bssid_bcast` | 0 | access point: BSSID sent with `SET_SSID` (1 `ff:ff:ff:ff:ff:ff`, 0 zero); *live*; never run |
| `ap_sec_vars` | 0 | access point: 1 sets `auth`, `wsec` and `wpa_auth` as variables at a BSS start; *live*; never run |
| `ap_wme_off_always` | 0 | access point: 1 sends `wme_bss_disable` 1 for every RSN element; *live*; never run |
| `ap_regulatory` | -1 | access point: the `SET_REGULATORY` value sent at a BSS start, -1 none; *live*; never run |
| `ap_evcheck` | 1 | access point: which fields of `ASSOC_IND`/`REASSOC_IND` mean the firmware accepted the station; *live*; never run |
| `iface_create_ver` | 0 | second interface: the `interface_create` version sent; *live*; never run |
| `ap_scb_authorize` | 0 | access point, WPA2: 1 sends `SET_SCB_AUTHORIZE` or `SET_SCB_DEAUTHORIZE` to the firmware; *live*; never run |
| `ap_wide` | 0 | 1 offers 40 and 80 MHz channels at 5 GHz; the monitor interface took them on the Pi 4, the access point never ran; loader tunable only |
| `ap_hide_live` | 0 | access point: 1 applies `hidessid` to a running BSS without restarting it; *live*; run on the Zero 2 W with a connected client |
| `ap_up_retry` | 1 | access point: 1 starts again an interface-up that net80211 dropped, or a vap left in RUN with no BSS; 0 switches it off; run on the Pi 4 and the Zero 2 W; loader tunable only |
| `ap_cac_max` | 660 | access point on a radar channel (never run): seconds a start may wait for the channel to be in service, 0 no limit; *live* |
| `ap2_absorb` | 1 | second interface (never run): 1 absorbs net80211's parking of a vap; *live* |
| `ap2_follow` | 1 | second interface: 1 restarts the access point on the station's channel after a station join; *live*; never run |
| `ap2_stop_on_move` | 1 | second interface: 1 stops the access point's BSS before a station join on another channel; *live*; never run |
| `ap2_sta_override` | 1 | second interface: 1 sends `SET_PM` 0 and `roam_off` 1 with every station join; *live*; never run |
| `ap2_mpc_stop` | 1 | second interface: 1 sends `mpc` 1 at the stop of the access point's BSS; *live*; never run |
| `bus_hs` | -1 | high-speed bus: -1 the board profile decides (off on every board), 0 off, any other value on: switches card and controller to high-speed timing in a stage `speed` |
| `glom_rx` | 0 | aggregated receive frames: 1 takes aggregates of up to 32 frames |
| `f2_block` | -1 | function 2 CMD53 in block mode (`mmcbr`): -1 the board profile decides (off on every board), 0 off, any other value on; read at load |
| `card_intr` | -1 | card interrupt: -1 the board profile decides (on for the Raspberry Pi 4 Model B on `mmcbr`, off elsewhere), 0 off, any other value on: the chip's interrupt wakes the poll thread; `mmcbr` only |
| `bus_sleep` | 0 | bus sleep: 1 lets the chip sleep when the bus is idle |
| `bus_sleep_idle_ms` | 50 | bus sleep: idle time before a sleep, 0 to 10000 ms |
| `bus_sleep_check_ms` | 100 | bus sleep: how often a sleeping chip is woken to look, 1 to 10000 ms |
| `arp_offload` | 0 | firmware offloads, station mode: 1 lets the firmware answer ARP; *live* |
| `nd_offload` | 0 | firmware offloads: 1 does the same for neighbour discovery; *live* |
| `pkt_filter` | 0 | firmware offloads: 1 installs five receive filters; *live* |
| `mon_probe` | 0 | monitor probe M3: 1 lets `mon_set` send command 108 (`SET_MONITOR`); read at load |
| `monitor` | 0 | monitor interface M4: 1 or 3 lets `wlanmode monitor` create one monitor interface; read at load |
| `keepalive_ms` | 0 | firmware offloads: period of a null data frame sent by the firmware, 1000 to 3600000 ms; 0 sends none; *live* |

### Notes on tunables

- `bus_width`: On bus `sdiob` it applies only with `sdiob_bus=1`.

- `bus_clock`: With `bus_hs` 1 it is the clock a failed switch returns to.

- `sdiob_bus`: 1 switches width and clock to `bus_width` and `bus_clock` through CAM and back at unload. 0 leaves them as the kernel set them ([pi5.md](pi5.md)). Not run on 15.1.

- `sdiob_block`: 0 keeps every CMD53 in byte mode by splitting it below the function's block size. Not run on 15.1.

- `board`: The name is in the device tree's spelling (`raspberrypi,5-model-b`). It is ignored when the tree has a name. Without it such a machine is looked up by its SMBIOS product name. Reads back as the name in use.

- `mmc_unit`: -1 finds the unit by the controller's device tree node (`0x7e300000`). A number forces that unit. A unit that does not exist is read without touching the Wi-Fi hardware.

- `debug`: Logs every command and frame, SSID and BSSID in join lines, and the BSSID in the line of a refused scan result (compiled, not run). An added scan record logs `scan result <bssid>, channel N, R dBm, raw_rssi R raw_noise N net80211_rssi X net80211_nf Y`: the values from the firmware, then the values handed to net80211 (compiled on the Pi 3 Model B, not run on a board).

  The one exception is the firmware and NVRAM download and the read-back after it. The download sends one CMD53 per 64 bytes, 7000 to 9700 commands, and a line for each went through the synchronous kernel console. So the CMD52 and CMD53 lines are off while an image is written and read back, on both bus layers, and one summary line per image replaces them: `image of N bytes written in about M CMD53 writes; per-command lines are off during the download and the read-back`. A command that fails still gets its line. The cause is read in the source and the times are measured, see `download_ms` ([below](#notes-on-read-only-values)).

  It also logs the name of each EAPOL-Key message received or sent until the pairwise key is installed, for example `cywfm: EAPOL 4-way message 1 received at N ms, flow control mask 0x0`. The names are 4-way message 1 to 4, group message 1 and 2, and key frame.

  It logs one line of the interface state at leaving RUN, entering RUN, a join sent and a stall guard fire: `cywfm: interface 0 left RUN at N ms: running, port open, key gate, packets queued and flushed, EAPOL kept, flow control mask`.

- `unload_reset`: Applies to a chip that keeps its power at unload: the Pi 5, or `manage_pins=0`, or `keep_power=1`. After the CPU halt, 0 does nothing, 1 resets the SDIO device core through its wrapper, and 2 starts the chip common watchdog (4 ticks), which resets the whole chip. After 1 or 2 the module sends the chip nothing more but the bus width.

  Diagnostic only. On the Pi 5 the next load after either gets no answer to CMD5 and the board has to be restarted (1: the reset write itself gets no answer; 2: the write passes). One run each. Why, and why no reset from the OS brings the chip back on that firmware: [pi5.md](pi5.md#resets-and-the-power-line).

  On the Zero 2 W with `keep_power=1` both are harmless (measured). With 1 the reset write at unload fails with error 60 (`SDIO core reset at unload: error 60`) and the next load answers, 2 of 2. With 2 the log reads `chip common watchdog at unload: error 0` and the next load answers, 2 of 2. No restart was needed. Whether the slot stayed powered was not read.

- `pi5_wl_on`: Raspberry Pi 5 Model B, bus `mmcbr` (**compiled, not run**). The module drives the chip's power line `WL_ON`, GIO pin 28 of the SoC. Read at load. There are two routes. If an attached controller of device class `gpio` names pin 28 "WL_ON", the module drives the line through gpio(4): it reads the pin's flags and level, and in mode 2 sets the level and reads it back. It maps nothing itself: no reservation of GIO bank 0, no register access, and the direction of the pin is never changed. Each access takes the bus topology lock and looks the controller up again; the waits (100 ms low, 250 ms settle) run outside it. With no GPIO driver attached the module maps GIO bank 0 itself, as described below. A GPIO driver that is attached but does not name the pin keeps the feature off. FreeBSD 15.1 has no GPIO driver for this block, so the gpio(4) route needs a controller driver loaded separately. It is compiled on the Pi 5 for both buses without warnings and never run.

  0: nothing is mapped, read or logged and the load is unchanged.

  1: check only. The guards are the board by SMBIOS and not by `board`, the product, boot firmware `worproject` `v0.3`, a SKU that is a Pi 5 Model B revision code, and the line an output driven high. On the own-mapping route also no GPIO driver attached and GIO bank 0 free to reserve; on the gpio(4) route the pin must read as an output driven high, else `not used: WL_ON not as the firmware leaves it`. One read of the bank's data and direction words is logged and nothing is written. Stage `pins` completes.

  2: as 1, then the line low for 100 ms and high, 250 ms to settle. Each write is a read-modify-write checked by a read-back that only bit 28 changed. The chip then counts as cold: no I/O reset before CMD5, no `chip state at load`, no first-interrupt wait.

  Any other value is logged, then treated as 0. A failing guard logs `WL_ON on GIO: not used: <reason>` (with a GPIO driver that lacks the pin: `a GPIO driver without the WL_ON pin is attached`; a read error: `gpio(4): cannot read pin 28: error E`) and the load goes on as with 0; `manage_pins=0` is a guard. The line is left high at unload, which is unchanged (CPU halt, `unload_reset`). On bus `sdiob` a non-zero value is only logged as not available.

  See [pi5.md](pi5.md#wl_on-from-the-module-compiled-not-run) and [pi5-wlon-design.md](pi5-wlon-design.md).

- `fw_verify`: Off saves about 0.3 s per load. The first difference is logged with its address.

- `card_guard`: SD card I/O waits about 0.5 s while it holds the controller. Off because `irq_fix` fixes the cause. It still runs whenever the filter is not installed.

- `irq_fix`: The filter keeps one controller's interrupt from taking the other's DMA event ([hardware.md](hardware.md), Finding 4). It is removed on unload. On a board whose two controllers share the interrupt line (the Pi 4, and every board without a profile of its own) the poll thread starts only with the filter installed. On the Pi Zero 2 W, where the SD card has its own line, it also starts without.

- `poll_tx_ms`: Packets held by the firmware's flow control wait `poll_ms`: in a stall on the Pi 4 the poll thread otherwise polled 1000 times a second for 30 minutes behind a mask of `0xff`. 0, or a value above `poll_ms`, gives `poll_ms`.

- `fc_stall_ms`: When the firmware's flow control mask has held the queued packets of a station in `RUN` this long, the module logs `cywfm: flow control stall: mask 0xff for N ms with N packets queued, tx N rx N, flow stops N starts N; re-joining (stall N)` and counts `fc_stalls`. It moves the station to SCAN as for a firmware link down (`cywfm: link lost: flow control stall`), so that `wpa_supplicant` joins again.

  It does not apply to an access point, an idle link or a join before `RUN`. The time counts from the latest of the stop, `RUN` and the first queued packet.

  If the guard fires again after its own re-join and no data frame came in since the port opened, it does not re-join a second time: the fault is `stall` (see `recover`). The path ran by injection (class `stall`, `recover` 0 and 1, Zero 2 W and Pi 4); a real stall that outlives the re-join has not run.

  Run on the Pi 4 only, never on the Zero 2 W or the Pi 5. 5 ms is a test value that fires on ordinary TCP stops. See [net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard).

- `ctl_timeout_ms`: Measured on the Pi 4: with the card interrupt on, the answer to a command arrives in under 1 ms, so the value 1 does not raise `ctl_timeouts`. With `card_intr` 0 it does: 20 reads of a firmware variable (`fw_get=ver`) raised it from 0 to 20, and `fault` stayed `none`.

- `recover`: How many times the module may restart the chip by itself in one load after a fatal fault: the bus stopped working (`bus`, `frames`), the firmware halted (`trap`) or stopped answering (`silent`), or a re-join did not release the data the firmware held (`stall`). A restart detaches `cywfm0`, stops the chip and runs the bring-up again, and `restarts` counts it. `wlan0` is gone afterwards and userland creates it again; the `RESTARTED` notification below lets `devd` do it.

  With 0 the module logs one line at the first fatal fault, takes the interface down and stays loaded; it can be unloaded and loaded again. The fault `stuck` (a request is still in the controller) is never restarted: the stop answers `EBUSY` and the board has to be restarted. A chip the module did not power-cycle at start is not restarted for `bus` or `frames`, and with `unload_reset` other than 0 for no class. An unload during a restart succeeds, or answers `EBUSY` with a log line and ends the thread at its next stage, so the next attempt succeeds. Measured on the Zero 2 W and the Pi 4 (see `fault_inject`); the decision and the text are host-tested.

- `assoc_info`: Without it firmware 7.45.286 stopped the data path 2.5 s after the key in 4 of 5 cycles.

- `join_down`: 0 sends the radio DOWN and UP only before the first join after load. Runs K1 to K3 showed no difference.

- `leave_disassoc`: the rate of failed first joins after a load is the same either way. With 0 and `join_ie_rejoin` 1 the rejoin's join fails: no disassociation goes out and the link down comes after the 1000 ms bound (measured).

- `leave_wait_ms`: The radio's `DOWN` otherwise follows the `DISASSOC` about 30 ms later. No effect measured.

- `join_counters`: The firmware's frame counters (`counters`, [below](#the-counters-answer)) are read before each join's first command and again at its authentication result. The 32-bit words that changed are logged as `offset:+delta`, at most 24 per line: `cywfm: join counters, authentication status N: K changed ...`.

- `join_seq_burst`: With 1, the driver sends an active scan of its own on the join's channel just before the first join since attach (`cywfmScanBurst()`, `driver/cywfm_scan.c`; the rule is in `driver/cywfm_wlburst.h`, read in source). The scan asks for 1 to 16 probe requests, drawn at random at the join, with 20 ms of active time each. The join waits for the end of the scan: at most the active time plus 500 ms, 820 ms at most, not counting the commands. The wait ends at the scan's end event, when the interface goes down or is destroyed or the module unloads, or at the time limit; a wait that did not see the end stops the firmware scan. The join is sent after every outcome. No burst runs when another scan holds the firmware or the join names no channel. With `debug` 1 each burst that was tried logs `cywfm: join: probe burst N: P probes on channel C, <outcome> after T ms`.

  The purpose: on the CYW43455 (Pi 4, Pi 5) the firmware's 802.11 sequence counter starts again at each load, so the first authentication can carry the number the access point already answered in the load before, and the access point can drop it as a duplicate. The burst is meant to move the counter. Whether it does is not measured: compiled and host-tested (`tests/test_wlburst.c`), never run on a board.

  The first join after a load is used up even with 0: `cywfmAssocSend()` sets the flag whatever the value (`driver/cywfm_assoc.c`, read in source). Writing 1 with `sysctl` after that join changes nothing until the next load. Set it as a loader tunable (`kenv` before `kldload`, or `loader.conf`) or before the first join. `cywfmStart()`, which the `recover` restart runs, reaches `cywfmAssocAttach()` through `cywfmWlAttach()` and clears the flag, so after a restart the next join is a first one again (read in source, not run).
- `init_set`: A mask of settings Linux `brcmfmac` and OpenBSD `bwfm(4)` send at start and the module does not, sent once after the net80211 attach.

  1: scan times (`SET_SCAN_CHANNEL_TIME` 40 ms, `SET_SCAN_UNASSOC_TIME` 40 ms, `SET_SCAN_PASSIVE_TIME` 120 ms). 2: `mpc` 1. 4: `join_pref` (RSSI delta 8 for 5 GHz, then RSSI). 8: `bcn_timeout` 4. 16: infrastructure mode with the radio still down, so that with `join_down=0` the first join sends no `DOWN` and `UP` either. 32: `SET_BAND` (142) 2, the radio held to 2.4 GHz (neither driver sends it).

  None of them changes the rate of failed first joins (measured on the Pi 4). A refused setting is logged and the load goes on.

- `mfp`: 1 offers 802.11w. The chip is said to do BIP-CMAC-128, the IGTK of index 4 and 5 goes into the chip through the module, and each join sends `mfp` 0, 1 or 2 from the RSN element and `wpa_auth` `0x8000` for PSK-SHA256. 0 does none of this and joins send what they sent before.

  Compiled on the Zero 2 W (FreeBSD 15.1). 0 passed a WPA2 regression there (4 of 4 cycles, no `mfp` sent).

  1 ran on the Zero 2 W and the Pi 4. The join line reads `mfp 1` with `ieee80211w=1` whatever the access point offers (part 1). The Pi 4 installed the IGTK in slot 4 or 5 against a 5 GHz network that offers 802.11w. A network that requires 802.11w was not tried ([net80211-design.md](net80211-design.md), section 9).

- `sae`: 1 prepares the module for a `wpa_supplicant` with external SAE, which FreeBSD 15.1 does not have. It needs `mfp` 1 and a firmware whose `cap` answer lists `sae_ext` (the Pi 4 and Pi 5 chips; the Zero 2 W firmware has no route and logs one `no firmware route` line). With 0 a join with an SAE element is refused. The private interface is in `driver/cywfm_extauth.h` and [wpa3-sae.md](wpa3-sae.md).

  Measured with 1 and no WPA3 network: the Pi 5 (43455, firmware 7.45.286) accepted `event_msgs_ext` for events 187 to 189 and reported `sae_cap` 1; the Zero 2 W (43436s) has no `sae_ext` and reported `sae_cap` 0. With 0 the behaviour is unchanged (20 of 20 load cycles on both boards). On the Pi 5 `sae_rx_dropped` rose to 1 in 3 of 20 cycles, each during a re-join on the WPA2 network ([wpa3-sae.md](wpa3-sae.md), section 10). The external authentication itself has not run.

- `country`: net80211 then reports regdomain `DEBUG` and these letters, and the module claims no other country at attach. Without it the module claims the firmware's own country in net80211's regdomain, as `ath(4)` does, so `ifconfig wlan0 create` without `country` applies no FCC/US default and `ifconfig wlan0` shows the firmware's country and no FCC transmit power. `country_claim` (read-only) tells which: 0 none (the firmware's country is not readable), 1 from `country`, 2 from the firmware's country, 3 the firmware's code has no number in net80211 (nothing claimed; `ifconfig` sets its default at create). Read-only after load: use `ifconfig wlan0 country XX` with the interface down. Measured: load without tunables, `country_claim` 2 on the Pi 4 and the Pi 5 (regdomain from the firmware's US), 3 on the Zero 2 W ([hostap-net80211.md](hostap-net80211.md), section 1.2).

- `ap_bssid_bcast`: 1 sends `SET_SSID` at a BSS start with the BSSID `ff:ff:ff:ff:ff:ff` (OpenBSD), 0 with zero (Linux, the recommended variant; [hostap-firmware.md](hostap-firmware.md), section 2). Read at each start. Never run.

- `ap_sec_vars`: 1 sets `auth`, `wsec` and `wpa_auth` as variables (Linux). 0 uses the commands `SET_AUTH`, `SET_WSEC`, `SET_WPA_AUTH` that the station join uses ([hostap-firmware-security.md](hostap-firmware-security.md), section 1).

- `ap_wme_off_always`: Applies to WPA2 and WPA/WPA2 mixed. 1 sends `wme_bss_disable` 1 for every RSN element (OpenBSD). 0 follows the Linux rule: 0 when hostapd's element has replay counter bits, else 1.

- `ap_regulatory`: The value (0 or 1: country element in the beacon) is sent at a BSS start only when `GET_REGULATORY` answered at the first start. -1 sends none.

- `ap_evcheck`: 1 checks status 0, 2 reason 0 (Linux), 3 both, 0 neither. A join that fails the check is logged (`join not taken`) and no node is made.

- `iface_create_ver`: 0 works as Linux does: version 1, then 2, then the version the firmware reports if it is 3. 1 to 3 send only that version. - `ap_scb_authorize`: 1 sends `SET_SCB_AUTHORIZE` (121) or `SET_SCB_DEAUTHORIZE` (122) when hostapd authorises or unauthorises a station. 0 changes only net80211's flag, which the data path reads. Whether the firmware needs the command is open ([hostap-firmware.md](hostap-firmware.md), section 5).

- `ap_wide`: 1 offers 40 and 80 MHz channels at 5 GHz as far as the firmware's `chanspecs` list has them. It reads the values of [hostap-wide-dfs.md](hostap-wide-dfs.md) section 2 at attach and after each country change, and gives the com HT (and VHT) capabilities. Station vaps keep no HT or VHT flags. 0: the channel table and the commands at attach are those of the module without `ap_wide`.

  A monitor interface (`monitor` 1 or 3) uses the same table. `ifconfig wlan0 channel 36:ht/40+`, `40:ht/40-` or `36:vht/80` then sets a 40 or 80 MHz chanspec (measured on the Pi 4: 0xd826, 0xd926, 0xe02a, frames on each), and a plain `channel 36` may be promoted to HT40+ by ifconfig (`36:a` or `36:ht/20` keep 20 MHz). With 0 the monitor interface is 20 MHz only and `/40` or `/80` are dropped by ifconfig ([monitor-mode.md](monitor-mode.md) 8.12).

- `ap_up_retry`: 1 starts again an interface-up that net80211 dropped because the vap was not yet back in INIT. A first check after each move of the access point vap to INIT only arms a second one 100 ms later, and the second starts the vap only if it still sees the up lost; each start is one line `is up but net80211 dropped its start` and one count in `ap_up_retries`. A give-up task that leaves the vap alone queues the first check too. A vap left in RUN with no BSS and not running is started the same way when the interface is up, else moved to INIT with the line `is down, in RUN with no BSS: to INIT`. 0: nothing is queued (default 1). Read at load. Measured with 1: first and repeat starts 40 of 40 on the Pi 4 and 60 of 60 on the Zero 2 W, each count of `ap_up_retries` followed by exactly one BSS start ([hostap-net80211.md](hostap-net80211.md), section 1.6).

- `ap_hide_live`: Host-tested in `tests/test_wlaplive.c`; a hidden BSS of the Zero 2 W was observed on the air (measured); the effect on a connected client has no run on 15.1.

  1 makes `ifconfig wlan0 hidessid` and `-hidessid` on a running BSS send the firmware's `closednet` at once, through the vap's own `iv_reset` method, and the BSS does not restart. Only a vap in `RUN` whose BSS runs is handled. Every other request, and a switch at 0, gets net80211's answer.

  If the firmware refuses the variable, the module logs it and counts `ap_hide_live_failed`; the next BSS start sends `closednet` from the flag.

  0: net80211 restarts the BSS and the stations are gone for several seconds. Measured on the Zero 2 W: with the setting at 0 the client disconnected in 8 of 8 transitions, for 2.7 to 5.0 s at a hide and 0.3 s at an unhide.

  Measured with 1: the firmware applied `closednet` to the running BSS (`ap_hide_live_sent` rose, `ap_hide_live_failed` stayed 0, `ap_gen` unchanged) and the client stayed joined. In 8 of 8 hides and unhides the client had no disconnect. On the air a hidden BSS beacons an SSID element of the name's length filled with zero bytes (1033 beacons, none of length 0), answers a directed probe with the name and answers no broadcast probe. The setting at 0 restarts the BSS (above).

  The counters are `ap_hide_live_sent` and `ap_hide_live_failed` ([below](#notes-on-read-only-values)).

- `ap_cac_max`: A safety stop, not the CAC time (the firmware's). It also ends a CAC whose `dfs_status` is never read, logged `dfs_status state -2 (not read)`; `-1 (unsupported by the firmware)` is logged only when the firmware does not know the variable.

- `ap2_absorb`: 1: when the other interface scans from a non-`INIT` state (`markwaiting()`), the vap stays in its state and nothing is sent. 0 lets net80211 park it (the access point stops and restarts). [multi-vap.md](multi-vap.md), section 2.2.

- `ap2_follow`: 1 restarts the access point on the station's channel after a station join when its BSS was stopped or runs on another channel. It also restarts it on its own channel when a join that stopped it ends without `RUN` (`ap2_restores`). 0 restarts nothing, and then a station join never stops the BSS either (as `ap2_stop_on_move=0`: the firmware decides), so the driver cannot leave the access point dark (probe B7 once: what the firmware does alone).

- `ap2_stop_on_move`: 1 stops the BSS before a station join on another channel or an unknown one. 0 leaves it to the firmware.

- `ap2_sta_override`: 1 sends `SET_PM` 0 and `roam_off` 1 while a second interface exists, whatever `pm` and `roam_off` say. 0 sends those two (probe B10).

- `ap2_mpc_stop`: 1 sends `mpc` 1 as Linux does. 0 leaves the `mpc` 0 of the start.

- `bus_hs`: Run on the Zero 2 W at 50 MHz and on the Pi 4 at 41.67 MHz. The stage `speed` follows `chipid` and checks the switch with chip ID reads on the data lines; a failed check goes back to the clock of `bus_clock` and is counted. -1 takes the board profile (`cywfmBoardTune()` in `driver/cywfm_board.c`, read in the source), which turns it on for no board, and on `sdiob` it is always off; an explicit -1 used to mean on. 0, and -1 where the profile has it off, read and write nothing and add no stage. [bus-high-speed.md](bus-high-speed.md).

- `glom_rx`: Run on the Pi 4 and the Zero 2 W; no lost or repeated number in 2 loads on the Pi 4. 1 sets `bus:txglom` to 1. 0 keeps `bus:txglom` 0 and drops frames on the aggregate channel. [glom.md](glom.md).

- `f2_block`: Run on the Pi 4 and the Zero 2 W. 1, when the card's capability register has the multi-block bit, moves the whole 512-byte blocks of a function 2 transfer longer than one block in one block-mode CMD53 of up to 64 blocks and the rest in byte mode. 0 keeps every CMD53 in byte mode of at most 512 bytes. -1 takes the board profile, which turns it on for no board, so it is off; an explicit -1 used to mean on. `mmcbr` only; on `sdiob` see `sdiob_block`. [glom.md](glom.md), section 4.

- `card_intr`: -1 takes the board profile (`cywfmBoardTune()` in `driver/cywfm_board.c`, read in the source). The only profile that turns it on is the Raspberry Pi 4 Model B (device tree name `raspberrypi,4-model-b`) on `mmcbr`; on every other board -1 is off, and on `sdiob` it is always off. `hw.cywfm.card_intr=0` in `loader.conf` turns it off on the Pi 4. An explicit -1 used to mean on. 0 is off and any other value is on. Run on the Pi 4 and the Zero 2 W with 1. The Pi 4 default is host-tested and compiled for `mmcbr` and `sdiob` on FreeBSD 15.1, and has been loaded on the Pi 4 (measured): 20 of 20 reload cycles with a network, the card interrupt counters rose and the log held no SD card error line. With the interrupt on, `poll_ms` is the fallback interval: the poll thread sleeps up to `poll_ms` and an interrupt wakes it earlier. On the Pi 4 with `irq_fix` 0 nothing changes: polling is refused before the card interrupt is considered. `mmcbr` only, on the `sdhci_bcm` controller and only with `irq_fix` active. Otherwise the module says so and polls: `needs the status filter` with `irq_fix` 0, or `controller X has no status filter on this bus layer` on another controller such as the Pi 5's `sdhci_acpi`. With `bus_sleep` 1 as well, an interrupt wakes a sleeping chip at once (run on the Pi 4). [card-interrupt.md](card-interrupt.md).

- `bus_sleep`: Run on the Pi 4; the Zero 2 W chip has no engine and stays awake. 1 sets up the chip's save/restore engine. 0 keeps the HT clock forced. [bus-sleep.md](bus-sleep.md).

- `bus_sleep_check_ms`: With `card_intr` active a card interrupt wakes the chip earlier (run on the Pi 4), so the interval can be long. Without the card interrupt a 10000 ms interval left the Pi 4 answering no ping in one measured build and 87 and 100 of 100 in a later one, at an average of 240 to 260 ms ([bus-sleep.md](bus-sleep.md), section 9).

- `arp_offload`: Run on the Pi 4 and the Zero 2 W. Station mode only; off while an access point's BSS runs beside it and while the interface is promiscuous (never run). 1 lets the firmware answer ARP for the interface's IPv4 addresses (at most 8), taken back at leave. A change is read at the next `RUN`, address change, access point start or stop, or promiscuous switch. [fw-offloads.md](fw-offloads.md).

- `nd_offload`: Covers the IPv6 addresses (at most 8, no anycast or tentative ones). The CYW43455 firmware answers `nd_hostip_clear` with "unsupported": the module notes it once (`offload_nd_absent` 1) and sends no more, seen on the Pi 4 and the Pi 5.

- `pkt_filter`: The five filters accept all unicast frames, and group frames only for IPv4, ARP, IPv6 and EAPOL. They are removed at leave.

- `mon_probe`: Run on the Zero 2 W only. 0 sends nothing, logs nothing and leaves the receive path as it is; the tunable `monitor` uses the same command on its own. [monitor-mode.md](monitor-mode.md), section 7.

- `monitor`: Run on the Zero 2 W, the Pi 4, the Pi 3 Model B and the Pi 5, measured. [monitor-mode.md](monitor-mode.md), section 8.

  The frame format comes from the chip table. On the CYW43455 (Pi 4, Pi 5) a 64-byte receive status header precedes each frame and the module strips it. The frame keeps its FCS (radiotap flag `FCS`) and its duration, and rate, channel and signal come from the header ([monitor-mode.md](monitor-mode.md) 8.11).

  The rest of this note describes the BCM43430 family (Zero 2 W). 1 or 3 announces the monitor capability to net80211, attaches a radiotap header and lets `ifconfig wlan0 create wlandev cywfm0 wlanmode monitor` create one monitor interface, the only one on the device. `wlanmode monitor` must come before the other arguments: placed after `country GB` it gives a station interface and `wlanmode: bad value`.

  The radiotap header holds flags, channel and signal in dBm. The flags byte is 0: the frame is passed without its FCS, since the firmware changed bytes the FCS covers (measured on the Zero 2 W: ACK and CTS 10 bytes).

  The signal is the int16 the firmware writes over bytes 2-3 of each frame (the place of the duration) when it lies between -128 and -1. A frame with another value announces no signal. The frame handed to net80211 has 0 there in both cases: the sender's duration is lost (measured on the captures of zm1 and zm2, [monitor-mode.md](monitor-mode.md) 8.3).

  When the interface goes up the module sets the chanspec of the current channel and sends UP and then command 108 (`SET_MONITOR`) with this value, through the same path as `mon_set`. The chanspec has the channel's width: 20 MHz, or 40 and 80 MHz with `ap_wide` 1 (see there). A channel the module cannot encode is not sent and sets `mon.chan_errno` 22. Going down, destroying the interface and unloading send 108 with 0.

  0, and any value other than 1 or 3, keep the module as before: no capability bit, no radiotap, and the mode is refused by net80211 (`ifconfig: SIOCIFCREATE2 (wlan0): Operation not supported`, kernel line `cywfm0: MONITOR mode not supported`; 1 of 1 on the Zero 2 W). Without `mon_probe` 1 no line is logged per frame.

## Commands

| Write | Effect |
| --- | --- |
| `sysctl hw.cywfm.fw_get=<name>` | read a firmware variable and log it |
| `sysctl hw.cywfm.fw_get=<name>/x` | as above, and log the whole answer in hex, 16 bytes per line with the offset |
| `sysctl hw.cywfm.fw_get=<name>:<hex bytes>` | write up to 64 bytes to a firmware variable and log the result |
| `sysctl hw.cywfm.fw_get=<name>+<hex bytes>` | read a firmware variable that takes input (up to 64 bytes); the answer goes to the log in hex |
| `sysctl hw.cywfm.fw_get=<form>@<n>` | any form above for bsscfg `n`, 0 to 15 |
| `sysctl hw.cywfm.fw_get=<number>[/<len>][+<hex bytes>]` | send one of the firmware's get commands by number |
| `sysctl hw.cywfm.mon_set=<0, 1 or 3>` | monitor probe M3: send command 108 (`SET_MONITOR`) and read 107 back; only with `mon_probe=1` |
| `sysctl hw.cywfm.chip_state` | read one line of chip registers, collected by the poll thread; the kernel log gets it only with `debug` 1 |
| `sysctl hw.cywfm.fault_inject=<1 to 5>` | test aid: the next poll round reports that fault class (1 `bus`, 2 `frames`, 3 `trap`, 4 `silent`, 5 `stall`) without touching the chip; 0 clears it; `EBUSY` while the recovery is not armed (before the bring-up reached `net80211`, after the stop began), `EINVAL` above 5 |

### Notes on commands

- `fw_get=<name>`: Every write form of `fw_get` fails with `ENXIO` before the attach, after the unload and from the start of the unload, and the summary stays as it was. Measured on the Pi 4 with `fw_get=ver` read in a loop across 20 unloads: `ENXIO` 306 times inside the unload window, then "unknown oid" once the sysctl is gone, and no panic. A text that does not parse gets its `EINVAL` or `EPERM` first.

  Reading `hw.cywfm.fw_get` then shows length, first word and text, or the errno (`45`, `EOPNOTSUPP`, for a name the firmware does not know).

  The answer is read with a buffer of 448 bytes first, 896 for `counters` (compiled, not run). When the firmware answers "buffer too short" (errno 55) the module reads it again with twice the buffer, up to 8192 bytes (896, 1792, 3584, 7168, 8192; each try is logged).

  A text longer than the sysctl shows (79 characters) is logged whole, so `sysctl hw.cywfm.fw_get=cap` puts the firmware's whole capability list into `dmesg`.

- `fw_get=<name>/x`: The answer is the whole buffer of the last try, so a value shorter than it is followed by zeros.

  The firmware refuses an answer longer than 448 bytes (errno 55): `counters` on firmware 7.45.286. The read of `counters` therefore starts with 896 bytes, so it is neither refused nor counted in `ctl_fw_errors` (`cywfmFwProbeVarLen()` in `driver/cywfm_fwprobe.c`, host-tested, read in the source). A first read with 448 bytes was refused once, counted and logged `fw_get counters: 448 bytes too short, read again with 896` (measured).

  Layout of `counters`: [below](#the-counters-answer).

- `fw_get=<name>:<hex bytes>`: Write form: up to 64 bytes go to a firmware variable and the result is logged (diagnostics: a name the firmware does not know answers errno 45). The whole text may be 159 characters. A name longer than 31 bytes gets errno 22. A write can halt the firmware: on the Pi 4 every `mgmt_frame` write tried did.

  Names with a colon. Firmware variable names can hold a colon: the `bus:` family (`bus:txglom`, `bus:txglomalign`, `bus:rxglom`) and the `bsscfg:` prefix (`bsscfg:ssid`). After a leading `bus:` or `bsscfg:` the colon that makes the write form is the last colon of the text, and only when everything behind it is hex digits (or nothing). Any other text is a name and the request is a read. This rule keeps `fw_get=bus:rxglom` a read.

  Reads: `bus:rxglom`, `bus:txglomalign/x`, `bsscfg:ssid@1` and `foo:bar`. `bus:dead` is a read too (the prefix is skipped, so it is never a write of `dead` to `bus`), and so is `mpc:0g`, which holds a non-hex character: the firmware answers errno 45 (it was refused with `EINVAL` before this rule).

  Writes: `mpc:01000000`, `wsec:00000000@1` and `bus:rxglom:01` (name `bus:rxglom`, value `01`). A colon followed by an odd number of hex digits (`mpc:010`) or by more than 64 bytes is a write that is refused with `EINVAL`. The name `interface_create` or `interface_remove` is refused after any prefix as well.

  Until this rule every colon began the write form and `bus:rxglom` was refused with `EINVAL`.

  `name+<hex>/x` is the input form below with the `/x` allowed and ignored.

- `fw_get=<name>+<hex bytes>`: Up to 64 bytes go after the name and its NUL, and the whole answer goes to the log in hex as with `/x`. `sta_info+` followed by a station's address as 12 hex digits reads that station's record (layout in [hostap-firmware.md](hostap-firmware.md), section 5). Not run on a chip yet.

- `fw_get=<form>@<n>`: A variable is read or written for bsscfg `n` with the `bsscfg:` prefix (name, NUL, `n` as 32 bits, then input or value), `@0` too, so that `ssid@0` can be compared with `ssid`. The command goes on interface 0. A command number goes to firmware interface `n` instead, still only the get commands below.

  Examples: `ssid@1`, `cur_etheraddr/x@1`, `wsec:00000000@1`, `117@1`.

  `interface_create` and `interface_remove` are refused in every form, with or without `@n`, with errno 1 (`EPERM`): the first creates an interface although it is a get. Never run.

- `fw_get=<number>[/<len>][+<hex bytes>]`: The answer buffer is `<len>` bytes (1 to 484, default 4) and starts with the input bytes (the buffer grows to hold them). The answer goes to the log in hex, labelled `cmd <number>`, and the summary reads `cmd <number>: ...`. A text that starts with a digit is always this form.

  Read only. The module sends only the get commands 1, 12, 19, 21, 23, 25, 46, 75, 77, 85, 98, 107, 117, 127, 133, 135, 159, 164, 217, 242 and 245, always without the set flag:

  `GET_VERSION`, `GET_RATE`, `GET_INFRA`, `GET_AUTH`, `GET_BSSID`, `GET_SSID`, `GET_REGULATORY`, `GET_BCNPRD`, `GET_DTIMPRD`, `GET_PM`, `GET_REVINFO`, `GET_MONITOR` (read on the Zero 2 W: word 0, [monitor-mode.md](monitor-mode.md) M2), `GET_AP`, `GET_RSSI`, `GET_WSEC`, `GET_PHY_NOISE`, `GET_ASSOCLIST`, `GET_WPA_AUTH`, `GET_VALID_CHANNELS`, `GET_RADAR`, `GET_SPECT_MANAGMENT`.

  Every other number, a set such as 118 (`SET_AP`) or an action such as 3 (`DOWN`), is refused with errno 1 (`EPERM`) before anything goes to the chip, because the firmware chooses what to do by the number, not by the flag. A text that does not parse gets errno 22.

  Examples: `75` (beacon interval), `159/484+50000000` (associated stations, at most 80: the capacity is the first word). `85` (`GET_PM`) was read on the Pi 4; the other numbers have not run on a chip yet.

- `mon_set`: Run on the Zero 2 W with 1 and 3, accepted both times ([monitor-mode.md](monitor-mode.md) section 7.5); not run elsewhere. See also [monitor-mode.md](monitor-mode.md), section 7.

  Only with the tunable `mon_probe=1`, otherwise `EPERM` and no log line. It sends command 108 (`SET_MONITOR`) with the word, then reads 107 (`GET_MONITOR`) back, and logs both answers (`cywfm: mon_set by hand: SET_MONITOR 1: errno E, firmware status S; GET_MONITOR: errno E, 4 bytes, word W`) and the probe's counters.

  Refused without a command: `EINVAL` for another value, `ENETDOWN` with the interface down, `EBUSY` for 1 or 3 while an access point BSS runs, and `ENXIO` before the attach, after the unload and from its start.

  From a 1 or 3 until the firmware takes a 0 the probe is armed (`mon_on`, [below](#notes-on-read-only-values)). An armed probe sends 0 by itself when the interface goes down and at unload. Reading gives the last value sent. Command 108 stays outside `fw_get`.

- `chip_state`: The line holds the sleep (`sleepcsr`) and clock (`clkcsr`) registers of function 1, the bytes left of a receive frame (`rfbc_lo`, `rfbc_hi`), the SDIO core's control, raw interrupt status, interrupt mask and both mailbox data words, I/O and reset control of the CPU, 802.11 and SDIO cores' wrappers, the chip common clock status (`cc_clkst`), PMU status, resources up and pending, and the module's flow control mask, send sequence, credit window and trap flag. `?` stands for a register that did not answer.

  A read returns the line in the sysctl reply (read in source: `driver/cywfm_warm.c`, `cywfmSysctlChipState()`; not run on a board). Earlier versions returned an empty reply: the size probe reported a 15 byte placeholder, and the line of 400 to 500 bytes did not fit the buffer sized from it. The worst-case line is 457 characters in a 512 byte buffer (`driver/cywfm_state.h`). The kernel log gets the `cywfm: chip state now:` line only with `hw.cywfm.debug`. The lines at load and at unload are logged as before.

  Read by name only: `sysctl hw.cywfm` skips it. Without a poll thread it answers `no poll thread`. Before the attach (`sdiob`: module loaded, no card), after the unload or detach, and from the start of the unload it fails with `ENXIO` and touches nothing. By source the handler takes the lifetime gate first, so a read fails with `ENXIO` from the start of an unload, as a `fw_get` write does (`driver/cywfm_warm.c`, `cywfmSysctlChipState()`; `driver/cywfm.c`, `cywfmLifeEnter()`). A measurement on the Pi 4 with `sysctl(8)` reads in a loop across 20 unloads found `ENXIO` in none of 382 reads inside the unload window, which is 0.05 to 0.12 s long. `sysctl(8)` prints nothing for a failed read, so that measurement cannot show the error either way; a reader that prints `errno` is the open measurement.

  On a chip that keeps its power the same line is logged at load (after the core scan) and at unload (after the CPU halt).

- `fault_inject`: An injected `trap` carries no trap record. The injected fault takes the same path as a real one: the decision, the log line, the notification and, with `recover` above 0, the restart. Measured by injection: classes 1 to 5 with `recover` 0 and 1 on the Zero 2 W and on the Pi 4 (25 of 25 each; on the Pi 4 all five classes restart) Also on the Pi 4: the restart limit 3 of 3, the partial restart 10 of 10, and `kldunload` within 1 s of the injection with `recover` 1, 20 of 20 each, no `EBUSY`. A value above 5 is refused with `EINVAL` (3 of 3 range checks on both boards).

### Long answers

A firmware command carries a buffer length in its header, and the firmware answers with a buffer of that length. The module announces up to 8192 bytes, as Linux `brcmfmac` does (`BRCMF_DCMD_MAXLEN`). It sends at most 1518 bytes of the command, header included, as `brcmfmac` does (`BRCMF_TX_IOCTL_MAX_MSG_SIZE`); the length field still announces the whole buffer.

A command frame thus takes up to three transfers of 512 bytes. An answer frame of up to 8704 bytes (`CYWFM_SDPCM_CTL_MAX_FRAME`) is read in transfers of 512 bytes into the receive buffer. Frames on the other channels keep the limit of 2048 bytes. The request part of a variable (name, NUL, value) still holds at most 484 bytes, and the command form above still takes at most 484 bytes of answer.

### The `counters` answer

`sysctl hw.cywfm.fw_get=counters/x` puts the firmware's frame counters into the log. All fields are little endian. The layout below is taken from the public Infineon Wi-Fi host driver header `whd_wlioctl.h` (structures `wl_cnt_ver_six_t` to `wl_cnt_ver_ten_t`, `wl_cnt_info_t`, `wl_cnt_ver_30_t`); the offsets were computed by compiling those structures.

Read on two chips:

- **Pi 4** (firmware 7.45.286): the flat form, version 10, length 848. The read with 448 bytes is refused and the one with 896 succeeds, 3 of 3.
- **Zero 2 W** (BCM43430, firmware 7.45.96.s1): the same answer, flat form, version 10 (first bytes `0a 00 50 03`), length 848. Again the read with 448 bytes is refused (errno 55) and the one with 896 succeeds, 50 of 50 reads. The module logs 56 lines of 16 bytes (the buffer of the last try, 896 bytes; the last 48 are zeros).

The offsets of the table below were checked against the Zero 2 W's answers: `txframe` rose by the number of frames sent, `rxframe` by the data frames passed up, `rxcrc` and `rxbadfcs` always by the same amount, `txbyte` by the bytes of the frames sent.

The answer starts with two 16-bit words at offset 0 and 2:

- Flat form, version 6, 7, 8 or 10: offset 0 is the version, offset 2 the length of the whole structure (740, 744, 804 or 848 bytes), then 32-bit counters from offset 4. The fields below sit at the same offset in all four versions.
- Tagged form (`wl_cnt_info_t`): offset 0 is the version, offset 2 the length of the data after this 4-byte header. The data are tagged blocks (16-bit tag, 16-bit length, contents padded to 4 bytes). The block of the driver's own counters (`wl_cnt_ver_30_t`, 772 bytes) has the same fields without the 4-byte header and with a different order further on. The tag numbers are not in that header; that version 30 means this form is taken from other Broadcom sources and is not checked.

| Counter | Meaning | Flat form, offset | Tagged form, offset in the block |
| --- | --- | --- | --- |
| `txframe` | data frames sent | 4 | 0 |
| `txbyte` | data bytes sent | 8 | 4 |
| `txretrans` | MAC retransmissions | 12 | 8 |
| `txerror` | transmit errors (sum) | 16 | 12 |
| `txnobuf` | transmit, no buffer | 32 | 28 |
| `rxframe` | data frames received | 64 | 60 |
| `rxbyte` | data bytes received | 68 | 64 |
| `rxerror` | receive errors (sum) | 72 | 68 |
| `rxnobuf` | receive, no buffer | 80 | 76 |
| `txallfrm` | frames of every kind sent (data, management, ACK, RTS, CTS) | 196 | none |
| `txackfrm` | ACK frames sent | 208 | none |
| `rxbadfcs` | frames with a bad FCS | 272 | none |
| `rxdfrmucastmbss` | data frames received with a good FCS and this station as receiver | 288 | none |
| `rxmfrmucastmbss` | management frames received with a good FCS and this station as receiver | 292 | none |
| `rxcfrmucast` | control frames received with a good FCS and this station as receiver | 296 | none |
| `rxackucast` | unicast ACKs received with a good FCS | 308 | none |
| `rxbeaconmbss` | beacons received from a member of the joined network | 344 | none |
| `rxbeaconobss` | beacons received from other networks | 352 | none |
| `rxrsptmout` | response timeouts for frames sent that expect a response | 356 | none |
| `txfrag` | `dot11TransmittedFragmentCount` | 424 | 192 |
| `txmulti` | `dot11MulticastTransmittedFrameCount` | 428 | 196 |
| `txfail` | 802.11 `dot11FailedCount`: frames given up after retries | 432 | 200 |
| `txretry` | `dot11RetryCount` | 436 | 204 |
| `txretrie` | `dot11MultipleRetryCount` | 440 | 208 |
| `txnoack` | `dot11ACKFailureCount` | 456 | 224 |
| `rxdup` | `dot11FrameDuplicateCount` | 444 | 212 |
| `rxfrag` | fragments received | 460 | 228 |
| `rxmulti` | multicast frames received | 464 | 232 |
| `rxcrc` | `dot11FCSErrorCount` | 468 | 236 |
| `rxf0ovfl` | receive FIFO 0 overflows | 364 | none |

The tagged offsets of `txfrag`, `txmulti` and `txnoack` come from `offsetof()` in `wl_cnt_ver_30_t` of the same header, compiled on the host (size 772, `NREINITREASONCOUNT` 8 as the header defines it). The tagged column comes from the header; the tagged dumps of the tests are built by hand (`tests/fixtures/fw-counters-tagged.txt`).

In the hex dump a 32-bit counter at offset `n` is the four bytes from `+n`, lowest byte first. The counters count from the firmware's start (or its last reset of them); compare two reads, not one.

**Zero 2 W: which fields move.** In 24 runs (ping floods, UDP echo, TCP) `txfail`, `txretry` and `txretrie` stayed 0, and `rxackucast` and `txackfrm` moved by at most 4, although the board retransmitted frames. On this firmware the signal for "the access point did not acknowledge" is `txretrans` (offset 12). The frames heard are counted by:

- `rxdfrmucastmbss`: data frames for this station with a good FCS.
- `rxbadfcs` and `rxcrc`, and `rxbadplcp`: heard but damaged.
- `rxdup`: the sender repeated a frame this station had acknowledged.
- `rxrtry`: received with the retry bit.

`rxnobuf` equals `rxerror` in every run and rose by 23 000 to 38 000 in TCP runs towards the board (57 to 73% of the frames received, with none missing in the TCP counters). It is therefore not a count of lost data frames, and its meaning on this firmware is not established.

**What the header says of `rxnobuf` and `rxf0ovfl`.** In `whd_wlioctl.h` (the structures of the counters, read on the web) the comment of `rxnobuf` is "rx out of buffers errors" and that of `rxf0ovfl` "Number of receive fifo 0 overflows" (`rxf1ovfl`, the second FIFO, is marked obsolete). The header says no more than that: which buffers (the firmware's own, not the host's) and what the firmware does with the frame are not stated. Both are firmware counters, so they say nothing of the module's queues. How the firmware's `rxnobuf` relates to the TCP counters is in the Zero 2 W paragraph above. [U] that it counts the same thing on every chip and firmware.

**Decoder.** `sh tools/fw-counters.sh [FILE...]` (stdin without a file) reads one or more `counters/x` dumps from a log, between other lines and behind syslog prefixes.

- One dump: form (flat or tagged), version and length word, then the counters of the table above (`absent` where the form has none, not 0).
- Two or more dumps: first, last and difference per counter, a wrap of the 32-bit value counted.
- A dump that is too short, has a missing row, or whose length word does not fit its version or the bytes present is named on stderr and the exit status is 1.

The tagged form is decoded from the layout above and was only tested on a dump built by hand (the real dumps of both chips are flat). [U] on a chip that answers in the tagged form, including that its block of the driver's counters is the one of 772 bytes.

The offset of `rxf0ovfl`, 364, is the same in versions 6, 7, 8 and 10, and the field is not in `wl_cnt_ver_30_t` (read in `whd_wlioctl.h`, structures compiled with `NFIFO` taken as 6, which gives 848 bytes for version 10; the other 29 offsets of the table agree with the same compile). It is decoded on the host, from a test dump with known bytes. It has not been read from a board yet, so what it counts on the Pi 4 and the Zero 2 W is [U]. Test: `tests/test_fw_counters.sh`.

### The `wme_counters` answer

`sysctl hw.cywfm.fw_get=wme_counters/x` answers with 196 bytes on the Zero 2 W (the default buffer of 448 bytes is enough; Pi 4 not read). Offset 0 is the version (1), offset 2 the length (196, `c4 00`). Then come six groups of four access categories (BE, BK, VI, VO), each category a pair of 32-bit values, packets and bytes: `tx` (from offset 4), `tx_failed` (36), `rx` (68), `rx_failed` (100), `forward` (132), `tx_expired` (164).

The layout is that of `wl_wme_cnt_t` in the Broadcom headers and was checked on the board:

- `tx` best effort packets equal `txframe` of `counters` within a few frames (2002 and 2001 in a flood of 2000).
- The `rx` rows together with `rx_failed` equal `rxframe` (51 193 + 21 + 1 = 51 215 in one TCP run, 106 + 26 = 132 in 20 idle seconds).
- Ping floods and TCP only touched BE; the voice rows counted a few frames of the network's own traffic.
- `tx_failed`, `forward` and `tx_expired` stayed 0 in 24 runs; `rx_failed` moved once, by 1.

## Read-only values

| Area | Values |
| --- | --- |
| Reset | `reset_status`, `irq_fix_active`, `irq_hidden` |
| Card | `ocr`, `functions`, `vendor`, `device`, `bus_width_set`, `bus_clock_set` |
| Chip | `chipid_reg`, `chip_id`, `chip_rev`, `chip_name`, `cores`, `erom_addr`, `erom`, `cpu_halted`, `ram_base`, `ram_size` |
| Firmware | `board`, `fw_bytes`, `clm_bytes`, `nvram_bytes`, `download_ms`, `verify_ms`, `ht_ms`, `func2_ms`, `reset_vector`, `fw_version`, `mac`, `clm_version`, `clm_chunks`, `clm_ms` |
| Poll and frames | `polling`, `polls`, `poll_us`, `rx_control`, `rx_event`, `rx_data`, `rx_glom`, `rx_other`, `rx_errors`, `rx_bad_seq`, `rx_seq_early`, `rx_seq_lost`, `rx_seq_back`, `rx_seq_shared`, `rx_seq_overflow`, `tx_frames`, `tx_waits`, `ctl_rtt_us`, `mailbox` |
| Commands | `ctl_calls`, `ctl_timeouts`, `ctl_fw_errors`, `ctl_dropped`, `ctl_if_mismatch` |
| Events | `ev_frames`, `ev_bad`, `ev_dropped`, `ev_handled` |
| Scan | `scans`, `scan_results`, `scan_refused`, `scan_stale`, `scan_noise_odd`, `scan_busy`, `scan_join_cancels` |
| Link (state `RUN`, 0 when not read) | `link_rssi`, `link_noise` (dBm), `link_rate` (500 kbit/s units), `link_chan` (primary channel), `link_txpower` |
| Data path | `tx_packets`, `tx_bytes`, `rx_packets`, `rx_bytes`, `tx_queued`, `tx_queue_peak` (at most 128), `fc_mask`, `flow_stops`, `flow_starts`, `fc_stalls` |
| Drops | `tx_drop.down`, `.short`, `.long`, `.queue_full`, `.queue_full_credit`, `.queue_full_flow`, `.queue_full_round`, `.bus`, `.flush`, `.port`; `rx_drop.header`, `.short`, `.long`, `.event`, `.no_mbuf`, `.down`, `.port`, `.no_node`, `.no_if`, `.monitor` |
| Second interface (never run) | `iface_ver`, `iface_ifidx`, `iface_bsscfg` |
| Second interface, access point (never run) | `ap2_follows`, `ap2_restores` |
| Access point (run on the Zero 2 W) | `ap_running`, `ap_gen`, `ap_channel`, `ap_bss_starts`, `ap_bss_failed`, `ap_joins`, `ap_rejoins`, `ap_leaves`, `ap_join_bad`, `ap_kicks`, `ap_cmd_dropped`, `ap_hide_live_sent`, `ap_hide_live_failed`, `ap_up_retries` |
| Access point, wide and DFS channels (never run) | `chanspecs`, `ap_chanspec`, `ap_dfs_state`, `ap_dfs_stops` |
| Country (run on three boards) | `country_claim` |
| Station join (run on three boards) | `join_ie_differs`, `join_ie_rejoins`, `join_unsolicited` |
| Station join (never run) | `join_seq_bursts`, `join_seq_burst_probes` |
| Channel table after a country change (Pi 4) | `chan_table_writes`, `chan_table_moves` |
| Early EAPOL | `rx_eapol_held`, `rx_eapol_passed`, `rx_eapol_stale` |
| Bus speed (run on the Zero 2 W and the Pi 4) | `bus_hs_set`, `bus_hs_why`, `bus_speed_reg`, `bus_hs_fallbacks` |
| Aggregates (run on three boards) | `rx_glom`, `rx_glom_aggregates`, `rx_glom_subframes`, `rx_glom_errors`, `rx_glom_last_error` |
| Function 2 block mode (run on three boards) | `f2_block_max`, `f2_block_cmds` |
| Card interrupt (run on the Pi 4 and the Zero 2 W) | `card_intr_active`, `card_intrs`, `card_intr_wakes` |
| Bus sleep (run on the Pi 4 and the Pi 5) | `bus_sleep_sr`, `bus_asleep`, `bus_sleeps`, `bus_wakes`, `bus_wake_timeouts`, `bus_sleep_fails` |
| Firmware offloads (run on three boards) | `offload_v4`, `offload_v6`, `offload_plans`, `offload_errors`, `offload_nd_absent`, `offload_over` |
| Monitor probe (run on the Zero 2 W) | `mon_status`, `mon_sets`, `mon_on`, `mon_rx.refused`, `mon_rx.not_bcdc`, `mon_rx.not_ours`, `mon_rx.bytes`, `mon_rx.unlogged` |
| Monitor interface (run on the Zero 2 W, the Pi 4 and the Pi 5) | `mon.delivered`, `mon.mgmt`, `mon.ctrl`, `mon.data`, `mon.ext`, `mon.bytes`, `mon.len_max`, and the others listed in the notes |
| Pi 5 power line (compiled, never run) | `pi5_wl_on_state` |
| External SAE (compiled, authentication never run) | `sae_cap`, `sae_requests`, `sae_aborts`, `sae_rx`, `sae_rx_dropped`, `sae_req_dropped`, `sae_frame_dropped`, `sae_tx`, `sae_tx_refused`, `sae_status`, `sae_status_skipped`, `sae_tx_status` |
| Bluetooth coexistence | `btc_mode` |
| Error recovery (run on the Zero 2 W and the Pi 5) | `fault`, `restarts` |

### Notes on read-only values

- Counters that start at 0: every counter in the softc starts at 0 with each start of the module, a load or a restart by the recovery (`restarts` counts those). Compare a counter with the log only within one start.

- Reset: `reset_status` is the SoC reset status at load: `0x1000` after power-on, another value after a software or watchdog reset. `irq_hidden` counts status reads where the filter hid bits: each an event the stock kernel would have mishandled.

- Chip: `cores` gives ID, name, revision, register and wrapper base per core. `erom` prints with `sysctl -x` in the form of the test fixture.

- Firmware: `board` is the first `compatible` string of the device tree root. `verify_ms` is 0 when not checked. With `debug` 1 these times no longer include a console line per command. Measured with `debug` 1, before and after the console lines were left out: the Zero 2 W wrote the image in 35683 ms before and 237 ms after, and the Pi 4 took 273 ms; the same load ran from 75.0 s to 4.2 s on the Zero 2 W. With `debug` 0 the time did not change on the Zero 2 W (234 ms).

- External SAE: `sae_cap` is 1 when external SAE is on for this load. `sae_requests` counts events 187 taken as the start of SAE and `sae_aborts` those taken as an abort. `sae_rx` counts authentication frames passed up and `sae_rx_dropped` SAE events and records dropped; `sae_req_dropped` and `sae_frame_dropped` are the part of it that was event 187 and event 188. With `debug` 1 each dropped event logs its kind, the state it met and its status fields (compiled, not run on a board). `sae_tx` counts `mgmt_frame` writes and `sae_tx_refused` transmit requests refused before they reached the firmware. `sae_status` counts `auth_status` writes and `sae_status_skipped` those of a leave that were skipped because a command was still in flight. `sae_tx_status` counts events 189, the status of a `mgmt_frame`. All are 0 without `sae` 1 ([wpa3-sae.md](wpa3-sae.md)).

- Poll and frames: `rx_glom` counts aggregated frames and dropped ones.

  `rx_errors` counts frames refused or not read. The log lines of a refused receive header and of a mailbox word (`mailbox`) are printed at most 8 times per load each, without limit with `debug` 1; the counter keeps counting.

  `rx_bad_seq` counts frames not in the order of their sequence numbers: the next five together.

  `rx_seq_early`: came ahead of its turn, nothing lost. The firmware lets a control frame pass queued data frames or an aggregate. The tracker holds up to 16 such numbers.

  `rx_seq_lost`: numbers that never came, summed.

  `rx_seq_back`: a number seen before. Right after a `rx_seq_overflow` it is explained by that counter: the numbers between that arrive later count here.

  `rx_seq_shared`: a frame, not on the control channel, right after the turn of one or more early control frames, that carries the first one's number. With `glom_rx` 1 a control frame that passes an aggregate still being filled carries its own number (measured on the Pi 4), or the number of the frame numbered before it with its own never coming (seen on the Zero 2 W); both are handled, and nothing is lost or repeated. Counted once per such turn, at most `rx_seq_early` ([glom.md](glom.md), section 2).

  `rx_seq_overflow`: control frames that came ahead of their turn while sixteen numbers were already held. Nothing is counted lost for them. Normally 0. The accounting only: frames are passed on in arrival order whatever the verdict. Host-tested; it has not risen on a board (Pi 4, `glom_rx` 1), so the path ran only in host tests.

  Measured with `glom_rx` 1: on the Pi 4 `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` stayed 0 in 12 of 12 TCP transfers in 4 loads (`rx_seq_early` 87 to 112 and `rx_seq_shared` 64 to 82 per load).

  With each lost or seen-before log line the module prints the last 8 frames the tracker saw (`rx seq <n>, the last <c> frames: ...`, [glom.md](glom.md), G2).

  `tx_waits` counts polls that ended with packets waiting for a credit.

- Commands: `ctl_fw_errors` counts commands refused by the firmware, except scan requests answered busy. A `fw_get=counters` read no longer raises it (read in the source; a first read of 448 bytes raised it by one per read).

  `ctl_dropped`: answered no request. The log line of a dropped control frame is printed at most 8 times per load, without limit with `debug` 1; the counter keeps counting.

  `ctl_if_mismatch`: answers on another firmware interface than their command. The first four are logged.

- Events: `ev_dropped` counts frames dropped because the queue was full. `ev_bad` counts refused event frames; the log line of a refused event frame is printed at most 8 times per load, without limit with `debug` 1, and the counter keeps counting.

- Scan, `scans`: "Scan numbers taken: escan requests made, refused ones and probe bursts included" (`sysctl -d`). It counts escan requests, one per `ic_scan_curchan` that finds no scan running (`driver/cywfm_scan.c`, `cywfmScanCurchan()`, read in source), and also the requests the firmware refused as busy and the probe bursts of `join_seq_burst`. It does not count scans a user asked for, and a scan cancelled for a join takes no number. It rises by +4 or +5 per `ifconfig up scan` (measured).

  One net80211 scan sends one request, because `ieee80211_scan_done()` sets `ss_next = ss_last` (`ieee80211_scan_sw.c`, read in source, 15.1 sources). The others are scans net80211 starts again: an automatic station scan that finds no candidate returns `0, restart scan` (`ieee80211_scan_sta.c`, `sta_pick_bss()`), and the kit waits several seconds after the first request, while one firmware scan takes about 2.5 s.

  That this is the cause of the +5 is read, not measured: no log counts the restarts. The module prints `scan N ended` only on an error or with `debug`. With `debug` 1 the `dmesg` ring overflows because every CMD53 is logged.

- Scan, `scan_results`, `scan_stale`, `scan_busy`: `scan_results` counts networks added by the last scan. `scan_stale` counts results of an earlier scan. `scan_busy` counts scan requests the firmware refused as busy, error -16, while a join runs; they are logged and not counted in `ctl_fw_errors`.

- Scan, `scan_join_cancels`: cancel requests for a net80211 scan of the joining vap, made because a firmware join ran. When a join starts, the module cancels that scan, and while the join runs no escan is sent (`driver/cywfm_scan.c`, read in source). net80211 keeps its cancel flag private, so a repeated request counts again. Measured with 0.22.13: no `scan N not started: errno 16` line in any join on the Pi 4 and the Pi 5 (30 of 30 loads each on the first-join runs), and `scan_join_cancels` stayed 0 in those runs.

- Scan, `scan_refused`: Result records the module refused, not scan requests. With `hw.cywfm.debug` each one logs `scan result <bssid> refused:` and the stage (compiled, not run).

- Scan, `scan_noise_odd`: Read-only unsigned counter, from the module load. It counts the records added to the scan table whose noise value is not 0 and is above -40 dBm; 0 means the firmware gave no value and is not counted. The record is added with the unchanged conversion, so the counter changes nothing in what net80211 sees. It exists because scan lists on the Pi 3 Model B showed signal and noise as `-23:-23` in every row at a cold start. A nonzero count says the firmware put something other than a measurement in the record. The noise measured on the Pi 3 Model B is -92 dBm. Read in source (`driver/cywfm_scan.c`, `driver/cywfm_wlscan.c`) and host-tested, 100% of lines and branches of `cywfm_wlscan.c`. Run on the Pi 3 Model B (0.22.21-t98): 0 after 5 of 5 scans and in 181 of 181 samples; it has not counted a record yet, because the `-23:-23` list was seen only with the boot module, which has no counter ([boards.md](boards.md#pi-3-model-b-scan-counter-reload-gate-and-monitor-02221-t98)).


  Such a BSS has no HT elements, and Linux brcmfmac reads the chanspec when the control channel byte (offset 88) of a record is 0 (Linux brcmfmac `cfg80211.c` line 3412, `brcmf_inform_single_bss()`, read in source). The module takes the control channel from the record's chanspec when that byte is 0 and refuses the record only when the chanspec does not decode either (`driver/cywfm_wlscan.c` `cywfmWlEscan()`, host-tested).

  Measured on a build of that change: TKIP only, WEP-40 open and mixed TKIP were listed 3 of 3 each, `scan_refused` +0. The first release with that change was loaded on no board.

- Link: `link_txpower` is the firmware cap from `qtxpower` in half dBm: 63 is 31.5 dBm. `ifconfig wlan0` shows the smaller of it and the regdomain's limit.

- Data path: `fc_stalls` counts re-joins started by the flow control stall guard (`fc_stall_ms`); it is 0 again at each load.

- Teardown, `ioctl_refused`, `vap_delete_waits`, `vap_delete_wait_ms`: a destroy of `wlanN` waits for the ioctls in progress on that vap, with no time limit; after 5 s it logs one line `cywfm: <ifname> destroy waits for N ioctl(s) in progress` (read in source, `driver/cywfm_wlan.c`). An ioctl that arrives while the vap is being destroyed is refused with `ENXIO`. `ioctl_refused` counts those ioctls, `vap_delete_waits` the destroys that found at least one ioctl in progress, and `vap_delete_wait_ms` is the longest such wait in ms. Measured with `tools/teardown-race-test.sh`, 20 loads in each of its three modes on each board (R: processes killed, `down` and `destroy` at once; W: processes waited for first; S: reader loops of `ifconfig` and `wpa_cli` running during the destroy): every destroy returned 0 (60 of 60 per board), with no hang and no panic. `vap_delete_waits` rose only in mode S: 14 of 20 on the Zero 2 W, 15 of 20 on the Pi 4 and 8 of 20 on the Pi 5, with the longest wait 69, 30 and 67 ms.

- Drops, `tx_drop.queue_full_credit`, `.queue_full_flow`, `.queue_full_round`: the drops of `queue_full` by cause, which add up to it (`driver/cywfm_ifnet.c`, read in source). `credit`: the credit window was shut. `flow`: flow control held the priority. `round`: the gate was open and the poll thread was not round yet. A TCP run to the Pi 4 at 5 GHz showed 0 in all three (measured).

- Drops: `tx_drop.flush`: queued when the station left `RUN`. `tx_drop.port`: access point, a frame other than EAPOL to a station not authorised.

  `rx_drop.port`: not EAPOL before the pairwise key; access point: not EAPOL from a station not authorised. `rx_drop.no_node`: access point, the source is no associated station, for example a frame that overtook its `ASSOC_IND`. `rx_drop.no_if`: on a firmware interface the driver has not. `rx_drop.monitor`: a monitor vap drops 802.3 payloads instead of passing them as Ethernet input.

- Second interface (never run): `iface_ver` is the `interface_create` version the firmware took, 0: none yet. `iface_ifidx` and `iface_bsscfg` are the firmware interface and bsscfg of the second interface from its IF event, -1: none.

- Second interface, access point (never run): `ap2_follows` counts restarts of the access point on the station's channel after a station join. `ap2_restores` counts restarts on the access point's own channel after a station join that stopped it and did not reach `RUN`. `ap_running`, `ap_channel`, `ap_chanspec` and the other `ap_*` values describe the access point on either interface.

- Access point: Run on the Zero 2 W with open, WPA2, TKIP only and WEP networks (including the scan change of run ap4).

  `ap_running` is 1 while the BSS runs in the firmware. `ap_gen` is the BSS generation, one up per start and per stop. `ap_channel` is the channel of the last start.

  `ap_bss_starts` counts starts. `ap_bss_failed` counts starts refused before any command, a start step that failed, or the firmware reporting `SET_SSID` failed during the steps. It does not count the wait for hostapd's RSN/WPA element: that start is logged `BSS start waits` and hostapd repeats it, 5 of 5 first starts measured. It still counted the start with an empty SSID, which hostapd sets after it brings the vap up. An empty SSID is a wait too, logged `BSS start waits: SSID not set yet` (5 of 5 first starts with `debug` 1, `ap_bss_failed` 0 to 0, measured, run ap3), and only an SSID over 32 bytes is counted.

  `ap_joins` counts `ASSOC_IND` turned into a node, `ap_rejoins` `REASSOC_IND`, and `ap_leaves` nodes removed after a leave event while a BSS runs. `ap_join_bad` counts joins refused: elements malformed or cut, no node, no association ID left in net80211, BSS restarted during the join.

  `ap_kicks` counts every removal sent to the firmware, command 201: kicks by `mac:kick` or `hostapd_cli deauthenticate`, hostapd's own removal after a failed 4-way handshake, and the removal of a join that came before the BSS ran. It can therefore read higher than the number of kicks: 11 after 10 kicks, read in the source and measured. The firmware answered status -14 to 6 of 6 with a 10-byte payload and status 0 to 10 of 10 with the 12-byte payload the module sends now, run d14.

  `ap_cmd_dropped` counts station commands dropped: queue full, or for an older BSS.

  `ap_hide_live_sent` and `ap_hide_live_failed` (measured in run ap3): `closednet` sent for `hidessid` on a running BSS and taken, and refused. Both stay 0 with `ap_hide_live` 0.

  `ap_up_retries` counts interface-ups net80211 dropped because the vap was not in INIT and the driver started again, with the line `is up but net80211 dropped its start`. It stays 0 with `ap_up_retry` 0 ([hostap-net80211.md](hostap-net80211.md) section 1.6).

- Access point, wide and DFS channels (never run): `chanspecs` gives counts of the firmware's last `chanspecs` list per width, skipped entries (among them a chanspec with a control channel above 255, or 2.4 GHz at 80 or 160 MHz, which is refused), and 5 GHz channels marked radar and not for an access point; `not read` with `ap_wide` 0. `ap_chanspec` is the chanspec sent at the last BSS start; the one read back is in the log. `ap_dfs_state` is `none`, `cac` (data gate closed, waiting for the firmware), `service`, or `stopped`, which is kept until the next start. `ap_dfs_stops` counts BSS stops on a radar channel; the reason is in the log.

- Station join: one status 6 event has been seen on a board, in a load on the Pi 4; the join went on (measured).

  `join_ie_differs` counts joins whose association request, as `assoc_req_ies` reports it, carried another RSN or WPA element than the one the join gave the firmware. The check reads the elements from byte 0 Each one is logged `cywfm: join: request has RSN capabilities 0x...., wpa_supplicant's element 0x....` when only the capabilities differ, else `cywfm: join: request element against wpa_supplicant's: element differs`. `no RSN or WPA element sent` and `request elements not readable` are logged and not counted. It needs `assoc_info` 1 ([net80211-design.md](net80211-design.md#the-element-in-the-request-and-in-message-2-of-4)).

  `join_ie_rejoins` counts associations that `join_ie_rejoin` 1 left and joined again, at most one per join request. Each one is logged `cywfm: join: request element differs from wpa_supplicant's; leaving and joining again`. When the second request differs too, the association is reported and logged `cywfm: join: request element still differs after the rejoin; association reported`. A join event that comes between the decision and the second `join` command belongs to the association left and is logged `cywfm: join: <event> status N of the association left, ignored`. The rejoin's join waits for the link down of the association left and for the settle; the lines are `cywfm: join: rejoin after the link down (N ms after the leave) and 500 ms settle` and, when no link down came within 1000 ms, `cywfm: join: rejoin without a link down of the association left after 1000 ms`. When that join fails, the line is `cywfm: join: the rejoin's join failed; the next join is an ordinary one`; a request that still differs after it is reported with `request element differs after a failed rejoin; association reported, no second rejoin`.

  `join_seq_bursts` counts the bursts of `join_seq_burst` whose scan request the firmware accepted since attach. It is counted before the wait, so a burst that timed out is in it. Switch 0, a join that is not the first, a scan already running, no channel and a refused request do not count. `join_seq_burst_probes` is the number of probe requests the last of those bursts asked for, 1 to 16, 0 before the first. Both go back to 0 at attach. Read in source (`driver/cywfm_scan.c`), compiled, never run on a board.

  `join_unsolicited` counts authentication, association or reassociation events with status 6, `unsolicited`, that came during a join and were ignored instead of ending it. Each one is logged `cywfm: join: <event> status 6 (unsolicited) ignored, the join goes on (N so far)`. The rule is in [net80211-design.md](net80211-design.md#join-events).

- Channel table after a country change:

  `chan_table_writes` counts the times the country task rewrote net80211's channel table because the firmware's table differed; an unchanged table is not written. `chan_table_moves` counts those rewrites that moved channels: a channel added below the highest one moves those above it. `DFS` and `PASSIVE` marks and changes after the last kept entry do not count.

  Only a reader running during such a copy can miss a channel. A `country` request, including the one `create` sends, returns after the rewrite ([hostap-net80211.md](hostap-net80211.md) section 1.2).

  Measured on the Pi 4: `create` without a country writes 0 and moves 0; `create ... country GB` writes 1 and moves 1 and returns after 79 ms. The log line `channel table from the firmware: N channels, ...` names the case each time.

- Early EAPOL: Frames that came before `RUN`: `rx_eapol_held` kept, `rx_eapol_passed` passed up on entering `RUN`, `rx_eapol_stale` freed as older than 2 s or replaced.

- Bus speed: `bus_hs_set` is 1 while card and controller run high speed. `bus_hs_why` is the outcome at the last load: `off`, `on`, or the reason it stayed at default speed. `bus_speed_reg` is CCCR `0x13` as read before the switch. The clock reached is in `bus_clock_set`.

- Aggregates: `rx_glom` counts frames on the aggregate channel; they are dropped unless `glom_rx` is 1.

- Function 2 block mode: `f2_block_max` is the blocks per block-mode CMD53, 64 while on, 0 off. `f2_block_cmds` counts block-mode CMD53 sent since load.

- Card interrupt: `card_intrs` counts interrupts taken. `card_intr_wakes` counts poll rounds started by one.

- Bus sleep: `bus_sleep_sr` is -1 not probed, 0 no engine or set-up failed, 1 set up.

- Firmware offloads: `offload_v4` and `offload_v6` count addresses in the firmware tables. `offload_errors` counts plans the firmware refused; the first "unsupported" answer to an ND step is not one. `offload_nd_absent` is 1 once the firmware has answered an ND step "unsupported": no ND step is sent until the module is reloaded, and the one probe counts once in `ctl_fw_errors`. `offload_over` counts tables cut at 8 addresses.

- Monitor probe: Run on the Zero 2 W; `mon_rx.not_ours` counted frames of other stations with modes 1 and 3.

  `mon_status` is the last `SET_MONITOR` with its errno and firmware status and the `GET_MONITOR` read back; `none sent`. `mon_sets` counts commands 108 sent. `mon_on` is 1 while armed.

  `mon_rx.refused` counts frames the header checks refuse, also counted in `rx_drop`. `mon_rx.not_bcdc`: BCDC version not 2, dropped. `mon_rx.not_ours`: destination neither this station nor a group address, dropped. `mon_rx.unlogged`: beyond 8 log lines a second.

  Counted only while armed. Frames for this station and group frames are not counted and take the normal path. With a monitor interface (`monitor` 1 or 3) the counters run too; a log line per frame only with `mon_probe` 1.

- Monitor interface: Run on the Zero 2 W and, since mon4, on the Pi 4. [monitor-mode.md](monitor-mode.md), sections 8 and 8.11.

  `mon.delivered` counts frames given to net80211, and by type `mon.mgmt`, `mon.ctrl`, `mon.data`, `mon.ext`. `mon.bytes` and `mon.len_max` both count frames as received, FCS included.

  Refused by the frame parser: `mon.empty`, `mon.too_long` (above 11454 bytes), `mon.bad_version`, `mon.trunc` (shorter than the header of its type). `mon.no_mbuf` counts frames with no mbuf or no receive parameter tag.

  Facts for the board session: `mon.ctl10` and `mon.ctl14` (ACK and CTS of 10 or 14 bytes: whether frames carry their FCS). Both count control frames as the chip delivers them, with their FCS, so `ctl10` 0 while 10-byte frames are handed up is expected (measured on the Zero 2 W: `ctl14` 262, `ctl10` 0, ACK and CTS handed up at 10 bytes). `mon.beacon_bcast` and `mon.beacon_odd` (address 1 of a beacon at bytes 4-9 broadcast or not: whether the 2 bytes after frame control keep the 802.11 layout; `beacon_odd` 0 on the Zero 2 W). `mon.signal` and `mon.no_signal` (frames delivered with a signal between -128 and -1 dBm, from bytes 2-3 or from the receive status header, and without one; 3108 and 37 on the Zero 2 W, 3701 and 0 on the Pi 4). `mon.chan_same` and `mon.chan_other` (the channel in a beacon's DS element against the set channel).

  Channel sets for the monitor interface: `mon.chan_sets`, `mon.chan_errors`, `mon.chan_errno`.

  `mon.format` is the chip's frame format: `bare frame, signal in bytes 2-3` or `64-byte receive status header`; `none` before a load with `monitor` 1 or 3.

  CYW43455 only: `mon.hdr_short` (refused, shorter than the receive status header), `mon.hdr_len` (refused, the header's length neither the frame nor up to 2 more), `mon.hdr_err` (delivered, the header's error word not 0), `mon.hdr_chan_other` (delivered, the header's channel not the set one). All four 0 on the Pi 4.

- Pi 5 power line: `pi5_wl_on_state` is what `pi5_wl_on` did at this load: `off`; `not used: <reason>` (the first guard that failed); `checked: data 0x… dir 0x…` (mode 1, the words of GIO bank 0); `cycled: data 0x…` (mode 2, the data word after the line went high); `failed: before 0x… after 0x…` (a read-back showed a change outside bit 28; the bring-up stopped). Through gpio(4): `checked through gpio(4): pin 28 out high`; `cycled through gpio(4): pin 28`; `failed through gpio(4): pin 28 error E` (E is an errno, 5 also when the read-back was not the level written; the bring-up stopped). Log lines on that route: `WL_ON through gpio(4): <gpioN>: pin 28 out high`, `WL_ON on GIO: checked, nothing written`, `WL_ON cycled through <gpioN>: low 100 ms, settle 250 ms`; on failure `WL_ON through gpio(4): pin 28 error E`, then `WL_ON put back high through gpio(4): error E2, now high|low|unknown; no more writes until the next load`. Bus `mmcbr` only.

- Error recovery: `fault` is the text of the last fault of this load and what followed, `none` before the first; `restarts` is the number of automatic restarts in this load, 0 at each load. After `down` the counters of the failed load are cleared, so `fault` and the log line are the only record of the fault. The text is one class and one ending:

  | Class | Text | Found when |
  | --- | --- | --- |
  | `bus` | `bus: 10 failed polls, error N` | ten poll rounds in a row failed with errno N |
  | `frames` | `frames: 10 polls with refused frames and none valid` | ten poll rounds in a row refused frames and took none |
  | `trap` | `trap: mailbox 0xN` for a real halt, `trap: firmware halted` for an injected one, then `, type 0xN epc 0xN pc 0xN` and `, assert line N` when the trap record in the firmware's shared area could be read; measured on the Pi 4, a real trap reads `trap: mailbox 0x40012, type 0x4 epc 0xN pc 0xN`, and the record was read in 10 of 10 traps | the firmware reported a halt |
  | `silent` | `silent: 3 commands without an answer` | three commands timed out with no frame received in between |
  | `stall` | `stall: held N ms after a re-join, no frame since` | the flow control guard's re-join did not release the data |
  | `stuck` | `stuck: a request is still in the controller` | a request to the bus controller did not finish |

  Endings: `; down` (no restart: `recover` is 0, its limit is reached, or the chip is not restarted for this class); `; restart N of M`, which becomes `; restarted N of M` after a restart that reached `net80211` and `; restart N of M failed after <stage>` after one that did not; `; restart the board` (`stuck`); `; during the bring-up` (the recovery was not armed yet, nothing was done); `; no recovery thread` (the thread could not be started).

  Each fault is logged as `cywfm: <text>`, and a `DOWN` is followed by `: reload the module (kldunload cywfm; kldload cywfm)`. It also sends `devctl_notify("cywfm", "chip", <type>, "class=<class>")`, which `devd(8)` sees as system `cywfm`, subsystem `chip`, with `<type>` `DOWN` (the interface went down for good, also after a restart whose start failed), `RESTARTED` (a restart reached `net80211`) or `HOLD` (`stuck`), and `<class>` one of `bus`, `frames`, `trap`, `silent`, `stall`, `stuck`. A rule that creates `wlan0` again:

  ```
  notify 100 {
  	match "system"	"cywfm";
  	match "type"	"RESTARTED";
  	action "ifconfig wlan0 create wlandev cywfm0 && service netif start wlan0";
  };
  ```

  The rule is an example; it is not shipped and has not run. The recovery ran on the Zero 2 W and the Pi 4 (every class by injection, `recover` 0 and 1, the restart limit, the partial restart, the unload during a restart). The decision and the text are host-tested. A real trap and its trap record have run on the Pi 4, not on the Pi 5; the real `bus`, `frames` and `stall` faults have been seen on no board. Design: [error-recovery.md](error-recovery.md).

- Bluetooth coexistence: `btc_mode` is the firmware's coexistence mode, read from the firmware at each call. It is read only and root only (`priv_check(PRIV_DRIVER)`), and it carries `CTLFLAG_SKIP` (read in source), which keeps it out of the `sysctl -a` listing (measured on the boards: 0 lines): name it to read it. Whether `sysctl hw.cywfm` also leaves it out is not settled: the board runs disagree, so the check counts only a line that starts with `hw.cywfm.btc_mode:`. Each read sends one command to the firmware, so the value is the current one and not the one at load. It is -1 when the firmware did not answer or no poll thread runs, and the read fails with `ENXIO` when the module is not up. The module writes no coexistence setting ([bt-coex.md](bt-coex.md)). Nothing is cached. The firmware answers 0 after the load and 1 later: measured, 3 of 3 loads on each board, the first 1 comes after `ifconfig wlan0 create` on the Zero 2 W and after the country is set (`country GB`) on the Pi 4 and the Pi 5. The line logged at load is the value before any interface exists. Read in source (`driver/cywfm_btc.c`); the per-call read and the values are measured as above.

## Logging

### Access point

Events and joins:

- Every event of a hostap vap is one line `cywfm: ap: event <name>: status, reason, auth type, flags, ifIdx, bssIdx, data length, address`.
- A join adds `station joined: aid, stations, the security of the BSS (`open`, `WEP`, `WPA`, `WPA2`, `WPA+WPA2`), authorised or waiting`.
- Right after it comes `join request: rates, element bytes, the elements the request carried (`RSN element`, `WPA element`, `HT (not used)`)`.
- A leave is `station left (<event>, reason)`, with `no BSS running, nothing removed` outside a running BSS: net80211 removes the nodes itself.
- A join before the BSS runs is `join ignored: no BSS running; station removed in the firmware` (command 201 at once).
- A refused join is `join refused: <why>`: `join refused by net80211: no association ID` when the table is full, or `the BSS restarted during the join`.

Two lines per join, measured on the Zero 2 W (0 of 24 cut):

- Each line stays under the 128-byte `PRINTF_BUFR_SIZE` of the arm64 kernel (`sys/arm64/conf/std.arm64` 56): a longer line leaves `printf()` in pieces, and another thread's line can come between them. The element wait line below is kept short for the same reason.
- Hostapd's port changes are `hostapd authorised a station` and, only with `debug` 1, `hostapd unauthorised a station`. Hostapd closes the port of every station that joins, so that line comes with every join and says nothing.
- The security label follows the BSS flags, so a request that carries a WPA element in a WEP BSS is labelled `WEP` (`driver/cywfm_wlap.c` `cywfmWlApAuthAtJoin()`, read in source).

BSS start and stop:

- Each BSS start is `BSS started: generation, channel, chanspec, security, ssid length, beacon, dtim, steps`. The SSID appears only with `debug=1`.
- Each failed start or stop step is `<start|stop> step N failed: <name>, command, value: firmware status, errno`.
- A `SET_SSID` the firmware reports failed before the steps are done is `BSS start failed: the firmware reported SET_SSID failed or the BSS stopped during the steps`, then `BSS not started: wlanN to INIT`. This also holds for `DFS_AP_STOP` and `CSA_COMPLETE_IND` during the steps, each noted as `<event> during start attempt N: the start fails`.
- One that comes before the start sent its own `SET_SSID` is `<event> before start attempt N sent its SET_SSID: ignored (the previous stop's)`.
- Group keys the key task's queue could not take after a start are `N group keys not queued after the start`.
- Each stop is `BSS stopped`. The firmware values the stop writes back are logged once (`firmware values kept for the stop`).

Refused starts and waits:

- A start refused before any command names its cause: the channel, the security, or the SSID length (an SSID over 32 bytes; an empty one is a wait, compiled, not run).
- The cause can also be (measured 1 of 1) `pairwise ciphers of the WPA and RSN elements differ or list two`, for a mixed network whose two elements do not name the same single cipher.
- A refused security ends `offered: open, WEP, WPA2-PSK with CCMP only, WPA-PSK and WPA/WPA2-PSK with TKIP or CCMP`.
- A start before hostapd has delivered its RSN or WPA element is `cywfm: ap: BSS start waits: element not delivered yet (<security>); the start is repeated`. The text is kept short so that `printf()` does not cut it, as above. It was measured 5 of 5 first starts. Before that wait existed, the log read `BSS start refused before any command: element past the end`, measured, 11 starts of 11 by the tester's count.

Security and keys:

- The security in `BSS started` is `open`, `WEP`, `WPA-PSK`, `WPA2-PSK` or `WPA/WPA2-PSK` (both elements; `F_WPA1` without a WPA element runs as `WPA2-PSK`).
- The group keys sent again after a start log `ap: group key N (AES-CCM|TKIP), B bytes: errno E` (TKIP, 32 bytes with both MIC keys).
- WPA-PSK with TKIP only started a BSS in the runs (group key 1 with errno 0, 8 group rekeys) but no client joined and no scan showed its beacon. The mixed mode with different lists failed at message 3 of 4 and is refused at the start.
- A Michael failure (event `MIC_ERROR` in both roles, compiled, never run) is one line `wlanN: MIC error (Michael), <group|pairwise> key, from <address>, flags 0x..: reported to net80211`. It goes to `hostapd` or `wpa_supplicant` as `RTM_IEEE80211_MICHAEL`, which run the countermeasures. Without a TKIP group key on the vap it ends `no TKIP key, not reported`. There is no counter of the module's: net80211 counts the reported ones in `is_rx_tkipmic`.

### Second interface

- Every `interface_create` try is one line `interface_create version N for <address>: errno E` or `... taken: answer address, if_index`. The version query is `firmware reports version N`.
- The IF event is `event interface <add|delete|change>: ifidx, bsscfg, role, flags, status, address, message ifidx and bsscfg`.
- The result is `second interface created: version, IF event after N ms: ifidx, bsscfg, role, address (asked ...)`. The address read back is `cur_etheraddr of bsscfg N: <address>, as confirmed` (or `not the address of the IF event`).
- The removal is `interface_remove of bsscfg N on interface M: errno E` and `second interface removed: IF event after N ms`.
- `no interface event add in 1500 ms` appears when the firmware does not confirm. Then, and when the event's indexes are refused, the log reads `second interface: the firmware may still hold the interface; reload the module before the next attempt`.
- A late add event of that creation is removed: `late interface event add, ifidx N, bsscfg M, of an abandoned creation: interface_remove errno E` (never for index 0 or above 15).
- A key of the second interface after its interface is gone: `key: index N of a removed interface dropped`, never sent to bsscfg 0.
- Events of a bsscfg other than 0 that is not mapped (while the second interface is being created, or the bsscfg of one already removed) are dropped with `event N (<name>) of bsscfg N, not mapped, dropped`.
- Events of the second interface's bsscfg go to the access point code. An access point event of another bsscfg is dropped there with `ap: event <name> of bsscfg N is not the access point's: dropped`.

### Station beside an access point

- Every iv_newstate call that is not the normal path, and every decision on it, is one line `wlanN: state <A> -> <B> (iv_nstate <C>): <why>`. The reasons are `parked by the other interface's scan (markwaiting): absorbed, nothing sent`, `... not absorbed (hw.cywfm.ap2_absorb=0): stock handling`, `... in a state that is not absorbed: stock handling`, `woken by the station's RUN (wakeupwaiting)`, `INIT to RUN: the start waits for create_ibss's RUN to RUN`, `direct call not classified: stock handling` and `the interface's address was changed: refused`.
- An unpark is `wlanN: unparked (wlanM scans): SCANWAIT cleared, state <S> kept`.
- Each station join beside an access point is `join beside the access point: channel N, access point channel M (running|not running): no DOWN/UP, PM p, roam_off r: <why>`. A join on another channel logs `join on another channel: access point stopped`, then the `BSS stopped` line.
- With `ap2_follow=0` the join line ends `access point left running (hw.cywfm.ap2_follow=0: nothing would start it again)`.
- After each station `RUN`, and after its `SCAN` or `INIT` while a join has stopped the access point: `follow check: station <state>, chanspec 0x.... (bsscfg 0, channel N), access point 0x.... (bsscfg M, channel K): <why>`. The reasons are `restart on the station's channel`, `access point BSS stopped: restart on the station's channel`, `the station's join ended without RUN: restart on the access point's channel`, `station joining: the end of its join decides`, `station not in RUN: access point kept`, `nothing to do`, `following off`, `access point not in RUN`, `access point interface not running` and `a state change is pending: the next one decides`. Only the first three queue a restart and count in `ap2_follows` or `ap2_restores`.
- Each access point start on the second interface: `ap: second interface: chanspec 0x.... on bsscfg 0 (station), 0x.... on bsscfg N before the start; channel C at 20 MHz (the station's | station not in RUN: the access point's own | station chanspec not read: net80211's, net80211 channel K)`. Then come the `BSS started` line and `chanspec 0x.... sent, 0x.... read back`, read on the access point's interface.
- A changed address on the second vap: `wlanN: address A is not B, the one the firmware took: a changed address is not supported (ifconfig wlanN ether B)`.
- Removing the station while the access point exists: `station removed while wlanN exists: ...`.
- A refused vap names the reason (`interface refused: ...`, `wlanmode ... not supported`).

### Re-join (only with `debug` 1, compiled, not run)

`cywfm: EAPOL <message> <received|sent> at N ms, flow control mask 0xN` for each EAPOL-Key frame before the pairwise key is installed, and `cywfm: interface N <left RUN|entered RUN|join sent|at the stall> at N ms: running R, port open P, key gate G (N left), N queued, N flushed, EAPOL kept K, flow control mask 0xN`. The state line is printed from a state change, a join and the stall guard, never from the data path.

### Monitor probe (armed only)

Each counted frame, at most 8 lines a second: `cywfm: mon rx <class>[: reason]: N bytes, bcdc flags 0x.. prio 0x.. flags2 0x.. offset N words, K not logged before; <first 48 bytes in hex>`. These lines hold other stations' addresses.

### General

The first eight frames after a load are logged with channel, length, sequence number and credit window; `debug=1` logs every one. Join and link changes are logged; the SSID only with `debug=1`, keys never.
