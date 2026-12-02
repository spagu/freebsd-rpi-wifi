# GENERIC or MMCCAM: the two kernels and what each gives the driver

FreeBSD has two MMC stacks, and a kernel contains one of them: the classic stack (`device mmc`, in GENERIC) or the CAM-based one (`options MMCCAM`, in `GENERIC-MMCCAM`). Only the second has an SDIO bus. They cannot be in one kernel ([findings.md](findings.md), section 1), so the choice between them is a choice of kernel, made before the module is built.

`cywfm` runs on GENERIC. A second bus layer for MMCCAM kernels is in the sources (`driver/cywfm_sdiob.c`, chosen at build time with `CYWFM_BUS`). It was compiled and run on the Raspberry Pi 5 under a `GENERIC-MMCCAM` kernel built on the board: attach, card identification and the chip ID work; the full bring-up has not completed on that route ([pi5.md](pi5.md)). Both boots that went past the chip ID (one with all stages, one with `chipid` then `cores`) stopped the board without a trace on the test host; the stage and the operation are not known.

Each row says where the statement comes from: **measured** on the Pi 4 Model B with this module (GENERIC column) or on the Pi 5 (MMCCAM column, marked "Pi 5"), **sources** (read in `releng/15.0`, not run; the bus files involved are identical in 15.1, [findings.md](findings.md)), or **not tried**.

## Side by side

| | GENERIC (classic stack) | MMCCAM kernel |
| --- | --- | --- |
| Kernel | the one a release installs | rebuilt from `sys/arm64/conf/GENERIC-MMCCAM`, and again after each kernel update; on the Pi 5 from the release's `src.txz` with `config` and `make -j2`, 42 min, installed beside GENERIC as `/boot/kernel.mmccam` (measured, Pi 5) |
| SDIO layer | none in the kernel; the module carries its own and sends commands through the controller driver's bridge interface (measured) | the kernel's `sdiob`: one device per function, CMD52/CMD53 helpers (sources); on the Pi 5 `sdiob0` on `sdhci_acpi1` with four function devices (measured, Pi 5) |
| `cywfm` | works: scan, WPA2-PSK, DHCP, traffic (measured) | compiles unchanged; attach, stages `identified` and `chipid`, unload (measured, Pi 5); the boot that ran all stages did not come back, nor did a boot to `chipid` and then `cores` (measured, Pi 5, cause not known) |
| Boot configuration | unchanged `config.txt`; the module switches the pins and the chip's power line itself (measured) | the Wi-Fi slot has to be routed and powered before the bus scan; the stock controller driver does not release the chip's reset line (sources) |
| SD card | `mmcsd0`, as installed | becomes `sdda0`; `mmcsd.ko` must not be loaded (sources). On the Pi 5 `/dev/mmcsd0*` exist beside `sdda0*`, and root, EFI partition and swap mount by label unchanged (measured, Pi 5) |
| Card ID of this board | read by the module, chip told by its ID register (measured) | `0xa9a6` is not in `sdiodevs`; a driver has to match it itself (sources). The Pi 5's chip reports `0x4345`; the module matches by its own chip table on both boards (measured, Pi 5) |
| Bus width and clock | 4 bits, 25 MHz, set by the module (measured); high speed behind `hw.cywfm.bus_hs`, run on the Zero 2 W, the Pi 4 and the Pi 5 (50 MHz on the Pi 5, [bus-high-speed.md](bus-high-speed.md)) | an SDIO-only card is left at 1 bit and 400 kHz (measured, Pi 5, read through CAM transfer settings); the module can raise both through CAM with `hw.cywfm.sdiob_bus=1` (not tried) |
| High-speed mode | off: the controller driver never sets the bit (sources) | the same controller driver (sources) |
| Block size of a transfer | always `min(len, 512)`; the block size of a request is ignored, so the module moves memory in 64-byte commands (measured) | the block size of a request is honoured (sources) |
| Card interrupts | none from the kernel; without the card interrupt the module polls every 10 ms (measured). The module can take the in-band interrupt itself through its status filter, `hw.cywfm.card_intr`, whose default `-1` takes the board profile: on for the Pi 4 Model B (compiled, not yet run on this module), off for every other board ([card-interrupt.md](card-interrupt.md), [board-defaults.md](board-defaults.md); the interrupt itself ran on the Pi 4 and the Zero 2 W on older modules) | none either: `sys/dev/sdio` has no interrupt interface (sources); `card_intr` is not offered on this route |
| Calls from interrupt context | the module decides | no: every `sdiob` call sleeps in CAM (sources) |
| Where the bring-up runs | inside `kldload` (measured) | in a start thread of the module; the attach returns at once, also on `kldload`, and `hw.cywfm.start` reports the thread (compiled, not run) |
| Shared interrupt with the SD card ([hardware.md](hardware.md), Finding 4) | lost SD card writes without the module's status filter `hw.cywfm.irq_fix` (measured) | the fault is in the controller driver, which both kernels use; not tried |
| Who owns pins, power, identification | the module, by reaching into a bus that `mmc.c` also owns (measured, no interference seen) | the kernel |

Figure measured on GENERIC: firmware of 616 KB written in 0.27 s ([driver-plan.md](driver-plan.md)). Nothing has been measured on an MMCCAM kernel on the Pi 4; on the Pi 5 the MMCCAM route has not reached the firmware yet, so there are no figures to set beside these.

## GENERIC

For:

- No kernel build. `kldload` on a fresh installation, and a system update does not take the Wi-Fi away until a kernel is rebuilt.
- Nothing else on the machine changes: the SD card keeps its name, the boot configuration stays as shipped.
- Every figure above was measured here; this is the route the test runs cover.

Against:

- The module does work that belongs to the kernel (its own SDIO layer, pins, power, a filter inside another driver's register access). That code depends on details of `sdhci_bcm` and can break with a release that changes them.
- Polling instead of an interrupt: latency of up to one poll interval, and a thread that wakes 100 times a second.
- 64-byte commands for memory access and no block size other than 512.
- Not a form in which the driver could enter FreeBSD's source tree (a judgement, not an answer from the project; the question is part of [the letter](freebsd-wireless-letter.md)).

## MMCCAM

For:

- The kernel's own SDIO bus: function devices, probing, command helpers. The module would carry less code and none that reaches into another driver.
- Block sizes are honoured, so block-mode transfers at the function's block size are possible.
- It is the stack on which the kernel's SDIO code lives, so later work on SDIO in FreeBSD would arrive there.

Against:

- A rebuilt kernel, kept up by the user from then on.
- The SD card changes its device name; a system that mounts by device name does not boot unchanged.
- As read from the sources, it gives an SDIO card less than the module takes for itself on GENERIC: 1 bit and about 400 kHz against 4 bits and 25 MHz, and no card interrupt either. Unless the kernel is patched, or a driver raises width and clock itself, the bus is slower. Another project for this chip lists four kernel patches for this route on the same board (power sequencing, bus width and clock, an interrupt masking fault; `narqo/freebsd-brcmfmac`, `RPI4-HOWTO.md`, not checked by us).
- On this route the module has reached the chip ID on the Pi 5 and no further; two boots that went past it (the full bring-up, and `chipid` then `cores`) did not come back.

## How to tell which kernel is running

`sysctl kern.conftxt | grep -i mmccam` (a kernel built with `INCLUDE_CONFIG_FILE`, as GENERIC is), or the SD card: `sdda0` exists only under MMCCAM. `/dev/mmcsd0` alone does not tell, since an MMCCAM kernel creates it beside `sdda0` (seen on the Pi 5).
