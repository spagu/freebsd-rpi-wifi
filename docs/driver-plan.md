# Driver plan

What exists for the Raspberry Pi on-board Wi-Fi to work under FreeBSD, in the order the pieces depend on each other, and the choices behind the driver.

## Layers

```
net80211 / wlan(4)            FreeBSD wireless stack (interface, scan, WPA supplicant glue)
        |
FullMAC glue                  maps net80211 requests to firmware commands
        |
firmware interface            "dcmd" / "iovar" commands and asynchronous events
        |
protocol                      BCDC framing of control and data packets
        |
bus framing                   SDPCM: sequence numbers, flow control, glomming
        |
SDIO function driver          function 1 (backplane access), function 2 (data)
        |
SDIO bus                      CMD52/CMD53, interrupts, clock and bus-width setup
        |
SDHCI controller              Arasan controller at 0x7e300000
        |
device tree + power           mmcnr node enabled, WL_ON asserted, 32 kHz clock
```

The chip is FullMAC: scanning, association and the 802.11 state machine run in the firmware on the chip. The host loads the firmware and talks to it with commands. net80211 is built around drivers that implement the MAC in software, so the glue layer is the part with the least prior art in FreeBSD. How the in-tree firmware-driven drivers (`ipw`, `iwi`) and the BSD `bwfm` drivers attach, and the design taken from them: [net80211-design.md](net80211-design.md).

## Steps

The steps are the technical order in which the pieces depend on each other. Each exists in the driver, except where marked.

1. **Device tree.** Boot without `dtoverlay=mmc` so that `mmcnr@7e300000` is enabled (see [hardware.md](hardware.md), Finding 1).
2. **SDIO bus.** The module carries its own SDIO layer and drives the controller through the stock bridge interface, on the classic MMC stack of GENERIC (`mmcbr`). A second layer on the kernel's SDIO bus (`sdiob`, `options MMCCAM`) is in the sources. Stock FreeBSD offers SDIO only under `options MMCCAM`, without card interrupts and without raising bus width or clock ([findings.md](findings.md), section 1).
3. **Power-up.** `WL_ON` is pin 1 of the firmware GPIO expander (`gpioc1`); `sdhci_bcm` has no power-sequence handling, so the module raises it and provides the low-power clock.
4. **Enumeration.** The module reads the SDIO card information (CIS) and the chip ID through the backplane. Chip ID `0x4345`, revision 6; the CIS of the test board reports card ID `0xa9a6` ([hardware.md](hardware.md), Finding 3). It uses byte-mode CMD53 and a 4-bit bus at up to 25 MHz by default; see [findings.md](findings.md), section 5, for what the stock controller allows.
5. **Firmware download.** Three files go into the chip: firmware image, NVRAM (board calibration text) and the regulatory blob. The code and the NVRAM are written over function 1, compared, the CPU is started, the HT clock is requested and function 2 becomes ready. The regulatory blob is sent by a firmware command.
6. **Control path.** SDPCM + BCDC, then firmware commands: the module reads the firmware version and the MAC address and loads the regulatory blob.
7. **Data path and events.** The module transmits and receives frames and handles firmware events (link up/down, scan results).
8. **net80211 integration.** The device `cywfm0` creates station vaps through `wlan(4)`; the firmware scans into the net80211 scan cache, `wpa_supplicant` runs the WPA2 handshake over the data path, and DHCP works. Access-point mode follows ([hostap-net80211.md](hostap-net80211.md)), power save is behind `hw.cywfm.pm` ([sysctl.md](sysctl.md)).
9. **Not implemented:** host-side rate control. The driver has no rate code (read in source); the firmware chooses the rates.

## Firmware files

| File (Linux naming) | Purpose |
| --- | --- |
| `brcmfmac43455-sdio.bin` | firmware image executed on the chip |
| `brcmfmac43455-sdio.txt` | NVRAM: board-specific radio calibration; the Raspberry Pi variant is board-named |
| `brcmfmac43455-sdio.clm_blob` | regulatory (country/channel/power) database |

Exact names, versions and licence terms are in [findings.md](findings.md), section 3. The files are kept in `firmware/` with their licence texts ([firmware/README.md](../firmware/README.md)): `make install-firmware` (`tools/fetch-firmware.sh -i`) takes them from there (or downloads a missing one at a fixed commit), checks their SHA-256 and installs them as `/boot/firmware/brcmfmac43455-sdio.raspberrypi,4-model-b.{bin,clm_blob,txt}`. The module asks `firmware(9)` for the board-named file first (board = first `compatible` string of the device tree root) and for the plain `brcmfmac43455-sdio.*` second, so files installed under the Linux names are found too.

## Existing code to study

| Source | Why it matters | Licence | Status |
| --- | --- | --- | --- |
| Linux `brcmfmac` (`drivers/net/wireless/broadcom/brcm80211/brcmfmac`) | reading reference only, no code reuse; implementation by the chip vendor; files `bcmsdh.c`, `sdio.c`, `chip.c`, `firmware.c`, `bcdc.c`, `fwil.c`, `cfg80211.c` map one-to-one onto the layers above | ISC | confirmed; add `fweh.c` and `of.c` |
| OpenBSD `bwfm(4)` | independent BSD-licensed driver for the same chip family, with an SDIO attachment, known to run on Raspberry Pi boards | ISC | confirmed: SDIO IDs `0x4345` and `0xa9bf` |
| NetBSD `bwfm(4)` | port of the OpenBSD driver to another BSD kernel: a worked example of exactly this kind of port | ISC | confirmed |
| FreeBSD `sdio(4)` and the SDIO bus code under `sys/dev/sdio` | the bus this driver must attach to | BSD | MMCCAM only, no card interrupt, see [findings.md](findings.md) |
| `b1nc0d3x/bwfm-driver` | native FreeBSD driver for the same chip on the same board, with the kernel patches it needs | BSD-2-Clause, ISC portions | code read, see [findings.md](findings.md) section 2; not run here |
| `Medvidek77/FreeBSD15-RPi5-modules` (`cyw43455`) | second native attempt, for the Pi 5, attaching to `sdiob` | BSD-3-Clause | needs MMCCAM; see [findings.md](findings.md) |
| `sys/contrib/dev/broadcom/brcm80211` in FreeBSD `src` | LinuxKPI `brcmfmac`, added in 15.1 | n/a | SDIO path disabled and not compilable |

## Status in FreeBSD releases and outside the tree

Read against the release pages and the `freebsd/freebsd-src` branches `main`, `stable/15`, `releng/15.1` and `releng/15.2`.

- **FreeBSD 15.1-RELEASE:** no driver for this chip. The release notes list `iwlwifi` and `rtw89` updates and, for Raspberry Pi, only an xHCI fix for the Pi 400 and a `bcm2835-virtgpio` GPIO driver. The hardware notes list `bwi(4)`/`bwn(4)` for older Broadcom PCI parts only.
- **FreeBSD 15.2:** no driver for this chip in `releng/15.2`; the hardware notes show the same Broadcom list as 15.1.
- **Source tree, all four branches:** no `sys/dev/bwfm`, no FullMAC layer in `sys/net80211`. `sys/dev/sdio` holds the same six files in each (`sdiob.c`, `sdio_subr.c`, `sdio_if.m`, `sdiodevs`, headers). `sys/contrib/dev/broadcom/brcm80211` (LinuxKPI `brcmfmac`) exists from 15.1 on; it is not in the default build and its SDIO path does not compile.
- **Out-of-tree, `b1nc0d3x/bwfm-driver`** (BSD-2-Clause with ISC portions): a native FreeBSD driver named `bwfm` with PCIe, USB and SDIO modules. Its own documentation states: station mode with WPA2-PSK and WPA3-SAE and access-point mode tested on the BCM43455 of a Raspberry Pi 4 under FreeBSD 15.1; the SDIO module needs a kernel patch shipped in that repository (`01-mmc-sdio-function-driver.diff`: an SDIO function layer, the card interrupt and Raspberry Pi 4 SD controller changes), because stock FreeBSD does not provide these; 802.11w and WPA3 need a second kernel patch to net80211. None of this was reproduced here.
- **Out-of-tree, `Medvidek77/FreeBSD15-RPi5-modules`** (BSD-3-Clause): a `cyw43455` SDIO module for the Raspberry Pi 5 targeting 16-CURRENT, attaching to `sdiob`. Not examined beyond its README.

What this means for the driver:

- The releases read above (15.1 and 15.2) bring no driver.
- Stock FreeBSD lacks the SDIO function layer and the Pi 4 controller support, so the module carries its own.
- The existing native driver needs a rebuilt kernel ([findings.md](findings.md), section 2), which this project avoids; it writes its own module (see "Design choices").

## Design choices

What the driver does and why.

- **Native driver, no Linux code.** The driver is written against FreeBSD's own SDIO and net80211 interfaces. LinuxKPI and Linux `brcmfmac` sources are neither a base nor linked in. The BSD-licensed `bwfm(4)` drivers are the porting reference, with their notices kept on code taken from them; Linux `brcmfmac` is readable documentation of the chip's behaviour only.
- **Module only, no kernel rebuild.** The module carries its own SDIO layer and drives the controller through the stock bridge interface ([findings.md](findings.md), section 4). What the other kernel (MMCCAM) would give and cost is compared in [kernel-stacks.md](kernel-stacks.md).
- **Two bus layers, one per module build.** `mmcbr` (classic MMC stack, GENERIC) is the route of every tested board, the Pi 5 included ([pi5.md](pi5.md)). `sdiob` is a second layer for kernels with `options MMCCAM`, selected by the kernel the module is built for. It was compiled and run on the Pi 5 under a `GENERIC-MMCCAM` kernel: attach, card identification and the chip ID work; the firmware does not start on that route yet ([pi5.md](pi5.md), [kernel-stacks.md](kernel-stacks.md), [test-matrix.md](test-matrix.md)). `aphor/FreeBSD15-RPi5-modules` is read for what the hardware and `sdiob` do; no code is taken from it, because its driver files carry no copyright notice or licence header.
- **One loadable module that grows by observable capabilities.** The module is out of tree, named `cywfm`, licensed BSD-2-Clause.
- **Firmware files in the repository.** They sit in `firmware/` with their licence texts; the scripts take them from there and check the SHA-256 sums ([findings.md](findings.md), section 3; [firmware/README.md](../firmware/README.md)).
- **Start sequence of the firmware.** The order and the values of OpenBSD `bwfm(4)` and Linux `brcmfmac`: code at the RAM base, packed NVRAM at the end of RAM, SDIO core interrupt status cleared, reset vector (first word of the code) to address 0, CPU out of reset without the halt bit, HT clock requested and forced, framing version 4 in the mailbox data register, function 2 enabled, host interrupt mask `0x200000f0` (mailbox and chip-active), watermark 8. Memory moves in 64-byte byte-mode CMD53 ([findings.md](findings.md), section 5). The read-back comparison is on by default (`hw.cywfm.fw_verify`) and costs 0.27 s per load.
- **Card interrupts are on by default on the Pi 4 Model B only.** Elsewhere, and with `hw.cywfm.card_intr` 0, the CCCR interrupt enables are not set and the module polls. A card interrupt would arrive on the line shared with the SD card controller ([hardware.md](hardware.md), Finding 4). Behind `hw.cywfm.card_intr` (default -1, the board profile; [board-defaults.md](board-defaults.md)) the in-band interrupt only wakes the poll thread, through the status filter of `irq_fix`, on the `mmcbr` route ([card-interrupt.md](card-interrupt.md)).
- **The HT clock stays forced, save/restore is off by default.** `brcmfmac` and `bwfm` set up the chip's save/restore engine (wake-up control, CMD14 support in the vendor card capability register) on chips that have it and then drop the forced clock; the module keeps the HT clock forced while loaded. With the loader tunable `hw.cywfm.bus_sleep` (default 0) the module sets the engine up and lets the chip sleep when the bus is idle ([bus-sleep.md](bus-sleep.md)).
- **A kernel thread polls the SDIO core.** Every `hw.cywfm.poll_ms` (default 10 ms) the thread reads the interrupt status register of the SDIO device core over the backplane, writes the bits it found back to clear them, reads and acknowledges the mailbox word when the firmware left one, drains up to 16 frames from function 2 and sends the control slot. One idle poll costs 42 to 72 µs (measured), about 0.5% of the bus at 10 ms. The thread runs only with the interrupt status filter installed (`hw.cywfm.irq_fix`): the card guard covers short commands at load and unload, not a driver that keeps talking.
- **Bus access is owned, not locked.** While the poll thread exists it is the only thread that sends commands to the chip; load starts it after the last bring-up command and unload stops it, and waits for it, before the first shut-down command. Lock order: `pollMtx` (stop flag, thread pointer, control slot; never held across a bus command), then `reqMtx` (inside `cywfmCommand`), never both at once. Written at the top of `driver/cywfm_poll.c`.
- **Aggregated (glom) receive frames are off by default.** The module sets the firmware variable `bus:txglom` to 0 as its first setting (the name is the chip's view: its transmit is the host's receive), and frames that still arrive on the glom channel are read by their length, counted (`hw.cywfm.rx_glom`) and dropped. With the loader tunable `hw.cywfm.glom_rx` = 1 the module sets `bus:txglom` = 1 and takes aggregates in the poll thread ([glom.md](glom.md)). No other setting is needed to read the version and the MAC address and to load the regulatory blob; the table with the reason of each setting is at the top of `driver/cywfm_fwinit.c`.
- **Function 2 transfers.** Block size 512, set before function 2 is enabled; byte-mode CMD53 of at most 512 bytes to the FIFO at function 2 address `0x8000`, fixed address. A frame is read as its 12 header bytes first, then the rest, in whole words (a read ending inside a word returns wrong last bytes); a header that fails the check ends the frame with `RF_TERM` in the frame control register of function 1. Transmit pads to whole words, and beyond one block to whole blocks; the length in the header stays the real one. The first frame goes out on one credit; after that the window from the chip's headers counts (a window of more than 64 frames is taken as damaged and replaced by two credits).
- **Synchronous firmware commands through the poll thread.** A caller (load thread, sysctl handler) builds one BCDC command (16-byte header: command, buffer length, flags with the set bit and the request ID in bits 16-31, status) into the control slot, wakes the poll thread and sleeps until the answer with the same request ID arrives, `hw.cywfm.ctl_timeout_ms` (default 1000) passes or polling stops; one command at a time. Answers are matched on the request ID alone: the firmware answers a set with command 0. An answer that matches no waiting request is dropped and counted (`ctl_dropped`). The firmware's error code maps to an errno (`-23` unsupported, the answer to an unknown variable name, gives `EOPNOTSUPP`). The control state is under `pollMtx`. Code in `driver/cywfm_ctl.c`, codec in `driver/cywfm_bcdc.[ch]`.
- **A control frame fits one transfer.** The control slot holds at most 500 bytes, so with the SDPCM headers a frame is at most 512 bytes and goes out in a single byte-mode CMD53; whether the chip takes a frame split over several CMD53 was not tried. The regulatory blob goes in chunks of 464 bytes (2676 bytes: 6 chunks, about 90 ms).
- **Events leave the poll thread through a queue.** The poll thread decodes an event frame (`driver/cywfm_event.c`), copies it (up to 2048 bytes, a whole frame, so scan results keep their information elements) into a queue of 16 entries under a leaf lock `evMtx`, and wakes a task in its own taskqueue thread, which runs the handler (`driver/cywfm_evhandlers.c`) on the oldest entry in place. A handler may sleep and send firmware commands, which would deadlock in the poll thread. A full queue drops the event (`ev_dropped`).
- **Event layout.** On firmware 7.45.286 the BCDC data offset is 0, the event message version 2, and the Broadcom length field equals the bytes after it to the end of the frame, 2 bytes more than message plus data; the parser requires the data inside that length and the length inside the frame.
- **Event mask.** `event_msgs` (18 bytes, one bit per event) gets exactly the events of the handler table: join result (0), authentication (3), deauthentication (5, 6), association (7), reassociation (9), disassociation (11, 12), link (16), legacy scan complete (26), scan result (69). The firmware has 13 events on by default. Escan results are event 69 (`WLC_E_ESCAN_RESULT`); 70 is another event, and with it the scan runs but nothing comes back.
- **Scan by escan.** A scan is the command UP (2) followed by a set of `escan` with version 1, action start and 64 bytes of scan parameters (empty SSID, broadcast BSSID, any BSS type, active, firmware default times, all channels): 72 bytes. Every network comes back as a scan result event with status partial (8) and one BSS description whose length fills the result; the end is one more scan result event with status success (0) and no BSS. The control channel is in the description at offset 88; the low byte of the chanspec is the centre channel (42 for an 80 MHz channel whose control channel is 36).
- **MAC address.** The firmware reports an address with the board vendor's prefix next to the one of `genet0`, not the fixed `macaddr` of the NVRAM file; the driver uses what `cur_etheraddr` returns.
- **Data path.** A packet travels on the data channel (2) behind a 4-byte BCDC data header (priority, interface index, data offset in words; codec `driver/cywfm_data.[ch]`, shared with the event parser). Data frames carry BCDC version 0 and the receive side does not check it. Transmit: `if_transmit` puts the packet into a queue of 128 under the leaf lock `txMtx` and wakes the poll thread; after the control slot the thread sends up to 16 packets per poll while the gate is open (a credit, and the best-effort fifo not stopped), each copied behind the headers into the transmit buffer and freed before the transfer; a full queue refuses with `ENOBUFS`. Every packet goes out at priority 0 on interface 0. Receive: header and length checked, one mbuf with the IP header aligned, `if_input()` with no lock held. A packet with the firmware event type (`0x886c`) on the data channel is dropped: events have their own channel, and one on the data channel may have come over the air. Code in `driver/cywfm_ifnet.c` (interface) and `driver/cywfm_datapath.c` (poll thread).
- **Flow control.** The flow control mask comes in every received header and in mailbox words with bit 2 (mask in bits 24-31); a set bit stops a precedence. Priority 0 (best effort) uses precedence 2 and priority 2 precedence 0, as in `brcmfmac`. While associated the firmware can set the mask to `0xff` and release it only at the disassociation.
- **The firmware has no supplicant.** `sup_wpa` and `bsscfg:sup_wpa` return -23 (unsupported) on firmware 7.45.286. WPA2-PSK therefore runs the 4-way handshake on the host: EAPOL frames over the data path, keys installed in the chip. This settles item 4 of the net80211 design.
- **net80211 attachment.** Station FullMAC glue written in the module against stock net80211, no net80211 patch: firmware scan with `IEEE80211_FEXT_SCAN_OFFLOAD` and results into the scan cache, `iv_newstate` sends the join and firmware events drive the state, 802.3 frames both ways (`IEEE80211_C_8023ENCAP` on transmit, `ieee80211_vap_deliver_data` on receive), keys in the chip through `iv_key_set` and the `wsec_key` variable, the handshake in `wpa_supplicant`. The module depends on `wlan_ccmp` and `wlan_tkip`, because net80211 does not load them on demand. The generic FullMAC layer of `b1nc0d3x/bwfm-driver` is the reference, not a dependency. Mapping table and risks in [net80211-design.md](net80211-design.md).

Open:

- **Supported FreeBSD versions.** The driver is built and tested on 15.1; it was developed and tested on 15.0 earlier. 15.1 has identical bus sources ([findings.md](findings.md), section 1). Runs per board: [test-matrix.md](test-matrix.md).

## Test setup

- Target: the machine described in [hardware.md](hardware.md), reachable over Ethernet (`genet0`) while Wi-Fi is being developed.
- Console: HDMI panel on the port next to the power connector, 1024x600; serial console is also enabled (`boot_serial`, `boot_multicons`).
- Every kernel or `config.txt` experiment keeps a way back: copy of the working `config.txt`, previous kernel in `/boot/kernel.old`.
