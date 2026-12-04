# Raspberry Pi 5

**Status:** the Pi 5 Model B runs on the stock FreeBSD GENERIC kernel: firmware started, scan, WPA2-PSK, DHCP, pings. The module can be unloaded and loaded again without a restart of the board, and the board boots onto Wi-Fi from `rc.conf`. FreeBSD 15.1 is the release the module is built and tested on; on 15.1 the Pi 5 ran three boots from `rc.conf` (firmware start, join, DHCP) and, on `0.22.13-t90`, 20 reload cycles with the network, 30 delayed first joins, 60 interface teardowns with no abort and the `btc_mode` steps ([boards.md](boards.md#pi-5-teardown-and-join-scans-02213-t90)). The other results on this page, including the `sdiob` route, were measured on 15.0 and have not been repeated on 15.1. One board; what it covered and what it did not is in [boards.md](boards.md#raspberry-pi-5). No kernel rebuild and no kernel patch is involved.

The second way to the chip, the kernel's SDIO bus on a kernel with `options MMCCAM` (`CYWFM_BUS=sdiob`), was compiled and run: the module attaches, identifies the card and reads the chip ID; the full bring-up has not completed on that route. Its notes are at the end.

## What the board needs

| Need | How it was met in the run |
| --- | --- |
| A way to boot | The FreeBSD arm64 `RPI` image has no boot files for the Pi 5 (checked on the 15.0 image). Three files of the UEFI firmware release v0.3 for this board went onto the FAT partition: `RPI_EFI.fd`, `bcm2712-rpi-5-b.dtb` and its `config.txt` (which replaces the image's; keep a copy if the card also serves another board). The firmware then starts the image's own `EFI/BOOT/bootaa64.efi` |
| A console | Screen and USB keyboard work |
| A way to get files there | The on-board Ethernet has no driver. A USB Ethernet adapter the system knows would do; after the first join the run used Wi-Fi itself |
| Kernel sources | Not in the image. A module build needs the header files of `sys/` of the same release; the released module in `release/` avoids the build |
| Firmware files | The CYW43455 set under this board's name: `tools/fetch-firmware.sh -i -b raspberrypi,5-model-b` |

## Steps

1. Build: `cd driver && make` (on GENERIC the Makefile picks `CYWFM_BUS=mmcbr`).
2. First load, nothing sent to the chip but identification: `kenv hw.cywfm.stop_after=identified; kldload ./cywfm.ko; sysctl hw.cywfm`. Expected: `board: raspberrypi,5-model-b`, `vendor: 720`, `device: 17221`, `functions: 3`, and in the log `Wi-Fi controller sdhci_acpi1, bus mmc1`.
3. `kldunload cywfm; kenv -u hw.cywfm.stop_after; kldload ./cywfm.ko`: stage `net80211`.
4. `ifconfig wlan0 create wlandev cywfm0 country XX`, then as on the other boards ([README](../README.md#on-a-running-board)).

## What differs from the Pi 4

- **No device tree.** The board is found by its SMBIOS product name (`Raspberry Pi 5 Model B`); `hw.cywfm.board` overrides it.
- **The controller** is found by driver and register address (`sdhci_acpi` at `0x1001100000`), not by a device tree node.
- **Pins and power** stay with the boot firmware: the module switches none, whatever `hw.cywfm.manage_pins` says. The chip is not power-cycled between loads; the module resets its I/O part before identification instead. The one exception is the option `hw.cywfm.pi5_wl_on` (off by default; compiled, not run): [WL_ON from the module](#wl_on-from-the-module-compiled-not-run).
- **No power cycle between loads.** At unload the module halts the chip's CPU; at the next load it waits for the first interrupt of the new firmware, because the clock and function 2 state of the old one are still set. After the first unload, only a restart of the board brings the chip back.
- **The chip after the halt.** It stays awake: sleep register `0x3`, HT clock running, the PMU's resources as during operation; the module logs this as `chip state` at unload and at the next load, and `sysctl hw.cywfm.chip_state` reads it while loaded. `hw.cywfm.unload_reset` 1 (SDIO core reset) or 2 (chip common watchdog) adds a reset after the halt; after either, the next load gets no answer to CMD5 and only a restart of the board brings the chip back (one run each), so leave it at 0; why, and what it would take, is in [Resets and the power line](#resets-and-the-power-line). A silence of the firmware after a reload, seen once before the module read the chip state at load, has not come back; its cause was not found.
- **A restart can hang.** One `shutdown -r now` of the GENERIC kernel did not come back (after `syslogd` exited nothing followed, no network and no getty, until the power was cut); more than twenty others took under a minute. The cause is not known. A script that restarts the board unattended can therefore leave it down ([boards.md](boards.md#raspberry-pi-5)). What can be made visible of such a hang without new wiring, from sources: [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md).
- **No out-of-band wake line:** the ACPI tables give `SDC1` only its controller's own interrupt (GSI `0x132`) and its `WLAN` child no resources at all; there is no `GpioInt` and no GPIO controller anywhere in them, so only the in-band card interrupt exists, and the `sdiob` route has no kernel interface for that ([card-interrupt.md](card-interrupt.md), section 2; [freebsd-gap-sdio-card-interrupt.md](freebsd-gap-sdio-card-interrupt.md)).
- **No shared interrupt:** the SD card's controller has its own line, and the status filter finds nothing to attach to (`irq fix: no attached sdhci_bcm controller`, harmless).

## Resets and the power line

Why the chip does not answer CMD5 after `hw.cywfm.unload_reset` 1 or 2 until the board restarts. Each statement below is marked **measured** or **read** (in source; file and line). "Linux" names sources of facts about the chip and the board, not a model to copy.

**Answer.** The evidence points to the card side, with the chip needing a power cycle of `WL_ON`, and no way to switch `WL_ON` from the OS exists on firmware v0.3:

- For 1 this is certain from the code: the module puts into reset the core it talks through, and nothing can take it out of reset again short of a chip reset.
- For 2 it is the likely reading, not a proven one. The host sequence of the failing load is the same as that of loads that work. Neither Linux nor Infineon's host driver resets this chip over SDIO with a watchdog; both power-cycle it.

The only lever is the line itself, and neither the firmware nor ACPI hands it to the OS (plan below).

The firmware side of this, written for the firmware's maintainers, is in [pi5-firmware-wlon.md](pi5-firmware-wlon.md).

### The power line

| Statement | Kind |
| --- | --- |
| `WL_ON` is pin 28 of the SoC's GIO block (bank 0 at `0x107d508500`, data register at +4, direction at +8, bit 28) | read: `bcm2712-rpi-5-b.dts` (Raspberry Pi Linux, `rpi-6.12.y`) lines 68-80 and 585; UEFI `Bcm2712.h` line 21, `Bcm2712GpioLib.c` lines 15-22 |
| Under Linux the line is a fixed regulator, `wl_on_reg` (startup delay 150 ms), and that regulator is the slot's `vmmc-supply`, so the MMC core switches the chip off and on whenever it powers the slot off and on | read: dts lines 68-80, 424-430; Linux 6.12 `drivers/mmc/core/core.c` lines 1332-1395 (`mmc_power_up`, `mmc_power_off`, `mmc_power_cycle`) |
| UEFI firmware v0.3 raises the line once at boot (`GpioWrite (BCM2712_GIO, 28, TRUE)`, then output) and never lowers it. It routes the slot's six pins to SD2 with pull-ups on CMD and DAT, none on CLK. It registers only the SD card's controller (SDIO1) as an SD host, so the firmware sends the Wi-Fi chip no command | read: worproject `edk2-platforms` at the v0.3 pointer `8e1779b5`, `Platform/RaspberryPi/RPi5/Drivers/RpiPlatformDxe/Peripherals.c` lines 36-42, 67-94 |
| ACPI gives the OS nothing for the line. `SDC1` (the Wi-Fi controller) has `_HID`, `_CID`, `_UID`, `_CCA`, `_CRS`, a `_DSM` that only reports UHS modes and a `_DSD` caps mask. Its child `WLAN` has `_ADR` 1 and `_RMV` 0. There is no `_PS0`, `_PS3`, `_PR0`, `_RST`, power resource, `GpioIo` or `_DEP` anywhere in the tables. The only GPIO region is `SDC0`'s over GIO_AON bit 3 (the SD card's 1.8 V switch) | measured: `acpidump -dt` of the board; read: `Dsdt.asl` lines 209-444 |
| FreeBSD has no GPIO device on this board: no `dev.gpio`, no `/dev/gpioc*` | measured |
| FreeBSD does not apply the `_DSD` caps mask; the Wi-Fi slot's signalling voltage is fixed | read: `Dsdt.asl` lines 233-234 (firmware's own comment), 369-372; the dts gives `sdio2` no `vqmmc-supply` |

### The chip side

| Statement | Kind |
| --- | --- |
| `unload_reset` 1 writes the reset bit of the SDIO core's wrapper through CMD53, that is, through the SDIO core itself. The write is the one that got no answer (`addr 0xc800` = wrapper offset `0x800`, reset control, with the 32-bit access flag `0x8000`) | read: `driver/cywfm_core.c` lines 69-101, `cywfm_erom.h` line 64, `cywfm_chip.h` line 63; measured |
| A core in reset answers nothing. Its reset bit can be cleared only over the backplane, which the host reaches only through the SDIO core, or by the chip's CPU, which the module halted just before. So after 1 the SDIO side stays in reset until a chip reset from outside: `WL_ON` low, or a loss of power | read: same files; brcmfmac puts a core into reset the same way, Linux 6.12 `brcmfmac/chip.c` lines 350-382 (`brcmf_chip_ai_coredisable`) |
| Three loads after 1 in the same boot (at about 2 s, 30 s and 2 min) all got no answer to CMD5 | measured |
| `unload_reset` 2 writes 4 to chip common register `0x80` (the chip common watchdog), as brcmfmac does on PCIe before it restores the link from the host | read: `driver/cywfm_warm.c` lines 246-252; Linux 6.12 `brcmfmac/pcie.c` lines 680-683 |
| On chips with a PMU, Linux's `bcma` uses the PMU watchdog (`0x634`) and not chip common `0x80` | read: Linux 6.12 `drivers/bcma/driver_chipcommon.c` lines 37-54, 236-262. Whether `0x80` reset the CYW43455 at all was not measured. The next load got no answer to CMD5, which a write with no effect would not cause (halt-only unloads reload cleanly) |
| Two loads after 2 (about 7 s and 20 s after the unload) got no answer to CMD5 | measured |
| brcmfmac's removal leaves an SDIO chip passive (CPU halted, 802.11 core disabled), with no chip reset. Its recovery reset of an SDIO chip is `mmc_hw_reset`, which for SDIO is a power cycle of the slot. On the Pi 5 under Linux that power cycle is `WL_ON` | read: Linux 6.12 `brcmfmac/sdio.c` lines 4154-4172, 4553-4590; `drivers/mmc/core/sdio.c` lines 1151-1175 |
| Infineon's WHD resets a chip over SDIO only for chips with the bootloader handshake (`BLHS_SUPPORT`, newer than the CYW43455), through the PMU watchdog or a CCCR bit. Otherwise it logs "Wifi Driver Deinit not implemented" | read: `wifi-host-driver` `bd99da7b`, `whd_bus_sdio_protocol.c` lines 2238-2290 |
| Whether the chip comes out of a watchdog reset with its SDIO side asleep, held by the PMU, or waiting for CMD0: | not determined |

### The host side

| Statement | Kind |
| --- | --- |
| Every unload powers the slot off. The stock driver then runs `sdhci_init()`, which starts with `SDHCI_RESET_ALL`. Every load powers it up again at 400 kHz, 1 bit, normal timing, push-pull, waits 10 ms and sends the I/O reset (CMD52) before CMD5. So each failing load above went through a full controller reset first | read: `driver/cywfm_mmcbr.c` lines 118-136, 174; `driver/cywfm_host.c` lines 247-283; 15.0 `sys/dev/sdhci/sdhci.c` lines 385-388, 1365-1378 |
| The same host sequence gets an answer from a chip just switched on by the firmware (the first load of every boot) and from a chip after a halt-only unload (23 in-place reloads and 6 restarts, all with an answer) | measured |
| The kernel's own probe of the slot sends CMD0, CMD8, CMD55/ACMD41 and CMD1 (it finds no card and powers the slot off). Linux's probe sends the CMD52 reset, CMD0, CMD8 and CMD5. The module sends no CMD0. CMD0 does not reset the I/O part of an SDIO card, but whether it changes a chip after a watchdog reset was not measured | read: 15.0 `sys/dev/mmc/mmc.c` lines 563-585, 2035-2096; Linux 6.12 `core.c` lines 2054-2080, `sdio.c` lines 625-648 |
| The controller's registers with a working chip: present state `0x01ff0000` (CMD and DAT[3:0] high, card present), host control `0x03` (4 bit), power `0x0f` (3.3 V on), clock `0x0407` (25 MHz, running), host control 2 `0` | measured |
| The registers of a dead chip's slot | not measured. `sysctl dev.sdhci_acpi.1.slot0.debug.dumpregs` (stock driver) reads them without module code |

### What it would take

There is no way from the OS on firmware v0.3 that uses an interface the firmware offers. Two plans, neither tried:

1. **The module drives `WL_ON` itself (OS side).** Only on `raspberrypi,5-model-b` with this firmware, in the `pins` stage, the way `cywfm_wlon.c` does it on the Pi 4:
   - map GIO bank 0 (`0x107d508500`, 0x40 bytes);
   - clear bit 28 of the data register (+4) and keep the pin an output (direction +8, bit clear);
   - wait 100 ms (`CYWFM_WL_ON_LOW_MS`), set the bit, wait at least 150 ms (the dts startup delay; the Pi 4 path waits 250 ms);
   - then go on with `powered` and CMD5 as on a cold chip;
   - at unload, clear the bit again, so the chip is off between loads and the halt rule, the first-interrupt wait and `unload_reset` are no longer needed.

   What could go wrong:
   - The address comes from the dts and the UEFI sources, not from anything the firmware publishes. A board revision or firmware that moves the line would be switched blindly, and the Pi 500 and CM5 must stay out.
   - The data register is shared by the bank's 32 pins, among them `BT_ON` (29) and the power button (20). A read-modify-write that races another writer, or a wrong bit, switches something else. No FreeBSD driver writes the bank; whether the firmware's runtime services do was not determined.
   - A GPIO driver for this block in a later FreeBSD, or a firmware that hands the line to ACPI, would then fight the module for it.
   - With the chip off, its SDIO pins sit on the SoC's pull-ups. Linux switches the line with the same pulls, but what that does to the chip was not checked against the data sheet (not read).
   - Whether `WL_ON` low also resets the chip's Bluetooth side was not determined.
   - It would also be the first register poke of the module outside its controller and the chip.

   A review of this plan against the chip's data sheet, the board's sources and FreeBSD's resource handling, with a specification and a test plan, is in [pi5-wlon-design.md](pi5-wlon-design.md). It is built as an option, with the line left high at unload: [below](#wl_on-from-the-module-compiled-not-run).

2. **The firmware describes the line (firmware side).** If `SDC1.WLAN` had a power resource or `_PS0`/`_PS3` or `_RST` over an operation region on GIO bank 0, the module could ask ACPI to cycle the chip. The firmware already does this for `SDC0`'s GIO_AON bit, `Dsdt.asl` lines 269-277. That needs a firmware change, not present in v0.3. The module would then need an ACPI path on `mmcbr`, and the evaluation could race the stock `sdhci_acpi` driver's own power handling (suspend and resume only, `sdhci_acpi.c` lines 378-397).

Until one of those exists, `unload_reset` stays a diagnostic with default 0, and a module that lost the chip needs a restart of the board.

### WL_ON from the module (compiled, not run)

Plan 1, built as an option of bus `mmcbr`: compiled on the Pi 5 with no warning, **never loaded**, and no GIO register has been read or written by it yet. Specification, guards, the owner's decisions and the test plan: [pi5-wlon-design.md](pi5-wlon-design.md).

| `hw.cywfm.pi5_wl_on` | What the module does at load |
| --- | --- |
| 0 (default) | nothing: no mapping, no read, no wait, no log line, no stage; the load is the one described above |
| 1 | checks the guards (board found by SMBIOS and not by `hw.cywfm.board`, product `Raspberry Pi 5 Model B`, firmware `worproject` `v0.3`, SKU a Pi 5 Model B revision code, no GPIO driver attached, GIO bank 0 free to reserve), reads the data and direction words of GIO bank 0 once, logs them with pins 28, 20 and 29, writes nothing, completes stage `pins`, then loads as with 0 |
| 2 | as 1, then `WL_ON` low for 100 ms and high again, 250 ms to settle, each write checked by a read-back; the chip then counts as cold: no I/O reset before CMD5, no `chip state at load`, no wait for the first interrupt of the firmware |

- A failing guard logs `WL_ON on GIO: not used: <reason>` once and the load goes on as with 0. `hw.cywfm.manage_pins=0` is one of the guards.
- The block is reserved and mapped only during stage `pins` and released at its end.
- **At unload nothing changes:** the CPU halt and `hw.cywfm.unload_reset` as before, and the line stays high, so a module without the option still finds the chip powered.
- If a read-back shows any other bit changed, the module logs both words, puts the line back high if it reads low (one write), and stops the bring-up after `host`.
- `hw.cywfm.pi5_wl_on_state` reports the outcome of this load (`off`, `not used: …`, `checked: …`, `cycled: …`, `failed: …`).
- On bus `sdiob` the option does not exist; a non-zero value is logged as not available there.

Whether a cycle brings the chip back after `unload_reset` 1 or 2 is the open question the test plan answers.

## The other route: `sdiob` on a kernel with `options MMCCAM`

`make CYWFM_BUS=sdiob` builds `driver/cywfm_sdiob.c` and `cywfm_sdiob_cam.c`, a driver on function 1 of the kernel's SDIO bus. It was run on the Pi 5 under a `GENERIC-MMCCAM` kernel.

| Step | Result (measured unless marked) |
| --- | --- |
| Kernel | `sys/` of the 15.0-RELEASE `src.txz` on the board, `GENERIC-MMCCAM` unchanged plus [patches/test-kernel-mountroot-noask.diff](../patches/test-kernel-mountroot-noask.diff) (a boot that cannot mount its root panics instead of waiting at `mountroot>`); built on the board with `config` and `make -j2`, 42 minutes; installed as `/boot/kernel.mmccam`, `/boot/kernel` untouched |
| Module build | compiles without a warning and without a change; the same sources still build with `CYWFM_BUS=mmcbr` against GENERIC |
| Root and SD card | the card is `sdda0`; `/dev/mmcsd0*` exist as well (aliases of `sdda0`); root (`/dev/ufs/rootfs`), the EFI partition and swap mount by label as before |
| Kernel's view of the Wi-Fi slot | `sdiob0` on `sdhci_acpi1`, `<SDIO card>` at `scbus1`, four function devices (0 to 3) |
| Attach | `cywfm0` on `sdiob0` from `kldload`; card `0x02d0`/`0x4345`, 3 functions, block sizes 64 (function 1) and 512 (function 2) as the kernel read them |
| `stop_after=identified` | stage `identified`, no command sent; unload detaches cleanly |
| `stop_after=chipid` | bus as the kernel left it: 1 bit, 400 kHz (read through CAM transfer settings); function 1 ready, ALP clock at the first poll, chip `0x4345` rev 6, register `0x15264345`; the chip was awake at the first "keep SDIO on" poll; unload detaches cleanly |
| All stages, scan | not reached: the boot that ran them did not come back (below) |
| Stages `chipid`, then `cores` | not known: that boot did not come back either (below) |

| Tunable | Default | Meaning |
| --- | --- | --- |
| `hw.cywfm.sdiob_bus` | 0 | 0: leave width and clock as the kernel set them (1 bit, 400 kHz, measured). 1: switch to `hw.cywfm.bus_width` and `hw.cywfm.bus_clock` through CAM, and back at unload (not run) |
| `hw.cywfm.sdiob_block` | 1 | 0: no block-mode CMD53; every transfer is split below the function's block size (not run) |

- **Bring-up in a start thread: compiled, not run.** The attach sets up the softc and returns, on `kldload` and at boot alike, and a thread runs `cywfmStart()` (at boot after the root mount). `hw.cywfm.stage` shows its progress and `hw.cywfm.start` its state ([sysctl.md](sysctl.md#bring-up-stages)); `stop_after` ends it as before. A failed stage leaves `cywfm0` attached and idle (`hw.cywfm.start` reads `failed after <stage>`, the log names the step). `kldunload` asks the thread to stop at its next completed stage and waits up to 60 s; if it is still inside a command then, the unload fails with `EBUSY` and the module stays loaded, so the code that thread runs is not removed under it. Built on the Pi 5 against the kernel of the MMCCAM run and on GENERIC for `mmcbr`, 0 warnings. A hung command still hangs the start thread: this keeps `kldload` and the shell free, it does not end the hang.
- The stages `host` to `selected` do not appear; the chip keeps its power over a reload, the module wakes it before the first backplane access and halts its CPU at unload (wake-up on a fresh chip measured; reload and halt not run).
- **The boots that went past the chip ID stopped the board.** The boot that ran all stages (scan, join, unload, reload) and the boot that ran `chipid` then `cores` neither returned to GENERIC nor answered on the network or on the serial getty (20 minutes and more), although an orderly reboot after 600 s and a reboot without sync after 750 s were armed, and a panic would have rebooted after 5 s. That points at a hang of the kernel, or at a panic path that does not end, and not at the script; which stage it reached is not known. After a power cycle the card held no log of those boots.
- **The kernel console is not on the serial line.** The kernel console of this firmware is `uart0` (PL011), which is not wired to the test host. A kernel with `ucom` built in and `hw.usb.ucom.cons_unit=0` listed `ucom` in `kern.console` but sent nothing on a USB serial adapter during the boot: `ucom` was only in the list of available consoles, because the kernel picks its consoles before it reads the tunable, and every close of the tty stops it (read in source). How to make it an active console from the start of `rc`, and what it then shows: [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md).
- `tools/pi5-recon.sh` prints the kernel's view (controllers, `sdiob`, CAM devices) before a load.

### Booting the MMCCAM kernel once, unattended

The board's only network is Wi-Fi through this module, so a boot of the MMCCAM kernel has to come back by itself. `tools/mmccam-boot/` holds the scripts used: a hook in `rc.conf` that runs only when a loader variable is set (without it nothing changes), a test script that arms two fallback reboots (an orderly one after a limit, then a program locked in memory that reboots without a sync), mounts the root file system `sync`, saves `dmesg` periodically, runs one of the step scripts (recon, stage by stage, full bring-up) with a `sync` after each step and reboots. `nextboot -k kernel.mmccam` with the loader variables sets up the one-shot boot. `debug.debugger_on_panic=0` changes nothing on these kernels: they have `KDB` and `KDB_TRACE` but no debugger backend (`DDB` and `GDB` are not in the release GENERIC), so a panic prints its trace and reboots after `kern.panic_reboot_wait_time` either way (read in source and `kern.conftxt`). After a power cycle, what each state of the one-shot files means is in [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md#3-evidence-that-survives).

The UEFI loader of this board rewrites `/boot/nextboot.conf` to `nextboot_enable="NO"` itself (measured with `/sbin/nextboot` made non-executable so that `rc` could not do it), so the next boot after any failure is GENERIC; a hang needs a power cycle. `tests/test_mmccam_boot.sh` checks that the scripts parse and what the stage script runs.
