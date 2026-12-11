<h1 align="center">freebsd-rpi-wifi</h1>

<p align="center"><b>cywfm</b>: FullMAC driver for the on-board Wi-Fi (Broadcom/Cypress chip on SDIO) of the Raspberry Pi under FreeBSD.</p>

<p align="center">
  <img alt="FreeBSD 15.1 arm64" src="https://img.shields.io/badge/FreeBSD-15.1%20arm64-AB2B28?style=flat-square&labelColor=1f2328&logo=freebsd&logoColor=white">
  <img alt="Raspberry Pi 4 Model B, 5 Model B and Zero 2 W" src="https://img.shields.io/badge/Raspberry%20Pi-4%20B%20%C2%B7%205%20B%20%C2%B7%20Zero%202%20W-C51A4A?style=flat-square&labelColor=1f2328&logo=raspberrypi&logoColor=white">
  <img alt="Wi-Fi: WPA2-PSK" src="https://img.shields.io/badge/Wi--Fi-WPA2--PSK-0A7EA4?style=flat-square&labelColor=1f2328">
  <img alt="Version 0.22.20-t97" src="https://img.shields.io/badge/version-0.22.20--t97-3D7EBB?style=flat-square&labelColor=1f2328">
  <img alt="Host test coverage 100%" src="https://img.shields.io/badge/host%20tests-100%25%20coverage-2DA44E?style=flat-square&labelColor=1f2328">
  <img alt="Licence BSD-2-Clause" src="https://img.shields.io/badge/licence-BSD--2--Clause-6E7781?style=flat-square&labelColor=1f2328">
</p>

<p align="center">
  <img alt="Four-panel comic: a red daemon tests a Pi 4, a Pi 5 and a Pi Zero 2 W over UART, chases an interrupt conflict and a kernel panic, and ends with wlan0 associated on all three boards" src="docs/images/three-boards-comic.jpg" width="820">
</p>

<p align="center"><sub>AI-assisted driver, tested on real devices, with human checks and verification.</sub></p>

FreeBSD ships no driver for the Wi-Fi chip on Raspberry Pi boards. `cywfm` is one: a kernel module for the GENERIC kernel that gives you a `wlan0` for `ifconfig(8)`, `wpa_supplicant(8)` and `rc.conf(5)`. A board with no Ethernet cable joins your network at boot, and you log in over ssh.

## Boards

| Board | Chip | Bands | Status |
| --- | --- | --- | --- |
| Pi 4 Model B Rev 1.4 | CYW43455 | 2.4 + 5 GHz | ✓ **works**: [test matrix](docs/test-matrix.md) |
| Pi Zero 2 W Rev 1.0 | 43430 family | 2.4 GHz | ✓ **works**: [test matrix](docs/test-matrix.md) |
| Pi 3 Model B Rev 1.2 | 43430 family | 2.4 GHz | ✓ **works**: [test matrix](docs/test-matrix.md) |
| Pi 4 Model B, other revisions | CYW43455 | 2.4 + 5 GHz | ◌ expected to work, [report wanted](#test-your-board) |
| Compute Module 4 (wireless) | CYW43455 or CYW43456 | 2.4 + 5 GHz | ◌ expected to work, [report wanted](#test-your-board) |
| Pi 400 | CYW43456 | 2.4 + 5 GHz | ◌ expected to work, [report wanted](#test-your-board) |
| Pi 3 Model B+, 3 Model A+ | CYW43455 | 2.4 + 5 GHz | ◌ expected to work, [report wanted](#test-your-board) |
| Pi Zero 2 W, other revisions | 43436 or 43430 | 2.4 GHz | ◌ expected to work, [report wanted](#test-your-board) |
| Pi 5 Model B | CYW43455 | 2.4 + 5 GHz | ✓ **works**: [Pi 5 notes](docs/pi5.md) |
| Compute Module 5, Pi 500 | CYW43455 | 2.4 + 5 GHz | ◌ expected to work, [report wanted](#test-your-board) |

Every board runs the stock GENERIC kernel; the Pi 5 starts through UEFI firmware. ✓ ran here. ◌ has the same chip as a tested board and nobody has reported a run yet. Per board: [docs/boards.md](docs/boards.md).

## FreeBSD versions

The driver is built and tested on FreeBSD 15.1-RELEASE, on all three boards. It was also tested on 15.0 earlier. Other releases are untested.

The module in [release/](release/README.md) is built on 15.1. On another release, build it on the board against that release's kernel sources ([why](release/README.md#which-kernels-a-module-loads-on)). Every feature against every board: [docs/test-matrix.md](docs/test-matrix.md).

## Install

> ⚠ **Pi 4:** load it only on a machine you can reach physically. The Wi-Fi and SD card controllers share an interrupt line that the stock kernel mishandles; the module works around it ([docs/hardware.md](docs/hardware.md), Findings 4 and 5).

### On a fresh SD card

No compiler and no network on the board. Write the stock FreeBSD `RPI` image, then run one script on the same computer:

```
tools/prepare-card.sh -b zero2w -m /mnt/fat -r /mnt/root -s "network name" -c GB   # FreeBSD
tools/prepare-card.sh -b pi4 -m /media/$USER/EFI -s "network name" -c GB           # Linux
powershell -ExecutionPolicy Bypass -File tools\prepare-card.ps1 -Board pi4 -Drive E: -Ssid "network name" -Country GB
```

From FreeBSD the board joins the network on first boot. From Linux and Windows, log in once and run `sh /boot/efi/cywfm/install.sh`.

Guide, and the serial console for a board with no network yet: [docs/install-card.md](docs/install-card.md). Release archives: [GitHub releases](https://github.com/spagu/freebsd-rpi-wifi/releases).

### On a running board

Needs kernel sources in `/usr/src/sys`.

```
make install-firmware   # Pi Zero 2 W: tools/fetch-firmware.sh -i -c 43436s; Pi 3 Model B: -c 43430
make module
make load
ifconfig wlan0 create wlandev cywfm0
wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf
dhclient wlan0
```

Zero 2 W: first remove `dtoverlay=mmc` from `config.txt` and reboot. [Why](docs/boards.md#raspberry-pi-zero-2-w).

### At boot

Copy `cywfm.ko` to `/boot/modules` and run `kldxref /boot/modules` (`make install` does both). Load the module from `kld_list`, not from `loader.conf`. Then in `/etc/rc.conf`:

```
kld_list="cywfm"
wlans_cywfm0="wlan0"
create_args_wlan0="country XX"
ifconfig_wlan0="WPA DHCP"
```

Your network goes into `/etc/wpa_supplicant.conf`, mode 0600.

## Features

Each item has run on a tested board.

- **Loadable module** for the stock GENERIC kernel, with no kernel rebuild or patch.
- **A normal `wlan0`:** a net80211 interface for `ifconfig(8)`, `wpa_supplicant(8)`, `dhclient(8)` and `rc.conf(5)`.
- **Station mode** at 2.4 GHz on every tested board and at 5 GHz on the Pi 4.
- **WPA2-PSK** and open networks.
- **Access point mode** with `hostapd(8)` ([test plan](docs/hostap-test-plan.md)).
- **Start at boot** from `rc.conf(5)`.
- **Reassociation** after the access point restarts.
- **Safe interface teardown:** `ifconfig wlan0 destroy` waits for ioctls in progress ([design](docs/vap-teardown-and-scan-design.md)).
- **No scans during a join:** the module cancels net80211's scan when a join starts ([design](docs/vap-teardown-and-scan-design.md)).
- **Regulatory country:** the firmware's own by default, or `country XX` when the interface is created.
- **Reloads without a restart:** `kldunload` and `kldload` on a running board.
- **SD card preparation** from FreeBSD, Linux or Windows ([guide](docs/install-card.md)).
- **Firmware files** and their licences in the repository ([firmware/README.md](firmware/README.md)).
- **Pi 4 SD card interrupt workaround,** on by default (`hw.cywfm.irq_fix`).
- **Diagnostics:** counters, tunables and firmware probes under `sysctl hw.cywfm` ([docs/sysctl.md](docs/sysctl.md)).
- **Signal survey** of the Wi-Fi channels with `tools/rf-survey.sh`, per channel from scans or from a monitor interface; run on the Pi 3 Model B ([docs/development.md](docs/development.md)).
- **Scripts for a board not yet reported:** a board report and a self-test ([Test your board](#test-your-board)).
- **Host tests** for the code that needs no kernel.

## Troubleshooting

```
sysctl hw.cywfm.stage      # "net80211" when the module is up
dmesg | grep cywfm:
ifconfig wlan0
sysctl hw.cywfm
```

Tunables and counters: [docs/sysctl.md](docs/sysctl.md).

## Test your board

Three boards are tested. Yours can be the next row. A failed run is as useful as a good one.

```
sh tools/board-report.sh -d dump.txt > report.md    # reads the board's description, changes nothing
sh tools/self-test.sh -m driver/cywfm.ko > test.md  # load, scan, pings, counters
```

Run the second only when the first reports a profile, and only on a machine you can reach physically. Then open an issue with the "Board report" template and paste both files; they hold no network name, passphrase, MAC or IP address. More: [docs/boards.md](docs/boards.md#reporting-a-run-on-another-board).

## Optional features

Each is switched on with a loader tunable and leaves the module as it is when off, except where a row says it is on by default. Which of them has run on which board is in the [test matrix](docs/test-matrix.md).

| Feature | Tunable | What it does |
| --- | --- | --- |
| High-speed bus | `hw.cywfm.bus_hs` | runs the SDIO bus above 25 MHz and falls back when the check fails ([doc](docs/bus-high-speed.md)) |
| Block-mode transfers | `hw.cywfm.f2_block` | sends a frame as one block-mode command instead of several ([doc](docs/glom.md)) |
| Card interrupt | `hw.cywfm.card_intr` | lets the chip's interrupt wake the poll thread; on by default on the Pi 4 Model B, `0` switches it off ([doc](docs/board-defaults.md)) |
| Aggregated receive | `hw.cywfm.glom_rx` | takes several frames from the chip in one transfer ([doc](docs/glom.md)) |
| Bus sleep | `hw.cywfm.bus_sleep` | lets the chip sleep when the bus is idle, on chips that can ([doc](docs/bus-sleep.md)) |
| Firmware offloads | `hw.cywfm.arp_offload`, `nd_offload`, `pkt_filter`, `keepalive_ms` | the firmware answers ARP and neighbour discovery, filters received frames and sends keep-alives ([doc](docs/fw-offloads.md)) |
| Power save | `hw.cywfm.pm` | 802.11 power save in the firmware ([doc](docs/sysctl.md)) |
| 802.11w | `hw.cywfm.mfp` | protected management frames ([doc](docs/net80211-design.md)) |
| WPA3-SAE, driver side | `hw.cywfm.sae` | passes the SAE exchange between the firmware and a `wpa_supplicant` with external SAE (Pi 4 and Pi 5 chips); FreeBSD 15.1 has no such `wpa_supplicant` yet, so WPA3 joins do not work ([doc](docs/wpa3-sae.md)) |
| Hidden SSID without a restart | `hw.cywfm.ap_hide_live` | access point: `ifconfig wlan0 hidessid` on a running network takes effect without restarting it ([doc](docs/sysctl.md)) |
| Monitor interface | `hw.cywfm.monitor` | `wlanmode monitor` with radiotap headers for `tcpdump(1)`; run on the Zero 2 W and the Pi 4 ([doc](docs/monitor-mode.md)) |
| Access point start retry | `hw.cywfm.ap_up_retry` | starts again an interface-up that net80211 dropped; on by default, 0 switches it off; run on the Pi 4 and the Zero 2 W ([doc](docs/hostap-net80211.md)) |
| Station rejoin | `hw.cywfm.join_ie_rejoin` | leaves and joins again once when the first WPA2 request carried another element than `wpa_supplicant` gave; on by default, `0` switches it off ([doc](docs/net80211-design.md)) |
| Probe burst before the first join | `hw.cywfm.join_seq_burst` | sends 1 to 16 probe requests on the join's channel before the first join after a load; off by default ([doc](docs/sysctl.md)) |
| Pi 5 chip power cycle | `hw.cywfm.pi5_wl_on` | switches the chip's power line at load so that it starts cold, through a gpio(4) controller that names the line or the module's own mapping ([doc](docs/pi5.md)) |
| Error recovery | `hw.cywfm.recover` | restarts the chip by itself after a fatal fault; 0, the default, takes the interface down with one log line ([doc](docs/error-recovery.md), [tunable](docs/sysctl.md)) |

## Limits

Known limits, untested features and what is not implemented: [docs/limits.md](docs/limits.md).

## Documentation

- Manual page: [man/cywfm.4](man/cywfm.4).
- Installation: [docs/install-card.md](docs/install-card.md).
- Boards and runs: [docs/boards.md](docs/boards.md), [docs/hardware.md](docs/hardware.md), [docs/test-matrix.md](docs/test-matrix.md), [docs/pi5.md](docs/pi5.md).
- Tunables and counters: [docs/sysctl.md](docs/sysctl.md).
- Design: [docs/background.md](docs/background.md), [docs/net80211-design.md](docs/net80211-design.md), [docs/kernel-stacks.md](docs/kernel-stacks.md), [docs/error-recovery.md](docs/error-recovery.md), [docs/vap-teardown-and-scan-design.md](docs/vap-teardown-and-scan-design.md), [docs/teardown-and-scan-findings.md](docs/teardown-and-scan-findings.md).
- Access point mode: [docs/hostap-net80211.md](docs/hostap-net80211.md), [docs/hostap-firmware.md](docs/hostap-firmware.md), [docs/hostap-test-plan.md](docs/hostap-test-plan.md), [docs/multi-vap.md](docs/multi-vap.md).
- Bus and power: [docs/board-defaults.md](docs/board-defaults.md), [docs/bus-high-speed.md](docs/bus-high-speed.md), [docs/glom.md](docs/glom.md), [docs/card-interrupt.md](docs/card-interrupt.md), [docs/bus-sleep.md](docs/bus-sleep.md), [docs/fw-offloads.md](docs/fw-offloads.md).
- Limits: [docs/limits.md](docs/limits.md).
- What cannot be offered and why: [docs/p2p.md](docs/p2p.md), [docs/monitor-mode.md](docs/monitor-mode.md), [docs/bt-coex.md](docs/bt-coex.md).
- Reports drafted for FreeBSD: the `docs/freebsd-*.md` files.
- Development: [docs/development.md](docs/development.md), [firmware/README.md](firmware/README.md), [CHANGELOG.md](CHANGELOG.md).

## Install from the freebsd-rpi package repository

The modules of this repository are also built as the package `freebsd-rpi-wifi-kmod` in the signed pkg repository of [freebsd-rpi](https://github.com/spagu/freebsd-rpi), for `FreeBSD:15:aarch64` (`kmods_<minor>` per FreeBSD minor release). On a freebsd-rpi image the repository is already configured; update the drivers, and only them, with:

```sh
freebsd-rpi-update -n    # dry run
freebsd-rpi-update       # upgrade, kldxref, names loaded modules that need a reload
```

On another system, copy `freebsd-rpi.conf` and the public key from the freebsd-rpi repository (`files/pkg/`, `files/keys/`; see docs/BUILD.md there), then `pkg install freebsd-rpi-wifi-kmod`. The package kernel must match the release the modules were built for.

## Licence

BSD-2-Clause, see [LICENSE](LICENSE).

The chip's firmware in [firmware/](firmware/README.md) is the vendors' binary under their own licences, kept in that directory.
