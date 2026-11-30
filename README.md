<h1 align="center">freebsd-rpi-wifi</h1>

<p align="center"><b>cywfm</b>: on-board Wi-Fi for Raspberry Pi under FreeBSD.</p>

<p align="center">
  <img alt="FreeBSD 15.0 and 15.1 arm64" src="https://img.shields.io/badge/FreeBSD-15.0%20%C2%B7%2015.1%20arm64-AB2B28?style=flat-square&labelColor=1f2328&logo=freebsd&logoColor=white">
  <img alt="Raspberry Pi 4 Model B, 5 Model B and Zero 2 W" src="https://img.shields.io/badge/Raspberry%20Pi-4%20B%20%C2%B7%205%20B%20%C2%B7%20Zero%202%20W-C51A4A?style=flat-square&labelColor=1f2328&logo=raspberrypi&logoColor=white">
  <img alt="Wi-Fi: WPA2-PSK" src="https://img.shields.io/badge/Wi--Fi-WPA2--PSK-0A7EA4?style=flat-square&labelColor=1f2328">
  <img alt="Version 0.22.3-t79" src="https://img.shields.io/badge/version-0.22.3--t79-3D7EBB?style=flat-square&labelColor=1f2328">
  <img alt="Host test coverage 100%" src="https://img.shields.io/badge/host%20tests-100%25%20coverage-2DA44E?style=flat-square&labelColor=1f2328">
  <img alt="Licence BSD-2-Clause" src="https://img.shields.io/badge/licence-BSD--2--Clause-6E7781?style=flat-square&labelColor=1f2328">
</p>

FreeBSD ships no driver for the Wi-Fi chip on Raspberry Pi boards. `cywfm` is one: a kernel module for the GENERIC kernel that gives you a `wlan0` for `ifconfig(8)`, `wpa_supplicant(8)` and `rc.conf(5)`. A board with no Ethernet cable joins your network at boot, and you log in over ssh.

## Boards

| Board | Chip | Bands | Status |
| --- | --- | --- | --- |
| Pi 4 Model B Rev 1.4 | CYW43455 | 2.4 + 5 GHz | ✓ **works**: [test matrix](docs/test-matrix.md) |
| Pi Zero 2 W Rev 1.0 | 43430 family | 2.4 GHz | ✓ **works**: [test matrix](docs/test-matrix.md) |
| Pi 4 Model B, other revisions | CYW43455 | 2.4 + 5 GHz | · untested |
| Compute Module 4 (wireless) | CYW43455 or CYW43456 | 2.4 + 5 GHz | · untested |
| Pi 400 | CYW43456 | 2.4 + 5 GHz | · untested |
| Pi 3 Model B+, 3 Model A+ | CYW43455 | 2.4 + 5 GHz | · untested |
| Pi Zero 2 W, other revisions | 43436 or 43430 | 2.4 GHz | · untested |
| Pi 3 Model B | 43430 family | 2.4 GHz | · needs a board profile |
| Pi 5 Model B | CYW43455 | 2.4 + 5 GHz | ✓ **works**: [Pi 5 notes](docs/pi5.md) |
| Compute Module 5, Pi 500 | CYW43455 | 2.4 + 5 GHz | · untested |

Every board runs the stock GENERIC kernel; the Pi 5 starts through UEFI firmware. ✓ is a result from a run, the other rows come from public descriptions. Per board: [docs/boards.md](docs/boards.md).

## FreeBSD versions

| FreeBSD | Pi 4 Model B | Pi Zero 2 W | Pi 5 Model B |
| --- | --- | --- | --- |
| 15.0-RELEASE | ✓ tested | ✓ tested | ✓ tested |
| 15.1-RELEASE | ✓ tested | ✓ tested | · untested |
| 15.2 | · untested | · untested | · untested |
| 16-CURRENT | · untested | · untested | · untested |

The module in [release/](release/README.md) was built on 15.0. On other versions build it on the board. Every feature against every board and version: [docs/test-matrix.md](docs/test-matrix.md).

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

Guide, and the serial console for a board with no network yet: [docs/install-card.md](docs/install-card.md).

### On a running board

Needs kernel sources in `/usr/src/sys`.

```
make install-firmware   # Pi Zero 2 W: tools/fetch-firmware.sh -i -c 43436s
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
- **Station mode** at 2.4 GHz on every tested board and at 5 GHz on the Pi 4 and Pi 5.
- **WPA2-PSK** and open networks.
- **Access point mode** with `hostapd(8)` ([test plan](docs/hostap-test-plan.md)).
- **Start at boot** from `rc.conf(5)`.
- **Reassociation** after the access point restarts.
- **Regulatory country:** the firmware's own by default, or `country XX` when the interface is created.
- **Reloads without a restart:** `kldunload` and `kldload` on a running board.
- **SD card preparation** from FreeBSD, Linux or Windows ([guide](docs/install-card.md)).
- **Firmware files** and their licences in the repository ([firmware/README.md](firmware/README.md)).
- **Pi 4 SD card interrupt workaround,** on by default (`hw.cywfm.irq_fix`).
- **Diagnostics:** counters, tunables and firmware probes under `sysctl hw.cywfm` ([docs/sysctl.md](docs/sysctl.md)).
- **Scripts for untested boards:** a board report and a self-test ([Test your board](#test-your-board)).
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

Three boards and two releases are tested. Yours can be the next row. A failed run is as useful as a good one.

```
sh tools/board-report.sh -d dump.txt > report.md    # reads the board's description, changes nothing
sh tools/self-test.sh -m driver/cywfm.ko > test.md  # load, scan, pings, counters
```

Run the second only when the first reports a profile, and only on a machine you can reach physically. Then open an issue with the "Board report" template and paste both files; they hold no network name, passphrase, MAC or IP address. More: [docs/boards.md](docs/boards.md#reporting-a-run-on-another-board).

## Optional, off by default

Each is switched on with a loader tunable and leaves the module as it is when off. Which of them has run on which board is in the [test matrix](docs/test-matrix.md).

| Feature | Tunable | What it does |
| --- | --- | --- |
| High-speed bus | `hw.cywfm.bus_hs` | runs the SDIO bus above 25 MHz and falls back when the check fails ([doc](docs/bus-high-speed.md)) |
| Block-mode transfers | `hw.cywfm.f2_block` | sends a frame as one block-mode command instead of several ([doc](docs/glom.md)) |
| Card interrupt | `hw.cywfm.card_intr` | lets the chip's interrupt wake the poll thread; Pi 4 and Zero 2 W ([doc](docs/card-interrupt.md)) |
| Aggregated receive | `hw.cywfm.glom_rx` | takes several frames from the chip in one transfer ([doc](docs/glom.md)) |
| Bus sleep | `hw.cywfm.bus_sleep` | lets the chip sleep when the bus is idle, on chips that can ([doc](docs/bus-sleep.md)) |
| Firmware offloads | `hw.cywfm.arp_offload`, `nd_offload`, `pkt_filter`, `keepalive_ms` | the firmware answers ARP and neighbour discovery, filters received frames and sends keep-alives ([doc](docs/fw-offloads.md)) |
| Power save | `hw.cywfm.pm` | 802.11 power save in the firmware ([doc](docs/sysctl.md)) |
| 802.11w | `hw.cywfm.mfp` | protected management frames ([doc](docs/net80211-design.md)) |
| Hidden SSID without a restart | `hw.cywfm.ap_hide_live` | access point: `ifconfig wlan0 hidessid` on a running network takes effect without restarting it ([doc](docs/sysctl.md)) |
| Monitor interface | `hw.cywfm.monitor` | `wlanmode monitor` with radiotap headers for `tcpdump(1)`; run on the Zero 2 W, the Pi 4 and the Pi 5 ([doc](docs/monitor-mode.md)) |
| Access point start retry | `hw.cywfm.ap_up_retry` | starts again an interface-up that net80211 dropped; run on the Pi 4 ([doc](docs/hostap-net80211.md)) |
| Pi 5 chip power cycle | `hw.cywfm.pi5_wl_on` | switches the chip's power line at load so that it starts cold ([doc](docs/pi5.md)) |

## Untested

The code compiles; none of these has passed on a board. Per board: [test matrix](docs/test-matrix.md).

- **Access point on the Pi 4 with a client:** it started and stopped its networks, nothing joined ([docs/boards.md](docs/boards.md)).
- **Access point on 40 and 80 MHz** at 5 GHz, behind `hw.cywfm.ap_wide` ([docs/hostap-wide-dfs.md](docs/hostap-wide-dfs.md)).
- **Access point on DFS channels** ([docs/hostap-dfs.md](docs/hostap-dfs.md)).
- **A second interface on one chip:** an access point beside the station ([docs/multi-vap.md](docs/multi-vap.md)).
- **WEP and WPA-PSK (TKIP) as a station** on the Pi 4 and Zero 2 W; joined on the Pi 5 ([test plan](docs/hostap-test-plan.md)).

## Not implemented

- **Aggregated transmit frames:** the computed gain is small, so measurements come first ([docs/glom.md](docs/glom.md), section 4).

## Known limits

- **WPA3-SAE:** FreeBSD has no SAE for this kind of driver ([docs/net80211-design.md](docs/net80211-design.md), section 9).
- **P2P (Wi-Fi Direct):** FreeBSD has no interface for it ([docs/p2p.md](docs/p2p.md)).
- **Scheduled scans and wake on wireless:** not available on FreeBSD on these boards ([docs/fw-offloads.md](docs/fw-offloads.md)).
- **Kernels with `options MMCCAM`:** the second bus layer does not start the firmware yet ([docs/pi5.md](docs/pi5.md)).
- **5 GHz on the Zero 2 W:** the chip has no 5 GHz radio.
- **Monitor interface:** 40 and 80 MHz need `hw.cywfm.ap_wide`, and on the Zero 2 W frames come without FCS and duration ([docs/monitor-mode.md](docs/monitor-mode.md)).
- **Pi 4, data held by the firmware:** rare at 2.4 GHz; the module rejoins after `hw.cywfm.fc_stall_ms` ([docs/net80211-design.md](docs/net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard)).
- **Zero 2 W next to a Pi 5:** 6 to 20% of frames it transmits are lost at very short range ([docs/boards.md](docs/boards.md)).
- **Zero 2 W, large ping floods:** only part of pings of 1000 bytes or more are answered ([docs/boards.md](docs/boards.md)).
- **Access point, mixed WPA/WPA2:** both elements must name the same single cipher ([test plan](docs/hostap-test-plan.md)).
- **Access point, hidden SSID:** `hidessid` on a running network restarts it unless `hw.cywfm.ap_hide_live` is 1 ([docs/sysctl.md](docs/sysctl.md)).
- **Access point, switching security off:** needs `ifconfig wlan0 down up` ([docs/hostap-net80211.md](docs/hostap-net80211.md), section 1.5).
- **Access point, first WPA2 join of a `cywfm` station:** refused once by `hostapd`, the retry joins; `wmm_enabled=1` avoids it ([docs/net80211-design.md](docs/net80211-design.md), section 8).
- **Access point, first start after a load:** rarely the network does not come up; restart `hostapd` or set `hw.cywfm.ap_up_retry` ([docs/hostap-net80211.md](docs/hostap-net80211.md)).

## Documentation

- Manual page: [man/cywfm.4](man/cywfm.4).
- Installation: [docs/install-card.md](docs/install-card.md).
- Boards and runs: [docs/boards.md](docs/boards.md), [docs/hardware.md](docs/hardware.md), [docs/test-matrix.md](docs/test-matrix.md), [docs/pi5.md](docs/pi5.md).
- Tunables and counters: [docs/sysctl.md](docs/sysctl.md).
- Design: [docs/background.md](docs/background.md), [docs/net80211-design.md](docs/net80211-design.md), [docs/kernel-stacks.md](docs/kernel-stacks.md).
- Access point mode: [docs/hostap-net80211.md](docs/hostap-net80211.md), [docs/hostap-firmware.md](docs/hostap-firmware.md), [docs/hostap-test-plan.md](docs/hostap-test-plan.md), [docs/multi-vap.md](docs/multi-vap.md).
- Bus and power: [docs/bus-high-speed.md](docs/bus-high-speed.md), [docs/glom.md](docs/glom.md), [docs/card-interrupt.md](docs/card-interrupt.md), [docs/bus-sleep.md](docs/bus-sleep.md), [docs/fw-offloads.md](docs/fw-offloads.md).
- What cannot be offered and why: [docs/p2p.md](docs/p2p.md), [docs/monitor-mode.md](docs/monitor-mode.md), [docs/bt-coex.md](docs/bt-coex.md).
- Reports drafted for FreeBSD: the `docs/freebsd-*.md` files.
- Development: [docs/development.md](docs/development.md), [firmware/README.md](firmware/README.md), [CHANGELOG.md](CHANGELOG.md).

## Licence

BSD-2-Clause, see [LICENSE](LICENSE).

The chip's firmware in [firmware/](firmware/README.md) is the vendors' binary under their own licences, kept in that directory.
