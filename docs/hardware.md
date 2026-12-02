# Hardware and system facts

Facts about the Raspberry Pi 4 target machine and its Wi-Fi chip. Everything here was read from the running system unless marked **unverified**.

## Target machine

| Item | Value | Source |
| --- | --- | --- |
| Board | Raspberry Pi 4 Model B Rev 1.4, 8 GB | `sysctl hw.fdt.model`, `hw.physmem` |
| SoC | BCM2711, 4 x Cortex-A72 | device tree `compatible`, `hw.model` |
| OS | FreeBSD 15.1-RELEASE-p7, GENERIC, arm64 (the board ran 15.0-RELEASE-p13 earlier) | `uname -a` |
| Boot chain | Raspberry Pi firmware -> `u-boot.bin` -> FreeBSD loader (EFI) | `config.txt` of the boot partition |
| Network interfaces seen by the OS | `genet0`, `lo0` | `ifconfig -l` |

## Wi-Fi chip

| Item | Value | Status |
| --- | --- | --- |
| Chip | Broadcom/Cypress (Infineon) CYW43455 | verified: chip ID register `0x15264345` = chip `0x4345` rev 6, package 2, 5 cores. The CIS card ID is `0xa9a6` (Finding 3). |
| Host interface | SDIO, 4-bit, on the Arasan SDHCI controller at `0x7e300000` | device tree node `mmcnr@7e300000` (`bus-width`, `non-removable`) |
| Power/reset line | `WL_ON`, driven through the firmware GPIO expander | pin 1 of `/soc/firmware/gpio` (`gpio-line-names` in the device tree), exposed as `gpioc1`; reads 1 as an input while the chip does not answer, so the module drives it (Finding 3) |

## SD/SDIO controllers on this system

| Controller | Address | Device-tree node | State in the live tree | FreeBSD driver |
| --- | --- | --- | --- | --- |
| Arasan SDHCI | `0x7e300000` | `mmc@7e300000` | `okay` | `sdhci_bcm0`, bus `mmc0` |
| Arasan SDHCI (same hardware, Wi-Fi role) | `0x7e300000` | `mmcnr@7e300000` | `disabled` | none |
| SDHOST | `0x7e202000` | `mmc@7e202000` | `disabled` | none |
| EMMC2 (SD card slot) | `0x7e340000` | `emmc2@7e340000` | `okay` | `sdhci_bcm1`, bus `mmc1` |

### Finding 1: the Wi-Fi bus is switched off by the boot configuration

`config.txt` contains `dtoverlay=mmc`. With it, the controller at `0x7e300000` is exposed as `mmc@7e300000` (a card slot) and the Wi-Fi node `mmcnr@7e300000` is `disabled`. The SD card itself is on EMMC2, so that overlay is not what makes the system boot from the card. The overlay also routes the controller to GPIO 48-53, where nothing is attached; the Wi-Fi chip sits on GPIO 34-39, used by `mmcnr`.

Consequence visible in the boot log: `sdhci_bcm0` attaches, the `mmc0` bus probes it as a memory card, and the kernel logs repeated `Got command interrupt 0x00030000, but there is no active command` register dumps.

### Finding 2: the kernel has no SDIO-capable MMC stack loaded

`GENERIC` is built with `device mmc` / `device mmcsd` (`sysctl kern.conftxt`). `/boot/kernel` ships `sdio.ko`, `wlan.ko`, `linuxkpi_wlan.ko` and `if_bwn.ko` (`kldstat`, `ls /boot/kernel`); none of them is loaded and none of them attaches to this chip.

Confirmed in the sources ([findings.md](findings.md), section 1): FreeBSD's SDIO bus (`sdiob`) is built only with `options MMCCAM`, and `device mmc` is excluded from such a kernel. A custom kernel is needed for any SDIO function driver that uses the kernel's SDIO bus; the module avoids this with its own SDIO layer on the classic stack.

### Finding 3: the chip can be reached without a reboot and without a kernel change

Measured with the `cywfm` module on the stock GENERIC kernel:

- With the stock boot configuration, GPIO 48-53 are in function `alt3` (the Arasan controller) and GPIO 34-39 are inputs (`sysctl dev.gpio.0.pin.N.function`). Setting 48-53 to `input` and 34-39 to `alt3` at runtime connects the controller to the Wi-Fi chip. `config.txt` is not changed.
- `WL_ON` reads 1 while configured as input, and the chip does not answer CMD5. After configuring the pin as output and driving it 0 then 1, the chip answers. Reading the pin back afterwards returns 0, so the read-back of this expander pin is not reliable.
- The module drives the controller through the bridge interface and reaches `stage=identified`: 3 SDIO functions, voltage window `0xffff00`, vendor `0x02d0`, device `0xa9a6` (decimal 43430). Identification works at 1 bit and 400 kHz; the defaults are 4 bits and 25 MHz.
- The device ID is not one of the two expected for a CYW43455 (`0x4345`, `0xa9bf`). Public SDIO ID tables list `0xa9a6` for the CYW43430 family. Reading the chip ID register through the backplane settles it: `0x15264345`, chip `0x4345` (CYW43455) rev 6. This board's CYW43455 reports card ID `0xa9a6`; the module's chip table maps `0xa9a6` to the CYW43455, and the chip ID register is the deciding value.

Core layout, from the enumeration ROM (EROM, 88 words; `tests/fixtures/cyw43455-erom.inc`):

- Cores: chip common `0x800` rev 51, 802.11 `0x812` rev 54, ARM Cortex-R4 `0x83e` rev 9, PCIe2 `0x83c` rev 14, SDIO device `0x829` rev 21 (registers at `0x18000000` + `0x1000` per core, wrappers at `0x18100000` + `0x1000`), plus two ARM interconnect parts (designer `0x43b`, parts `0x135` and `0x240`). That is five Broadcom cores, as the chip ID register says.
- The EROM ends at the exact word `0x0000000f`. The word `0x7fffffff` has low bits that look like the end marker, but it is the high word of a 64-bit size (the word before it, `0xe3000008`, has the 64-bit flag).
- The Cortex-R4 reads I/O control `0x21` (clock and halt bit) and reset `0` before the halt, so the boot ROM leaves it halted.
- RAM: 8 banks, 800 KB, base `0x198000`.

Firmware facts, from the load of the files on the Pi 4:

- The board name is `raspberrypi,4-model-b`. The firmware is 616233 bytes, the regulatory data 2676 bytes, the NVRAM 2074 bytes packed to 81 entries in 1748 bytes. Code and NVRAM fit the 800 KB of RAM.
- The card takes a byte-mode CMD53 of at most the function block size, 64 bytes on function 1 (512 bytes fails with error 5; [findings.md](findings.md), section 5).
- After the CPU is released the last word of RAM changes from the NVRAM trailer to an address inside RAM (`0x203700` once): that shows the firmware running.

Firmware 7.45.286 (`ver`: `wl0: Oct 28 2024 23:27:00 version 7.45.286 (be70ab3 CY) FWID 01-95efe7fa`; regulatory data `clmver`: `API: 12.2; Data: RPi.4; Compiler: 1.29.4; ClmImport: 1.39.1; Customization: v2 21/11/15; Creation: 2021-11-15 01:32:40`):

- It answers a set with command 0 instead of the command number, so answers are matched on the request ID alone. An unknown variable name returns status -23 (unsupported).
- `cur_etheraddr` returns an address with the board vendor's prefix, next to the address of `genet0` on the same board, not the fixed `macaddr` of the NVRAM file.
- It has no supplicant: `sup_wpa` and `bsscfg:sup_wpa` return -23, while `wpa_auth` and `wsec` read back as set. WPA2 needs the 4-way handshake on the host.
- Control frames of 512 bytes go out in one CMD53 each; the regulatory blob loads in 6 chunks of at most 464 bytes.
- Escan results are event 69. An event frame has the BSS length at result length − 12, the information elements at 128, the control channel at 88 and the RSSI at 78; the low byte of the chanspec is the centre channel (42 for an 80 MHz channel whose control channel is 36). `GET_VALID_CHANNELS` takes the capacity of the channel list from the first word of the buffer (64 gives 11 channels at 2.4 GHz and 25 at 5 GHz for US).
- Data frames carry 0 in the BCDC version bits; events and control answers carry 2.
- A read of function 2 that ends inside a 32-bit word returns wrong last bytes, so reads cover whole words (the key data of message 3 of the handshake came back with wrong last 2 bytes).
- An unassociated chip drops unicast data frames: the flow control mask stays 0 and the credit window never closes under a flood.

Behaviour that shaped the association code:

- net80211 (15.0 sources) does not load `wlan_ccmp` on demand, so the module depends on `wlan_ccmp` and `wlan_tkip`.
- The firmware can set the flow control mask to `0xff` a little after the pairwise key and hold the data path until the station leaves. Reading `assoc_info` and the association elements after the association (the quirk reported for 7.45.x, section 7 of [net80211-design.md](net80211-design.md)) is the default, as in `brcmfmac`; runs with `hw.cywfm.assoc_info=0` did not stall either, so what triggers the stall is not settled.
- Message 1 of the 4-way handshake can arrive before the vap is in `RUN`. The driver keeps it and passes it up on entering `RUN`; without that the access point ended the association some seconds later.
- Authentication and association timeouts are frames the firmware sent and the access point did not answer (status 2 after 775-804 ms for authentication, 375-409 ms for association). They are outside the driver, and `join_down` makes no difference to them, so it keeps its default of 1.
- net80211 reports nothing to userland when a station goes from `AUTH` back to `SCAN` (only leaving `RUN` sends a disassociation), so `wpa_supplicant` waited for its own association timeout. The driver sends the disassociation itself.
- The firmware takes the country at load. `ifconfig wlan0 create` sets the regulatory domain back unless the driver keeps the firmware's value; with the country task the firmware's channel list becomes net80211's table (DE: 13 channels at 2.4 GHz and 19 at 5 GHz; US: 11 and 25). The firmware's list carries no power limit, so `txpower` is 0 without a regdomain.
- `qtxpower` returns the firmware's own cap (31.5 dBm on channel 11 with country GB), not the regulatory limit, which the firmware applies on top from its tables; the driver uses it only for the channel's `ic_maxpower`. With `ifconfig wlan0 country GB`, net80211 reports the smaller of the `regdomain.xml` limit for ETSI at 2.4 GHz (30 dBm) and the firmware's cap.
- `ifconfig(8)` builds the channel table from `ic_getradiocaps` cut down by `regdomain.xml`.
- `ifconfig wlan0 up` puts the vap into `SCAN` at once and net80211 starts its own scan, so a separate `ifconfig wlan0 scan` right after gets "active scan already in progress" and prints the cache before the first firmware scan (about 2.5 s) has ended. Run `ifconfig wlan0 up scan` and scan again a few seconds later.

### Finding 4: a write to the SD card in flight while the Arasan controller is used can stop the machine

Symptom: user processes stop, the kernel answers ping for 9 to 10 s, then the machine goes down and reboots (the root file system is unclean afterwards). It is not a power loss: `PM_RSTS` (read by the module as `hw.cywfm.reset_status`) reads `0x1000` after a real power-on and `0` after such a reset. The kernel has no debugger backend (`debug.kdb.available` is empty) and no dump device; a panic would print its message, wait `kern.panic_reboot_wait_time` seconds and reboot. No hardware watchdog is armed (`hw.watchdog.wd_last_msecs` is 0).

Reproducer: a writer on the SD card that appends a line to a file and calls `fsync(1)` in a loop (about 70 synchronous writes a second), while the module is loaded and unloaded in a loop. `tools/irqfix-test.sh` and `tools/reload-test.sh` do this; with the module's status filter off, `hw.cywfm.manage_pins=0` is enough (no pins, no `WL_ON`: CMD5 times out and the load ends at `powered`). Without a writer on the card the same loops run clean. `WL_ON` switching and the pin switching on their own do not lose writes (30 cycles each by hand, module not loaded).

State at the moment of the loss (dump taken 1 s after the writer stopped, and again 1 s later, the same both times):

- EMMC2 (`sdhci_bcm1`, the SD card) in the middle of a multi-block write: transfer mode `0x26` (write, multi-block, block count, auto CMD12), 43 blocks left, present state `0x1fff0506` (data line busy, write transfer active, buffer ready for data), interrupt status `0`, data interrupts enabled in the signal mask (`0x01ff003b`), so the platform DMA was not running. The controller waits for data and nothing is pending that would make the driver send it.
- No interrupt at all on `gic0,s126` (both controllers) or on `bcm_dma0` during that second.
- `fsync` asleep in `bufobj_wwait`, the `mmcsd0` thread in `mmcreq`, `syslogd` in `getbuf`.

How that state comes about, read in the source (`sdhci.c` and `bcm2835_sdhci.c` are identical in 15.0 and 15.1, [findings.md](findings.md)):

- `vmstat -i` lists `gic0,s126` as `++`: the Arasan (`sdhci_bcm0`) and EMMC2 (`sdhci_bcm1`) handlers share one interrupt line, and an interrupt of either runs both handlers.
- During a DMA transfer `bcm2835_sdhci.c` masks the data interrupts (buffer ready, data end) in the signal enable register only; the status bits keep latching (`bcm_sdhci_start_dma_seg`).
- `sdhci_generic_intr()` (`dev/sdhci/sdhci.c`) reads the whole status register, without masking it with the signal enable, clears the data bits it finds and passes them to `sdhci_data_irq()`, which starts another platform transfer. The checks that would catch this (`KASSERT`s in `bcm_sdhci_will_handle_transfer` and `bcm_sdhci_dmacb`, "data pending interrupt pushed through SDHCI framework") exist only with `INVARIANTS`, which GENERIC does not have (`kern.conftxt`).
- So when the Arasan raises an interrupt while EMMC2 has a DMA write in flight, the EMMC2 handler takes the buffer-ready event that the DMA completion handler was going to look for. The request then waits until the 10 s timeout of the controller driver (`hw.sdhci.timeout`); the failed write of file system metadata takes the machine down. Every command the module sends ends in an Arasan interrupt, and a CMD5 that times out is followed by a second one (`Got command interrupt 0x00030000, but there is no active command`). Only loads that meet a card write in its DMA phase fail.

This is a kernel defect, not one of the module: any use of the Arasan controller next to an SD card write can trigger it, the stock `mmc0` probing a card too (read in source and consistent with the dump; the event itself was not observed directly). FreeBSD `main` has the same code as 15.0. Mitigations:

- **Card guard** (`driver/cywfm_guard.c`, tunable `hw.cywfm.card_guard`, default 0, used only when the status filter is not installed): acquires the host of every other `sdhci_bcm` controller for the whole bring-up and the whole unload, so the SD card driver has no transfer in flight while the Arasan is used, and waits 20 ms for late interrupts before giving it back. Card I/O waits during that time (about 0.5 s for a load to `identified`). It does not scale to a running Wi-Fi driver, which sends commands all the time.
- **Status filter in the module** (`driver/cywfm_irqfix.c`, tunable `hw.cywfm.irq_fix`): the method tables of drivers are const, so the module points the `sdhci_bcm` class at a writable copy of its table with a wrapped `sdhci_read_4`, and the ops cache slot of that method at the copy. The wrapper hides the data transfer bits (buffer ready, data end) of the interrupt status while the controller's signal mask has them all masked. Unload points the class and every cache slot back to the original table; the copy is not freed. `hw.cywfm.irq_hidden` counts the reads in which bits were hidden. With the filter and no guard, loads with the synchronous writer lost no write, and `irq_hidden` rose in a fraction of the cycles: the event happens and is filtered.
- **Kernel patch** [patches/bcm2835_sdhci-shared-irq.diff](../patches/bcm2835_sdhci-shared-irq.diff): `bcm_sdhci_read_4()` hides the same bits while `slot->intmask` has all of them masked, which is the state `bcm_sdhci_start_dma_seg()` sets for its DMA; `bcm_sdhci_dma_intr()` reads the register with `RD4()` directly. Error and command bits and `0xffffffff` pass through. It applies to 15.0 and to `main` and compiles with `-Werror`; not run. Draft bug report: [freebsd-bug-shared-irq.md](freebsd-bug-shared-irq.md).
- The loader tunable `hw.bcm2835.sdhci.pio_mode=1` turns the platform DMA off for both controllers and would remove this path; not tried, it needs a change of the boot configuration.

### Finding 5: the firmware reports under-voltage on this machine, and it is not the cause of the stop

`tools/throttled.c` (one read-only firmware request, tag `0x00030046`) read `0x50000` a few minutes after a boot with the module never loaded: bit 16 says the firmware has seen the supply voltage below its threshold since boot, bit 18 that it throttled the CPU since boot. Bit 0 (under-voltage at this moment) was clear in 20 samples, idle and under CPU load. The flag is sticky and set at every boot on that supply, so reading it before and after a load cannot show a new dip. On a different power supply it read `0`.

The stop of Finding 4 happened on both supplies, with no under-voltage reported at any point, so the supply is not its cause. The machine's supply may still sag on its own; a short dip does not have to reset the SoC to disturb the SD card.

Facts that remain from the search for the cause:

- Switching `WL_ON` changes the level of a line on the 3.3 V rail the SD card uses, and its mode is changed through the firmware expander, which also carries `SD_PWR_ON` and `VDD_SD_IO_SEL`. `SD_PWR_ON` is configured as an input on this system and the regulator `vcc-sd` has an enable count of 0, so the card's supply switch is held only by the default level of that line.
- A firmware property request waits up to 10 s for the answer (`bcm2835_mbox.c`, `mtx_sleep(..., 10*hz)`); `kldunload` did not wait on anything during the stop, so the mailbox is not the cause.
- Building the module with `make -j4` on the machine once killed two of four compiler processes with exit code 132 (illegal instruction); the same build with one job passed. A CPU that executes a valid instruction wrongly under full load fits the under-voltage flag, but one event proves nothing: **unverified**. Builds on the machine use one job.
