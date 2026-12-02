# Background

Why this driver exists, which kernel route it takes, and what has been run on which board. The short version for users is the [README](../README.md).

## Why

FreeBSD 15.1-RELEASE ships no driver for the Wi-Fi chip on Raspberry Pi boards: the Raspberry Pi 4 exposes only its Ethernet port (`genet0`) and nothing attaches to the chip. 15.2 has none either (read in source). A stock 15.0 board showed the same.

- The stock boot configuration disables the Wi-Fi SDIO node (`dtoverlay=mmc`). The module switches the controller pins and the chip's power line itself.
- GENERIC uses the classic MMC stack. FreeBSD's SDIO bus exists only under `options MMCCAM`, which needs a rebuilt kernel ([docs/findings.md](findings.md)).
- Without MMCCAM the stock controller driver uses blocks of at most 512 bytes and stays at 25 MHz ([docs/findings.md](findings.md), section 5).
- The chip is FullMAC and needs firmware files loaded by the host (three on the Pi 4, two on the Pi Zero 2 W).
- Chosen route: a native driver as a loadable module on GENERIC, with no kernel rebuild, no LinuxKPI and no Linux sources in the build. The module only uses the MMC bus on the Arasan controller at `0x7e300000`, and only when no card is attached to it. The SD card controller is never touched.

## Kernel

The module runs on the stock GENERIC kernel; that is the route of every tested board. The sources also hold a second bus layer for kernels built with `options MMCCAM`, which have an SDIO bus of their own: `make` in `driver/` picks the layer from the running kernel (`CYWFM_BUS=mmcbr` or `sdiob`), and `sysctl hw.cywfm.bus` names it. That layer was first compiled and run on the Raspberry Pi 5: it attaches and reads the chip ID, and the full bring-up has not completed on it yet ([docs/pi5.md](pi5.md)); the Pi 5 itself runs on the GENERIC route. What each stack gives the driver, measured or read from sources: [docs/kernel-stacks.md](kernel-stacks.md).

## Tested boards

The Pi 4 Model B Rev 1.4, the Pi Zero 2 W Rev 1.0 and the Pi 5 Model B run the module on the stock GENERIC kernel: scan, WPA2-PSK, DHCP, boot from `rc.conf` without Ethernet and reconnection after an access point restart. Board by board: [boards.md](boards.md) and [hardware.md](hardware.md). Feature by board and release: [test-matrix.md](test-matrix.md).

## Notes on the first minutes

The first `up scan` can come back empty. net80211 starts its own scan when the interface comes up, and the explicit one ends with it. A second `scan` a few seconds later shows the cache. The module loads `wlan_ccmp` and `wlan_tkip` itself, because net80211 does not load them on demand (read in the 15.0 sources).

On a Pi Zero 2 W the stock `config.txt` (`dtoverlay=mmc`) puts the SD card on the only controller that reaches the Wi-Fi chip, and the module refuses to load its hardware part. Remove that line from `config.txt` on the boot partition and reboot; the card then runs on the SDHOST controller, whose driver is in GENERIC ([docs/boards.md](boards.md#raspberry-pi-zero-2-w)). The chip there is 2.4 GHz only. On this board the SD card is then on another controller type with its own interrupt line, so the warning above does not describe it: with `hw.cywfm.irq_fix=0` a synchronous writer on the card lost no write (the filter stays on by default and hid nothing there).

## Versions

What each version added: [CHANGELOG.md](../CHANGELOG.md). The kernel-independent code (protocol helpers, board profiles, EROM, NVRAM, SDPCM, BCDC, events, scan results, data path, link codec) is tested on the host, partly against data captured from the chip.

## Plan

The driver grows by one runnable capability at a time. Reports to FreeBSD are a separate track; one comment has been posted, on FreeBSD PR 250552 ([docs/freebsd-bug-fib-stale-routes.md](freebsd-bug-fib-stale-routes.md)); nothing else has been submitted. The shared SDHCI interrupt has a reproducer that needs no Wi-Fi driver: on stock GENERIC it lost a write within a second in 5 of 5 runs, with the filter in 0 of 5 ([docs/freebsd-bug-shared-irq.md](freebsd-bug-shared-irq.md)).

Further reading: [docs/driver-plan.md](driver-plan.md) (layers, firmware files, design choices, other drivers for this chip), [docs/findings.md](findings.md) (what FreeBSD's sources establish), [docs/net80211-design.md](net80211-design.md) (how the chip attaches to net80211).

## Conventions

- Statements not checked on the machine or in sources are marked **verify** or **unverified** in the documents. The mark comes off only together with the evidence.
- Changes are recorded in [CHANGELOG.md](../CHANGELOG.md).
