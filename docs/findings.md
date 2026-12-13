# Research findings

What the sources say about the chip's bus, the existing drivers, the firmware files and the start path. Sections 1, 2 and 5 and the tables of section 6 are source reading; items that need the machine are marked **untested**. Board measurements are in section 3 (the `firmware(9)` loading checks), section 4 (the route up to CMD52 on the Pi 4) and the closing paragraphs of section 6 (measured on the Zero 2 W); each says so where it starts. FreeBSD file and line numbers are from the FreeBSD source tree; the bus files of section 1 are the same in 15.1, the others were not rechecked against 15.1.

## 1. SDIO in stock FreeBSD 15.1

### The SDIO bus exists only under MMCCAM

- `sdio_if.m`, `sdio_subr.c`, `sdiob.c` are built only with `options MMCCAM` (`sys/conf/files:3114-3116` in 15.1). `sdiob` is a CAM peripheral driver (`sdiob.c:1166`) that attaches on devices found by `cam/mmc/mmc_xpt.c`.
- `mmc.c` and `mmcsd.c` are `optional mmc !mmccam` (`sys/conf/files:2462,2465` in 15.1): the two stacks cannot coexist. Under MMCCAM the SD card is `sdda0` instead of `mmcsd0` (`mmc_da.c:210,1514`).
- A ready configuration exists: `sys/arm64/conf/GENERIC-MMCCAM`.
- On the target, root mounts from `/dev/ufs/rootfs`, so the root file system survives the rename. Other `fstab` entries were not checked. `mmcsd.ko` is preloaded as a module and must not be loaded under MMCCAM.

### What a function driver gets from `sdiob`

- One child device per SDIO function; a driver declares `DRIVER_MODULE(x, sdiob, ...)` and probes with `sdio_get_vendor`, `sdio_get_device`, `sdio_get_funcnum` (`sdiob.h:64-86`).
- IDs in `sdiodevs`: Broadcom `0x4345` and `0xa9bf` (`sdiodevs:47,79,90`). This board reports neither: its CYW43455 (chip ID register `0x4345` rev 6) has card ID `0xa9a6` ([hardware.md](hardware.md), Finding 3), so a probe that matches on `sdiodevs` alone would not attach to it.
- CMD52 byte access and CMD53 multi-byte/block access (`sdio_if.m:33-69`); helpers for function enable, block size, 1- and 4-byte reads and writes (`sdio_subr.h:92-102`).
- `sdio_enable_func` does not wait for the function to become ready (`sdio_subr.c:72-104`); the driver must poll.
- Every call sleeps in CAM (`sdiob.c:172,331,435`); none can be made from interrupt context.

### What is missing

1. **Card interrupts.** `sys/dev/sdio` has no interrupt interface. `SDHCI_INT_CARD_INT` is defined (`sdhci.h:216`) and never enabled or handled; the live register dump shows the bit clear. A driver on stock sources has to poll.
2. **Bus width and clock for SDIO.** `mmc_xpt` leaves the bus at 1 bit and the identification frequency (`mmc_xpt.c:641,652`); only the memory-card driver raises them (`mmc_da.c:1432-1453`). An SDIO-only card stays at 1 bit, about 400 kHz.
3. **Power sequencing in `sdhci_bcm`.** `mmc_pwrseq.c` implements `mmc-pwrseq-simple`, asserts reset at attach (`:107-114`), and only `mmc_fdt_set_power` releases it. `sdhci_bcm` never calls that function (the only caller is `dwmmc.c:885`).
4. **Regulator hooks under MMCCAM.** With MMCCAM, `sdhci_cam_update_ios` is used (`sdhci.c:2824-2866`) and the `bcm_sdhci_update_ios` regulator handling (`bcm2835_sdhci.c:394-419`) is skipped.
5. **Any SDIO function driver.** None in the kernel.
6. **Attach order of the GPIO expander.** `raspberrypi_gpio` attaches before the mailbox it needs (`raspberrypi_gpio.c:453`, `bcm2835_mbox.c:292`); visible on the target as `regfix0: Cannot set GPIO pin: 6`.

### `sdhci_bcm` on this board

- Matches `brcm,bcm2835-mmc` and `brcm,bcm2835-sdhci` (`bcm2835_sdhci.c:137-144`), which is what `mmcnr@7e300000` carries.
- No MMCCAM-specific code; it calls `sdhci_start_slot`, whose MMCCAM variant registers a CAM SIM (`sdhci.c:2600-2620`). Expected to work under MMCCAM, **untested**.

### Power line and pin routing

- `WL_ON` is pin 1 of the firmware GPIO expander (`/soc/firmware/gpio`, `gpio-line-names` in the device tree), exposed as `gpioc1`. Its state after boot is not known; `gpioctl -f /dev/gpioc1 1` reads it. **untested**
- With `dtoverlay=mmc` the Arasan controller is routed to GPIO 48-53, where nothing is attached; `mmcnr` uses GPIO 34-39, where the chip is. This explains the "no active command" register dumps.
- The live tree has no `wifi-pwrseq` node. The Linux tree has one with reset on expander pin 1, active low (`bcm2711-rpi-4-b.dts:270-272`). With that tree FreeBSD would hold the chip in reset (item 3 above).
- No source for the 32 kHz low-power clock appears in either tree.

### In-tree `brcm80211`

- Added in 15.1 through LinuxKPI, not in the default module build, SDIO disabled by default (`BRCMFMAC_SDIO=0`). The LinuxKPI `linux/mmc/*.h` headers are empty placeholders and `sdio.c`/`bcmsdh.c` carry no FreeBSD adaptations: the SDIO path does not compile.

### Which line numbers are 15.1

The line numbers quoted for `sdiob.c`, `sdio_subr.c`, `sdhci.c` and `bcm2835_sdhci.c` are those of 15.1. The other files of this section were not rechecked against 15.1.

### Smallest experiment that should show the chip (**untested**)

1. Remove `dtoverlay=mmc` from `config.txt`.
2. Kernel from `GENERIC-MMCCAM`.
3. No `mmc`/`mmcsd` module loading; no `mmcsd*` names in `fstab`.
4. `gpioctl -f /dev/gpioc1 1 1`, then `camcontrol rescan all`.
5. Expected: `sdiob0` in `dmesg`, the SDIO device in `camcontrol devlist`.

## 2. Existing drivers

### `b1nc0d3x/bwfm-driver`

Read from the code; nothing was built or run.

- About 31 000 lines of C. For the Pi: `if_bwfm_sdio.c` (4309 lines: attach, backplane, firmware download, watchdog), `bwfm_chip.c` (713), `bwfm_sdpcm.c` (1099), `bwfm.c` (5426: commands, events, scan, join, keys, net80211 glue), `ieee80211_fullmac.c` (2904: generic FullMAC layer, compiled into the module when the kernel lacks it).
- **It uses the classic `device mmc` stack, not MMCCAM.** Kernel patch 01 (about 1200 lines) adds an SDIO probe to `mmc.c`, a new `sdio_func.c` function layer, a card-interrupt method in `mmcbr_if.m`, and changes `bcm2835_sdhci.c`. All of these are compiled into the kernel: **a rebuilt kernel is required**.
- Patch 01 applied cleanly in a `git apply --check` on the touched files; patch 02 (net80211; needed for 802.11w and WPA3 only) failed one hunk. Neither check was repeated on 15.1.
- Patch 01 adds a global mutex taken in the SDHCI interrupt handler for both the Wi-Fi and the SD-card controller, and the driver sets the controller IRQ's CPU affinity itself.
- Patch 02 changes the size of `struct ieee80211vap` (kernel binary interface of every wlan module) and adds a fixed Extended Capabilities element to association requests of all drivers.
- Power: neither driver nor patches touch `WL_ON` or the power sequence; it relies on the state left by the boot firmware. Nothing in the repository mentions `dtoverlay=mmc` or `config.txt`.
- MAC address is read from the firmware; the shipped NVRAM contains a fixed `macaddr`. The address is not unique on every board: the Pi 5 comes up with that fixed address (measured; [mac-address.md](mac-address.md)).
- Licences: BSD-2-Clause; `bwfm_chip.*`, `bwfmreg.h`, `bwfm_sdio_regs.h` BSD-2-Clause and ISC; `bwfm_sdpcm.*` ISC. No GPL code. Reuse requires keeping both notices.
- Project state: one author, 3 commits, no tests, no issues. Lengths from the chip are checked in the SDPCM, BCDC and event paths. No scripts, nothing fetched or executed at build time; the only binaries are firmware images.

### `Medvidek77/FreeBSD15-RPi5-modules` (`cyw43455`)

Attaches to `sdiob`, so it needs MMCCAM. Targets 16-CURRENT on the Pi 5. The repository is a fork of `aphor/FreeBSD15-RPi5-modules` (the fork's later commits touch the fan, thermal and Ethernet modules, and one firmware URL). Its README states WPA2-PSK association through `wpa_supplicant` on 2.4 and 5 GHz with data both ways on chip `0x4345` rev 6, firmware 7.45.265, receive by polling, and warns that quick unload/load cycles can leave the SDIO core unusable until a cold boot. Its plan names the SDIO code of `narqo/freebsd-brcmfmac` as the base and that project's four SDHCI patches as possibly needed. Read from README, `TODO.md` and `doc/cyw43455.md` only; the code was not read and nothing was run. Driver sources carry no copyright or SPDX headers (repository licence BSD-3-Clause). Its `TODO.md` lists SDHCI patches it still needs.

### OpenBSD and NetBSD `bwfm(4)`

Both ISC. Both match SDIO IDs `0x4345` and `0xa9bf`. Firmware is chosen by chip ID and revision, file names are `brcmfmac<chip>-sdio.<board>.bin/.txt` with the board taken from the root `compatible`. Layers: `ic/bwfm.c` (commands, events, 802.11 glue), `sdmmc/if_bwfm_sdio.c` (SDIO, SDPCM, download).

### Linux `brcmfmac`

The file-to-layer mapping in [driver-plan.md](driver-plan.md) holds; add `fweh.c` (events) and `of.c` (board naming). Reading reference only.

## 3. Firmware

| File | Source | Size | Licence |
| --- | --- | --- | --- |
| `cyfmac43455-sdio-standard.bin`, version 7.45.265 | `RPi-Distro/firmware-nonfree`, `debian/config/brcm80211/cypress/` | 609309 | `LICENCE.cypress` |
| `brcmfmac43455-sdio.raspberrypi,4-model-b.clm_blob` | same repository, `brcm/` | 2676 | `LICENCE.cypress` |
| `brcmfmac43455-sdio.raspberrypi,4-model-b.txt` (NVRAM) | same repository, `brcm/` | 2074 | listed as GPL-2 (Linaro, Raspberry Pi) and, by an overlapping entry, as Cypress |

The repository has moved its files to `debian/added-firmware/` (branch `trixie`). The board-named files there are symbolic links: `.txt` to `brcm/brcmfmac43455-sdio.txt`, `.clm_blob` to `cypress/cyfmac43455-sdio.clm_blob`, `.bin` to `cypress/cyfmac43455-sdio.bin`, which the package selects at install time (not a file in the repository). `tools/fetch-firmware.sh` fetches the three real files at commit `b1833f18a816` and checks their SHA-256: `cyfmac43455-sdio-standard.bin` is now version 7.45.286 (`be70ab3 CY`), 616233 bytes; the regulatory file (2676 bytes) and the NVRAM (2074 bytes, 81 entries) are as above.

- Upstream `linux-firmware` carries 7.45.286 for the generic file name and the same board NVRAM under GPLv2.
- `LICENCE.cypress` grants reproduction and distribution "in object code form only, solely for use in connection with Cypress integrated circuit products", forbids modification, and is non-transferable. It neither clearly grants nor clearly forbids keeping the files in a public source repository.
- No FreeBSD port shipping these files was found (the ports listing was truncated, so a miss is possible). `sysutils/rpi-firmware` and the FreeBSD Raspberry Pi images contain no Wi-Fi firmware.
- `firmware(9)` can load a raw file from `/boot/firmware/<name>` (`sys/kern/subr_firmware.c`, `try_binary_file`), root file system mounted, size limit 8 MB (`debug.firmware_max_size`). Confirmed in the FreeBSD sources on the machine and by a load: `firmware_get()` first asks the kernel linker for a module of that name, then reads the raw file in its own task thread. A module event handler may call it: the kernel linker drops its lock around a module's initialisation (`linker_file_sysinit`). `FIRMWARE_GET_NOWARN` suppresses the "could not load firmware image" line of the module lookup; the "could not load binary firmware ... either" line is then printed only when the raw file is also missing (the flag test in `try_binary_file` is inverted relative to its name).
- A raw file stays in the `firmware(9)` table after its last `firmware_put()`, even with `FIRMWARE_UNLOAD`: `firmware_put()` schedules the unload task only for images that came from a module. The FreeBSD sources say so and `vmstat -m` showed 627488 bytes of type `firmware` after the module was unloaded. A reload of `cywfm` therefore uses the copy in memory; a changed file on disk is seen after a reboot.

**Decision taken from this:** the files are in the repository, in `firmware/`, with the vendors' licence texts ([firmware/README.md](../firmware/README.md)). `tools/firmware.list` holds the commit and the SHA-256 of every file; `tools/fetch-firmware.sh` and `tools/prepare-card.ps1` check the sum and take the file from `firmware/` or, when it is missing, from the network. The 43455, 43456 and 43436s files are there; `.gitignore` now excludes only the board-named copies the fetch script makes.

## 4. A route without rebuilding the kernel (confirmed up to card identification)

Requirement: no kernel rebuild. Reading the FreeBSD sources shows a way that needs only a loadable module and the `config.txt` change:

- GENERIC already contains the controller driver and the classic stack (`device sdhci` in `arm64/conf/std.broadcom:31`, `device mmc` in `arm64/conf/std.dev:111`). With `mmcnr` enabled, `sdhci_bcm0` attaches and creates its `mmc0` child (`sdhci.c:705`); `mmc.c` then finds no memory card and stays idle.
- The controller is driven through the bridge interface `mmcbr_if` (`request`, `update_ios`, `acquire_host`, `release_host`; `bcm2835_sdhci.c:830-834`). These methods find the slot through the instance variables of the requesting child (`sdhci.c:1367,2140,2182,2528`), so a module can issue requests on behalf of the existing `mmc0` device.
- A module can therefore carry its own SDIO layer (CMD5, CMD3, CMD7, CMD52, CMD53, bus width and clock through `update_ios`) instead of patching `mmc.c`. This is the same work that kernel patch 01 of `bwfm-driver` does inside the kernel.
- Card interrupts stay unavailable: `SDHCI_INT_CARD_INT` is not enabled by the stock controller code and an unexpected interrupt is only logged (`sdhci.c:2429`). The module has to poll the chip for pending frames, which costs latency and throughput. The size of that cost is unknown.
- `WL_ON` is raised from the module or by `gpioctl`.

Open risks: `mmc.c` still owns `mmc0` and may rescan or power the slot down (`mmc.c:300,2096`); sharing the host with it relies on `acquire_host`; behaviour of the stock interrupt handler when the chip raises its interrupt line anyway. The first experiment is a small probe module that powers the slot, sends CMD5 and reads the chip ID.

Result on the machine ([hardware.md](hardware.md), Findings 3 and 4): the route works on stock GENERIC, from CMD5, CMD3, CMD7 and CMD52 up to the whole bring-up. Removing `dtoverlay=mmc` is unnecessary on the Pi 4, because the pins can be switched at runtime. `mmc.c` did not interfere. Reloads that ended with the machine unreachable were the shared interrupt line of the two SD controllers, not the unload path (hardware.md, Finding 4).

## 5. Data transfers through the stock controller

Read from the FreeBSD sources, for issuing CMD53 from the module through `mmcbr_request`. GENERIC is built without `MMCCAM` (section 1), so only the non-MMCCAM branches below apply. The transfers described here run in the module ([hardware.md](hardware.md), [test-matrix.md](test-matrix.md)).

What works for us:

- `mmcbr_request` of `sdhci_bcm` is `sdhci_generic_request` (`bcm2835_sdhci.c:831`). It accepts any `struct mmc_request` while no other request is in the slot (`sdhci.c:2143`), so a command with a data phase can be issued the same way as the identification commands.
- A command with `cmd->data` set gets the data-present flag (`sdhci.c:1839`); `MMC_DATA_READ` selects the read direction of the transfer mode register.
- Block size and count: without MMCCAM the controller is always programmed with blocks of `min(len, 512)` bytes and `howmany(len, 512)` blocks (`sdhci.c:2010-2011`); the `MMC_DATA_BLOCK_SIZE` path that honours `block_size`/`block_count` is under `#ifdef MMCCAM` (`sdhci.c:1998`). The PIO loops have the same split (`sdhci.c:573-579`, `622-628`). Consequence: CMD53 in byte mode with 1-512 bytes becomes one controller block of exactly that length, which matches what the card sends. Block mode works only if the function's block size is 512; a transfer above 512 bytes is sent as a multi-block transfer (`sdhci.c:1731`).
- `sdhci_bcm` registers as a platform-transfer driver (`bcm2835_sdhci.c:310`) and hands a transfer to its DMA engine only when at least 512 bytes are left (`bcm2835_sdhci.c:779`, `BCM_DMA_BLOCK_SIZE` 512 in `bcm2835_dma.h:32`). Register-sized transfers (4 bytes) therefore run in PIO through `sdhci_transfer_pio`. The Arasan block size and count registers are written as one 32-bit word just before the command (`bcm2835_sdhci.c:511-546`).
- Bus width: `sdhci_generic_update_ios` sets or clears `SDHCI_CTRL_4BITBUS` from `ios.bus_width` (`sdhci.c:1379-1389`); `bcm_sdhci_update_ios` wraps it with the regulator handling only (`bcm2835_sdhci.c:394-419`). The module sets the ivar on behalf of `mmc0` and calls `update_ios`, as for the identification commands.
- Clock: the clock ivar is rounded down to what the divider can make from the base clock (`sdhci.c:2546-2567`). `sysctl dev.sdhci_bcm.0.slot0.debug.dumpcaps` on the target reports `250MHz HS 4bits VDD: 3.3V ... PIO`, and the controller version register reads `0x9902` (SDHCI 3.0), so 25 MHz is an exact divider (250/10).

What does not:

- No block size other than 512 for CMD53 block mode (above). Function 1 is usually run with 64-byte blocks by other drivers; whether this chip's function 1 accepts 512 is **untested**.
- Byte mode is limited by the function block size too, not only by 512: with function 1 at 64-byte blocks the chip answered a 512-byte CMD53 write with an error (`MMC_ERR` other than timeout, EIO), while 64-byte writes and reads work (measured, [hardware.md](hardware.md)). The SDIO specification sets the byte-mode limit at the smaller of the block size and 512. The module moves memory in 64-byte commands: 616 KB take 0.27 s each way at 4 bits and 25 MHz (measured).
- No high-speed timing for this slot: the configuration for `brcm,bcm2835-mmc` carries `SDHCI_QUIRK_DONT_SET_HISPD_BIT` (`bcm2835_sdhci.c:124`), so the host-control high-speed bit is never set (`sdhci.c:1391-1392`). The module stays at default speed, at most 25 MHz, and does not switch the card's high-speed mode.
- The UHS mode bits in host control 2 are still written for clocks above 400 kHz on an SDHCI 3.0 controller (`sdhci.c:1333-1361`); at 3.3 V they should have no effect (**untested**; [bus-high-speed.md](bus-high-speed.md), U4).
- Card interrupts remain unavailable (section 4).

## 6. Start path of chip 43430

Read from Linux `brcmfmac` at tag `v6.12` (`drivers/net/wireless/broadcom/brcm80211/brcmfmac/`) and OpenBSD `bwfm(4)` (`sys/dev/ic/bwfm.c` rev 1.118, `sys/dev/sdmmc/if_bwfm_sdio.c` rev 1.45), as reading references. Both agree on every point; the module's code (`driver/cywfm_cm3.c`) is written from this description. All of it ran on the Zero 2 W ([boards.md](boards.md#raspberry-pi-zero-2-w)).

| Question | Answer | Linux | OpenBSD |
| --- | --- | --- | --- |
| Telling the chip from the Pi 4's CYW43455, which reports the same card ID `0xa9a6` | the chip ID register: chip number `0xa9a6` (43430 decimal) against `0x4345` | `sdio.c:648-650` | `if_bwfm_sdio.c:396-402` |
| Firmware by revision | rev 0 `brcmfmac43430a0-sdio`, rev 1 `brcmfmac43430-sdio` (with a regulatory file), rev 2 and up `brcmfmac43430b0-sdio`; OpenBSD names rev 2 `43436` | `sdio.c:615-618`, `648-650` | `if_bwfm_sdio.c:396-402` |
| The Zero 2 W's files | not in either driver's table: the board's device tree carries its own (`firmwares` node below the Wi-Fi node of the board's device tree): chip `0xa9a6`, revision mask 2, `brcm/brcmfmac43436s-sdio`; mask 4, `brcm/brcmfmac43436-sdio`. Revision 1 on other boards is the CYW43438 with the `43430` files, so the choice is the board's, not the chip table's | n/a | n/a |
| RAM base | 0: only chips with a Cortex-R4 get a base from a table | `chip.c:755-800` | `bwfm.c:1564-1606` (the Cortex-R4 table; nothing sets a base for a memory core) |
| RAM size | memory core, from revision 8 on (not 12): bank count in bits 4-7 of `COREINFO` (`0x00`), one more bit from revision 23; per bank write the index to `BANKIDX` (`0x10`), read `BANKINFO` (`0x40`), size (low 7 bits + 1) × 8 KB; the core is reset first if it is not up | `chip.c:579-651` | `bwfm.c:1447-1499`, `bwfmreg.h:97-115` |
| Halt | no halt bit: disable the Cortex-M3 core (it stays in reset), reset the 802.11 core with PHY reset and PHY clock, reset the memory core; for chip 43430 write 3 to `BANKIDX` and 0 to `BANKPDA` (`0x44`), which switches off the remap of bank 3 | `chip.c:1052`, `1265-1286` | `bwfm.c:1362-1381` |
| NVRAM place | end of RAM: base + size − packed length, as for the Cortex-R4 | `sdio.c:3373` | `if_bwfm_sdio.c:527-534` |
| Start | the memory core must be up; clear the SDIO core's interrupt status; no reset vector is written (the bus hook writes it only when it is not 0, and the Cortex-M3 path passes 0); reset the Cortex-M3 core with no bits set, which releases it | `chip.c:1288-1305`, `sdio.c:3888-3903` | `bwfm.c:1345-1360` |

Measured on the chip (rev 1, memory core rev 22): 4 banks, 512 KB; firmware `7.45.96.s1` of 442211 bytes starts 24 ms (HT clock) and 91 ms (function 2) after the release.

**Firmware files of the 43436s.** `RPi-Distro/firmware-nonfree` at commit `b1833f18a816`, `debian/added-firmware/brcm/`: `brcmfmac43436s-sdio.bin` (442211 bytes, version 7.45.96.s1) and `brcmfmac43436s-sdio.txt` (1185 bytes, 43 entries); the names with `raspberrypi,model-zero-2-w` are symbolic links to them. There is no `.clm_blob` for the 43436s: the firmware carries its regulatory data, and the module skips the regulatory file when the board's entry says so. `tools/fetch-firmware.sh -c 43436s` fetches the two files with checked SHA-256 sums.

**Firmware `7.45.96.s1` in use.** The files `brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.{bin,txt}` run with the commands, events and key installs written for the CYW43455's `7.45.265`: nothing in the control or data path has to be told apart by firmware version (measured on the Zero 2 W: WPA2-PSK association, DHCP, ping flood). The regulatory data is built into the image (no `.clm_blob`); country GB gives 13 channels. Board notes: [boards.md](boards.md#raspberry-pi-zero-2-w).
