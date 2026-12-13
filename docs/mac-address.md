# Wi-Fi station address

Facts for a design of how `cywfm` picks the station address. Each claim is marked measured, read (file and line; FreeBSD sources are 15.1) or unverified.

## What happens today

- The module reads `cur_etheraddr` once, after `bus:txglom` and before the regulatory blob, and copies it into `ic_macaddr`. It never writes an address (read: `driver/cywfm_fwinit.c` 108-118, `driver/cywfm.c` 290-298, `driver/cywfm_wlan.c` 642).
- Every 43455 NVRAM file in `firmware/` has the same active `macaddr=` line (read: line 9 of `brcm/brcmfmac43455-sdio.txt`, `brcm/brcmfmac43456-sdio.txt`, `brcmfmac43455-sdio.raspberrypi,4-model-b.txt`). The 43430 and 43436s files share another default (read: line 12).
- The Pi 5 always comes up with the NVRAM default (measured, modules 0.22.21-t98 and 0.22.11-t88).
- The Pi 4 normally comes up with its own address, next to that of `genet0` ([hardware.md](hardware.md), line 69): `perm_etheraddr` and `cur_etheraddr` both read it, and it is not the NVRAM default (measured, 20 of 20 loads with the network).
- The Pi 4 reported the NVRAM default in two kinds of runs (measured). Once on 21 loads in a row: the first load after about 20 hours of uptime, 20 reload cycles, then the boot copy of the module. And in each of three series of loads with `hw.cywfm.monitor=1`, at load 2, 3 and 8 of the series; the 20 loads with the network had none. In that state `perm_etheraddr` reads the NVRAM default too, so the firmware did not find its own address at all, and the chip state registers read as usual (`sleepcsr` 0x3, `clkcsr` 0xd2, CPU not in reset). Two more unload and load cycles did not clear it, nor did a load with `keep_power=1` and `unload_reset=2`. A board restart did, 3 of 3, and the own address stayed on later reloads of the same module. That monitor loads cause it is not shown: 3 of 3 series against 0 of 20 is an inference, and one monitor session of `tools/rf-survey.sh` was followed by a load with the own address.
- With both boards on the default, the access point dropped one of them (deauthentication, reason 7) and DHCP gave the Pi 4 the Pi 5's lease (measured, once, in the stretch of 21 loads). While the default was in use in the monitor series no network was started on the Pi 4, so no collision happened there.
- Pi 3 Model B and Zero 2 W: no problem seen, not measured either way.

The module writes nothing and the NVRAM line is the same everywhere, so the Pi 4's own address comes from inside the chip, and the firmware prefers it to NVRAM `macaddr` (inferred from the above). Which store holds it (OTP or other) and the firmware's order are in no vendor document found (unverified).

## Where a board's own address can come from

| Source | Pi 3 B, Zero 2 W | Pi 4 | Pi 5 (UEFI, ACPI) |
| --- | --- | --- | --- |
| Wi-Fi chip | unverified | reported normally (measured) | none reported (measured) |
| Device tree, Wi-Fi node | Zero 2 W: `wifi@1` has no address property (read: `tests/fixtures/zero2w-device-tree.txt` 1570-1577) | `mmcnr` has no child with `dtoverlay=mmc`; only `ethernet@7d580000` has `local-mac-address` (read: `tests/fixtures/pi4-device-tree.txt` 2692-2721, 3133-3134) | no device tree ([pi5.md](pi5.md), line 26) |
| ACPI | none | none | `WLAN` under `SDC1` has only `_ADR` and `_RMV` (measured, [pi5.md](pi5.md) line 55) |
| SoC OTP | address from the board serial, optional OTP override | one address per board, sequential at production | OUI plus three bytes from a production database; customer slots for Ethernet, wireless and Bluetooth (tags `0x0003008x`) |
| Firmware mailbox | tags `0x00010003` (board MAC), `0x00010004` (serial) | same | FreeBSD's mailbox driver attaches only by FDT (read: `bcm2835_mbox.c` 95-97, 292): out of reach |
| Ethernet | Pi 3 B: USB driver reads `mac-address`, `local-mac-address` (read: `usb_fdt_support.c` 98-111) | `genet` reads both, else `ether_gen_addr()` (read: `if_genet.c` 354, 455-457) | no FreeBSD driver (unverified) |

The SoC OTP row is from Raspberry Pi's white paper "Changing the MAC Address on Raspberry Pi Single-Board Computers" (release 1.7, pages 4-7); the tags are from the firmware's "Mailbox property interface" page. `sys/dev/ofw` has no MAC helper; each driver reads the properties itself (read). The rule that ties the Pi 4's Wi-Fi address to its Ethernet address is unverified, and so is whether the Pi 5's UEFI firmware puts the board serial into SMBIOS.

## Why the default can appear

On the Pi 4 each load drives `WL_ON` low for 100 ms, then high, and waits 250 ms (read: `driver/cywfm_pins.c` 224-235, `driver/cywfm_wlonrule.h` 45-46). Unload drives it low and restores the line's mode (read: `driver/cywfm_wlon.c` 91-102). CPU halt and `unload_reset` run only on boards without that power cycle, such as the Pi 5 (read: `driver/cywfm_mmcbr.c` 175-179); `keep_power` is 0 by default (read: line 42). The NVRAM is packed and downloaded the same way on every load (read: `driver/cywfm_firmware.c` 167-184). The driver does the same on a reload as on a cold start; only the board's state differs, and a restart cleared it. Untested hypotheses:

1. The `WL_ON` write through the firmware GPIO expander did not reach the chip; its read-back is not reliable ([hardware.md](hardware.md), line 49). The chip's sleep and clock registers read as usual in the default state and the firmware answered, so the chip was powered (measured). Decide the rest with `sysctl hw.cywfm.chip_state` (PMU `res_state`) right after a load, in both states.
2. A part of the chip outside the `WL_ON` domain, such as the Bluetooth side, kept a state that stops the firmware reading its address. Decide by reading the Bluetooth power line and the chip state when the default appears.
3. The firmware's read of its address store failed. `perm_etheraddr` reads the default in that state (measured), which fits this and does not say why; decide with any OTP read variable that `fw_get=cap` lists, in both states.

## Writing the address

`cywfmVarSet()` and `cywfmVarSetIf()` write any variable (read: `driver/cywfm_ctlvar.c` 115-139); `fw_get=<name>:<hex>` does it at run time ([sysctl.md](sysctl.md), line 285). `WLC_UP` goes out only at scan, join or interface up (read: `driver/cywfm_scan.c` 243, `driver/cywfm_wlan.c` 557), so a write placed before the `cur_etheraddr` read finds the radio down. The second interface's address is derived from `sc->mac` (read: `driver/cywfm_iface.c` 131-133, `driver/cywfm_wlif.h` 48-50), so two boards on the default share that one too.

Measured on the Pi 5 with module 0.22.21-t98, one run:

- A write of a locally administered address to `cur_etheraddr` after the load, before `wlan0` exists, returns errno 0. `cur_etheraddr` then reads the new address and `perm_etheraddr` still reads the NVRAM default.
- `wlan0` created with the same address as `wlanaddr` joined the WPA2 network, got a DHCP lease different from the board's usual one, and answered 20 of 20 pings to the router and 3 of 3 to the Pi 4. Another host on the network had the new address in its ARP table for that lease.
- A second write while the station was associated also returned errno 0 and `cur_etheraddr` read the second address, but the link stopped: 5 pings to the router got no answer. The write belongs before the radio comes up.
- The address does not survive an unload: three loads without a write each read the NVRAM default in both variables.

## net80211 and ifconfig

`wlanaddr` sets `IEEE80211_CLONE_MACADDR`, and net80211 then passes `icp_macaddr` instead of `ic_macaddr` (read: `ieee80211_ioctl.h` 881, `ieee80211_freebsd.c` 156-157) on to `ether_ifattach()` (read: `ieee80211.c` 710). `cywfmApVapCheck()` refuses it for an access point on the primary interface (read: `driver/cywfm_apif.c` 223-227). A primary station takes it into the ifnet while the firmware keeps its own address (read: `driver/cywfm_wlan.c` 460-496), and `ifconfig wlan0 ether` reaches no driver method (read: `ieee80211_freebsd.c` 1128-1131). With the same address written to `cur_etheraddr` first, a station created with `wlanaddr` works (measured on the Pi 5, above); with the two addresses different the effect on air is unverified. `ether_gen_addr_byname()` derives a stable address from `kern.hostuuid`, or a random one without it (read: `if_ethersubr.c` 1477-1521).

## Design options

| Option | Needs |
| --- | --- |
| Write a board address when the firmware reports the NVRAM default | the default from the packed NVRAM; a source per board (mailbox on FDT boards; on the Pi 5 the SMBIOS serial is a candidate); the `cur_etheraddr` write, which works on the Pi 5 before the radio is up |
| Tunable `hw.cywfm.macaddr` | a unicast check, the same write, a man page entry |
| `wlanaddr` on the primary station | the write before `WLC_UP`, a refusal while up |
| `ether_gen_addr_byname()` as fallback | a stable `kern.hostuuid`; stable per installation, not per board |
| Sysctl naming where the address came from | the code that picks it |

## To measure before a design

- Pi 4: the access point with a client, and the Pi 4 alone as a 2.4 GHz station of the Pi 5's access point, with the address of each board known.
- Pi 4: `chip_state` (PMU `res_state`) and an OTP read in the good and in the default state, and whether a monitor load brings the default on at all (a series of plain loads against a series with `hw.cywfm.monitor=1`).
- Pi 3 B and Zero 2 W: `hw.cywfm.mac` against the NVRAM default.
- Pi 5 under UEFI: SMBIOS carries a 16-character system serial, equal to the planar serial, and a system UUID (measured, `kenv`). Whether the serial is the board's own and whether ACPI carries an address is not checked.
- Pi 4: the same `cur_etheraddr` write, in the good state and in the default state.
