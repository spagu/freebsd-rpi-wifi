# High-speed bus, 50 MHz

Specification of the switch of the SDIO bus from default speed (4 bits, 25 MHz) to high speed (4 bits, up to 50 MHz), behind `hw.cywfm.bus_hs` (default -1, the board profile; no board's profile turns it on, so it is off unless set to 1: [board-defaults.md](board-defaults.md)). The code is compiled for the `mmcbr` bus layer and has run on the Zero 2 W, the Pi 4 and the Pi 5 (section 9); the Pi 5 runs were made on FreeBSD 15.0 and have not been repeated on 15.1. The `sdiob` layer is compiled and not run.

## Sources and marks

| Mark | Meaning |
| --- | --- |
| **[F]** | FreeBSD 15.1-RELEASE sources, `sys/` (file and line given) |
| **[L]** | Linux `master`: `drivers/mmc/core/sdio.c`, `drivers/mmc/core/sd.c`, `include/linux/mmc/sdio.h`, `drivers/mmc/host/sdhci-iproc.c` |
| **[O]** | OpenBSD `master` of the source mirror: `sys/dev/sdmmc/sdmmc_io.c`, `sdmmc_ioreg.h`, `if_bwfm_sdio.c` |
| **[R]** | read or measured on a board |
| **[U]** | unverified: to be checked on the board, with the probe given |

Facts only, no code taken over.

## 1. Card side

- The bus speed register is CCCR byte `0x13`. Bit 0, SHS, is read only: the card supports high speed. Bits 3:1, BSS, select the bus speed; code 1 (SDR25, value `0x02`) is the high-speed enable EHS. Codes 2 to 4 are UHS modes (SDR50, SDR104, DDR50), which need 1.8 V signalling and are out of scope here. `sys/dev/mmc/mmcreg.h:575-583` (`SD_IO_CCCR_SPEED`, `CCCR_SPEED_SHS`, `CCCR_SPEED_EHS`) **[F]**; the same values in `include/linux/mmc/sdio.h:134-144` **[L]** and `sdmmc_ioreg.h:76-84` **[O]**.
- To enable, OpenBSD clears the whole BSS field and then sets EHS; it refuses when SHS is clear (`sdmmc_io.c:888-900`) **[O]**. Linux sets or clears only the EHS bit in the value read (`sdio.c:397-425`) **[L]**. `cywfm` clears the field and writes the code (`cywfmSpeedValue()`, `driver/cywfm_hs.c`), then reads the register back and requires the field to hold the code (`cywfmSpeedIsHs()`).
- With high speed on, Linux runs SDIO cards at 50 MHz whatever the CIS says: "it seems that 50 MHz is mandatory" (`mmc_sdio_get_max_clock()`, `sdio.c:442-463`) **[L]**. `cywfm` uses the same limit, `CYWFM_SDIO_HS_CLOCK` in `driver/cywfm_sdio.h`.
- Whether the CYW43455 (Pi 4, Pi 5) and the 43436 (Zero 2 W) set SHS is **[U]**. Probe: `hw.cywfm.bus_speed_reg` after a load with `hw.cywfm.bus_hs=1` (bit 0).
- Neither reference driver for this chip does anything about the bus speed: `if_bwfm_sdio.c` has no speed or clock code **[O]**; the switch is the job of the generic SDIO layer in both systems.

## 2. Host side

### What the bridge interface offers (`mmcbr` route, GENERIC)

The module sets ivars of the idle `mmc` bus and calls `mmcbr_update_ios`, as for the width (`driver/cywfm_host.c`). On `sdhci(4)` without MMCCAM:

| Item | Behaviour | Source |
| --- | --- | --- |
| `caps` | `MMC_CAP_HSPEED` when the controller's capability bit `SDHCI_CAN_DO_HISPD` is set | `dev/sdhci/sdhci.c:974-975` **[F]** |
| `f_max` | the base clock of the controller | `sdhci.c:951` **[F]** |
| `clock` | rounded down to `base / (2n)` on an SDHCI 3.0 controller; `mmcbr_get_clock` returns the rounded value | `sdhci.c:2546-2567` **[F]** |
| host control high-speed bit | set when the clock is above 25 MHz, unless the slot has `SDHCI_QUIRK_DONT_SET_HISPD_BIT`; the timing ivar plays no part | `sdhci.c:1391-1395` **[F]** |
| host control 2 | UHS mode SDR25 for a clock above 25 MHz on an SDHCI 3.0 controller | `sdhci.c:1330-1361` **[F]** |
| `timing` | stored only (`sdhci.c:2587`); read by `set_uhs_timing` for DDR modes | **[F]** |

So on this route the clock alone switches the controller. The module still sets `bus_timing_hs`, so that a bridge driver that reads the timing gets the truth (`driver/cywfm_hshost.c`). Host control 2 with a UHS mode at 3.3 V signalling should have no effect, as already noted in [findings.md](findings.md), section 5 **[U]**; probe: `sysctl dev.sdhci_bcm.0.slot0.debug.dumpregs` at 50 MHz, `Host ctl2` field.

### Per controller and board

| | Zero 2 W | Pi 4 | Pi 5 |
| --- | --- | --- | --- |
| Driver, node | `sdhci_bcm0`, `mmcnr@7e300000`, `brcm,bcm2835-mmc` **[R]** (`dev.sdhci_bcm.0.%pnpinfo`) | the same controller and driver ([findings.md](findings.md), section 1) **[R]** | `sdhci_acpi1`, `_HID BRCM5D12`, matched through `_CID 80860F16` **[R]** |
| Quirks | `DATA_TIMEOUT_USES_SDCLK`, `BROKEN_TIMEOUT_VAL`, `DONT_SET_HISPD_BIT`, `MISSING_CAPS` (`arm/broadcom/bcm2835/bcm2835_sdhci.c:123-125`) **[F]** | the same | `WAIT_WHILE_BUSY`, `PRESET_VALUE_BROKEN` (`dev/sdhci/sdhci_acpi.c:68-70`) **[F]**: no `DONT_SET_HISPD_BIT` |
| High-speed capability | set by the driver while `hw.bcm2835.sdhci.hs` is 1, the default (`bcm2835_sdhci.c:108,146,313-314`) **[F]**; `dumpcaps` prints `HS` **[R]** | the same (`dumpcaps` `HS`, [findings.md](findings.md), section 5) **[R]** | from the controller's capability register: `0x55eec832`, bit 21 set **[R]** (section 9) |
| Base clock | 200 MHz (`dumpcaps` `200MHz`) **[R]** | 250 MHz **[R]** | 200 MHz (`dumpcaps` `200MHz 8bits`) **[R]** |
| 25 MHz default | 200/8, clock register `0x0407` **[R]** | 250/10 | 25 MHz measured **[R]** ([boards.md](boards.md), Raspberry Pi 5) |
| High speed reached | 200/4 = 50 MHz exactly | 250/4 = 62.5 MHz is above 50, so 250/6 = **41.67 MHz** | 200/4 = 50 MHz exactly **[R]** |
| Host high-speed bit | never set (quirk) | never set (quirk) | set above 25 MHz **[R]**: host control `0x07` at 50 MHz, `0x03` at 25 MHz |

- No `max-frequency` and no `cap-sd-highspeed` in the Zero 2 W tree for this node (`ofwdump -p /soc/mmcnr@7e300000`) **[R]**, so `mmc_fdt_parse` changes neither `f_max` nor `caps` (`dev/mmc/mmc_helpers.c:48-49,102-108`) **[F]**. The node carries `brcm,overclock-50 = <0>`, a property no FreeBSD driver reads.
- Linux describes the same controller the same way: `bcm2835_data` sets `SDHCI_CAN_DO_HISPD` and `SDHCI_QUIRK_NO_HISPD_BIT` (`sdhci-iproc.c:252-269`) **[L]**, and the Linux core switches an SDIO card to high speed whenever the host has the high-speed capability (`sdio.c:874-886`) **[L]**. With the host bit off, the controller keeps its default-speed output timing while the card runs high-speed timing. Whether that holds at 50 MHz (Zero 2 W) and 41.67 MHz (Pi 4) on these boards is **[U]**; it is what the check after the switch is for.
- The Pi 5's SD card slot, the same controller type at another address, runs its card at 50 MHz **[R]**. That said nothing certain about the Wi-Fi slot's capability register; `sysctl dev.sdhci_acpi.1.slot0.debug.dumpcaps` reads it (`0x55eec832`, section 9).
- Wiring: trace lengths, series resistors and pad drive strength of GPIO 34-39 (Pi 4, Zero 2 W) and of the Pi 5 Wi-Fi lines are not known from anything read here **[U]**. The module changes no pad setting.

## 3. Order of the switch and the check

The references switch the card to high speed before raising the clock, and the clock before widening the bus:

- Linux: `sdio_enable_hs()`, then `mmc_set_timing(MMC_TIMING_SD_HS)`, then `mmc_set_clock()`, then `sdio_enable_4bit_bus()` (`sdio.c:874-892`) **[L]**. An error of the switch ends the card's initialisation; there is no retry at default speed **[L]**.
- OpenBSD: `sdmmc_io_set_highspeed()`, then the clock at 50 MHz with high-speed timing, then 4 bits; without high speed it stays at 25 MHz and 1 bit (`sdmmc_io.c:188-199`) **[O]**. No check after the switch **[O]**.

`cywfm` keeps its existing bus stage (4 bits at 25 MHz, `cywfmBusSetUp()`) and adds the switch as stage `speed`, after stage `chipid` (`driver/cywfm_hsbus.c`, hook in `cywfmBringUp()`):

1. Decide (`cywfmHsDecide()`, host-tested): `hw.cywfm.bus_hs` set; width and clock set by the module (always on `mmcbr`; on `sdiob` only with `hw.cywfm.sdiob_bus=1`); host with the high-speed capability; host `f_max` above 25 MHz; card SHS bit set. Otherwise the reason is logged, `hw.cywfm.bus_hs_why` says it, and the bus stays at default speed.
2. Card: write EHS to CCCR `0x13` (CMD52 at 25 MHz), read it back. A card that does not show the code is set back and the bus stays at default speed (`card refused the switch`).
3. Host: high-speed timing and the clock from `cywfmClockSelect(50 MHz, f_max, true)`; the reached clock is read back into `hw.cywfm.bus_clock_set`.
4. Check: the chip ID register of the chip common core read 8 times through `cywfmBpRead32()` and compared with the value read at default speed in stage `chipid`.

Why after `chipid`: the CMD52 read that `cywfmBusSetUp()` uses to confirm a bus change runs on the command line only. The chip ID read is a 4-byte CMD53 on function 1, which moves data on the 4 data lines, and stage `chipid` gives a known value to compare with. Function 1 and the ALP clock are needed for that read, so the check cannot come earlier.

## 4. The way back to 25 MHz

- After a failed step 3 or 4: the host first (normal timing, the clock in use before the switch), then the card (EHS cleared), then one chip ID read at default speed. `hw.cywfm.bus_hs_fallbacks` counts these, the log says at which clock it failed, and the bring-up goes on at default speed. Only when that last read fails too does the bring-up stop at stage `chipid`, as it would with any broken bus.
- Host before card, because a card in high-speed mode is expected to work at 25 MHz, while a card at default speed driven at 50 MHz is not **[U]**: the fallback's chip ID read shows it.
- At unload, `cywfmHsDown()` runs the same way back before the bus is narrowed to 1 bit (`cywfmBusRestore()` on `mmcbr`, `cywfmSdiobDown()` on `sdiob`). The host is not touched while a request is still in the controller.
- A chip that keeps its power between loads (Pi 5, and any board with `hw.cywfm.manage_pins=0`) may come back with EHS still set after an unload that did not finish; the next load starts at 400 kHz and 25 MHz in normal timing, which a high-speed card should follow **[U]**. Whether the I/O reset of the CCCR (`CYWFM_CCCR_IO_ABORT_RES`) clears EHS is **[U]**: `hw.cywfm.bus_speed_reg` at the next load shows it.

## 5. The `sdiob` route (kernels with MMCCAM)

- The kernel leaves an SDIO-only card at 1 bit, the identification clock and normal timing (`cam/mmc/mmc_xpt.c:641-653`) **[F]**. The module changes the bus only with `hw.cywfm.sdiob_bus=1` ([pi5.md](pi5.md)); high speed needs that too (`bus left to the kernel` otherwise).
- Capabilities and highest clock come with the current transfer settings: `host_caps`, `host_f_max` (`sdhci.c:2678-2682`) **[F]**.
- Timing and clock go down together as one `XPT_SET_TRAN_SETTINGS` with `MMC_BT | MMC_CLK` (`cam/cam_ccb.h:1090-1095`) **[F]**; the clock is rounded to the divider (`sdhci.c:2774-2777`) and read back. Under MMCCAM the host control high-speed bit follows the timing, not the clock (`sdhci_cam_update_ios()`, `sdhci.c:2852-2856`) **[F]**, still subject to `DONT_SET_HISPD_BIT`.
- Code: `cywfmHsHostCaps()` and `cywfmHsHostSet()` in `driver/cywfm_sdiob_cam.c`. Compiled on the Pi 5 against 15.0 `GENERIC-MMCCAM`, 0 warnings; **not run**.

## 6. Settings

| Name | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `hw.cywfm.bus_hs` | loader tunable, read-write | -1 | -1: the board profile, off on every board; 1: switch to high speed after stage `chipid`. 0: nothing is read or written and no stage is added |
| `hw.cywfm.bus_hs_set` | read only | 0 | 1 while card and host run high speed |
| `hw.cywfm.bus_hs_why` | read only, string | `off` | outcome at the last load: `off`, `bus left to the kernel`, `host offers no high speed`, `host clock at most 25 MHz`, `card without high speed`, `card refused the switch`, `on`, `check failed, back at default speed` |
| `hw.cywfm.bus_speed_reg` | read only | 0 | CCCR `0x13` as read before the switch (only read with `bus_hs=1`) |
| `hw.cywfm.bus_hs_fallbacks` | read only, counter | 0 | switches undone after a failed check, since the module was loaded |
| `hw.cywfm.bus_clock_set` | read only (exists) | | the clock reached, as the controller rounded it |

`hw.cywfm.bus_clock` stays the default-speed clock (at most 25 MHz) and is the clock the fallback returns to. Stage `speed` appears in `hw.cywfm.stage` and can be named in `hw.cywfm.stop_after` only with `bus_hs=1`.

## 7. Open items for the board session

| # | Item | Probe |
| --- | --- | --- |
| U1 | The cards set SHS. **[R]** Zero 2 W, Pi 4 and Pi 5: yes (section 9) | `hw.cywfm.bus_speed_reg` bit 0, each board |
| U2 | The Pi 5 Wi-Fi slot has the high-speed capability, and its base clock. **[R]** Capability register `0x55eec832` (high-speed bit set), base clock 200 MHz (section 9) | `sysctl dev.sdhci_acpi.1.slot0.debug.dumpcaps` |
| U3 | High-speed card timing with the host bit off works at 50 MHz (Zero 2 W) and 41.67 MHz (Pi 4). **[R]** `bus_hs_why` `on`, `bus_hs_fallbacks` 0 and no `rx_errors` under TCP on both | `bus_hs_why` `on`, `bus_hs_fallbacks` 0, then the traffic below without `rx_errors` |
| U4 | Host control 2 SDR25 at 3.3 V has no effect. **[R]** on the Pi 5 (section 9): the dump was read (host control 2 `0x0001` at 50 MHz, `0x0000` at 25 MHz, host high-speed bit set) and transfers ran without a bus error; open on the Zero 2 W and the Pi 4, where the dump did not appear in the log | `dev.sdhci_bcm.0.slot0.debug.dumpregs` at high speed |
| U5 | A high-speed card follows 25 MHz in normal timing (fallback, next load). Second half **[R]** on the Zero 2 W and the Pi 5: a load at `bus_hs=0` after one at 1 came up at 25 MHz without an error. The fallback itself never ran: `bus_hs_fallbacks` was 0 in every load on all three boards | force the fallback: none in the code; watch the first fallback that happens, and a load after an unload with `bus_hs=1` |
| U6 | The I/O reset clears EHS | `hw.cywfm.manage_pins=0` load after a `bus_hs=1` load: `bus_speed_reg` bits 3:1 |
| U7 | `sdiob` route compiles and works | build with `CYWFM_BUS=sdiob`; Pi 5 MMCCAM kernel, `sdiob_bus=1`, `bus_hs=1` |
| U8 | Wiring of each board holds the clock. **[R]** at 50 MHz on the Pi 5, 41.67 MHz on the Pi 4 and 50 MHz on the Zero 2 W: no bus error in loads, reload cycles and TCP (section 9) | U3 under load and in the reload cycles |
| U9 | Pi 4: the firmware sets the EMMC clock to 200 MHz on request, without touching EMMC2. Step 1 done **[R]**: the firmware reports EMMC (id 1) at 250 MHz with minimum and maximum both 250 MHz, so 200 MHz is outside the range it reports; EMMC2 (id 12) is a separate clock at 100 MHz. Whether a set is clamped to 250 MHz is open (step 2, not run) | section 10, board check steps 1 and 2 |

## 8. Measurement plan

Per board (Zero 2 W, Pi 4, Pi 5), with the owner's consent for each load:

1. `kenv hw.cywfm.bus_hs=1 hw.cywfm.stop_after=speed; kldload`. Read `bus_hs_set`, `bus_hs_why`, `bus_speed_reg`, `bus_clock_set`, `bus_hs_fallbacks` and the `cywfm:` log lines. Expected clocks: 50 000 000 (Zero 2 W), 41 666 666 (Pi 4), U2 (Pi 5).
2. Full load at `bus_hs=0` and at `bus_hs=1`: the firmware download time from the log (`written in N ms`). The download runs in 64-byte commands, so command overhead may keep the gain well below a factor of two **[U]**.
3. TCP both ways, one connection, 15 s, three runs each, at 25 and at high speed, same channel and position as the earlier runs ([boards.md](boards.md)); `rx_errors`, `rx_seq_lost`, `ctl_timeouts` before and after.
4. `tools/reload-test.sh 10` with `bus_hs=1`: every cycle `bus_hs_why` `on` and `bus_hs_fallbacks` 0, unload clean.
5. Pi 4 only: steps 3 and 4 with the SD card writer running, as for the shared interrupt runs.

Results go into this file (marks **[U]** become **[R]**) and into [boards.md](boards.md), "Bus clock". A board profile turns `hw.cywfm.bus_hs` on only after these runs.

## 9. What the boards report at high speed

**[R]** `mmcbr` route; the Zero 2 W and the Pi 4 on FreeBSD 15.1, the Pi 5 on 15.0. Every load with `bus_hs=1` reported `bus_hs_why` `on`, `bus_hs_set` 1, `bus_speed_reg` 1 (SHS set, no speed selected before the switch) and `bus_hs_fallbacks` 0.

| Board | Clock reached | Log line | Controller |
| --- | --- | --- | --- |
| Zero 2 W | 50 000 000 Hz (200/4) | `bus 4 bit, 50000000 Hz, high speed` | host high-speed bit never set (quirk) |
| Pi 4 | 41 666 666 Hz (250/6) | `bus 4 bit, 41666666 Hz, high speed` | host high-speed bit never set (quirk); `irq_fix` active in every load |
| Pi 5 | 50 000 000 Hz (200/4) | `bus 4 bit, 50000000 Hz, high speed` | capability register `0x55eec832` (high-speed bit 21 set, base clock 200 MHz), `200MHz 8bits`; at 50 MHz clock `0x0207`, host control `0x07` (high-speed bit set: no quirk against it), host control 2 `0x0001` (SDR25); at 25 MHz `0x0407`, `0x03`, `0x0000` |

- The card sets SHS on all three boards, and high-speed card timing with the host's high-speed bit off works at 50 MHz and 41.67 MHz.
- No bus error (`rx_errors`, `rx_seq_lost`, `rx_bad_seq`, `ctl_timeouts`, `tx_drop.bus`) in loads, reload cycles with a scan and TCP runs at either clock on all three boards. On the Pi 4 this holds under the SD card writer as well (`irq_hidden` rising).
- A load at `bus_hs=0` right after one at `bus_hs=1` comes up at 25 MHz without an error (Zero 2 W and Pi 5).
- The firmware download is shorter by about 15 to 30% (it runs in 64-byte commands, so command overhead keeps the gain below a factor of two).
- TCP gain: at 5 GHz on the Pi 4 the faster clock is worth about a third towards and from the board. On the Zero 2 W at 2.4 GHz transmit rose by about 16% (step 0 of [glom.md](glom.md), section 4.6). At 2.4 GHz on the Pi 4 and the Pi 5 the radio limits and the settings are not separated. On the Pi 5 at 5 GHz channel 36 (current module, measured) TCP towards the board rose from a median of 46.88 to 72.21 Mbit/s (3 runs each) and from 47.44 to 71.55 (6 runs each), about half more. From the board nothing changed (-2 to -3%), and the firmware stopped the flow about twice as often (`flow_stops` 702 against 310 per run). The download with debug off took 147 to 150 ms against 216 to 217 ([boards.md](boards.md#pi-5-control-run-tcp-at-5-ghz-monitor-and-devctl-02211-t88)).
- Module of this tree, 20 reload cycles per setting with the network (measured): the Zero 2 W with `bus_hs=1` 20 of 20, firmware download 197.4 ms against 237.6 ms on the defaults (about 17% shorter), `rx_errors` and `ctl_timeouts` 0; TCP measured with `nc` and `dd`, from the board a median of 27.57 Mbit/s against 24.23 (every run above every default run), towards the board 23.10 against 21.52 (ranges touching), `flow_stops` per run from the board 308 to 370 against 127 to 183. The Pi 5 with `bus_hs=1` 20 of 20 at 50 MHz, `bus_hs_fallbacks` 0, `rx_errors`, `ctl_timeouts` and `flow_stops` 0; the control run with nothing set was 20 of 20 with the same counters at 0. With `card_intr=1` and `f2_block=1` also set, 20 of 20 loads on the Zero 2 W, `bus_hs_fallbacks` 0, firmware download 195 to 202 ms, from the board a median of 35.1 Mbit/s against 23.5 for the defaults ([board-defaults.md](board-defaults.md#the-three-together-on-the-zero-2-w)); other combinations were not measured.
- No board profile turns `hw.cywfm.bus_hs` on, until 20 loads with it on the Pi 5's module of this tree (11 ran) and the rest of section 7 are done.

Open: U4 on the Zero 2 W and the Pi 4; U6; U7 (`sdiob` route with `sdiob_bus=1`); the first half of U5 (a fallback that actually happens); U9 step 2.

## 10. Pi 4: can the 250 MHz base clock be changed

Desk work: no set tag and no sysctl written. In this section **[F]** is FreeBSD 15.1-RELEASE (`releng/15.1-n283696-bb03631fe3b7`) `sys/`; **[L]** is Linux `master` at `4f069ab1ec24`, and **[L-rpi]** the Raspberry Pi kernel fork `rpi-6.12.y` at `8f5f2e158403`; **[W]** is the mailbox property interface page of the `raspberrypi/firmware` wiki and the Raspberry Pi `config.txt` documentation. **[I]** marks an inference from what is cited, not something read.

### Which controller and which clock

- The Wi-Fi chip is on the Arasan controller at `0x7e300000`; the SD card is on EMMC2 at `0x7e340000` ([hardware.md](hardware.md)). With `dtoverlay=mmc` in `config.txt` (read on the board) the node in use is `mmc@7e300000`, driven by `sdhci_bcm0` (`dev.sdhci_bcm.0.%pnpinfo` `name=mmc@7e300000 compat=brcm,bcm2835-mmc`) **[R]**.
- `mmc@7e300000` and `mmcnr@7e300000` both carry `clocks = <&cprman 0x1c>`, EMMC2 carries `<&cprman 0x33>` (`tests/fixtures/pi4-device-tree.txt`, nodes `0x701c`, `0x7134`, `0x7aec`; the same in `ofwdump -p` on the board) **[R]**. `0x1c` = 28 = `BCM2835_CLOCK_EMMC`, `0x33` = 51 = `BCM2711_CLOCK_EMMC2` (`include/dt-bindings/clock/bcm2835.h:36,62`) **[L]**; the upstream nodes say the same (`bcm283x.dtsi:423-429`, `bcm2711.dtsi:426-432`) **[L]**. Neither node has `clock-frequency` or `max-frequency` **[R]**.
- In Linux these are two separate clock manager channels, `CM_EMMCCTL` (`0x1c0`) and `CM_EMMC2CTL` (`0x1d0`), each with a 4-bit integer and 8-bit fractional divider and a mux over `gnd`, `xosc`, `testdebug0/1`, `plla_per`, `pllc_per`, `plld_per`, `pllh_aux` (`drivers/clk/bcm/clk-bcm2835.c:116-118,1559-1568,2080-2098`) **[L]**. Which source the firmware selects for EMMC on this board is not established.

### Where 250 MHz comes from in FreeBSD

- `bcm_sdhci_attach()` asks the firmware, `bcm2835_mbox_get_clock_rate(BCM2835_MBOX_CLOCK_ID_EMMC, ...)`, and keeps whole MHz; only when that gives 0 it falls back to `clock-frequency`, then to 50 MHz (`arm/broadcom/bcm2835/bcm2835_sdhci.c:243-256`, conf `:119-127`, default `:66`) **[F]**. The value goes into the capability word the driver supplies, `caps |= default_freq << SDHCI_CLOCK_BASE_SHIFT` (`:315`), because the conf sets `SDHCI_QUIRK_MISSING_CAPS` (`:123-125`) **[F]**. `dev.sdhci_bcm.0.slot0.quirks` reads 39936 = `0x9c00`, bits 10, 11, 12 and 15, which are those four quirks (`dev/sdhci/sdhci.h:57-67`) **[R]**.
- `dumpcaps` shows `250MHz` and the node has no `clock-frequency`, so 250 MHz is the firmware's answer to the get tag **[I]**: the other two paths give 0 or 50.
- `sdhci_init_slot()` turns the field (8 bits on SDHCI 3.0, `SDHCI_CLOCK_V3_BASE_MASK`, `sdhci.h:278`) into `slot->max_clk` once, at attach, and `host.f_max` from it (`dev/sdhci/sdhci.c:884-916,951`) **[F]**. Nothing reads the firmware clock again later.
- `bcm2835_clkman` attaches to `brcm,bcm2711-cprman` (`bcm2835_clkman.c:50-55`) but sets only the PWM unit (`:128-133`; units `GPIO0` to `GPIO2` and `PWM` in `bcm2835_clkman.h:31-36`). The `bcm2835_sdhci` code that would use it is under `#ifdef NOTYET`, and `clock_src` is -1 (`bcm2835_sdhci.c:121,260-279`) **[F]**.

### Divider and reachable clocks

- `sdhci_set_clock()` on SDHCI 3.0: divider `2n` from 2 to 2046, or 1 when the request is at least the base; only the 10-bit divided clock is used, never the programmable clock mode (`sdhci.c:454-475`) **[F]**. The `mmcbr` clock ivar is rounded the same way (`sdhci.c:2546-2567`) **[F]**. `bcm2835_sdhci` has no `sdhci_set_clock` method (method list `bcm2835_sdhci.c:820-850`), so the default returns the request unchanged (`sdhci_if.m:72-76,175-179`) **[F]**. Host version `0x9902`, SDHCI 3.0 **[R]**.
- From 250 MHz: 125, 62.5, **41.67**, 31.25, 25, 20.83 MHz and lower. 50 MHz is not reachable; the highest clock at or below 50 MHz is 250/6. The 41.67 MHz figure is confirmed; FreeBSD computes it in whole Hz, 41 666 666 **[F]**.
- Read on the board with the module loaded and `bus_hs=1`: `bus_hs_why` `on`, `bus_clock_set` 41666666, log line `bus 4 bit, 41666666 Hz, high speed`, clock control register of `sdhci_bcm0` `0x0307` (divider field 3, so 250/6) **[R]**.
- Bases that give exactly 50 MHz with a `2n` divider and fit the 8-bit MHz field: 100 MHz (/2) and 200 MHz (/4); 200 MHz also gives 25 MHz (/8) and 400 kHz (/500) exactly **[I]**.

### What Linux does

- Mainline `sdhci-iproc` takes the rate of the device-tree clock as it is, `devm_clk_get_enabled()` and `sdhci_pltfm_clk_get_max_clock()` (`drivers/mmc/host/sdhci-iproc.c:157-164,389`); the file has no `clk_set_rate()` **[L]**.
- The Raspberry Pi fork drives the same node with `bcm2835-mmc` (`compatible = "brcm,bcm2835-mmc"`, `bcm270x.dtsi:38-60`; Wi-Fi on `mmcnr`, `bcm2711-rpi-4-b.dts:306-311`) **[L-rpi]**. It also reads the rate once, `host->max_clk = clk_get_rate(clk)` (`bcm2835-mmc.c:1452`), uses the same even divider (`:1063-1107`) and offers only `brcm,overclock-50`: a request of 50 MHz or more is replaced by that value in MHz before the divider is chosen (`:1071-1072,1466-1469`) **[L-rpi]**. `dtparam=sdio_overclock` and the `overclock_50` / `sdio_overclock` parameters of the `mmc` and `sdio` overlays set that property (`overlays/README:439-440,3679-3680,4724-4725`); it raises the request, not the base clock **[L-rpi]**.
- The firmware clock driver registers only clocks that have an entry with `export` in `raspberrypi_clk_variants` (`clk-raspberrypi.c:76-160,481-492`); EMMC has no entry **[L]**. Linux therefore sends no set tag for EMMC. With the same firmware default, Linux on a Pi 4 would also reach 41.67 MHz for a 50 MHz request **[I]**; not read on a Linux system.
- `config.txt` documents no clock for the SD or SDIO controllers; the documented clock options are `arm_freq`, `core_freq`, `gpu_freq`, `h264_freq`, `isp_freq`, `v3d_freq`, `hevc_freq`, `sdram_freq` and their `_min` forms **[W]**. Which rate and source the firmware programs into EMMC at boot is not documented in what was read.

### The mailbox interface

- Tags: get clock rate `0x00030002`, get clock rate measured `0x00030047`, set clock rate `0x00038002` (request: id, rate in Hz, "skip setting turbo"), get max `0x00030004`, get min `0x00030007`; clock id EMMC = 1, EMMC2 = 12 **[W]**. The page says the rate "may be clamped to the supported range" and does not say which clocks may be set **[W]**.
- FreeBSD: tags in `bcm2835_firmware.h:34-37`, ids in `:39-49` and `bcm2835_mbox_prop.h:128-131` **[F]**. The set tag is sent only by `bcm2835_cpufreq_set_clock_rate()` (`bcm2835_cpufreq.c:274-330`), for ARM, CORE and SDRAM (`:655,688,723`), with a two-word request (no turbo word) **[F]**. No code sends it for EMMC.
- `bcm2835_mbox_property(void *, size_t)` is a global kernel function (`bcm2835_mbox.c:392`, `bcm2835_mbox_prop.h:459`) **[F]**, so a module can send any tag. `/dev/vcio` hands a whole property buffer from user space to the same function without looking at the tags (`bcm2835_vcio.c:49-76`) **[F]**; the device exists on the board, root only (`crw-------`) **[R]**.
- Running firmware: `dev.bcm2835_firmware.0.revision` 1614255040 = 2021-02-25 12:10:40 UTC **[R]**, older than the installed package `rpi-firmware-1.20230405` **[R]**. Whether the boot partition holds the package's files was not read.

### Risks

- The EMMC channel feeds only the Arasan controller; the SD card's EMMC2 is a separate channel and a separate mailbox id **[L]**, so a divider change of EMMC alone should not touch the SD card **[I]**. If the firmware moves EMMC to another source or changes a PLL to reach the rate, every block on that PLL is affected; Linux keeps clocks off `pllc_per` because the firmware changes PLLC on over-temperature or under-voltage without notice (`clk-bcm2835.c:1234-1241`) **[L]**. What the firmware does on a set for EMMC is not established.
- `sdhci` keeps `max_clk` from attach (`sdhci.c:916`), so after a later change FreeBSD computes every divider against 250 MHz: at a real 200 MHz a request for 50 MHz gives 33.3 MHz, 25 MHz gives 20 MHz, and `bus_clock_set` reports values that are not on the wire **[I]**. All of them lower, so within the card's range, but wrong.
- `sdhci_set_clock()` stops the card clock before it changes the divider (`sdhci.c:422-424`) **[F]**; a base change from outside has no such step. What a change does to a transfer in flight is not covered by anything read here **[U]**.

### Verdict

**Possible only in the kernel driver; from the module only as a workaround; not possible through the documented boot configuration.** Whether the firmware accepts 200 MHz for EMMC is **not established**.

- Kernel driver: `bcm_sdhci_attach()` would send the set tag for `conf->clock_id` before the get at `bcm2835_sdhci.c:243`; the existing code then puts 200 MHz into the capability word. The board rules allow no other kernel on the Pi 4, so this route cannot be tried there.
- Module: it can send the tag (`bcm2835_mbox_property()`), but `sdhci_bcm0` keeps 250 MHz in `max_clk`. The module would have to ask the bridge for 62.5 MHz to get 50 MHz on the wire, translate every other clock the same way, and `hw.cywfm.bus_clock_set` would show the assumed value. That needs code in `cywfmClockSelect()` and a tunable, off by default; not written.
- Boot configuration: no documented `config.txt` option. `sdio_overclock` and `overclock_50` exist only for the Raspberry Pi Linux driver and raise the request, not the base.

### Board check, with the owner's agreement

1. Read only, module as found: a small program that sends through `/dev/vcio` get rate, get rate measured, get max and get min for id 1 and id 12. Expected: id 1 at 250000000. Measured rate and max say whether 200 MHz is in range.
2. Only after 1, with `cywfm` unloaded and `sdhci_bcm0` idle: set rate for id 1 to 200000000 (skip turbo 1), then get rate measured for id 1 and id 12, `dev.sdhci_bcm.1.slot0.debug.dumpcaps`, and an SD card write; then set 250000000 back and read again. Passes when id 1 reads 200 MHz, id 12 is unchanged and the card write completes. A reboot restores the firmware default in any case **[I]**.
3. Only when 2 passes and the module workaround exists: a load with `bus_hs=1` and the override, the firmware download time against the 41.67 MHz loads (section 8, step 2), then the TCP runs.

### Material for FreeBSD

A missing feature, not a bug: `sys/arm/broadcom/bcm2835/bcm2835_sdhci.c:243-256` only reads the controller clock from the firmware and offers no way to request a rate, neither a tunable nor the generic `assigned-clock-rates` device-tree property. On the Pi 4 the firmware's 250 MHz limits the Arasan controller's high-speed clock to 41.67 MHz instead of 50 MHz. The set tag is already defined (`bcm2835_firmware.h:35`); the clock manager path in the same file is `#ifdef NOTYET` (`:260-279`), and `bcm2835_clkman_set_frequency()` handles only PWM (`bcm2835_clkman.c:128-133`). Step 2 above, whether the firmware accepts the rate, belongs with the material; without it the report is incomplete.

### Step 1: the clocks as the firmware reports them

**[R]** Pi 4 as found, two reads a minute apart: `cywfm` loaded at boot, Wi-Fi in use, `hw.cywfm.bus_clock_set` 25000000, firmware revision 1614255040. Tool: `tools/vcio-clocks.c`, get tags only, built with `cc` on the board. Nothing was set.

| Clock id | State | Rate | Measured (run 1 / run 2) | Max | Min |
| --- | --- | --- | --- | --- | --- |
| 1, EMMC (Arasan, Wi-Fi) | `0x1` (on) | 250 000 000 | 250 000 496 / 250 000 496 | 250 000 000 | 250 000 000 |
| 12, EMMC2 (SD card) | `0x1` (on) | 100 000 000 | 100 010 744 / 99 997 560 | 500 000 000 | 0 |

- The two reads differ only in the measured rate of EMMC2 (by about 13 kHz, 0.013%); every other value is the same.
- The kernel prints no base clock for either controller: `dmesg` and `/var/run/dmesg.boot` have only the attach lines (`sdhci_bcm0` at `0x7e300000`, `sdhci_bcm1` at `0x7e340000`, `mmc0`, `mmc1`) and `mmcsd0 ... at mmc1 50.0MHz/4bit`. The 250 MHz that `sdhci(4)` uses for `sdhci_bcm0` is the earlier `dumpcaps` reading (table in section 2) and matches the rate of id 1. 50 MHz on the SD card is 100 MHz / 2 **[I]**.
- On this firmware the tag's length word comes back without bit 31 (the "response" bit of the property interface) set; the tool checks the request code and the echoed clock id instead.

What this means for step 2:

- The Wi-Fi controller's base clock is id 1: its rate is the 250 MHz FreeBSD reads at attach (`bcm2835_sdhci.c:243`) **[R]**.
- The firmware reports id 1 with minimum and maximum both 250 MHz, so 200 MHz is outside the range it reports. The interface page says a set rate "may be clamped to the supported range" **[W]**; a set to 200 MHz would then most likely come back as 250 MHz and change nothing **[I]**. Whether the reported range is a real limit or only the firmware's answer for a clock without a defined range is not established **[U]**.
- EMMC2 is a separate clock in the firmware's view as well: its own id, another rate (100 MHz) and another range (0 to 500 MHz) **[R]**. That supports, but does not prove, that a set of id 1 leaves the SD card alone **[I]**.
- So step 2 looks unlikely to reach 200 MHz; its risk to the SD card is not removed by step 1, because what the firmware does on a set (PLL or source change) is still not known. The owner decides whether it runs.
