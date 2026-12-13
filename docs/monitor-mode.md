# Monitor mode

Whether `cywfm` can offer monitor mode (`ifconfig wlan0 create wlandev cywfm0 wlanmode monitor`, radiotap frames to `bpf(4)` and `tcpdump`) on the Pi 4, Pi 5 and Zero 2 W chips under FreeBSD 15.1: what the firmware offers, what net80211 expects from a driver, what is missing, and what cannot be done inside the module.

The first version of this document was written from sources and read-only chip answers. Later work:

- The diagnostic probe for M3 (section 7) ran on the Zero 2 W (section 7.5), and on no other board.
- M4 added a monitor interface behind the tunable `hw.cywfm.monitor` (section 8). It ran on the Zero 2 W (`0.22.0-t76`, run zm1). The radiotap change it led to (FCS flag, signal in dBm) ran there too (run zm2, 8.2).
- On the Pi 4 it ran in run mon3 (`0.22.1-t77`), which showed that the CYW43455 hands frames over in another format, and in run mon4 with the parser for that format (8.11).
- Channel width and the single radiotap channel writer ran on the Pi 4 with `0.22.3-t79` (8.12). The first channel after the create lands on the requested channel on the Pi 4 and the Zero 2 W (8.11).

## Marks and sources

| Mark | Meaning |
| --- | --- |
| **[S]** | FreeBSD 15.1-RELEASE kernel tree, `/root/src151/sys` on the Pi 4 (`conf/newvers.sh` 53-54: `REVISION="15.1"`, `BRANCH="RELEASE"`), read over ssh. Numbers are lines of `sys/net80211`. `monitor.c` means `ieee80211_monitor.c`, and so on |
| **[L]** | Linux `drivers/net/wireless/broadcom/brcm80211/brcmfmac`, `master` at `4f069ab1ec24`. Facts about the firmware interface only; no code is taken from it |
| **[O]** | OpenBSD `sys/dev/ic/bwfm.c`, `bwfmreg.h`, `master` at `264cada888a0` |
| **[R]** | this repo (file and line), the two files of `tools/firmware.list`, or an answer read from a chip by the owner with `hw.cywfm.fw_get` |
| **[W]** | FreeBSD `releng/15.1` `sys/net80211`, fetched from the web (section 8 only) |
| **[U]** | unverified; sections 6 and 8.10 name the probes |

## 0. Decision

**Monitor mode is off unless `hw.cywfm.monitor` is 1 or 3.** A module loaded without the tunable offers no monitor mode. The tunable is 0 by default (section 8).

What the firmware says:

- On the Pi 4 and Pi 5 chip (CYW43455, 7.45.286) the firmware answers "unsupported" (errno 45) to the variables `monitor` and `rtap`, and neither name is a word of its `cap` list.
- On the Zero 2 W chip (7.45.96.s1) the build tag contains `monitor`, yet `monitor` answers firmware error -23 (unsupported), `rtap` errno 45, and the `cap` list has no such word.
- The monitor command (107, 108), which `brcmfmac` uses, was settled for the Zero 2 W (section 6, M2): the chip accepts the get and answers 0 (off). The Pi 4 answers the same (0, read twice). That says the command exists in the firmware, not that setting it passes frames; M3 asked that.

What Linux does: `brcmfmac` reaches monitor mode only through the `cap` words `monitor` and `rtap`, and it delivers monitor frames only on the PCIe bus (message ring), never on SDIO. Linux therefore shows no way to hand monitor frames to the host over the BCDC data channel `cywfm` uses.

What the chips do:

- M3 on the Zero 2 W (section 7.5, measured): setting the command passes frames. Command 108 with 1 and 3 was accepted and the module counted frames of other stations over the BCDC channel.
- M4 feeds those frames to a monitor vap. On the Zero 2 W it works (runs zm1 and zm2, 8.10, measured): `tcpdump` on the monitor interface shows the beacons, probes, control and data frames of the channel, with the signal of each frame.
- On the Pi 4 it works with the parser for the CYW43455's format (runs mon3 and mon4, 8.11, measured).

The host side is small and known (section 2): the capability bit, a radiotap header, the frames fed to `ieee80211_input_mimo_all()`, and the monitor vap rule.

What may be reachable without firmware monitor support is in section 4: promiscuous reception while associated, and radiotap on the frames of the own association. Both would be synthetic and neither is monitor mode.

## 1. What the firmware offers

- build tag
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): no `monitor` **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): contains `monitor` (`...-wpf-monitor-idsup-...`) **[R]**
- `cap` words in the file
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): no `monitor`, no `rtap` ([net80211-design.md](net80211-design.md), section 9, 186-190) **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): the same **[R]**
- `cap` words from the chip (one load on each board)
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): no `monitor`, no `rtap`: `ap sta wme 802.11d 802.11h rm cqa cac dualband ampdu ampdu_tx ampdu_rx amsdurx radio_pwrsave btamp p2p proptxstatus mchan p2po anqpo vht-prop-rates dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp sae_ext fbt`, read on the Pi 4 **[R]**; Pi 5 not read **[U]**
  - Zero 2 W (43430 family, 7.45.96.s1): no `monitor`, no `rtap`: `ap sta wme 802.11d 802.11h rm cac ampdu ampdu_tx ampdu_rx amsdurx radio_pwrsave p2p proptxstatus mchan p2po anqpo dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp ndoe extsae` **[R]**
- `monitor` variable
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): errno 45, firmware "unsupported", read on the Pi 4 **[R]**; Pi 5 not read **[U]**
  - Zero 2 W (43430 family, 7.45.96.s1): firmware error -23 (unsupported), errno 45 **[R]**
- `rtap` variable
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): errno 45 **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): errno 45 **[R]**
- `allmulti` variable
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): answers, word 0 **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): answers, word 0 **[R]**
- monitor command 107 (`GET_MONITOR`)
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): answers, 4 bytes, word 0 (monitor off), twice in a row; the control `GET_VERSION` (1) answered word 2 **[R]**; Pi 5 not read **[U]**
  - Zero 2 W (43430 family, 7.45.96.s1): answers, 4 bytes, word 0 (monitor off), twice in a row; the control `GET_VERSION` (1) answered word 2 in the same session **[R]**
- names in the RAM image (`strings`)
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): `wlc_monitor_attach` (twice), `monitor_time_out`, `rssi_monitor`, `pkt_filter` **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): `ES: Error! Monitor mode is not supported!` among the scan messages, `rssi_monitor`, `signal_monitor`, `pkt_filter` **[R]**
- `rxsts`, `radiotap`, `promisc`, `sniff` in the file
  - Pi 4 / Pi 5 (CYW43455, 7.45.286): absent **[R]**
  - Zero 2 W (43430 family, 7.45.96.s1): absent **[R]**

Both images are RAM patches over ROM (`-roml`), so a name missing from the file proves nothing ([net80211-design.md](net80211-design.md), section 9). Only the chip's answers count, and they are the two rows above.

What the strings do and do not say:

- `wlc_monitor_attach` in the Pi 4 image is the name of a module attach function. What that module does is **[U]**; the name is not evidence that the chip delivers frames.
- The Zero 2 W message sits among the scan messages, so it is an answer of the scan code. Which condition prints it, and whether it concerns the monitor command, is **[U]**.
- The Zero 2 W build tag names a feature the chip refuses at run time (`monitor` -23). The tag is a build option list; it is not an answer from the chip.

The `fw_get=<name>` read is an iovar read. `brcmfmac` does not use a variable for monitor mode: it reads and sets it with the commands `BRCMF_C_GET_MONITOR` 107 and `BRCMF_C_SET_MONITOR` 108 (`fwil.h` 54-55; `core.c` 702-743) **[L]**. The chip's answer to the variable therefore does not settle the command. `fw_get=<number>` sends only a fixed list of get commands (`getCmds`, `driver/cywfm_fwprobe.c` 27; [sysctl.md](sysctl.md), Commands); 107 is in it. Linux `brcmfmac` sends 107 only through `brcmf_fil_cmd_int_get` (`brcmf_net_mon_open`) and 108 only through `brcmf_fil_cmd_int_set` **[L]**, so the get changes nothing in the firmware. 108 is not in `getCmds` and never will be: it goes out only through `hw.cywfm.mon_set` (section 7).

## 2. What a driver does, and what Linux and OpenBSD do

### 2.1 Linux `brcmfmac` **[L]**

- feature bits
  - What happens: `cap` is read once; each `strnstr` hit of a word sets a bit: `monitor` sets `BRCMF_FEAT_MONITOR`; `rtap` sets both `BRCMF_FEAT_MONITOR_FLAG` and `BRCMF_FEAT_MONITOR_FMT_RADIOTAP`
  - Where: `feature.c` 41-43, 230-251
- per firmware ID
  - What happens: four PCIe firmware builds (IDs for the 43602, 4366b, 4366c) get `MONITOR` or `MONITOR_FMT_HW_RX_HDR` from a table. No SDIO ID is in it
  - Where: `feature.c` 96-107
- what the bits do
  - What happens: only `MONITOR_FLAG` is tested outside `feature.c`: it adds the monitor interface type to the wiphy and to the interface combinations. `BRCMF_FEAT_MONITOR` is tested nowhere in the files read
  - Where: `cfg80211.c` 7699-7714, 7730
- interface
  - What happens: `brcmf_mon_add_vif()` makes a netdev of type `ARPHRD_IEEE80211_RADIOTAP`, one at most; changing a station to monitor is refused ("currently we do not support this type")
  - Where: `cfg80211.c` 901-962, 1394-1397
- enable
  - What happens: on open: `GET_MONITOR`; if non-zero, error; then `SET_MONITOR` with the value 3. On stop: `SET_MONITOR` 0
  - Where: `core.c` 702-743
- frames in
  - What happens: on PCIe, the receive-complete entry carries a flag "802.11 frame"; such frames go to the monitor interface through `brcmf_netif_mon_rx()`. Only `msgbuf.c` calls it
  - Where: `msgbuf.c` 62-64, 1207-1217; `core.h` 221
- frames on SDIO
  - What happens: the BCDC header read has version, checksum, priority and data offset, and no monitor mark; every frame goes to `brcmf_netif_rx()`. `sdio.c`, `bcmsdh.c`, `bcdc.c` have no monitor path
  - Where: `bcdc.c` 281-331; `core.c` 502-526
- header format
  - What happens: with `MONITOR_FMT_RADIOTAP` the frame is left as the firmware made it; with `MONITOR_FMT_HW_RX_HDR` the firmware's d11 receive header is stripped and an empty radiotap header (length only) is put on; otherwise the same empty header goes on and 4 bytes are cut. Comments say the radiotap fields are still to do
  - Where: `core.c` 434-473
- channel
  - What happens: no operation to set a monitor channel in `cfg80211.c`; `BRCMF_C_SET_CHANNEL` is used only when starting an IBSS or AP
  - Where: `cfg80211.c` 1909
- injection
  - What happens: the monitor netdev's transmit function frees every packet
  - Where: `core.c` 745-752

So the Linux monitor path is built for PCIe chips with their own firmware builds. For the SDIO chips of this repo it has no receive path and no channel control.

### 2.2 OpenBSD `bwfm(4)` **[O]**

`bwfm.c` has no monitor mode: its operating modes are station and host AP (`bwfm.c` 492-503, 791-800), `bwfmreg.h` names no monitor command, and the file has no radiotap code. It does pass the promiscuous flag: `bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_PROMISC, ...)` and the `allmulti` variable at 637-638, with the multicast list as `mcast_list` (615-636).

### 2.3 FreeBSD 15.1 net80211 **[S]**

| Piece | What 15.1 has | Where |
| --- | --- | --- |
| capability | `IEEE80211_C_MONITOR`; `ifconfig ... wlanmode monitor` is refused with "monitor mode not supported" (EOPNOTSUPP) when the bit is missing from `ic_caps` | `_ieee80211.h` 484; `ieee80211_freebsd.c` 139-142; `ieee80211.c` 78-85 |
| vap | `ieee80211_monitor_attach()` installs `monitor_vattach()`, which sets `iv_newstate` and `iv_input` | `monitor.c` 63-84 |
| state | `monitor_newstate()` goes to RUN, calls `ieee80211_create_ibss()` on `ic_curchan` and authorizes the BSS node; `ieee80211_proto.c` takes a monitor vap straight to RUN without a scan | `monitor.c` 91-120; `proto.c` 2046-2049 |
| receive | `monitor_input()` counts the packet, calls `ieee80211_radiotap_rx()` and frees it. It expects a whole 802.11 frame, header first | `monitor.c` 125-137 |
| frame feed | a driver passes each received frame to `ieee80211_input_all()` (with RSSI and noise) or `ieee80211_input_mimo_all()` (with `ieee80211_rx_stats` in the mbuf); both copy it to every running vap | `input.c` 104-160 |
| radiotap | `ieee80211_radiotap_attach()` (or `_attachv()`) with a driver-owned receive header (`ic_rh`) and transmit header (`ic_th`) gives each vap a `DLT_IEEE802_11_RADIO` tap; without `ic_rh` there is none. `ieee80211_radiotap_active_vap()` says whether anyone listens | `radiotap.c` 54-61, 112-124, 229-250; `ieee80211_var.h` 873-883; `freebsd.c` 1095-1118 |
| channel | on a running monitor vap `ifconfig wlan0 channel N` calls `ieee80211_setcurchan()` at once, which reaches `ic_set_channel` | `ioctl.c` 2023-2036; `proto.c` 1846-1853 |
| promiscuous | a monitor vap sets `IFF_PROMISC` through `ieee80211_promisc()`; `ic_update_promisc` runs when the first vap needs it. The default is a null function | `ioctl.c` 3601-3620; `ieee80211.c` 336, 831-845; `proto.c` 1841-1845 |
| raw transmit | a frame written to `bpf(4)` reaches `ic_raw_xmit` with `ieee80211_bpf_params` (rate, power, flags) | `output.c` 580-587 |

A driver with `IEEE80211_C_8023ENCAP` hands 802.3 frames to net80211 (`output.c` 272, 309). A monitor vap needs the other form, 802.11 frames with headers, and this is the form `cywfm` never has: the firmware delivers data frames as 802.3 on the BCDC data channel, and `cywfmDataInput()` passes them to `ieee80211_vap_deliver_data()` (`driver/cywfm_datapath.c` 102-169) **[R]**. Management frames reach the module only as firmware events with parsed fields ([hostap-firmware.md](hostap-firmware.md)), not as frames.

### 2.4 What `cywfm` does **[R]**

- `ic_caps` is `STA | HOSTAP | 8023ENCAP | WPA` (`driver/cywfm_wlan.c` 434-435). No `IEEE80211_C_MONITOR`, so net80211 refuses the mode before the module is asked.
- If the bit were set, `driver/cywfm_ifacerule.c` 76-80 would still refuse it, printing `cywfm: wlanmode monitor not supported: sta or hostap`. The header comment (line 15) lists monitor among the refused modes; [multi-vap.md](multi-vap.md) 114 and 203 say the same.
- No `ieee80211_radiotap_attach()` call exists in `driver/`; `ic_update_promisc` is not set (the default null function runs); `ic_set_channel` does nothing (`cywfm_wlan.c` 414-418: "The firmware picks the channel of the network it joins").
- `ic_raw_xmit` frees every frame and counts it in `rawDropped` (`cywfm_wlan.c` 403-412).
- The module sends `allmulti` and `mcast_list` (`driver/cywfm_mcast.c` 73-84) and never the promiscuous command 10.

This list is the state before the monitor interface (section 8) and still holds with `hw.cywfm.monitor` 0. With 1 or 3, the capability bit, the vap rule, the radiotap attach and `ic_set_channel` change as section 8 says (compiled on the Pi 4 for `mmcbr` and `sdiob` (FreeBSD 15.1 tree); ran, section 8.10).

## 3. Verdict per level

### (a) True monitor mode: all frames on a channel, with radiotap

- Pi 4 / Pi 5: **Possible on the Pi 4, with a frame format of its own.** The variables `monitor` and `rtap` are unsupported and no `cap` word offers it, but command 107 answers 0 on the Pi 4 (M2) and frames arrive after `SET_MONITOR` (runs mon3 and mon4, 8.11, measured).
- Zero 2 W: **Possible.** The variable `monitor` answers -23 though the build tag names it, but the command `GET_MONITOR` (107) is accepted and answers 0 (M2 **[R]**). M3 answered (section 7.5, measured): `SET_MONITOR` 1 and 3 are accepted and frames of other stations reach the host, as bare 802.11 frames behind a 4-byte BCDC header. M4 answered which channel they come from and how it is set (8.6, 8.10 U7). The escan message is unexplained **[U]**.

Beyond M2, three things needed a chip run: that frames arrive at the host (M3), over which channel and in which format (802.11 frame, firmware receive header, or radiotap), and how the channel is chosen (M4). Linux shows none of them for SDIO. The Zero 2 W and the Pi 4 answered them (sections 7.5, 8.10 and 8.11).

### (b) Lesser things that may be reachable

- promiscuous reception while associated
  - What it needs: command `SET_PROMISC` (10) and the `allmulti` variable, as `brcmfmac` and `bwfm` send them (`core.c` 195-206 **[L]**; `bwfm.c` 637-638 **[O]**); `ic_update_promisc` in the module. Linux turns the ARP and ND offloads off in this mode ([fw-offloads.md](fw-offloads.md), line 39). `brcmfmac` treats an error -EBADE as "unsupported by older chips"
  - Verdict: The command is a set, so `fw_get` refuses it (sysctl.md). Whether the chips honour it, and what extra frames they pass (unicast to other stations on the same channel, which is all a station could ever see) is **[U]** (M5). A STA vap would show them as 802.3 and nothing more
- radiotap on the frames of the own association
  - What it needs: `ieee80211_radiotap_attach()` with a header carrying fields the module knows: channel and the RSSI/noise it already reads (`cywfm_link.c`)
  - Verdict: Possible in the module alone. The 802.11 header would be **rebuilt**: the firmware gives 802.3, so addresses, frame control, sequence number and FCS would be made up, and rate and time stamp would be fixed or absent. A `tcpdump -i wlan0 -y IEEE802_11_RADIO` would show synthetic frames. This is not monitor mode and must not be named so. No caller exists, so none is written **[U]** whether it is wanted
- probe requests and management frames the firmware already reports
  - What it needs: event 44 (`PROBREQ_MSG`) and 72 (`P2P_PROBEREQ_MSG`) carry a frame; event 75 (`ACTION_FRAME_RX`) carries an action frame body (`fweh.h` 68, 92, 95; [p2p.md](p2p.md), section 1.1) **[L]**
  - Verdict: The module's event table has none of the three (`driver/cywfm_event.h` 87-109). Whether the chips send them, and with what payload, depends on the event mask (`event_msgs`, `driver/cywfm_evhandlers.c` 271-287) and the firmware **[U]** (M6). Delivery would be to a counter or the log: net80211 has no path to userland for received management frames ([p2p.md](p2p.md), section 2)
- raw transmit (injection)
  - What it needs: `ic_raw_xmit` sends the frame
  - Verdict: Not possible. The firmware sends its own management frames; only `actframe` accepts a frame body, with a channel ([p2p.md](p2p.md), section 1.1) **[L]**. Linux drops injection on its monitor interface too (`core.c` 745-752)

### (c) Outside the module

Facts only:

- Monitor frames from an SDIO chip need firmware that sets a delivery path and a header format the host can read. Stock firmware of these two chips offers none that was found. A change of firmware is not in scope of this repository and none is proposed.
- net80211 has everything a driver needs for monitor mode (section 2.3); no kernel change is needed for the host side.

## 4. What could be implemented

Monitor mode itself is implemented behind `hw.cywfm.monitor` (section 8). The two lesser items of (b) are small and need no firmware support, but neither was asked for and no caller exists, so they stay in this document. If the owner wants either later, the steps are in section 5.

## 5. Steps for a later task

1. **Settle M2 first** (one build, board session): add 107 to `getCmds` in `driver/cywfm_fwprobe.c` and a case to `test_fwprobe.c`; read on both chips. **Done on the Zero 2 W: 107 answers 0, so monitor mode is not closed there and README stays as it is; the Pi 4 answers 0 as well** (an errno 45 or a firmware error on both chips would have closed it).
2. **Only if 107 answers:** M3 and M4 in a board session with the owner. Needs a command 108 write, which `fw_get` forbids, so a guarded debug tunable (off by default) that sets monitor 3 and logs every data channel frame header that is not 802.3. No net80211 code before frames are seen. **Code done for the M3 probe (compiled for `mmcbr`): section 7. It ran on the Zero 2 W (7.5).**
3. **Only if frames arrive:** (written, section 8, run on the Zero 2 W only; promiscuous mode is not part of it) `IEEE80211_C_MONITOR` in `ic_caps`; allow `IEEE80211_M_MONITOR` in `cywfm_ifacerule.c` (one vap, alone, not beside a station); `ieee80211_radiotap_attach()` with a receive header of flags, channel, signal and noise; `ic_set_channel` sending the chanspec (needs the interface down or the firmware's own channel command); a path from the data channel to `ieee80211_input_mimo_all()`; `ic_update_promisc`; clean exit sending `SET_MONITOR` 0.
4. **Promiscuous mode on the own association** (independent of the above): `ic_update_promisc` sending command 10 and `allmulti` (M5), ARP/ND offloads switched off while it is on ([fw-offloads.md](fw-offloads.md)). Radiotap there is synthetic and documented as such.

## 6. Unverified, and the probes

All reads, for a board session with the owner's consent, except where marked.

- M1: the `cap` words on the chips lack `monitor` and `rtap`: **Settled on the Pi 4 and the Zero 2 W:** `sysctl hw.cywfm.fw_get=cap` (a module whose first read buffer is too short answers errno 55); neither answer has the words (section 1). Both answers lack `amsdutx`, which the word lists taken from the firmware files have. Open for the Pi 5 only: the same command there
- M2: the command 107 answer (`GET_MONITOR`): 107 is in `getCmds`. `sysctl hw.cywfm.fw_get=107` then `sysctl hw.cywfm.fw_get` (a 4-byte word; 0 means off, an error 45 or a firmware error means the command is unsupported). A get does not switch anything. **Zero 2 W (BCM43430, firmware 7.45.96.s1): `cmd 107: 4 bytes, word 0`, read twice, control `cmd 1: word 0x2`. Pi 4 (CYW43455, firmware 7.45.286): `cmd 107: 4 bytes, word 0`, read twice, control `cmd 1: word 0x2`.** A word 0 means the chip knows the command and monitor is off; it does not show that command 108 works
- M3: frames reach the host after `SET_MONITOR`: not read-only. The code is the M3 probe: `hw.cywfm.mon_probe=1` and `hw.cywfm.mon_set` (section 7). **Run on the Zero 2 W (measured): yes**, with 1 and 3, section 7.5. Not run on the Pi 4 or the Pi 5. Procedure and the meaning of each outcome in section 7.3
- M4: how the channel is set, and in which header the frames come: the same build; `fw_get=chanspec` before and after, and the first 48 bytes of each frame the probe counts (section 7.3, steps 3 and 4). Answered on the Zero 2 W: bare 802.11 after a 4-byte BCDC header, with its FCS and a signal over bytes 2-3 (7.5, 8.2, 8.3), and the channel set while up (8.10, U7). The M4 code and its probes U1-U10 are in section 8; U1-U9 ran on the Zero 2 W, U10 is open
- M5: command 10 accepted, and the frames it passes: a debug build that sends command 10 and counts frames the module receives that are not addressed to the board. Needs a second station on the same channel sending to a third address. Not proposed until a user asks
- M6: events 44, 72, 75 reach the host: needs the event mask changed (`cywfm_evhandlers.c` 271-287) and a counter; probe request from a phone nearby. Read `event_msgs` first with `sysctl hw.cywfm.fw_get=event_msgs/x`
- wlc_monitor module, escan message: cannot be read from outside the firmware; strings only. Stays open

## 7. Probe M3: the code and the board procedure

**Compiled for `mmcbr` on the Pi 4 (FreeBSD 15.1-RELEASE, no warnings). It ran on the Zero 2 W (7.5), so command 108 has gone to that chip and to no other.** Code: `driver/cywfm_mon.c` (sysctls, commands, receive hook), `driver/cywfm_monprobe.c` (rules and frame classes, host-tested in `tests/test_monprobe.c`). It is a diagnostic. Nothing of it reaches net80211, and `fw_get` stays read-only: 108 is not in its list.

### 7.1 What the code does

- tunable `hw.cywfm.mon_probe`: loader tunable, 0 by default, read at load. With 0 nothing in this section happens: no command, no log line, no receive change. Every write of `mon_set` answers `EPERM` without a log line. A monitor vap (`hw.cywfm.monitor`, section 8) sends the same command through the same function and arms the same hook; without `mon_probe` 1 it logs no line per frame
- control `hw.cywfm.mon_set`: write 0, 1 or 3 (1 for the probe, 3 is what Linux sends). It sends command 108 with that 32-bit little-endian word, then reads command 107 back. Both answers go to the log (`cywfm: mon_set by hand: SET_MONITOR 1: errno E, firmware status S; GET_MONITOR: errno E, 4 bytes, word W`) and to `hw.cywfm.mon_status`. A second line gives the counters so far. Reading `mon_set` gives the last value sent
- refusals (no command sent, `mon_probe=1` only, one log line): `EINVAL` for a value other than 0, 1, 3; `ENXIO` during unload; `ENETDOWN` while the interface is down (no vap up, so the radio is down); `EBUSY` for 1 or 3 while an access point BSS runs (`ap_running` 1). 0 is never refused for the access point: it is the way back
- armed: from the first write of 1 or 3 (armed before the command goes out) until the firmware takes a 0 without error. `hw.cywfm.mon_on` shows it. A 0 the firmware refuses leaves the probe armed
- way back: an armed probe sends 108 0 by itself when the radio goes down (`ic_parent`, before `DOWN`, logged `mon_set interface down: ...`) and at unload (first step of `cywfmStop()`, while the poll thread still runs, logged `mon_set unload: ...`). Set, way back and unload hold one lock, so they never overlap
- receive: while armed, each data channel payload is classified before `cywfmDataInput()` looks at it (table 7.2). Unarmed, the hook returns at once and the receive path is the one without the probe. With a monitor vap, classified frames that are 802.11 go to it instead of being dropped (section 8.9)

An access point started while the probe is armed does not disarm it. Do not start one during the probe.

### 7.2 Frame classes while armed

Where the normal path drops data channel frames: `cywfmDataRxPacket()` (`driver/cywfm_data.c`) refuses a payload shorter than its headers, one whose BCDC data offset points past it, one with a packet above 1518 bytes, and one of the firmware event type. Those are counted in `rx_drop.short`, `.header`, `.long`, `.event` and their BCDC header is logged for the first few frames after a load. Everything else is passed to net80211 as 802.3. The BCDC version is read and not checked, so a frame with another version is passed too. An 802.11 frame read as 802.3 passes as well when it is at most 1518 bytes: the bytes in the place of the EtherType are part of the second address. Frames on other SDPCM channels are counted in `rx_other`, and aggregates with `glom_rx=0` in `rx_glom`. Neither reaches `cywfmDataInput()`.

| Class | Rule | What happens | Counter |
| --- | --- | --- | --- |
| 802.3 | BCDC version 2, the header checks pass, destination this station's address or a group address | normal path, unchanged | none |
| refused | the header checks refuse it | logged by the probe, then the normal path drops and counts it in `rx_drop` as before | `mon_rx.refused` |
| not BCDC | version bits (flags bits 4-7) not 2 | logged, dropped by the probe | `mon_rx.not_bcdc` |
| not ours | the checks pass, destination neither this station nor a group address | logged, dropped by the probe. An 802.11 frame lands here: its first byte is frame control with protocol version 0, which never has the group bit | `mon_rx.not_ours` |

`mon_rx.bytes` sums the counted payloads and `mon_rx.unlogged` counts those beyond the log rate. A log line is `cywfm: mon rx <class>[: reason]: N bytes, bcdc flags 0x.. prio 0x.. flags2 0x.. offset N words, K not logged before; <first 48 bytes in hex>`, at most 8 lines per second. The hex starts with the 4-byte BCDC header. **The lines hold the addresses of other stations: mask them before a log is shared.**

### 7.3 Board procedure (owner's consent, serial console attached)

Run from the serial console, not over a Wi-Fi ssh session: the probe may cut the board's own connection. On the Pi 4 the only way in besides the console is Wi-Fi.

1. Check that the board is free. Copy the module of the commit to a directory of its own (`<dir>` below).
2. `kenv hw.cywfm.mon_probe=1`, then `service netif stop wlan0`, `ifconfig wlan0 destroy`, `kldunload cywfm`, `kldload <dir>/driver/cywfm.ko`, `ifconfig wlan0 create wlandev cywfm0 country GB`, `service netif start wlan0`. Wait for the association (`ifconfig wlan0` shows `status: associated`) and ping the gateway once.
3. Before: `sysctl hw.cywfm.version hw.cywfm.mon_probe hw.cywfm.mon_on hw.cywfm.mon_rx hw.cywfm.rx_data hw.cywfm.rx_other hw.cywfm.rx_glom hw.cywfm.rx_drop hw.cywfm.ev_frames hw.cywfm.rx_packets`; `sysctl hw.cywfm.fw_get=107` and `sysctl hw.cywfm.fw_get` (expected word 0); `sysctl hw.cywfm.fw_get=chanspec` and `sysctl hw.cywfm.fw_get`.
4. `sysctl hw.cywfm.mon_set=1`, then `sysctl hw.cywfm.mon_status`. Wait 30 s with a ping to the gateway running (`ping -c 30`). Read the step 3 values again, `fw_get=chanspec` again, and `dmesg | grep 'cywfm: mon'`.
5. `sysctl hw.cywfm.mon_set=0`, then `sysctl hw.cywfm.mon_status hw.cywfm.mon_on` (expected `mon_on` 0, `GET_MONITOR` word 0).
6. Only if step 4 was accepted and showed nothing: steps 4 and 5 with 3 instead of 1.
7. Way back, in this order of preference: `sysctl hw.cywfm.mon_set=0`; `ifconfig wlan0 down` (sends 0 by itself); `kldunload cywfm` (sends 0 first). The load power-cycles the chip (`manage_pins=1`, Pi 4 and Zero 2 W), so the next load starts from a clean chip whatever state the firmware was left in. Then restore the board in place, starting with `kenv -u hw.cywfm.mon_probe`, and mask the log before sharing it.

- `SET_MONITOR 1: errno 45` (or another errno) with a firmware status, and `GET_MONITOR` word 0: the firmware refuses 108: M3 closed for this chip, no monitor mode with this firmware. Section 3 (a) becomes "not possible" for it
- `errno 0`, `GET_MONITOR` word 1 (or 3), all `mon_rx` 0, `rx_other`, `rx_glom`, `ev_frames` moving as in step 3: the firmware takes the command and sends nothing more over SDIO: no frames to build monitor mode on. Closed in practice
- `errno 0`, `mon_rx.not_ours` or `.not_bcdc` growing: frames arrive. The bytes after the BCDC header (and after `offset` words) tell the format: frame control first (`80 00` beacon, `40 00` probe request, `08 ..` data) is a bare 802.11 frame; `00 00` and a 16-bit length is a radiotap header; anything else is likely the firmware's receive header (Linux: `wlc_d11rxhdr`, `MONITOR_FMT_HW_RX_HDR`). That opens M4 and section 5, step 3
- `mon_rx.refused` growing, with reason "packet above the limit" or "shorter than the headers": frames arrive and do not fit 802.3: read the hex the same way
- `rx_other` or `rx_glom` growing faster than in step 3: something arrives on another SDPCM channel; the probe counts but does not log those. A follow-up probe would log them
- the ping stops, or the association drops: monitor mode on this firmware leaves the station; note it, go back (step 7)
- `cywfm: the firmware reports a halt (trap)`, or no answer (`errno 60`): the firmware does not survive 108: reload the module (step 7, unload); the chip is power-cycled at load

The Zero 2 W gave the third outcome (frames arrive, 7.5). What was built on it is in section 8 (M4); its board runs zm1 and zm2 are in 8.10.

### 7.5 Result on the Zero 2 W

Measured, FreeBSD 15.1 GENERIC `mmcbr`, station associated at 2.4 GHz, steps 1 to 5 of 7.3 with a separate load for each mode. `SET_MONITOR` 1 and 3 are accepted (errno 0, firmware status 0) and `GET_MONITOR` reads back the word set. Frames of other stations arrive over the BCDC data channel: the third outcome of 7.3. The logged frames start with `20 00 00 00` (the BCDC header, flags 0x20, offset 0) and then a frame control field: `80 00` is a beacon and `c4 00` a CTS in the lines read. The counted frames were beacons, RTS, CTS, block ack, ACK, data and probe responses. The link stayed associated and no firmware halt was logged. Setting the command back to 0 ends it (errno 0, word 0). This opens step M4 of 7.3 and section 5, step 3.

Not known: what the two bytes after the frame control are (first inferred to be the duration; the monitor interface runs show a signal level, 8.3). Mode 2 was not tried. Not run on the Pi 4 or the Pi 5.

### 7.4 Linux `brcmfmac` re-read for the M3 probe **[L]**

Re-read from `master` at `4f069ab1ec24` (the files fetched raw; line numbers of that commit).

- `BRCMF_C_GET_MONITOR` 107, `BRCMF_C_SET_MONITOR` 108: `fwil.h` 54-55
- 108 takes one 32-bit word, little endian: `brcmf_fil_cmd_int_set()` puts `cpu_to_le32(data)` into a 4-byte buffer and sends it with the set flag: `fwil.h` 86-96
- `brcmf_net_mon_open()`: reads 107 first and fails with `-EEXIST` when it is not 0, then sends 108 with **3**; a failed 108 is only logged and returned: `core.c` 702-726
- `brcmf_net_mon_stop()`: sends 108 with 0: `core.c` 728-743
- PCIe message ring: the receive-complete entry has a `flags` field; `(flags & 0x07) == 0x02` (`BRCMF_MSGBUF_PKT_FLAGS_FRAME_802_11`, 802.3 is `0x01`) sends the buffer to the monitor interface (`brcmf_netif_mon_rx()`); without a monitor interface it is logged "Received unexpected monitor pkt" and freed: `msgbuf.c` 62-65, 1207-1217
- the frame's form: with `MONITOR_FMT_RADIOTAP` (`rtap` in `cap`) the firmware's buffer as it is; with `MONITOR_FMT_HW_RX_HDR` a `wlc_d11rxhdr` plus 2 pad bytes (`RXS_PBPRES`) plus the PHY header are cut, an empty radiotap header goes on and 4 bytes at the end are cut; otherwise only the empty radiotap header and the 4-byte cut: `core.c` 434-476
- BCDC (the SDIO and USB data header): flags bits 4-7 version 2, bit 2 good receive checksum, bit 3 checksum needed, priority bits 0-2, flags2 bits 0-3 interface, data offset in 32-bit words. `brcmf_proto_bcdc_hdrpull()` refuses a version other than 2 ("non-BCDC packet received") and has no monitor or 802.11 mark: `bcdc.c` 47-55, 64-75, 281-331
- `sdio.c`, `bcdc.c`, `fwsignal.c` contain no reference to monitor mode (`monitor`, `mon_rx`, `mon_if`): the three files, searched whole

What of this can apply to SDIO: the command and its argument do, since they are control commands and go the same way on every bus. The frame mark does not: it is a field of the PCIe message ring entry, and BCDC has no such field. Linux has no path that would take an 802.11 frame from SDIO. So if the chips send monitor frames over SDIO at all, nothing read says how they are marked. That is why the probe classifies by content (version bits, destination address, length) and logs the bytes. Monitor value 1 against 3: Linux sends 3, and no source read says what the bits mean **[U]**.

## 8. M4: the monitor interface

Build:

- It builds without an error or a warning on the Pi 4 against the FreeBSD 15.1 tree `/root/src151/sys`, once with `CYWFM_BUS=mmcbr` and once with `CYWFM_BUS=sdiob` (both ending in `rc=0`), and on the Zero 2 W against its `/usr/src/sys`.
- The FCS change after zm2 (8.3) is host-tested and, since `0.22.2-t78`, compiled for `mmcbr` and `sdiob` on the Pi 4 (0 errors, 0 warnings).

Runs:

- **It ran on the Zero 2 W: run zm1 (`0.22.0-t76`) and run zm2 (the FCS and signal change of 8.2), both measured, results in 8.10.** The FCS change after zm2 (8.3) ran there too (U4).
- It ran on the Pi 4 (8.11, 8.12), built for `mmcbr` and `sdiob` without a warning.

Code and tests:

- The frame parser and the radiotap header builder are host-tested (`tests/test_monframe.c`, 100 % of lines and branches of `driver/cywfm_monframe.c`, `driver/cywfm_monhdr.c` and `driver/cywfm_monrtap.c`).
- The chip table picks one of two frame formats (8.11): the bare frame of 8.2 and 8.3 for the BCM43430 family, a 64-byte receive status header for the CYW43455.
- The kernel side is `driver/cywfm_monvap.c`, with hooks of a few lines in `cywfm_mon.c`, `cywfm_wlan.c`, `cywfm_ifacerule.c`, `cywfm_wlstate.c` and `cywfm_assoc.c`.
- All of it sits behind the loader tunable `hw.cywfm.monitor`, 0 by default.

Use: capture with `tcpdump -i wlan0 -y IEEE802_11_RADIO`; a plain `tcpdump -i wlan0` opens the interface's Ethernet tap, the default link type of every net80211 interface, and captures 0 frames (measured; why: 8.1, bpf default). With `-y IEEE802_11_RADIO` the capture holds the frames, 20 of 20 requested frames, twice, on the Zero 2 W.

This section also uses **[W]**: FreeBSD `releng/15.1` `sys/net80211`, fetched from the web because no 15.1 tree was on the machine this was written on (`conf/newvers.sh` 53-54: `REVISION="15.1"`, `BRANCH="RELEASE-p7"`). Line numbers are those of that fetch. The [S] tree on the Pi 4 is `RELEASE` without patches, so its lines may differ a little.

### 8.1 How net80211 offers monitor mode to a driver **[W]**

- capability
  - What 15.1 does: `ieee80211_opcap[IEEE80211_M_MONITOR]` is `IEEE80211_C_MONITOR`; a vap of a mode whose bit is not in `ic_caps` is refused before the driver is asked
  - Where: `ieee80211.c` 78-85
- monitor vap
  - What 15.1 does: `ieee80211_monitor_attach()` (from the protocol attach) installs `monitor_vattach()`
  - Where: `ieee80211_monitor.c` 64, 80; `ieee80211_proto.c` 300
- state
  - What 15.1 does: `monitor_newstate()` (com lock held) goes to RUN, calls `ieee80211_create_ibss()` on `ic_curchan` when coming from INIT, and authorizes the BSS node. No scan, no frame goes out
  - Where: `ieee80211_monitor.c` 91-120
- receive
  - What 15.1 does: `monitor_input()` counts the packet on the interface, calls `ieee80211_radiotap_rx()` when `ieee80211_radiotap_active_vap()` says someone listens, and frees the mbuf
  - Where: `ieee80211_monitor.c` 125-137; `ieee80211_var.h` 879-883
- feed
  - What 15.1 does: `ieee80211_input_all()` stores RSSI and noise in the mbuf and calls `ieee80211_input_mimo_all()`, which skips vaps in INIT and gives the frame (a copy when more vaps follow) to each vap's `iv_input` with its BSS node
  - Where: `ieee80211_input.c` 104-163
- radiotap attach
  - What 15.1 does: `ieee80211_radiotap_attach()` is `_attachv()` without vendor fields. It writes `it_len` (rounded up to 4) and `it_present` into the driver's transmit and receive headers, keeps pointers to them in `ic_th` and `ic_rh`, and finds the channel field; without one it prints `no tx channel` or `no rx channel`
  - Where: `ieee80211_radiotap.c` 54-108
- radiotap per vap
  - What 15.1 does: `ieee80211_radiotap_vattach()`, called from `ieee80211_vap_setup()`, attaches a `DLT_IEEE802_11_RADIO` tap only when `ic_th` and `ic_rh` are both set, so the headers must exist before the first vap
  - Where: `ieee80211_radiotap.c` 112-123; `ieee80211.c` 668
- radiotap channel
  - What 15.1 does: `ieee80211_radiotap_chan_change()` writes frequency and flags of `ic_curchan` into the channel field; the driver does not fill it
  - Where: `ieee80211_radiotap.c` 163-175
- radiotap tap
  - What 15.1 does: `ieee80211_radiotap_rx()` puts `ic_rh` (`it_len` bytes) in front with `bpf_mtap2()`
  - Where: `ieee80211_radiotap.c` 229-247
- bpf default
  - What 15.1 does: each vap's ifnet has two taps, `DLT_EN10MB` from `ether_ifattach()` on `if_bpf` and `DLT_IEEE802_11_RADIO` on `iv_rawbpf`. `BIOCSETIF` binds a descriptor to the tap at `&ifp->if_bpf`, the Ethernet one, for every vap of every driver; the radiotap tap needs `BIOCSDLT` (`tcpdump -y`). A driver could change the default only by replacing the ifnet's own tap, which net80211 owns; `cywfm` does not
  - Where: `ieee80211.c` 668, 710; `if_ethersubr.c` 1008; `ieee80211_radiotap.c` 119-121; `bpf.c` 1595, 2091-2112, 2788-2792
- detach
  - What 15.1 does: `ieee80211_radiotap_detach()` is empty
  - Where: `ieee80211_radiotap.c` 110-113
- channel
  - What 15.1 does: `ifconfig wlan0 channel N` on a monitor vap: with the interface up and running, `ieee80211_setcurchan()` sets `ic_curchan` and queues `ic_chan_task`; otherwise only `ic_curchan` is set. The task (`update_channel()`) calls `ic_set_channel`, then updates the radiotap channel
  - Where: `ieee80211_ioctl.c` 2000-2040; `ieee80211_node.c` 842-846; `ieee80211_proto.c` 1849-1855

### 8.2 What the chip gives per frame (Zero 2 W, format BARE)

This section and 8.3 describe the BCM43430 family (the Zero 2 W's 43436s). The CYW43455 of the Pi 4 and Pi 5 puts a receive status header in front of each frame: 8.11.

- After `SET_MONITOR` 1 or 3 the Zero 2 W firmware hands frames over the BCDC data channel: the header `20 00 00 00` (version 2, priority 0, interface 0, data offset 0), then frame control (`80 00` beacon, `c4 00` CTS in the lines read): measured (7.5)
- So no radiotap header comes first (it would start with `00 00` and a length), and no firmware receive header sits in front of frame control. Linux strips such a header only in its `MONITOR_FMT_HW_RX_HDR` form (`wlc_d11rxhdr`, 2 pad bytes, PHY header): measured as above; **[L]** `core.c` 434-476
- The BCDC header has no field for RSSI, rate or channel: version, checksum bits, priority, interface, data offset: **[L]** `bcdc.c` 47-55, 64-75
- Linux has no SDIO monitor path to compare with; OpenBSD `bwfm` has no monitor mode: **[L]** 7.4; **[O]** 2.2
- The frame ends with its FCS: ACK and CTS are 14 bytes, `mon.ctl14` 192 against `mon.ctl10` 0; every control frame is 4 bytes longer than the standard: measured, zm1; zm2: `ctl14` 761, `ctl10` 0
- The last 4 bytes are the FCS of the frame as the sender sent it. Every captured frame verifies once bytes 2-3 hold the right value, which a search over the 65536 values finds, and exactly one value fits each frame: 1087 of 1087 in zm1, 2193 of 2193 in zm2. With the bytes as the firmware gave them, 0 of 1087 verify in zm1. So the firmware changes bytes 2-3 and nothing else (8.3): measured, captures p2.ch11 and p4.ch11 (zm1), p1.c20 and p1.c10v (zm2)
- No trailer after the FCS: no ACK or CTS of a length other than 14: measured, zm1
- No rate, noise or time stamp per frame: nothing in the bytes read carries them; the signal is in bytes 2-3 (8.3)

So the receive radiotap header carries flags, the channel net80211 set, and the signal in dBm of 8.3 (`driver/cywfm_monrtap.c`). In zm2 the flags had `FCS` (0x10) set. Since the change of 8.3 that followed zm2 the driver leaves the FCS out of the frame and the flags are 0 for this format (compiled on the Pi 4, not run on the Zero 2 W). Since 8.11 the header has a rate byte as well, which this format never fills:

| Bytes | Field | Notes |
| --- | --- | --- |
| 0-3 | version 0, pad, length 16 | |
| 4-7 | present: FLAGS (bit 1), RATE (bit 2), CHANNEL (bit 3), DBM_ANTSIGNAL (bit 5) | announced at attach; per frame bit 2 and bit 5 are cleared when the frame has no rate or no signal. The transmit header has bits 1 and 3 only |
| 8 | flags | 0 for BARE (0x10, FCS, in zm2); 0x10 for RXSTS (8.11) |
| 9 | rate, 500 kbit/s | RXSTS only. A 1-byte field; CHANNEL is 2-byte aligned and stays at 10 with or without it |
| 10-13 | frequency, channel flags | written per frame by the poll thread only: the channel set (a word the channel task publishes), or for RXSTS the frame's own chanspec (8.11, 8.12) |
| 14 | signal, int8 dBm | 1-byte aligned; after CHANNEL, as radiotap orders fields by bit |
| 15 | pad | `ieee80211_radiotap_attachv()` rounds the length up to 4 |

`ieee80211_radiotap_attach()` takes the present word once, writes it and the rounded length into the driver's header and works out the offset of the channel field from it (**[S]** read on the Zero 2 W, `/usr/src/sys/net80211/ieee80211_radiotap.c` 53-104, `radiotap_offset()` 346-373). After that net80211 reads `it_present` only to pick CHANNEL or XCHANNEL on a channel change (163-181), and the bpf tap copies `it_len` bytes of the header in front of each frame (229-247). So the present word may change per frame as long as the channel field does not move.

The signal field comes after the channel field, so clearing bit 5 for one frame moves nothing and the length stays 16. The driver does that for a frame whose bytes 2-3 are not a signal in range (8.3): that frame announces no signal, and byte 14 holds a 0 that no reader takes.

The poll thread writes byte 14 and bit 5 just before `ieee80211_input_mimo_all()`, which runs the tap. Since 8.12 it writes bytes 10-13 there too and is the only writer of the receive header.

Measured in zm2: `tcpdump` printed `-NNdBm signal` on 981 of 981 frames of a 20 s capture, and on 1198 of 1212 frames of a 10 s capture, where the other 14 had bytes 2-3 at 0.

### 8.3 Bytes 2-3: a signal level, not the duration

In an 802.11 header, frame control is followed by Duration/ID (2 bytes) and then address 1. The layout holds: `mon.beacon_odd` stayed 0 of 198 beacons in zm1 (address 1 of every beacon at bytes 4-9 is broadcast), and 0 of 393 in zm2. The two bytes are not the duration, though (measured, zm1): read as a little-endian int16 they lie between -98 and -66 on every frame (beacons -85 to -80), where a beacon's duration is 0. The firmware writes over the duration a value that fits a signal level in dBm per frame. That it is the received signal strength is an inference from its range and spread; no source read says so.

The FCS of the four captures was checked on the host (measured). A script (not in the repo) took each frame's last 4 bytes as a CRC-32 and asked which value of bytes 2-3 makes it verify. The CRC is linear in those 16 bits, so the answer comes from one CRC and a small GF(2) solve per frame, the same as trying all 65536 values. Captures p2.ch11 and p4.ch11 (zm1) hold bytes 2-3 as the firmware gave them; p1.c20 and p1.c10v (zm2) hold them as the driver of 8.2 left them (0 when a signal was taken from them). None was cut: snap length 262144, captured length equal to the original length on all 3280 frames.

| Class | zm1 frames | zm1 verify as received | zm1 verify with 0 | zm1 verify only with a searched value | zm2 frames | zm2 verify as captured (0) | zm2 verify only with a searched value | never |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| beacon | 281 | 0 | 281 | 0 | 302 | 302 | 0 | 0 |
| probe request | 35 | 0 | 35 | 0 | 10 | 10 | 0 | 0 |
| probe response | 140 | 0 | 0 | 140 (314 µs) | 117 | 0 | 117 (314 µs) | 0 |
| other management | 27 | 0 | 0 | 27 (314 µs) | 25 | 7 (action without ACK) | 18 (314 µs) | 0 |
| ACK | 216 | 0 | 214 | 2 | 464 | 434 | 30 | 0 |
| block ack | 14 | 0 | 14 | 0 | 72 | 43 | 29 | 0 |
| block ack request, NDP announcement | 2 | 0 | 0 | 2 | 9 | 0 | 9 | 0 |
| RTS | 18 | 0 | 0 | 18 | 404 | 0 | 404 | 0 |
| CTS | 9 | 0 | 0 | 9 | 143 | 0 | 143 | 0 |
| data, group address | 114 | 0 | 114 | 0 | 150 | 150 | 0 | 0 |
| data, unicast | 4 | 0 | 0 | 4 (60 µs) | 14 | 0 | 14 (60 µs) | 0 |
| null data | 137 | 0 | 0 | 137 | 269 | 0 | 269 | 0 |
| QoS data (all unicast) | 56 | 0 | 0 | 56 | 137 | 0 | 137 | 0 |
| QoS null | 34 | 0 | 0 | 34 (314 µs) | 77 | 0 | 77 (314 µs) | 0 |
| all | 1087 | 0 | 658 | 429 | 2193 | 946 | 1247 | 0 |

No frame verifies with two values and none with no value. Since every frame verifies with only bytes 2-3 changed, no other byte was altered (a change elsewhere would leave a wrong CRC, short of a 1 in 65536 chance per frame): not the retry bit, sequence control, QoS control, the length or the place of the FCS. Splitting the classes further by protected, retry, to and from DS, more data, HT control and the A-MSDU bit changes nothing. The searched values are durations a sender would write: 314 µs on every management frame and QoS null that needed one, 60 µs on unicast data, 44 to 314 µs on QoS data, and values that vary from frame to frame on RTS and CTS, as a NAV does. So the FCS covers the sender's duration, and a frame verifies with 0 only when that duration was 0 (beacons, probe requests, group data, most ACKs and block acks).

QoS data is explained by this. In zm1 it verified 0 of 56 with 0, because QoS data in both runs is unicast and its duration is not 0. Plain data (subtype 0) was 69 of 73 in zm1: those 69 frames are group-addressed, and their duration is 0. The 14 frames of zm2 whose bytes arrived as 0 had a duration of 48 µs (9) and 84 µs (5). RTS, CTS, null data and probe responses are shown too: each frame verifies with one searched duration (the counts above).

The firmware also writes 0 over the duration: 9 QoS data frames in zm1 and 14 in zm2 had 0 in bytes 2-3 and a real duration of 48 or 84 µs. In zm1, 0 of 1087 frames had the sender's duration in bytes 2-3. So the two bytes never carry the duration on this firmware.

On the Raspberry Pi 3 Model B (43430, bare format, `hw.cywfm.monitor` 1, `tcpdump -e` on 3 channels of 5 s, 20 runs; measured) 56 of about 8940 frames printed no `dBm signal`. All were QoS data frames of the channel of the own access point. Cause (read in source, `cywfmMonFrameParse()` in `driver/cywfm_monframe.c`, with the 0 values above measured on the Zero 2 W): the firmware wrote 0 into bytes 2-3 of those frames, 0 is outside -128 to -1, so the frame announces no signal and counts in `mon.no_signal`. The firmware gives no other signal for the frame in the bare format (no status header, no repeated value for aggregates), and the driver does not copy the signal of an earlier frame: it would not be a value of this frame. A second run on the Pi 3 B (`0.22.21-t98`; measured): in a 60 s capture on channel 1, 472 of 7197 frames had no `dBm signal`, and `mon.no_signal` rose by 472, the same count to the frame. All 472 were unicast protected QoS data (ToDS 48, FromDS 424); the retry flag was on in 46% of them, against 13% of the 509 unicast QoS data frames that had a signal. So the frames counted in `mon.no_signal` are the frames the capture shows without a signal, and they are a class of QoS data. That the firmware wrote 0 into bytes 2-3 of those frames stays as read in the code above, not measured: the copy given to net80211 has 0 in bytes 2-3 of every frame (below), 7197 of 7197 in the capture, so the capture cannot show what the firmware wrote.

What the driver does with them (`cywfmMonFrameParse()` and `cywfmMonFrameScrub()` in `driver/cywfm_monframe.c`; changed after zm2: host-tested; the module compiled on the Pi 4 in `0.22.2-t78`; not run on the Zero 2 W):

- An int16 between -128 and -1 is taken as the signal: it goes into the radiotap field (8.2) and the frame counts in `mon.signal`. Any other value means no signal: the frame announces none and counts in `mon.no_signal` (in zm2, `mon.no_signal` 37 against `mon.signal` 3108). The range -128 to -1 is that of the int8 radiotap field below 0 dBm. The values seen were -100 to -39 (zm2).
- The copy given to net80211 gets 0 in bytes 2-3 on every frame, with or without a signal, since the firmware wrote over them in every case. A reader sees duration 0; that is not the sender's duration, which is lost.
- The copy given to net80211 ends before the FCS, and the radiotap flags no longer say `FCS`. The FCS is right for the frame the sender sent, not for the frame the firmware hands over, and the driver cannot restore the duration without a CRC per frame in the receive path. With the FCS kept, a reader that checks it would mark 1247 of 2193 frames of zm2 bad although the radio received them whole. Without it, no tool claims a check that the driver knows fails. A frame shorter than its header plus 4 bytes is passed whole, since it has no FCS to strip (an ACK or CTS of 10 bytes, `mon.ctl10`, 0 in both runs). `mon.len_max`, `mon.bytes`, `mon.ctl10` and `mon.ctl14` still count the frame as received, FCS included.

Options weighed: keeping the FCS and the flag (zm2's behaviour) leaves a check that fails on more than half the frames; marking frames with the radiotap flag "bad FCS" (0x40) would call good frames bad and would need the same CRC to choose which; putting the duration back would need a CRC and the solve above per frame in the poll thread of a Zero 2 W, for a field no tool needs. Stripping is the simplest of these that does not mislead.

The Pi 4's firmware hands frames over in another form (U10, 8.11): there the FCS is right on every frame as received and is kept. The Pi 5 has the same chip; every frame of its channel 36 captures carried a signal field, and the FCS was not checked there (measured, [boards.md](boards.md#pi-5-reload-gate-monitor-signal-survey-and-access-point-02221-t98)).

With `mon_probe` 1 the M3 log lines still show the bytes as received: the probe reads the receive buffer, and only the mbuf copy is changed (read in source, not run).

### 8.4 Which frames `mon_rx.refused` counts

Read from the M3 path (`cywfmMonClassify()` in `driver/cywfm_monprobe.c`, `cywfmDataRxPacket()` in `driver/cywfm_data.c` 77-101). A frame counts as `refused` when its BCDC version is 2 and the 802.3 checks refuse it, for one of four reasons:

| Reason | For an 802.11 frame | Likely |
| --- | --- | --- |
| under 14 bytes after the offset | an ACK or CTS without FCS (10 bytes) | no: those are frequent and would have counted in the hundreds |
| data offset past the frame | BCDC byte 3 not 0 | no: every logged header had 0 |
| above 1518 bytes | a long data frame (A-MSDU) or a long beacon | yes: the one reason that fits a few frames in 30 s |
| EtherType `88 6c` | bytes 12-13 are bytes 3-4 of address 2 | no |

The reason that fits a few frames in 30 s is the third: frames above 1518 bytes (inference). zm1 saw `mon.len_max` 630; zm2 ended at 1546 with `mon_rx.refused` 1, one frame above 1518 that the monitor interface took. That fits the inference without proving it. M4 gives frames refused as too short or too long to the monitor interface as well (`cywfmMonToVap()`), and `mon.len_max` shows the longest. Probe: with `mon_probe=1` and `monitor=1`, `mon.len_max` above 1518 while `mon_rx.refused` grows.

### 8.5 Beside a station: one interface at a time

`driver/cywfm_ifacerule.c` allows a monitor vap only with `hw.cywfm.monitor` 1 or 3, and only alone: no vap is created beside it and it is not created beside another (`a monitor interface must be the only one`). The reasons:

- `ieee80211_input_mimo_all()` gives every 802.11 frame to every running vap (8.1). A station vap of this driver works on 802.3 frames (`IEEE80211_C_8023ENCAP`), and its `iv_input` would get the 802.11 frames of other stations.
- The multi-vap rules ([multi-vap.md](multi-vap.md), 2.1) let only an access point join a station, on a second firmware interface. A monitor vap has no firmware interface of its own.
- Linux allows one monitor interface and refuses to turn a station into one (**[L]** `cfg80211.c` 901-962, 1394-1397).
- M3 kept the station associated while monitor was on (measured, 7.5), so the firmware may well allow both. Allowing it here needs a receive path that splits frames by vap, which is not written.

The monitor vap takes slot 0, like a lone station. Its `iv_newstate` wrapper calls net80211's handler directly (`cywfm_wlstate.c`): no join, no link timer, no offload. The join event handler (`cywfmAssocEvent()`) ignores events while the vap is a monitor vap, so a stray firmware link event cannot move it out of RUN.

### 8.6 Channel

`ic_set_channel` (`cywfmWlSetChannel()`) does nothing without a monitor vap. With one, `cywfmMonVapChannel()` sends the `chanspec` variable for `ic_curchan`. The chanspec has the width of the net80211 channel (`cywfmWideChanOf()` and `cywfmWlChanspecBw()`, the access point's path), which is 20 MHz unless `hw.cywfm.ap_wide` is 1 (8.12).

It runs from net80211's channel task and in `ic_parent` before UP, so `ifconfig wlan0 channel 6 up` sets the channel before UP. Each set is counted in `mon.chan_sets`, a refusal also in `mon.chan_errors` and `mon.chan_errno`.

On the Zero 2 W the firmware takes `chanspec` while up with no BSS and the monitor frames follow it (measured, zm1, 8.10 U7). Linux never sets a monitor channel (2.1).

Probe: `ifconfig wlan0 channel 1`, wait 10 s, `channel 11`, wait 10 s; after each read `mon.chan_errno`, `fw_get=chanspec`, `mon.chan_same` and `mon.chan_other`. If the firmware refuses a set while up, the next step would be a DOWN, chanspec, UP cycle in `cywfmMonVapChannel()`; that is not written.

### 8.7 Start and stop

Every step has its mirror, and the way back works after a start that failed half-way:

- `IEEE80211_C_MONITOR` in `ic_caps`
  - Where: `cywfmMonVapCaps()`, before `ieee80211_ifattach()`
  - Mirror: none needed: the com is cleared at the next attach
- radiotap headers (static storage), `cywfmMonIc`
  - Where: `cywfmMonVapAttach()`, after `ieee80211_ifattach()` and before any vap
  - Mirror: `cywfmMonVapDetach()` after `ieee80211_ifdetach()`; net80211's radiotap detach is empty (8.1)
- `cywfmMonVapOn`
  - Where: vap create, after the vap is entered
  - Mirror: vap delete, first, before its `NET_EPOCH_WAIT()`
- chanspec
  - Where: `ic_parent`, before UP; `ic_set_channel`
  - Mirror: none, a known property: the vap destroy leaves the firmware on the monitor channel. The next use sets its own: a station join sends the chanspec of the chosen network in its join parameters (`driver/cywfm_assoc.c` 155-158, `driver/cywfm_wlkey.c` 77, read in source) after a firmware scan of all channels, and an access point sends its chanspec at the BSS start (`driver/cywfm_wlapcfg.c` 172). A join whose node has no channel sends none (`cywfm_wlkey.c` 74-75) and leaves the choice to the firmware. The next load power-cycles the chip on the Pi 4 and the Zero 2 W (7.3, step 7)
- `SET_MONITOR` with the tunable's word, which arms the receive hook
  - Where: `ic_parent` after an UP that took (none after a failed UP, so nothing is armed and the way back has nothing to undo): `cywfmMonVapStart()`, `cywfmMonSetFor()`, then M3's `cywfmMonSend()`
  - Mirror: `SET_MONITOR` 0: `ic_parent` before DOWN (`cywfmMonRadio()`), the vap delete, and the unload (`cywfmMonStop()`, the first step of `cywfmStop()`)

The arming rule is M3's: armed before a value other than 0 goes out, disarmed only when the firmware takes a 0. A `SET_MONITOR` that fails leaves the hook armed, and each way back sends 0 again. `cywfmMonSetFor()` sends nothing once the unload has begun or while the radio is down, and sends a 0 only while armed.

### 8.8 Locking

No new lock. `SET_MONITOR` goes through `cywfmMonSx`, M3's sx lock, which already has its place in the order (`cywfmLifeSx`, then `cywfmMonSx`, then `sc->pollMtx`; [development.md](development.md)). It is taken in `ic_parent`, in the vap delete and at unload, never with a mutex held.

- `cywfmMonVapChannel()` sleeps in a firmware command from net80211's channel task or from `ic_parent`, holding no lock.
- The poll thread reads `cywfmMonVapOn` and `cywfmMonIc` without a lock. It reads the flag again inside the net epoch before `ieee80211_input_mimo_all()`, and the vap delete clears the flag before its `NET_EPOCH_WAIT()`, so no frame reaches a vap that is being destroyed.
- The frame counters belong to the poll thread, the `chan_*` counters to the channel task.
- The receive radiotap header belongs to the poll thread alone (8.12): the channel task hands it the channel as one 32-bit word.
- The receive path logs nothing. A line per frame comes only with `mon_probe` 1 (M3), and `mon_rx.unlogged` counts only then (frames over the log rate), as in M3.
- A chanspec set the firmware refuses is counted in `chan_errors` and leaves the channel that `chan_same` and `chan_other` compare against at the last one that took (0, none compared, before the first).
- Escan results that arrive while the vap is a monitor vap are dropped before they reach its scan table (`cywfmScanAdd()`).

### 8.9 The tunable and the receive path

`hw.cywfm.monitor` is a loader tunable, read at load. 0 keeps the module exactly as before: no capability bit, no radiotap attach, the vap rule refuses the mode with the old message, and the receive hook stays unarmed unless `mon_probe` arms it. 1 or 3 is the word `SET_MONITOR` sends (Linux sends 3; the Zero 2 W took both). Any other value counts as 0 and is named once at attach. With 1 or 3 every vap gets a `DLT_IEEE802_11_RADIO` tap beside its Ethernet one (8.1). A station's radio tap stays silent, since its frames reach net80211 as 802.3.

While armed, M3 classifies each data channel payload (7.2) and counts it in `mon_rx`.

With a monitor vap, the payloads of class `not ours`, and those `refused` as too short or too long, go to `cywfmMonFrameParse()`. A frame it takes is copied into an mbuf (`m_devget()`), gets net80211's receive parameters with RSSI and noise 0 (`ieee80211_add_rx_params()`) and goes to `ieee80211_input_mimo_all()`. That is what `ieee80211_input_all()` does. The driver does it itself because `ieee80211_input_all()` returns without freeing the mbuf when the tag cannot be allocated (`net80211/ieee80211_input.c` line 112 of the [S] tree, read in source); the driver frees it and counts it in `mon.no_mbuf`.

One it refuses goes on as before: dropped by the probe, or passed to the normal path and counted in `rx_drop`. The counters are under `hw.cywfm.mon` ([sysctl.md](sysctl.md)). Raw transmit is unchanged: `ic_raw_xmit` frees every frame.

### 8.10 Open items and the board run

All of these run on the Zero 2 W first (the only board where M3 ran), with the owner's consent, from the serial console. Build: `make` on the Zero 2 W (`make SYSDIR=/root/src151/sys CYWFM_BUS=mmcbr` on the Pi 4). Load with `kenv hw.cywfm.monitor=1` (and `kenv hw.cywfm.mon_probe=1` for log lines), destroy `wlan0`, then `ifconfig wlan0 create wlandev cywfm0 wlanmode monitor`, `ifconfig wlan0 channel 6 up`, `tcpdump -i wlan0 -y IEEE802_11_RADIO -c 50 -w <file>`, and read `sysctl hw.cywfm.mon hw.cywfm.mon_rx hw.cywfm.mon_status`. The capture holds addresses of other stations: it stays local and is masked before anything of it is written down.

`wlanmode monitor` must come right after `wlandev`: `ifconfig wlan0 create wlandev cywfm0 country GB wlanmode monitor` creates a station interface and prints `wlanmode: bad value` (measured, zm1), while `ifconfig wlan0 create wlandev cywfm0 wlanmode monitor country GB` creates the monitor interface.

Runs (measured, Zero 2 W, FreeBSD 15.1 GENERIC `mmcbr`, no station during the monitor phases): zm1 with `0.22.0-t76`, zm2 with the change of 8.2 and 8.3 under the same version string (`cywfm.ko` SHA-256 `36d194f4...40e3`).

Run on module `0.22.9-t86` (Zero 2 W, `hw.cywfm.monitor` 1, channel 11; measured): `SET_MONITOR` accepted; 800 of 800 requested frames captured in 13 s. ACK of 10 bytes in 128 of 128 and CTS of 10 bytes in 66 of 66, so the frames reach net80211 without the FCS; radiotap flags 0 in 800 of 800 and no `bad-fcs`; a signal in 774 of 800. `mon.ctl14` 262 and `mon.ctl10` 0: these counters count the frames as the chip delivers them, with the FCS, so `ctl10` 0 does not mean a failure. A channel change to 1 and back read back correctly. After the teardown a station join succeeded 1 of 1 and pinged 10 of 10. Not done: mode 3 on this module and repeated create and destroy (one cycle).

- U1: the build
  - Probe: `make` with `CYWFM_BUS=mmcbr` and with `CYWFM_BUS=sdiob`
  - Decides: done: Pi 4, FreeBSD 15.1 tree, both clean, `rc=0`; Zero 2 W, `make` clean for zm1 and for zm2. Not built on the Pi 5
- U2: `monitor` 0 changes nothing
  - Probe: load without the tunable: `sysctl hw.cywfm.monitor` 0, `wlanmode monitor` refused as before, the station joins
  - Decides: done, zm1: refused 1 of 1 (`ifconfig: SIOCIFCREATE2 (wlan0): Operation not supported`). The kernel line is net80211's `cywfm0: MONITOR mode not supported`, not the driver's: without the capability bit net80211 refuses the mode before it asks the driver (8.1)
- U3: frames reach `tcpdump`
  - Probe: `mon.delivered` growing; `tcpdump -r` shows beacons of nearby networks
  - Decides: done, zm1: channel 6, 30 s, 46 delivered; channel 11, 15 s, 640 frames, 141 beacons, all decoded. Mode 1 over the run: 923 delivered (mgmt 405, ctrl 233, data 285); `empty`, `too_long`, `bad_version`, `trunc`, `no_mbuf` and `ctl_fw_errors` all 0. zm2: channel 11, 981 frames in 20 s (206 beacons) and 1212 in 10 s (96 beacons), the error counters 0 again; 0 lines with `[
- U4: FCS
  - Probe: `mon.ctl14` against `mon.ctl10` after 30 s
  - Decides: done: frames end in their FCS (8.2), which covers the sender's duration (8.3). zm2 set the radiotap `FCS` flag; `tcpdump -v` printed no `bad-fcs`. Since 8.3 the FCS is stripped and the flag is 0. Measured on the Zero 2 W (`0.22.2-t78`): 539 frames in 20 s, 181 beacons, ACK and CTS 10 bytes, radiotap flags 0
- U5: the two bytes after frame control
  - Probe: `mon.beacon_odd` 0 while `mon.beacon_bcast` grows
  - Decides: done: the layout holds (`beacon_odd` 0 of 198), but the bytes are a signal, not the duration (8.3)
- U6: frames above 1518 bytes
  - Probe: `mon.len_max` above 1518
  - Decides: not reproduced (8.4): `len_max` 630 in zm1, 1546 in zm2
- U7: channel
  - Probe: 8.6: `chan_errno`, `fw_get=chanspec`, `chan_same` against `chan_other` on channels 1 and 11
  - Decides: done, zm1: the channel can be set while up; chanspec read back 0x1006, 0x1001, 0x100b for channels 6, 1, 11; `chan_errors` 0, `chan_same` 216, `chan_other` 0. zm2: `chan_same` 393, `chan_other` 0
- U8: way back
  - Probe: `ifconfig wlan0 down`: `mon_status` word 0, `mon_on` 0; `ifconfig wlan0 destroy`; unload; after a reload the station joins again
  - Decides: done, zm1: 5 of 5 create, capture, destroy cycles clean; after each mode the station joined and 20 of 20 pings answered. zm2: `SET_MONITOR 0` at down, firmware status 0, word 0; station back, 20 of 20 pings
- U9: mode 1 against 3
  - Probe: U3 with each
  - Decides: done, zm1: no difference seen between 1 and 3 in frames or counters; what the bits mean stays unread. The poll thread took 0.30 % of a CPU while capturing
- U10: the Pi 4 and the Pi 5
  - Probe: M3 on each, then U3
  - Decides: Pi 4 done (8.11, measured): run mon3 with the BARE parser showed a 64-byte header before each frame (every frame read as an association request, 0 beacons, 0 signals); run mon4 with the RXSTS parser: channel 11, 1006 frames in 20 s, 373 beacons decoded, 0 `[|802.11]`, signal on 1006 of 1006, rate on 1002, 2462 MHz on all; channel 36, 2587 frames in 15 s, 138 beacons, signal on 2587, rate on 2585, 5180 MHz on all; FCS right on 1006 of 1006 and 2587 of 2587. Pi 5: not run on 15.1

### 8.11 The CYW43455: a receive status header (format RXSTS)

Written after run mon3 on the Pi 4 (`0.22.1-t77`) and measured in run mon4 (the `0.22.2-t78` monitor code, version string unchanged, `cywfm.ko` SHA-256 `fa2c79bc...fab7b`).

#### Run mon3 (measured)

With the parser of 8.2, every frame on the Pi 4 began with `00 00`: all were counted as management frames, 0 beacons, 0 signals, and `tcpdump` printed each one as `Assoc Request () [|802.11]`. The tester read the delivered bytes and found 64 bytes in front of an ordinary 802.11 frame, which ended in a right FCS on 1317 of 1317 frames (channel 11), 1706 of 1706 (channel 36) and 1155 of 1155 (mode 3).

#### The header

Checked on the two mon3 captures p2.ch11 and p2.ch36 (3023 frames, a script in the session scratchpad, counts only). Little endian, no padding between fields:

| Bytes | Field | On the captures (measured) |
| --- | --- | --- |
| 0-3 | error word | 0 on 3023 of 3023 |
| 4-7 | PHY type | 4 on 3023 of 3023 |
| 8-9 | chanspec | `0x100b` (channel 11, 20 MHz) on 1317 of 1317; `0xd024` (channel 36, 20 MHz) on 1706 of 1706 |
| 10-11 | rate in 500 kbit/s | 2, 12, 24, 48; 0 on 59 HT frames |
| 12, 13 | MCS, HT flags | MCS 7, 4, 3 and flags not 0 on the HT frames only; not used |
| 14-17 | antenna | 0 (channel 11), 1 (channel 36); not used |
| 18-21 | length | the frame plus 2 when the frame's 802.11 header length is a multiple of 4 (24, 16), else the frame (10, 26): 3023 of 3023. This is the L−62 and L−64 split the tester saw |
| 22-25 | time stamp, µs (inferred) | not used |
| 30-33 | signal, dBm (int32) | −89 to −16 on 3017 frames, 0 on 6 |
| 34-37 | noise | 0 on 3023 of 3023 |
| 38-49 | preamble, encoding, frame type words | small values; not used |
| 58-59 | 20 on 3023 of 3023 | perhaps a width in MHz; not used |
| 64 | frame control | the 802.11 frame starts here on 3023 of 3023, and its FCS is right on 3023 of 3023 |

The order and widths match the Broadcom DHD per-packet monitor status `wl_rxsts_t` (`include/monitor.h` of the bcmdhd driver) when it is packed. That file turned up in a web search and could not be fetched (HTTP 404), so it was not read: the names are a guess, and only the measured offsets are used.

#### Linux (read in source, **[L]** master)

In `drivers/net/wireless/broadcom/brcm80211/brcmfmac`, `brcmf_netif_mon_rx()` (`core.c` 434-480) knows three cases:

- With the firmware capability `rtap` (`feature.c` 42-43) the frame comes with a radiotap header and is passed as it is.
- With `MONITOR_FMT_HW_RX_HDR` the frame comes after `struct wlc_d11rxhdr`, 48 bytes (`core.c` 41-66), then 2 pad bytes when bit 2 (`RXS_PBPRES`) of `RxStatus1` is set, then 6 PHY bytes (`core.c` 37-39, 446-451). That case is chosen only by the firmware ID of two PCIe chips (`feature.c` 98-107), never by a capability word.
- Otherwise the last 4 bytes are cut and nothing is read.

The 43455's header matches none of the three: the frame starts at byte 64, not at 54 or 56, and bit 2 of bytes 16-17 is 0 on all 3023 frames. The Zero 2 W's bare frame is the third case, apart from the signal over bytes 2-3 that Linux does not read. No `brcmf_netif_mon_rx()` call was found in `sdio.c` or `bcdc.c`.

#### How the format is chosen

The firmware gives no self-description that the driver reads: neither chip lists `monitor` or `rtap` in its `cap` words (section 0), and no driver code reads `cap` at attach. So the format is a field of the chip table, `monFmt` in `driver/cywfm_chip.c`: RXSTS for the CYW43455 (measured) and the CYW43456 (same family, not run), BARE for the BCM43430 (measured on the 43436s) and the BCM43430B0 (not run). `cywfmMonVapAttach()` reads it once; a chip without a row gets BARE. `hw.cywfm.mon.format` names the format, and the attach logs one line (`cywfm: monitor frame format: 64-byte receive status header`, mon4).

#### The receive path

`cywfmMonHdrParse()` in `driver/cywfm_monhdr.c`, then `cywfmMonFrameParse()`:

- A payload shorter than the header after the BCDC header and data offset is refused and counted in `mon.hdr_short`. A length field below the frame or more than 2 above it is refused and counted in `mon.hdr_len` (0 of 3023 on the captures would be refused). A frame with an error word that is not 0 is delivered and counted in `mon.hdr_err`.
- The frame behind the header goes through the checks of 8.2 (empty, too long, protocol version, header of its type) and the counters keep their meaning.
- The frame is passed with its duration and its FCS, and the radiotap flags say `FCS` (0x10).
- The signal (int32 at 30) goes into the radiotap signal when it lies between −128 and −1; the rate (at 10) into the RATE field when it is 1 to 255; the chanspec decodes through `cywfmWlChanspecChan()` to the control channel, whose frequency and flags (2.4 or 5 GHz; CCK for 1, 2, 5.5 and 11 Mbit/s, else OFDM) the poll thread writes into the radiotap channel field (a chanspec that does not decode gets the channel set, 8.12). A frame whose header channel is not the channel net80211 set counts in `mon.hdr_chan_other`.
- HT frames have rate 0 and announce no rate; no MCS field is written (not needed).
- With `mon_probe` 1 the M3 lines still show the bytes as received, header included.

#### Run mon4 (measured)

Pi 4, FreeBSD 15.1 GENERIC `mmcbr`, mode 1, no station during the monitor phases. `make` for `mmcbr` and for `sdiob` with 0 warnings and `rc=0`; the `sdiob` build was build-only. Then:

| Capture | Frames | Beacons decoded | `[\|802.11]` | `dBm signal` | Rate shown | Radiotap frequency | FCS right |
| --- | --- | --- | --- | --- | --- | --- | --- |
| channel 11, 20 s | 1006 | 373 | 0 | 1006 (−82 to −41) | 1002 (1, 2, 6, 24 Mbit/s) | 2462 MHz on 1006 | 1006 of 1006 |
| channel 36, 15 s | 2587 | 138 | 0 | 2587 (−85 to −40) | 2585 (6, 12, 24 Mbit/s) | 5180 MHz on 2587 | 2587 of 2587 |

`tcpdump -v` printed no `bad-fcs`. Durations are real: 314 µs on probe responses, 60 µs on most null data, a NAV that varies on RTS and CTS. Counters after both captures: `mon.delivered` 3701 (mgmt 919, ctrl 2441, data 341), `mon.signal` 3701, `mon.no_signal` 0, `mon.ctl14` 883, `mon.ctl10` 0, `mon.beacon_odd` 0, `mon.chan_same` 408, `mon.chan_other` 0, `mon.hdr_short`, `mon.hdr_len`, `mon.hdr_err`, `mon.hdr_chan_other`, `mon.no_mbuf`, `ctl_fw_errors`, `fc_stalls` all 0. Down, destroy and unload clean. The pcaps stay on the board.

#### Channel 6 right after create (measured)

`ifconfig wlan0 channel 6 up` right after the create lands on channel 6 in 20 of 20 loads without a country and in 20 of 20 with `country GB` (Pi 4, `0.22.3-t79`), `chan_errors` 0, on the Zero 2 W 10 of 10. On `0.22.11-t88` the Pi 4 repeated it in 20 of 20 loads with `country GB`: chanspec `0x1006`, `chan_table_writes` 1 and `chan_table_moves` 1 each time, `mon.chan_errors` 0. Channel 6 is nearly empty at that place (40 frames in 20 captures of 6 s, no beacon), so the run shows the channel and the counters and little about reception. The create waits for the country task, so the channel is set against the final table ([hostap-net80211.md](hostap-net80211.md), section 1.2).

#### Still open

- Width, radar channels and the radiotap channel writers: 8.12.
- The meaning of the other header fields is not read in any source.

### 8.12 After mon3 and mon4: radiotap channel, width, radar channels

Written from the mon3 logs and from sources. **[W]** is the 15.1 fetch of section 8; **[F]** is the FreeBSD source tree read on the board (not rechecked against 15.1), used for `sbin/ifconfig` and `ieee80211_scan_sw.c`, which the fetch lacks; `ieee80211_radiotap.c`, `ieee80211_ioctl.c` and `ieee80211_node.c` are byte for byte the same in both trees. **[L]** is Linux `brcmfmac` master. The code below is host-tested and compiled for `mmcbr` and `sdiob` on the Pi 4. Items 1 and 2 ran on the Pi 4 with `0.22.3-t79`.

#### Item 1: two writers of the radiotap channel

- Measured on the Pi 4 (`0.22.3-t79`): `channel 1` and `channel 11` switched every 2 s for 30 s: 1014 frames, 0 with a radiotap frequency other than the two set. Not run: the Zero 2 W
- Read in source: Every receive tap uses `ic_rh`; there is no entry point with a header of the caller's: `ieee80211_radiotap_rx()` and `_rx_all()` both copy `ic_rh` with `bpf_mtap2()` (**[W]** `ieee80211_radiotap.c` 229-247, 255-267), and `monitor_input()` calls the first (`ieee80211_monitor.c` 134). `ieee80211_radiotap_chan_change()` writes `ic_curchan`'s frequency and flags into the receive header only when `ic_rxchan` is not NULL (163-172), with no lock: its callers drop the com lock first or run in a task (`ieee80211_proto.c` 1849-1855, `ieee80211_node.c` 790-797; **[F]** `ieee80211_scan_sw.c` 751-759, 832-837). `ic_rxchan` is set once at attach (88-102) and read nowhere else but in the `ddb` dump (`ieee80211_ddb.c` 772). So a channel change could land between the poll thread's write and the tap
- Decision: One writer, no new lock. After `ieee80211_radiotap_attach()` the driver sets `ic_rxchan` to NULL, so net80211 leaves the receive header alone; the transmit header stays net80211's. `cywfmMonVapChannel()` (the channel task and the step before UP) publishes the channel as one 32-bit word, frequency low and the low 16 bits of `ic_flags` high (`cywfmMonRtapChanWord()`, the same 16 bits `set_channel()` wrote), with a release store. The poll thread loads it with acquire and `cywfmMonRtapFrame()` writes all 4 bytes before each tap: the frame's own channel for RXSTS, else the published one. One 32-bit store cannot be seen half done, so a frame shows one channel or the other, whole. Side effect: a channel set while the interface is down (`ic_curchan` only, no `chan_change`, `ieee80211_ioctl.c` 2033-2036) now reaches the radiotap header at the step before UP
- Tests: `tests/test_monframe.c` `testRtap()`: the word, the channel set written for BARE, a change between two frames, the frame's channel winning for RXSTS and the set one when its chanspec does not decode
- Probe for the Zero 2 W: `monitor=1`, `ifconfig wlan0 channel 1 up`, `tcpdump -i wlan0 -y IEEE802_11_RADIO -w <file>`, switch `channel 11` and back to 1 every 2 s for 30 s; count frames whose radiotap MHz is neither 2412 nor 2462, and frames at 2412 after the switch to 11 beyond the first few: both 0 expected; `mon.chan_errors` 0

#### Item 2: 40 and 80 MHz on the monitor interface

- Measured on the Pi 4 (`0.22.3-t79`, `ap_wide` 1): `36:ht/40+` sets chanspec 0xd826, `40:ht/40-` 0xd926, `36:vht/80` 0xe02a, `36:ht/20` 0xd024; frames were captured on each (404, 248, 379 and 462 in 10 s). With `ap_wide` 0 the table has no wide entries, `ifconfig` drops `/40` and `/80`, and `36:ht/40+` and `36:vht/80` fail with `unknown/undefined channel number` (read in source, below)
- Read in source, ifconfig: **[F]** `sbin/ifconfig/ifieee80211.c`: a width without `:ht` or `:vht` is dropped (758-767), so `36/40` and `36/80` ask for any channel 36; `36:ht/40` without a sign sets no HT flag (735-749) and takes the HT flags of the channel `promote()` picks (775-786, 306-350), which needs HT entries in the table and the interface's `htconf`; `36:ht/40+` asks for an entry with `HT40U` (0x20000), `36:vht/80` for one with `VHT80` (0x8000000), and `mapchan()` fails when the table has none (373-390). `promote()` never picks VHT (303-305)
- Read in source, driver: The channel table has HT20, HT40 and VHT80 entries only with `hw.cywfm.ap_wide` 1: `cywfmWideBands()` returns no band or width flag while `cywfmWideCapsGet()` reports no HT, and that is always the case with `ap_wide` 0 (`driver/cywfm_widechan.c` 62-84, `driver/cywfm_wide.c` 197-204); wide entries the firmware did not list are removed (`cywfmWideFilter()`). With `ap_wide` 0 the table therefore holds 11a at 20 MHz only. Station mode is no model: its vaps get no HT or VHT flags (`cywfmWideVapSta()`) and its join sends a 20 MHz chanspec (`driver/cywfm_wlkey.c` 75). The access point path encodes the width (`cywfmWideChanOf()`, `cywfmWlApChanspec()`). net80211 hands a monitor vap the channel ifconfig found unchanged: `setcurchan()` (**[W]** `ieee80211_ioctl.c` 2000-2036) and `ieee80211_setupcurchan()` (`ieee80211_node.c` 806-836), whose HT and VHT promotion counts no monitor vap (`gethtadjustflags()` 718-742, `getvhtadjustflags()` 749-773)
- Decision: `cywfmMonVapChannel()` encodes the chanspec with the access point's helper: `cywfmWideChanOf()` (made public, no copy) gives control channel, centre and width from the net80211 flags, `cywfmWlChanspecBw()` the chanspec. With `ap_wide` 0 nothing changes: every channel is 20 MHz. A channel the encoder refuses is not sent and counts in `mon.chan_errors` with `mon.chan_errno` 22. With `ap_wide` 1, a plain `channel 36` may itself become HT40+ through ifconfig's `promote()`; `36:a` or `36:ht/20` keep 20 MHz
- Tests: `tests/test_wlchan.c` already covers the encoder for these channels (`0xd826`, `0xd926`, `0xe02a`); `tests/test_monframe.c` adds the receive header side: chanspecs `0xe02a` and `0xd926` decode to control channels 36 and 40, so `mon.hdr_chan_other` does not count frames of a wide channel

#### Item 3: channels 52, 100 and 120 (GB) silent

- Measured: mon3: each set returned 0, `chanspec` read back `0xd034`, `0xd064`, `0xd078` (20 MHz), 0 frames in 15 s on each; channel 36 gave 1706 in the same run. No scan of those channels was taken in that session. Scan rows kept from earlier access point runs list networks on channels 1, 6, 11 and 36 only; they were taken to find the test access point, not as a survey. `149` was refused by ifconfig (not in the channel table of that load)
- Read in source, net80211: `setcurchan()` refuses only a channel with `IEEE80211_CHAN_RADAR` (radar seen) with `EBUSY` (**[W]** `ieee80211_ioctl.c` 2005-2007); the driver never sets that flag or `IEEE80211_CHAN_DFS` (`driver/cywfm_apdfs.c` head comment), so the sets went through, as measured
- Read in source, driver: The monitor path tunes as the other paths do: one `chanspec` set. The access point path reads `per_chan_info` and sets `mpc` 0 before a BSS start (`cywfm_apdfsprep.c`, `cywfm_wlapcfg.c` 153), and then the firmware runs the CAC for a transmitter; the station joins after a firmware scan. Nothing in either is a receive step the monitor path lacks: the radio received on 36 with `mpc` at its default, so it was on. No change
- Read in source, Linux: **[L]** `brcmfmac` sets no channel for a monitor interface at all: `brcmf_netif_mon_rx()` only receives (`core.c` 434-480), monitor start and stop send `SET_MONITOR` 3 and 0 (`core.c` 706-741), and `cfg80211.c` has no `set_monitor_channel`. Its only plain `chanspec` set, for the survey, does not skip radar channels (`brcmf_set_channel()`, `cfg80211.c` 8338-8360, called at 8401, followed by `mpc` 0 at 8405). It marks a channel with `WL_CHAN_RADAR` in `per_chan_info` as `RADAR` and `NO_IR`, and `WL_CHAN_PASSIVE` as `NO_IR` (7323-7335): no transmission, nothing about reception. DFS is offloaded to the firmware when it has `dot11h` (7987-7990). Bits: `VALID_HW` 0x1, `VALID_SW` 0x2, `BAND_5G` 0x4, `RADAR` 0x8, `INACTIVE` 0x10, `PASSIVE` 0x20 (`include/brcmu_wifi.h` 64-70); channel 36 read 0x7 in run ap5
- Decision: Nothing in the sources says the firmware stops receiving on a radar channel; a passive channel is one it may not transmit on, and a passive scan listens there. An empty channel fits every fact measured. No driver change and no refusal: the firmware decides (project rule)
- Board probe: Pi 4, station first: `ifconfig wlan0 scan` twice and `ifconfig wlan0 list scan`: any network on 52 to 140 names a channel to monitor. Then monitor (`monitor=1`, with `mon_probe=1` for the M3 lines) on that channel and on 100: `sysctl hw.cywfm.fw_get=per_chan_info+64d00000` (100; `34d00000` for 52, `78d00000` for 120; the answer is in `dmesg`, look for 0x8 radar, 0x10 inactive, 0x20 passive), `sysctl hw.cywfm.fw_get=242` (`GET_RADAR`), `fw_get=245` (`GET_SPECT_MANAGMENT`), then a 60 s capture and `mon_rx.not_ours`, `mon.delivered`. Frames on a channel where the scan saw a network: the firmware listens there. 0 frames there while the same network is in the scan list: the firmware is deaf in monitor on radar channels, and the next question is whether `spect` or a CAC changes it. 0 frames and no network in the scan: the channel is empty, nothing is learned
