# Raspberry Pi 5: the module drives WL_ON itself (design review)

A review on paper of plan 1 in [pi5.md](pi5.md#what-it-would-take): on the Pi 5 Model B the module would switch the Wi-Fi chip's power line, `WL_ON` (GIO pin 28), itself, so that a chip lost after a reset or a stuck firmware comes back without a restart of the board. The review itself (sections 1-3 and 5) was written without building or running anything, and no register was read or written for it.

**Status: built, compiled, not run.** The owner decided the open questions ([Decisions](#decisions)), and section 4 is the specification as built: `driver/cywfm_gio.c` (mapping and writes, bus `mmcbr` only) and `driver/cywfm_wlonrule.c` (the decisions, host-tested in `tests/test_wlonrule.c`). The module was compiled on the Pi 5 for both buses with no warning. It was not loaded, and no GIO register has been read or written yet. A second route, through a gpio(4) controller that names the pin ([below](#the-gpio4-route)), is compiled for `mmcbr` on the Pi 5 and the Pi 3 Model B and for `sdiob` against the 15.1 headers; it has not run either. The first run is the [test plan](#test-plan-a-later-session-with-the-owner-at-the-board).

## Decisions

The owner's answers to the questions this review left open. They are final for the build.

1. A register write outside the controller and the chip is accepted, behind the tunable `hw.cywfm.pi5_wl_on`, which is off by default (0 off, 1 check only, 2 drive).
2. Mode 1 maps the block, checks the guards, reads and logs the data and direction words, and writes nothing. It is the first step of the test session and is useful on its own.
3. The firmware allowlist holds exactly the release reviewed here, `worproject` `v0.3`. A new release needs a new review. A failing guard leaves the feature off with one log line naming the guard, and the module then behaves exactly as with 0.
4. **The line is left high at unload**, as the firmware had it. Mode 2 power-cycles the chip at load (low, wait, high, settle, then the stages as for a cold chip). At unload the module does what it does without the option (CPU halt, `hw.cywfm.unload_reset` as set) and does not lower the line. The reason: a board whose line is low after an unload is dead for any older module, or for any module with the option off, until a restart, and the option must not mix anything up. This replaces "low at unload" in the first version of this design; that variant is kept below as the alternative not taken.
5. No test presses the power button. The test plan only observes: bits 20 and 29 of the data and direction words before and after. Bluetooth stays untouched, since FreeBSD runs no Bluetooth host here.
6. The `sdiob` route is out of scope. The option exists only on `mmcbr`; on `sdiob` a non-zero value is logged as not available on that bus.
7. Raising the firmware alternative with the firmware's maintainers stays with the owner.

Every statement carries its kind:

- **source**: read in source, with file and line, or in a document, with section and page;
- **board**: read on the board (Pi 5 Model B 8 GB, GENERIC, UEFI firmware v0.3, read-only commands);
- **assumption**: not established.

Sources used:

- the CYW43455 data sheet, document 002-15051 Rev. \*O, revised 2019-03-22, 121 pages (a third-party copy, SHA-256 `9f340afc…814b6c`; the vendor's own download was not reached, and whether a later revision exists was not checked);
- Raspberry Pi Linux `rpi-6.12.y` at `8f5f2e15`;
- the UEFI firmware's platform tree at the v0.3 pointer `8e1779b5`;
- FreeBSD `sys/`, the tree on the board (not rechecked against 15.1);
- this repository;
- `rp1fan` at `82bd4a1`.

## 1. The chip side (data sheet)

| Statement | Kind |
| --- | --- |
| `WL_REG_ON` high enables the internal regulators and takes the WLAN section out of reset; low puts the WLAN section in reset. `WL_REG_ON` and `BT_REG_ON` are OR-gated into the regulator enable: the regulators (CBUCK, CLDO, LNLDO) go off only when both are low | source: 002-15051 \*O, section 2.1, page 7; section 2.6, Table 2, page 11; section 19.1.1, page 112 |
| With `BT_REG_ON` high, `WL_REG_ON` low resets only the WLAN section; the Bluetooth section keeps its regulators. With `BT_REG_ON` low, `WL_REG_ON` low switches the whole chip's regulators off | source: same sections (the OR gate and "when this pin is low and WL_REG_ON is high, the BT section is in reset") |
| Both inputs have an internal 200 kΩ pull-down, on by default, so a pin left floating reads low | source: Table 2, page 11; Table 24, page 66 |
| Between toggles that leave both lines low: at least 10 ms, to let CBUCK discharge; without it a VDDIO in-rush of about 36 mA follows at the next cold start | source: section 19.1.1, note, page 112 |
| Power-on reset holds the device for at most 110 ms after VDDC and VDDIO pass the POR threshold. The data sheet asks for 150 ms after VDDC and VDDIO before the first access, worded for PCIe, which this chip does not bring up. No separate figure for the first SDIO command was found | source: section 19.1.1, note and footnote 7, page 112; searched in the whole text |
| VBAT must be up before or with VDDIO, never VDDIO first. In Figures 41, 43 and 44 the `xx_REG_ON` line rises about 2 sleep-clock cycles after VDDIO | source: section 19.1.2, Figures 41-44, pages 112-113 |
| The chip needs an external 32.768 kHz sleep clock (LPO). For automatic detection of the reference frequency, the clock must be valid when power-on reset happens | source: section 3.4, Table 4, page 15; section 3.3, page 14 |
| Where the Pi 5's sleep clock comes from, and whether it keeps running while `WL_ON` is low: not in the device tree, and no board schematic for this part was read. Linux switches `WL_ON` without touching any clock, which suggests a free-running clock | assumption |
| Whether `WL_ON` on the Pi 5 drives only `WL_REG_ON`, or also switches VBAT or VDDIO through a load switch: not known. The dts models it as a fixed regulator with a GPIO enable (`wl_on_reg`), which fits either | source: `bcm2712-rpi-5-b.dts` lines 68-80; the rest is assumption |
| SDIO pins: with both `xx_REG_ON` low and power present ("Power-down") the data sheet gives `SDIO_DATA[0:3]`, `SDIO_CMD` and `SDIO_CLK` as High-Z, no pull, "the pad is disabled because power is not supplied" to it. Active and out of reset: CMD and DATA have pull-ups, CLK has none. The table has no column for `WL_REG_ON` low with `BT_REG_ON` high | source: section 12.6, Table 24, pages 67-69, footnote 2 |
| In low-power shutdown with VDDIO applied, outputs are tristated and "input voltages must remain within the limits defined for normal operation" | source: section 5.7.3, page 23 |
| Absolute maximum for any I/O: undershoot −0.5 V, overshoot VDDIO + 0.5 V (no more than 25 % duty cycle); VDDIO −0.5 to 3.9 V | source: section 13.1, Table 25, page 70 |
| **External pull-ups on a switched-off chip.** The SoC keeps pull-ups on CMD and DAT[3:0] whatever `WL_ON` is (UEFI: `Peripherals.c` lines 76-87; Linux: `bcm2712-ds.dtsi` lines 172-188). If VDDIO stays present while `WL_REG_ON` is low, a pull-up to the slot's own signalling level is within Table 25, since that level is what the pins see during operation. If `WL_ON` also removed VDDIO, the pull-ups would back-power the I/O ring above VDDIO + 0.5 V | source for the pulls and ratings; which case applies on the Pi 5 is an assumption, see the VDDIO row above. Linux does the same on every power cycle of the slot (dts lines 424-430 with `wl_on_reg` as `vmmc-supply`) |

## 2. The board side

### The line and its register block

| Statement | Kind |
| --- | --- |
| `WL_ON` is `<&gio 28 GPIO_ACTIVE_HIGH>`, enable of `wl_on_reg`, startup delay 150 ms; that regulator is `sdio2`'s `vmmc-supply` | source: `bcm2712-rpi-5-b.dts` lines 68-80, 424-430 |
| `BT_ON` is `<&gio 29>`, the `shutdown-gpios` of the Bluetooth node on `uarta`; the power button is `<&gio 20 GPIO_ACTIVE_LOW>` (input, `gpio-keys`, pull-up); pin 1 is the chip select of the boot SPI flash (`cs-gpios = <&gio 1 1>` on `spi10`) | source: dts lines 366-381, 343-348, 402-416, 459-461 |
| Bank 0 line names: 1-4 boot SPI, 14-15 `PCIE_SDA`/`PCIE_SCL`, 20 `PWR_GPIO`, 21 `2712_G21_FS`, 24-27 Bluetooth UART, 28 `WL_ON`, 29 `BT_ON`, 30-35 Wi-Fi SDIO | source: dts lines 551-593 |
| GIO: `gpio@7d508500` (`0x107d508500` behind the SoC range), compatible `brcm,brcmstb-gpio`, `reg` 0x40, `brcm,gpio-bank-widths = <32 22>` (the Pi 5 dts narrows it to `<32 4>`), interrupt controller, `brcm,gpio-direct` | source: `bcm2712-ds.dtsi` lines 82, 191-202 (inside `&soc`); `bcm2712.dtsi` lines 189-191 (`soc` ranges: child 0 = `0x10_00000000`); dts line 554 |
| The D0 stepping tree (`bcm2712d0-rpi-5-b.dts`) includes the same board dts. It changes the pin controllers' compatibles and sizes, not GIO's address or pin 28 | source: `bcm2712d0-rpi-5-b.dts` lines 2, 4-25, 60-68 |
| Per bank, eight 32-bit registers: ODEN +0x00, DATA +0x04, IODIR +0x08, EC +0x0c, EI +0x10, MASK +0x14, LEVEL +0x18, STAT +0x1c; bank n at n × 0x20. Direction bit 1 = input, 0 = output. There are no set or clear registers, so every change of an output is a read-modify-write of the bank's whole DATA word | source: Linux `gpio-brcmstb.c` lines 14-34, 671-679; UEFI `Bcm2712GpioLib.c` lines 15-22, 299-316, 347-370 |
| With `brcm,gpio-direct`, Linux re-reads DATA before each change (`bgpio_set_direct`) instead of keeping a shadow copy. The commit that added this says the shadow "breaks attempts by raspi-gpio to change other GPIOs in the same bank" and that "genuinely simultaneous accesses are likely to lose updates". The same commit series stops clearing the MASK register, because "on BCM2712 it might be used to generate interrupts to the VPU firmware" | source: `gpio-brcmstb.c` lines 636-637; `gpio-mmio.c` lines 234-251, 611-613; `driver.h` line 726; commit `30d33f24e53d` (message) |
| GIO_AON is deliberately not an interrupt controller in Linux, because the firmware watches the PMIC interrupt through the VPU. So the VPU firmware is active at run time and uses GIO_AON. Whether it reads or writes GIO bank 0 at run time is not stated anywhere read | source: `bcm2712.dtsi` lines 259-269; the rest is not determined |

### The UEFI firmware v0.3

| Statement | Kind |
| --- | --- |
| At boot it routes pins 30-35 to SD2 with pull-ups on 31-35 and none on 30. It writes pin 28 high and then makes it an output. It sets no other GIO pin, pin 29 included | source: `Peripherals.c` lines 67-94 |
| Its `GpioWrite` is `MmioOr32`/`MmioAnd32` on DATA, a read-modify-write, the same as the module would do | source: `Bcm2712GpioLib.c` lines 299-316 |
| None of the runtime drivers in the build lists the GPIO library: `ResetLib`, `RpiRtcLib`, `VarBlockServiceDxe`; the `DXE_RUNTIME_DRIVER` library classes do not name it either. So firmware code running after `ExitBootServices` does not write GIO through that library | source: `RPi5.dsc` lines 204, 249-256, 544-569; the three `.inf` files, `[LibraryClasses]` |
| SMBIOS type 1 comes from the board revision code: product = the model name, version = the code in hex, SKU = the code as 16 hex digits | source: `PlatformSmbiosDxe.c` lines 869-876 |
| v0.3 is the newest release tag of the firmware (tags v0.1, v0.2, v0.3) | source: the firmware repository's tag list |

### What FreeBSD on this board uses

| Statement | Kind |
| --- | --- |
| SMBIOS: product `Raspberry Pi 5 Model B`, version `D04170`, SKU `0000000000D04170`, BIOS vendor `worproject`, BIOS version `v0.3`, release date 03/16/2024 | board: `kenv` |
| Revision code `d04170`: new-style flag (bit 23), type 0x17 (bits 4-11) = Pi 5, revision 1.0, 8 GB, Sony UK. Type 0x18 = CM5, 0x19 = Pi 500 and 500+, 0x1a = CM5 Lite | source: Raspberry Pi documentation, "Raspberry Pi revision codes" |
| No GPIO device: no `dev.gpio`, no `/dev/gpioc*`. No device holds memory at `0x107d5xxxxx` (`devinfo -u`). The only UART is `uart0`, the PL011 console at `0x107d001000`; nothing attaches to `uarta` at `0x107d50c000`, so FreeBSD has no Bluetooth host here | board: `devinfo -rv`, `devinfo -u`, `sysctl -N dev` |
| The DSDT (1185 lines) has one `OperationRegion` over GPIO, `SDC0`'s at `0x107D517C00` (GIO_AON). Nothing covers `0x107D508500`. There is no device for a power button; `acpi0: Power Button (fixed)` is the FADT fixed button, and `PM1a_EVT_BLK` is 0 | board: `acpidump -dt`, `dmesg` |
| Nothing in the FreeBSD `sys/` tree on the board or in a local checkout of `main` matches `brcmstb-gpio`, `bcm7445-gpio`, `bcm2712` or `BRCM5D12` outside `contrib` | source: search of both `sys/` trees |
| `rp1fan` (loaded on the board) maps with `pmap_mapdev_attr` the SoC AVS monitor page at `0x107d542000`, which it only reads (temperature at +0x200), and RP1 blocks at `0x1f00000000` + offsets (system, clocks, PWM1, RP1 pin control and pads of bank 2). It writes only RP1 registers. GIO is the page at `0x107d508000`, another page, and RP1's GPIO 45 is a pin of RP1, not of the SoC's GIO. The two modules share no register and no word | source: `rpi5-fan/driver/rp1fan_reg.h` lines 18-26, 66-70; `rp1fan_map.c` lines 24-58; `rp1fan_hw.c` line 109; board: `kldstat`, `rp1fan: RP1 at 0x1f00000000` |
| Neither module enters either module's mapping in a resource manager, so neither sees the other: `rp1fan` uses `pmap_mapdev_attr` directly | source: as above |

**So:** on this board, no driver in the FreeBSD tree read writes GIO bank 0, and the firmware's runtime code does not go through its GPIO library. The VPU firmware is the only other possible writer. Whether it writes bank 0 at run time is not known.

## 3. The FreeBSD side

| Statement | Kind |
| --- | --- |
| On arm64, `bus_space_map` is `generic_bs_map` → `pmap_mapdev_attr(pa, size, VM_MEMATTR_DEVICE)`. A module can map any physical range this way; neither path records an owner | source: `sys/arm64/arm64/bus_machdep.c` lines 96-110; `sys/arm64/include/pmap.h` lines 155, 163 |
| Ownership lives in the resource managers. Nexus's `mem_rman` covers the whole address space. A child of nexus that asks for an explicit range gets it through `bus_generic_rman_alloc_resource`, which refuses an overlap with a range already allocated | source: `sys/arm64/arm64/nexus.c` lines 169-175, 201-263 |
| An ACPI device's memory resource goes through `resource_list_alloc`, which passes it to the parent (nexus). A system resource (`PNP0C02`) range is reserved from nexus by `acpi_sysres_alloc` and sub-allocated from `acpi_rman_mem`. So a later ACPI or GPIO driver that allocates the GIO range meets an allocation made in nexus's `mem_rman` and fails, instead of sharing it silently | source: `sys/dev/acpica/acpi.c` lines 1480-1553, 1318-1330, 1339 |
| AML in an `OperationRegion` is mapped by the ACPI OS layer without any resource manager, so a reservation does not protect against a future firmware's AML that writes GIO | assumption (the OS layer was not read for this) |
| On `mmcbr` the module is a plain module (`DECLARE_MODULE`), not a newbus device, so it has no device of its own to hold a resource | source: `driver/cywfm_mmcbr.c` lines 217-223 |
| The board is recognised by `smbios.system.product` only: `hw.cywfm.board` wins, then an exact match of `Raspberry Pi 5 Model B`. The CM5 and Pi 500 entries are `sdiobOnly` and have no product string, so they are never chosen by SMBIOS | source: `driver/cywfm_firmware.c` lines 60-74; `driver/cywfm_board.c` lines 42-63; `tests/test_board.c` lines 77-82 |
| The Pi 500 and CM5 trees put `WL_ON` on GIO 28 too. Nothing was read from or run on such a board | source: `bcm2712-rpi-500.dts` lines 2, 43; `bcm2712-rpi-cm5.dtsi` lines 62-70 |

## 4. The design (as built; compiled, not run)

Scope: `mmcbr` route on `raspberrypi,5-model-b` only. On `sdiob` the tunable does nothing; a non-zero value logs `hw.cywfm.pi5_wl_on=N: not available on bus sdiob, nothing done` (decision 6).

### Recognising the board

The module touches the block only if all of these hold, in this order. At the first that fails it logs `cywfm: WL_ON on GIO: not used: <reason> (product "…", firmware "…" "…", SKU "…")` once, `hw.cywfm.pi5_wl_on_state` reads `not used: <reason>`, and the load goes on exactly as with 0 (warm path):

| # | Guard | Reason logged |
| --- | --- | --- |
| 0 | `hw.cywfm.manage_pins` is not 0 | `hw.cywfm.manage_pins=0` |
| 1a | the board profile has a GIO line (`gioBase` set: the Pi 5 Model B only) | `the board has no WL_ON on GIO` |
| 1b | `hw.cywfm.board` is not set: the board was found by SMBIOS. The override stays a way to name firmware files and never unlocks a register write | `board named by hw.cywfm.board, not by SMBIOS` |
| 1c | `smbios.system.product` is the profile's product, `Raspberry Pi 5 Model B` | `SMBIOS product is not the board's` |
| 2 | `smbios.bios.vendor` is `worproject` and `smbios.bios.version` is `v0.3`, exactly (decision 3) | `boot firmware not on the list` |
| 3 | `smbios.system.sku` is at most 16 hex digits, fits 32 bits, has bit 23 set and type (bits 4-11) 0x17. This keeps the CM5 (0x18, 0x1a) and the Pi 500 (0x19) out | `SMBIOS SKU is not a Pi 5 revision code` |
| 4 | no device of class `gpio` is attached, or every attached one names pin 28 `WL_ON`. This guard is the switch between the two routes: it fails only for an attached GPIO driver that does not name the pin | `a GPIO driver without the WL_ON pin is attached` |
| 5 | own mapping only: the range `0x107d508500`-`0x107d50851f` (bank 0 only) can be reserved in nexus's memory manager (below) | `GIO bank 0 is not free to reserve` |
| 6 | the first read shows pin 28 an output (IODIR bit 0 on the own route) driven high (DATA bit 1), the state `Peripherals.c` leaves | `WL_ON not as the firmware leaves it` |

Guards 0-3 hold for both routes. Guard 5 does not exist on the gpio(4) route; guard 6 there is the pin's flags (output) and level (high) read through the controller.

Guards 0-4 are pure functions in `driver/cywfm_wlonrule.c`, host-tested in `tests/test_wlonrule.c`. Guards 5 and 6 and the writes of the own route are in `driver/cywfm_gio.c`; the gpio(4) route is in `driver/cywfm_giogpio.c`. The profile fields `gioBase` (`0x107d508500`) and `gioWlOnPin` (28) are in `driver/cywfm_board.c`; `gioBase` 0 means none, so the other profiles needed no change.

**The reservation (checked when building, from the FreeBSD sources on the board; not rechecked against 15.1).** `nexus_alloc_resource()` with an explicit range calls `bus_generic_rman_alloc_resource()`, which reserves the range in nexus's `mem_rman` for the child and, with `RF_ACTIVE`, activates it; `nexus_activate_resource()` maps it with `pmap_mapdev_attr()`. Neither path checks that the child is attached, so a child that no driver attaches to can hold the range. The module adds the child `cywfm_gio` with `BUS_ADD_CHILD(nexus0)`, marks it quiet and disabled (so a driver loaded later does not probe it), allocates the range, and releases the range and deletes the child **at the end of the same stage**, not at unload. The range is held for about 350 ms per load in mode 2 and for two reads in mode 1. Nexus allocates a small ivar structure for each child and does not free it when the child is deleted (its own comment says so), so each load with mode 1 or 2 that gets that far leaves one such structure behind. That was accepted as smaller than keeping the child for the life of the module.

### The gpio(4) route

Used when an attached controller of device class `gpio` names pin 28 `WL_ON` (`GPIO_PIN_GETNAME`; the module NUL-terminates the buffer before comparing it with `CYWFM_WL_ON_NAME`, defined in `driver/cywfm_wlonrule.h`). Read in source and compiled; no such controller exists in FreeBSD 15.1, so it needs a controller driver loaded separately and has not run.

Why: with each module mapping bank 0 itself, the Wi-Fi power cycle and another user of the same data word (`BT_ON`, pin 29) exclude each other. One controller that owns the bank removes that.

1. Guards 0-4 as above. Mode 1: read the pin's flags and level through `GPIO_PIN_GETFLAGS` and `GPIO_PIN_GET`; guard 6 needs an output driven high. State `checked through gpio(4): pin 28 out high`. Go on warm.
2. Mode 2: `GPIO_PIN_SET` low, read back, wait 100 ms, set high, read back, wait 250 ms. State `cycled through gpio(4): pin 28`. The chip then counts as cold, as on the own route.

What it does not do: no reservation of bank 0, no child of `nexus0`, no register access, and `GPIO_PIN_SETFLAGS` is never called, so the direction stays with the controller's owner.

Locking: each access takes the bus topology lock (Giant on 15.1, `kern/subr_bus.c:427-438`, read in source), finds the controller again and drops the lock. No device pointer is kept, because detaching the controller needs the same lock. The waits run outside it. The module's own locks are not held there.

### The tunable

`hw.cywfm.pi5_wl_on` (loader tunable and sysctl, `CTLFLAG_RWTUN`, read once per load, default **0**):

| Value | Effect |
| --- | --- |
| 0 | Today's behaviour: `cywfmGioUp()` returns on its first line. Nothing is mapped, read or logged, no wait is added, no stage is added |
| 1 | Check only: guards 0-6, one read each of DATA and IODIR, logged, the range released; no write. Then stage `pins` and the warm path |
| 2 | Guards and read as with 1, then the power cycle below |
| other | Logged as `hw.cywfm.pi5_wl_on=N is not 0, 1 or 2: off`, then as 0 |

`hw.cywfm.manage_pins=0` overrides it (guard 0). With 1 or 2 the stage `pins` completes after the check, whatever the guards said, so `stop_after=pins` ends the load right after it.

`hw.cywfm.pi5_wl_on_state` (read-only string) says what the feature did at this load: `off`, `not used: <reason>`, `checked: data 0x… dir 0x…`, `cycled: data 0x…`, `failed: before 0x… after 0x…`. The gpio(4) route reports `checked through gpio(4): pin 28 out high`, `cycled through gpio(4): pin 28` and `failed through gpio(4): pin 28 error E`.

### Stages

**`pins`**, after `host`, before `powered`, when the value is 1 or 2. The pin mux stays as the firmware set it, because UEFI already routes 30-35 to SD2 with pulls:

1. Read `d0 = DATA`, `r0 = IODIR` once. Log `GIO bank 0: data 0x%08x dir 0x%08x (pin 28 out high, pin 20 in high, pin 29 …)`.
2. Guard 6 on these words. With 1, log `WL_ON on GIO: checked, nothing written`, release, and go on warm.
3. Low: the checked write below with bit 28 cleared.
4. Wait `CYWFM_WL_ON_LOW_MS` (100 ms; the data sheet asks for at least 10 ms).
5. High: the checked write with bit 28 set.
6. Wait `CYWFM_WL_ON_SETTLE_MS` (250 ms; above the 110 ms POR maximum, the data sheet's 150 ms and the dts's 150 ms).
7. Log `WL_ON cycled: low 100 ms, settle 250 ms, data 0x%08x`; release the range and delete the child.

The two timings are the same constants the Pi 4 and Zero 2 W path uses (`cywfm_pins.c`), defined once in `cywfm_wlonrule.h`.

**The checked write.** Inside `spinlock_enter()`/`spinlock_exit()` (interrupts off on this CPU): read DATA, store it with only bit 28 changed, read DATA back. Outside the section two checks:

- the read-back equals the read word with only bit 28 changed: no bit at all, input or output, differs between the read and the read-back;
- the outputs other than 28 (IODIR bit 0 in `r0`) still hold their value from `d0`. Inputs such as the power button (20) follow their pins over the 100 ms and are not compared here.

IODIR is never written; ODEN, EC, EI, MASK, LEVEL and STAT are never read or written. The store is a plain 32-bit store of the value just read with one bit changed, as Linux (`bgpio_set_direct`) and the firmware's `GpioWrite` do. With interrupts off the window is a few bus cycles on this CPU; another CPU or the VPU writing DATA in that window still loses an update, and the read-back is what detects it.

**`powered` onwards**, only after a completed cycle, as on a cold chip: `sc->warmChip = false`. That drops:

- the I/O-abort reset before CMD5 (`cywfm_mmcbr.c`, under `if (sc->warmChip)`);
- the chip-state log at load (`cywfm.c`, `sc->bus->warm || sc->warmChip`);
- the first-interrupt wait (`cywfmFwReadyWait`, `cywfm_download.c`).

With 0, with 1, and after any failed guard, `warmChip` is true as before and all three stay. The CPU halt before the download (stage `halted`) stays, as on every board.

**Unload (decision 4).** Nothing changes: the CPU halt, the chip-state log after it and `hw.cywfm.unload_reset` as set, then backplane down, bus restore and slot power off, as without the option. The line stays high, as the firmware left it, and the range was given back at load. `hw.cywfm.unload_reset` keeps its meaning and its default 0.

**Reload.** Every load with value 2 starts with the cycle in `pins`, so each load meets a chip that was just switched off and on. That includes the first load after boot, where the firmware raised the line.

### Failure handling

| Case | What the module does | State the board is left in |
| --- | --- | --- |
| A. A guard fails (0-6) | logs the reason, writes nothing, takes the warm path | as without the option |
| B. A read-back shows another bit changed, or bit 28 not as written, or an output other than 28 differs from `d0` | logs `GIO bank 0 changed outside bit 28: before 0x%08x after 0x%08x` (the word read before the store, or `d0` for the output check); `pi5_wl_on_state` reads `failed: …`. If bit 28 reads low, **one** more checked write puts it high and its words are logged (`WL_ON put back high: …; no more writes until the next load`); otherwise nothing is written. The range is released and the bring-up stops after `host` (`pins` is not completed) | bit 28 high as the firmware had it, if that one write took; whatever else changed is logged. The change could be another writer's, or a write the module lost |
| B'. gpio(4) route, mode 2: a set returns an error, or a read-back is not the level written (reported as error 5) | logs it and **always** tries one more set-high (the own route does that only when the bit reads low); state `failed through gpio(4): pin 28 error E`; the bring-up stops with `EIO` before stage `pins` | the line high if that set took; the controller's own state otherwise |
| B''. gpio(4) route: a read error before any write | one `not used: WL_ON not as the firmware leaves it (gpio(4): cannot read pin 28: error E)` line; nothing written; the load goes on as with 0 | as without the option |
| C. The cycle ran, but CMD5 gets no answer within its 100 tries | the existing `cmd5` failure; the stage stays at `powered`; unload as usual, line high | chip powered; a later load cycles it again; a restart of the board as before |

On `mmcbr` the bring-up runs inside `kldload`, so an unload cannot arrive during the waits (the design's case D applied to the start thread of `sdiob`, where the option does not exist).

The worst outcome of C is the one the module already has after `unload_reset` 1 or 2: Wi-Fi gone until a restart.

### The alternative not taken: line low at unload

The first version of this design lowered the line at unload: the chip off between loads, the halt-and-reset branch skipped when the line was cycled, `unload_reset` ignored with a log line while the line is in use, and the chip raised again only by the next load or the firmware at the next boot. That makes every unload a clean power-off and removes the halt rule. It was not taken (decision 4) because a board whose line is low after an unload is dead for any module that does not drive the line (an older release, or this one with 0) until the board restarts.

### Test plan (a later session, with the owner at the board)

The gpio(4) route needs a controller driver for GIO bank 0 first; with none attached, the steps below exercise the own mapping only. Least risky first. Nobody presses the power button (decision 5). Keep the serial console free for the owner. Before each load: `kenv` the values named, `kldload ./cywfm.ko`, then `sysctl hw.cywfm.stage hw.cywfm.pi5_wl_on_state` and `dmesg | grep cywfm: | tail -30`. Words to note each time: DATA and IODIR, and in them bit 28, bit 20 (power button: must stay an input, IODIR 1) and bit 29 (`BT_ON`: direction and value must be the same in every logged word).

1. **Regression, mode 0.** `pi5_wl_on` unset, a full load. Expected: no `GIO` or `WL_ON on GIO` line, no stage `pins`, `pi5_wl_on_state` `off`, the log otherwise as in a load without the option. **Stop** if any GIO line appears.
2. **Mode 1 alone.** `hw.cywfm.pi5_wl_on=1`, `hw.cywfm.stop_after=pins`. Expected: the `GIO bank 0: data … dir …` line with pin 28 `out high`, `checked, nothing written`, state `checked: …`, stage `pins`. Unload. Repeat once after a restart: the same words are expected (bit 20 may differ only if the button was pressed). **Stop** if a guard fails (the reason line says which; the module did nothing), if pin 28 is not `out high`, or if pin 20 is not `in`.
3. **Mode 2 on a healthy chip.** `pi5_wl_on=2`, `stop_after=pins`. Expected: `WL_ON cycled: low 100 ms, settle 250 ms, data …`, the data word equal to step 2's in every output bit, state `cycled: …`. Unload. Then `pi5_wl_on=2`, a full load to `net80211`, scan and join as in [pi5.md](pi5.md#steps); no `chip not power-cycled` line and no `chip state at load` line. Unload and load five times, each with the cycle logged. **Stop** at any `changed outside bit 28` line (note both words), at a CMD5 without answer, or if bit 29 or an output bit other than 28 differs from step 2.
4. **The case it is for, the softer reset first.** With `pi5_wl_on=0` and `unload_reset=2`: load, unload; the next load with 0 is known to get no answer to CMD5, so do not load with 0. Load with `pi5_wl_on=2`: does CMD5 answer, and does the load reach `net80211`? **Stop** (restart of the board needed, as known) if CMD5 does not answer; note whether the `cycled` line came.
5. **The same after `unload_reset=1`** (SDIO core reset), only if step 4 brought the chip back. **Stop** as in step 4.
6. Only if 1-5 pass and the owner agrees: set it in `/boot/loader.conf` and boot onto Wi-Fi from `rc.conf`.

After every step the line is high: the module never leaves it low (decision 4), and a board left after any step boots as before.

## 5. Verdict

### Risks

| Risk | Likelihood | Consequence |
| --- | --- | --- |
| The VPU firmware writes GIO bank 0 DATA at the same instant as the module's read-modify-write, and one update is lost | Low. Two writes per load with mode 2 (a third only after a failed read-back), each inside a section with interrupts off, and no known run-time writer; Linux does the same read-modify-write on every Pi 5 | A firmware-driven output on bank 0 takes a stale value until the firmware writes it again. Pin 1, the boot flash chip select, could be such an output; what it would do there is not known |
| The address is wrong on some board revision or firmware | Low on this board: the dts (C1 and D0), the UEFI source and Linux agree; the firmware allowlist and the revision type check stop other cases | A write to whatever lives at that address |
| `WL_ON` also gates VDDIO, so the pull-ups back-power the I/O ring while the chip is off | Not known. Linux does the same thing on every slot power cycle | Leakage, out of the data sheet's ratings while the chip is off (100 ms per load, since the line is left high at unload) |
| `BT_ON` is high, so `WL_ON` low leaves the regulators on and resets only the WLAN part | Not known; nothing drives pin 29 high in the firmware read | None for Wi-Fi: the WLAN section is reset either way |
| A GPIO driver for this block or firmware AML for GIO | Low for the next releases (no driver for this block in 15.1) | On the own route a driver conflict is refused by the reservation. A controller driver that names pin 28 `WL_ON` moves the module to the gpio(4) route and no mapping is made; one that does not name it fails guard 4. AML is not covered; the firmware allowlist is the guard |
| The cycle does not bring the chip back (a stuck state that survives `WL_REG_ON` low, for example with `BT_REG_ON` high) | Not known | Unchanged: a restart |

### Not known, and not learnable without trying

- Whether a `WL_ON` cycle brings the chip back after `unload_reset` 1 or 2: the point of the whole plan.
- The values of bank 0's DATA and IODIR on this board, and so the state of `BT_ON` (step 2 of the test plan reads them).
- Whether the VPU firmware touches GIO bank 0 at run time.
- The Pi 5's VDDIO and sleep-clock wiring for the chip (no board schematic of this part was read).
- Whether an unattached nexus child can hold the memory reservation: the FreeBSD sources read say yes (section 4); it has not run.

### The alternative: a firmware change

If `SDC1.WLAN` had a `_PS0`/`_PS3` pair, a power resource or `_RST` over an `OperationRegion` on GIO bank 0 DATA, the module could ask ACPI to cycle the chip, the way `SDC0` already describes its GIO_AON bit ([pi5-firmware-wlon.md](pi5-firmware-wlon.md#possible-shape)). That needs:

- a firmware release that has it; no release after v0.3 exists;
- an ACPI path in the module on `mmcbr`: find the `WLAN` handle under `sdhci_acpi1`, then evaluate `_RST`, or `_PS3` followed by `_PS0`;
- care that the evaluation does not race the stock `sdhci_acpi` driver's own power handling.

The firmware would then own the line and its timing. The module would write no register outside its controller and the chip, and both the allowlist and the reservation would be unnecessary.
