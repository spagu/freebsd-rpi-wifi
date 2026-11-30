# Access point mode: 40 and 80 MHz channels (part 1)

Design for running the access point of `cywfm` on channels wider than 20 MHz: 40 and 80 MHz at 5 GHz on the CYW43455 (Pi 4, Pi 5). DFS channels (52-144) are in the second part, [hostap-dfs.md](hostap-dfs.md). The access point as it is (fixed channel, 20 MHz, no DFS) is described in [hostap-firmware.md](hostap-firmware.md) and [hostap-net80211.md](hostap-net80211.md). Written on 2026-11-29 without a board run: nothing in this file has run on a chip unless marked **[R]**.

## Marks and sources

| Mark | Meaning |
| --- | --- |
| **[L]** | Linux `drivers/net/wireless/broadcom/brcm80211` (`master`, git.kernel.org, 2026-11-29): `brcmfmac/cfg80211.c`, `fwil.h`, `fwil_types.h`, `fweh.h`, `feature.c`, `brcmutil/d11.c`, `include/brcmu_d11.h`, `include/brcmu_wifi.h`; `net/wireless/chan.c` for cfg80211 |
| **[O]** | OpenBSD `sys/dev/ic/bwfm.c`, `bwfmreg.h` (`master` of the source mirror, 2026-11-29) |
| **[H]** | the public Infineon Wi-Fi host driver headers `whd_wlioctl.h`, `whd_events_int.h` (`master`, the only branch published, written for newer firmware than 7.45): definitions only, every one also **[U]** for 7.45 |
| **[S]** | FreeBSD `15.1-RELEASE-p7` sources, read on the test board (`/usr/src/sys/net80211`, file:line); `sbin/ifconfig/ifieee80211.c` from the `releng/15.1` mirror (the board has `sys` only) |
| **[R]** | this repo: code as it is, or a board run (file named) |
| **[U]** | unverified; the probe of section 6 settles it |

Facts only, no code taken over. Chanspecs are written as 16-bit hex values; in a firmware variable they travel in a 32-bit little-endian word.

## 1. Chanspec: the firmware's channel word

**Two layouts.** The firmware states its layout in the answer to `GET_VERSION` (command 1): 1 = the old 802.11n layout, 2 = the 802.11ac layout. Linux reads it before anything else and picks its encoder from it (`brcmf_cfg80211_attach()`, `brcmu_d11_attach()`) **[L]**; OpenBSD the same (`bwfm_preinit()`, `bwfm_chan2spec()`) **[O]**. `cywfm` never reads it and always sends the 802.11ac layout (`cywfmWlChanspec()` in `cywfm_wlkey.c`) **[R]**. That layout works on both chips: joins with `0x100b` (Zero 2 W, Pi 5) and `0xd024` (Pi 5, channel 36) in `data/pi5-t30-run.txt`, and the Pi 4 firmware itself reported an 80 MHz chanspec with centre 42 while joined as a station (run G2, [hardware.md](hardware.md)) **[R]**. So both firmwares speak layout 2; the read of command 1 (allow-listed in `fw_get`) confirms it.

| Bits | 802.11ac layout (type 2) | 802.11n layout (type 1) |
| --- | --- | --- |
| 0-7 | channel number; **centre** channel for 40 and 80 MHz | channel number; centre for 40 MHz |
| 8-10 / 8-9 | sideband: index of the control 20 MHz channel counted from the lowest, 0-1 for 40, 0-3 for 80, 0-7 for 160 | `0x0100` lower, `0x0200` upper, `0x0300` none |
| 11-13 / 10-11 | width: `0x1000` 20, `0x1800` 40, `0x2000` 80, `0x2800` 160, `0x3000` 80+80 | `0x0800` 20, `0x0c00` 40 (no 80) |
| 14-15 / 12-13 | band: `0x0000` 2.4 GHz, `0xc000` 5 GHz | `0x2000` 2.4 GHz, `0x1000` 5 GHz |

Source: `brcmu_d11.h`, `brcmu_d11ac_encchspec()` and `brcmu_d11ac_decchspec()` in `d11.c` **[L]**. For 20 MHz the encoder forces sideband 0 **[L]**. The repo's decoder `cywfmWlChanspecChan()` (`cywfm_wllink.c`) already implements the type 2 decode: control = centre − 2·(n − 1) + 4·sideband, with n the number of 20 MHz channels, 80+80 refused **[R]**.

**Encoding an access point channel** (Linux `chandef_to_chanspec()`: channel field = centre, sideband from the offset of the control channel against the centre, −10/+10 MHz for 40, −30/−10/+10/+30 for 80) **[L]**:

| Channel (net80211) | Centre | Sideband | Chanspec |
| --- | --- | --- | --- |
| 36, 20 MHz | 36 | 0 | `0xd024` (today's `cywfmWlChanspec()`) |
| 36, HT40 extension above (`36:ht/40`) | 38 | 0 | `0xd826` |
| 40, HT40 extension below | 38 | 1 | `0xd926` |
| 36, VHT80 | 42 | 0 | `0xe02a` |
| 48, VHT80 | 42 | 3 | `0xe32a` |
| 149, VHT80 | 155 | 0 | `0xe09b` |
| 1, HT40 above (2.4 GHz, refused below) | 3 | 0 | `0x1803` |

The decoder tests of `tests/test_wllink.c` already hold `0xd826`, `0xd926`, `0xe02a`, `0xe32a` **[R]**. Linux sets the chanspec for an access point after `SET_AP` and before `UP` ("Firmware 10.x requires setting channel after enabling AP and before bringing interface up", `brcmf_cfg80211_start_ap()`) **[L]**; the current plan already does (`cywfmWlApConfig()`, `cywfm_wlapcfg.c`) **[R]**. Nothing else changes in the start sequence: Linux sends no width variable when it starts an access point on a wide channel **[L]**. OpenBSD starts every access point at 20 MHz (`bwfm_hostap()` → `bwfm_chan2spec()`) **[O]**.

## 2. What the firmware permits: `nmode`, `vhtmode`, `bw_cap`, `chanspecs`

| Variable | Form | Meaning | Source |
| --- | --- | --- | --- |
| `nmode` | get, 32 bits | 1: 802.11n on | read only by Linux (`brcmf_setup_wiphybands()`) and OpenBSD (`bwfm_preinit()`) **[L][O]**; neither sets it |
| `vhtmode` | get, 32 bits | 1: 802.11ac on | as above **[L][O]** |
| `bw_cap` | get with 4-byte input: band (1 = 5 GHz, 2 = 2.4 GHz); answer a bit mask: `0x1` 20, `0x2` 40, `0x4` 80, `0x8` 160 | widths the firmware allows per band | `brcmf_get_bwcap()` **[L]**; set form `{band, mask}`, 8 bytes, used by Linux for 2.4 GHz only (`brcmf_enable_bw40_2g()`, `struct brcmf_fil_bwcap_le`) **[L]** |
| `mimo_bw_cap` | 32 bits: 0 20 MHz everywhere, 1 40 everywhere, 2 20 at 2.4 and 40 at 5 GHz | fallback when `bw_cap` is unknown | `brcmf_get_bwcap()` **[L]** |
| `chanspecs` | get; input: a chanspec as filter (band and width set, channel 0), all zero = everything; answer: 32-bit count, then count 32-bit words, each one chanspec | every chanspec the firmware accepts in the country in force | `brcmf_construct_chaninfo()`, `brcmf_enable_bw40_2g()`, `struct brcmf_chanspec_list` **[L]**; Linux reads it again after each country change (`brcmf_cfg80211_reg_notifier()` → `brcmf_setup_wiphybands()`) **[L]** |
| `per_chan_info` | get; input: the 20 MHz chanspec of one channel; answer: flags | `0x1` valid in hardware, `0x2` valid in the country, `0x4` 5 GHz, `0x8` radar, `0x10` inactive after radar, `0x20` passive, `0x40` restricted | `brcmf_construct_chaninfo()`, `brcmu_wifi.h` **[L]**; used for DFS, [hostap-dfs.md](hostap-dfs.md) |
| `rxchain` | get | bit mask of receive chains; Linux counts the bits as the number of streams | `brcmf_setup_wiphybands()` **[L]** |

- **Which wide channels are allowed.** Linux keeps a 40 or 80 MHz channel only when its chanspec is in the `chanspecs` answer *and* `bw_cap` of the band has the width bit; it marks each 20 MHz channel with the widths that appeared for it as control channel (`brcmf_construct_chaninfo()`, `brcmf_update_bw40_channel_flag()`) **[L]**. `cywfm` must do the same: the `chanspecs` answer is the only per-country list of wide channels. `GET_VALID_CHANNELS` (217), which `cywfm` uses today, gives 20 MHz channel numbers only (11 + 25) **[R]**.
- **Size.** Linux bounds the count by its buffer (`BRCMF_MAX_CHANSPEC_LIST`, `cfg80211.c`) **[L]**. With 20, 40 and 80 MHz at two bands the answer is expected below 1 KiB **[U]**; `fw_get` grows the buffer to 8192 bytes ([sysctl.md](sysctl.md)) **[R]**, and the attach code must check the count against the answer length, as `cywfmWlChanList()` does for channel 217 **[R]**.
- **2.4 GHz at 40 MHz.** Linux comments that the firmware's default is 40 MHz disabled at 2.4 GHz; when cfg80211 allows it, Linux sets `bw_cap` 2.4 GHz to 20+40 (or `mimo_bw_cap` 1), re-reads `chanspecs` with a 2.4 GHz 40 MHz filter and then sets `obss_coex` to −1 (automatic: 20/40 coexistence, "enable OBSS scanning"; 0 off, 1 on, `fwil_types.h`) **[L]**. The Pi 4 build tag carries `obss-obssdump`, the Zero 2 W tag does not ([net80211-design.md](net80211-design.md), section 9) **[R]**. Decision: **2.4 GHz stays 20 MHz on both chips**; `cywfm` sets neither `bw_cap` nor `mimo_bw_cap` nor `obss_coex`, and refuses a 2.4 GHz HT40 channel. What the coexistence logic of this firmware does with overlapping networks cannot be checked from the sources.
- **Beacon elements.** The firmware builds beacons and probe responses itself; Linux passes only vendor elements and never an HT or VHT element (`brcmf_vif_set_mgmt_ie()`, [hostap-firmware.md](hostap-firmware.md), section 2) **[L]**. So HT capabilities, HT operation, VHT capabilities and VHT operation come from the firmware and follow the chanspec **[U]** (probe W8).
- **Zero 2 W (43430 family).** Single band (no `dualband` in `cap`), single stream (`clm_ss_siso` in the build tag), no `obss` and no `vht-prop-rates` in the tag **[R]**. Nothing in the sources says whether its firmware accepts 40 MHz at 2.4 GHz; Linux would try (`brcmf_enable_bw40_2g()` runs for every chip with a 2.4 GHz band) **[L]**. With the decision above the Zero 2 W access point stays 20 MHz; whether its firmware runs HT20 (MCS 0-7) by itself is read with `nmode` (probe W2). 802.11ac does not apply.

## 3. net80211: what the driver declares (FreeBSD 15.1)

**Channel table.** `ieee80211_add_channel_list_5ghz()` takes band bits and width flags: `IEEE80211_MODE_11NA` adds HT20 entries, `IEEE80211_MODE_VHT_5GHZ` VHT20, `NET80211_CBW_FLAG_HT40` the HT40U and HT40D entries, `NET80211_CBW_FLAG_VHT80` the VHT80 entries (`getflags_5ghz()`, `ieee80211.c` 1383-1449; flags `ieee80211_var.h` 820-823) **[S]**. HT40 entries are made by arithmetic only: HT40U for a channel whose number + 4 is in the list, HT40D for − 4 (`add_chanlist()`, `ieee80211.c` 1673-1701) **[S]**, so 40 gets an HT40U entry towards 44, which is no valid 40 MHz pair; VHT80 entries are limited to the 80 MHz blocks of `vht80_chan_ranges` (1179-1188) and get the centre in `ic_vht_ch_freq1` (`set_vht_extchan()`, 1198-1250) **[S]**. At 2.4 GHz `IEEE80211_MODE_11NG` adds HT20 entries, no VHT ("XXX no VHT for now", 1722-1734) **[S]**. Consequence: the driver builds the list with those calls and then **removes every HT40 and VHT80 entry whose chanspec (section 1) is not in the firmware's `chanspecs` answer**; `ic_channels` is the driver's own array before `ieee80211_ifattach()` and in `cywfmWlChannelsApply()` **[R]**.

**Capabilities** (`struct ieee80211com`, `ieee80211_var.h`) **[S]**:

| Field | Value for the CYW43455 | Why |
| --- | --- | --- |
| `ic_htcaps` | `IEEE80211_HTC_HT`, `IEEE80211_HTCAP_SHORTGI20`, and with 40 MHz at 5 GHz `IEEE80211_HTCAP_CHWIDTH40`, `IEEE80211_HTCAP_SHORTGI40` | `ieee80211_ht_vattach()` turns `HTC_HT` into `FHT_HT`, `CHWIDTH40` into `FHT_USEHT40` (`ieee80211_ht.c` 251-300) **[S]** |
| not set | `IEEE80211_HTC_AMPDU`, `IEEE80211_HTC_AMSDU` | without them `FHT_AMPDU_TX`/`FHT_AMSDU_TX` stay off and `ieee80211_vap_pkt_send_dest()` never asks for an ADDBA (`ieee80211_output.c` 175-190, `_ieee80211.h` 520-523) **[S]**; the firmware aggregates itself (`ampdu_tx` in `cap`) **[R]** |
| `ic_txstream`, `ic_rxstream` | 1 (probe W6) | `ieee80211_chan_init()` sets 2 when left 0, and `ieee80211_init_suphtrates()` would then offer MCS 0-15 (`ieee80211.c` 240-245, `ieee80211_ht.c` 428-450) **[S]** |
| `ic_flags_ext` | `IEEE80211_FEXT_VHT` when `vhtmode` is 1 | `IEEE80211_CONF_VHT()` tests this flag, `ieee80211_vht_vattach()` returns early without it (`ieee80211_var.h` 96-97, 699; `ieee80211_vht.c` 136-158) **[S]** |
| `ic_vht_cap` | `vht_cap_info` with short guard interval at 80 MHz; MCS maps: one stream MCS 0-9, the others not supported | as Linux `brcmf_update_vht_cap()` with one chain **[L]**; `ieee80211_vht_vattach()` turns it into `FVHT_VHT`, `USEVHT40`, `USEVHT80` **[S]** |

**Selecting a channel.** `ifconfig wlan0 channel 36:ht/40` asks for HT with width 40 and no direction; `ifconfig` then takes the best entry of the channel table, HT40U before HT40D (`getchannelflags()` 669, `promote()` 307, `mapfreq()`) **[S]**; `36:vht/80` adds `IEEE80211_CHAN_VHT80`. The ioctl stores it in `iv_des_chan` and refuses an `IEEE80211_CHAN_NOHOSTAP` channel for a hostap vap (`setcurchan()`, `ieee80211_ioctl.c` 2006-2010) **[S]**. `hostap_newstate(SCAN)` passes `iv_des_chan` unchanged to `ieee80211_create_ibss()` (`ieee80211_hostap.c` 214-224), which makes it `ic_bsschan` and the channel of `iv_bss` and calls `ieee80211_ht_node_init()` (and `ieee80211_vht_node_init()`) for `iv_bss` on an HT or VHT channel (`ieee80211_node.c` 351-458, 445-453) **[S]**. A bare `channel 36` is promoted by `ifconfig` to HT40 when the vap has `FHT_HT` and `FHT_USEHT40` (`promote()`, `htconf` from `IEEE80211_IOC_HTCONF`) **[S]**.

**Frames.** As at 20 MHz ([hostap-net80211.md](hostap-net80211.md), section 1.3): net80211 builds no beacon and no response; HT state only changes counters and the protection mode (`ieee80211_ht_node_join()` → `htinfo_update()`, `ieee80211_ht.c` 1549-1590; `iv_update_beacon` is the null one) **[S]**.

**Stations that join.** The join of `cywfmApJoin()` uses `ieee80211_dup_bss()`, so the node gets `ic_bsschan` through `ieee80211_node_set_chan()`, which on an HT channel fills `ni_htrates` from `ic_sup_htrates` and on a VHT channel picks the VHT transmit parameters (`ieee80211_node.c` 303-337) **[S]**. `ieee80211_node_join()` calls `ieee80211_ht_node_join()` and `ieee80211_vht_node_join()` for an HT or VHT `ic_bsschan` (2809-2812); both only count when `IEEE80211_NODE_HT` is set (`ieee80211_ht.c` 1578-1590; the VHT one only logs) **[S]**; leave undoes it the same way (3002-3005) **[S]**. Design: **joined stations stay legacy nodes in net80211** (no `IEEE80211_NODE_HT`, `NODE_VHT`, `ni_chw` 0): `ieee80211_node_setuptxparms()` then picks the legacy mode of the channel, no A-MPDU state is touched and every HT counter stays balanced; nothing reads `ni_htcap` or `ni_vhtcap` of a node without the flags **[S]**. The HT capabilities element of the request stays in `ni_ies.htcap_ie` (set by `ieee80211_ies_expand()`, today) for `hostapd` and `ifconfig list sta -v` **[R]**. The firmware runs the rate control.

## 4. Station mode

- **Today** net80211 sees no HT or VHT: `ic_htcaps` is 0 and the table has 802.11b/g and 802.11a entries only (`cywfmWlRadioCaps()`, `cywfm_wlan.c`) **[R]**. The firmware still joins at 40 or 80 MHz on its own (run G2: 80 MHz, centre 42) **[R]**. It matters only for reporting: media `11a`, legacy rates.
- **With section 3** a station vap would inherit `FHT_HT` and `FVHT_VHT` from the com (`ieee80211_vap_setup()`, `ieee80211.c` 568-572, 664-665) **[S]**, and `ieee80211_sta_join()` would then build HT and VHT state for `iv_bss` from the scan entry and move its channel (`ieee80211_node.c` 1010-1060) **[S]**. To keep station mode as it is, `cywfmWlVapCreate()` clears `IEEE80211_FHT_HT`, `FHT_USEHT40`, `IEEE80211_FVHT_VHT` and the `USEVHT*` flags of a station vap after `ieee80211_vap_setup()`. `IEEE80211_IOC_HTCONF` and `VHTCONF` set them again without a capability check (`ieee80211_ioctl.c` 3095-3105, 3509-3520) **[S]**, so the station branch of `cywfmWlNewState()` clears them again on every change; `ifconfig wlan0 ht` on a station has no effect, which the docs say.
- Unchanged: the scan looks up legacy entries by exact flags (`ieee80211_find_channel_byieee(..., IEEE80211_CHAN_A)` in `cywfm_scan.c` **[R]**; the match covers the HT and VHT bits, `ieee80211.c` 1788-1802 **[S]**); joins keep sending a 20 MHz chanspec (`cywfmWlChanspec()`); `GET_VALID_CHANNELS` stays the base list. Visible change: `ifconfig wlan0 list chan` lists the HT and VHT entries too. Check: `tools/self-test.sh` on both boards after the change.

## 5. Proposal

**Pure functions** (no kernel headers, host tests at 100 % of each touched file):

| File | Function | Change |
| --- | --- | --- |
| `cywfm_wllink.c` | new `cywfmWlChanspecBw(ctl, centre, band, width)` | the encoder of section 1, the inverse of `cywfmWlChanspecChan()`; 0 for a sideband out of range, 2.4 GHz wider than 40, 160 and 80+80 |
| `cywfm_wlkey.c` | `cywfmWlChanspec()` | becomes `cywfmWlChanspecBw(chan, chan, band, 20)`: one encoder; `CYWFM_WL_CHSPEC_BW20` and `CYWFM_WL_CHSPEC_5G` (`cywfm_wlkey.h`) give way to the `cywfm_wllink.h` defines |
| `cywfm_wlscan.c` | new `cywfmWlChanspecs(buf, len, table)` | splits the `chanspecs` answer into per-control-channel bits (HT40 above, HT40 below, VHT80, with the centre); count checked against `len`; unknown widths skipped |
| `cywfm_wlap.c` | `cywfmWlApChanOk()` | takes a struct: control, centre, width, band, dual band, the firmware's bits for that control channel; 2.4 GHz: 20 MHz only; 5 GHz: 20, 40 or 80 when the firmware listed it, every 20 MHz sub-channel inside 36-48 or 149-165 (DFS: second part) |
| `cywfm_wlapcfg.h`, `.c` | `struct cywfmWlApBss`, `cywfmWlApConfig()` | fields `centre`, `width`; the `chanspec` step uses `cywfmWlChanspecBw()` |

**Kernel glue:**

| File | Change |
| --- | --- |
| `cywfm_wlan.c` `cywfmWlChannels()` | also read command 1 (layout), `nmode`, `vhtmode`, `bw_cap` for 5 GHz, `rxchain` and `chanspecs`; keep the table; wide channels only with layout 2, `nmode` 1 and the width bit; one log line with the counts |
| `cywfm_wlan.c` `cywfmWlRadioCaps()` | 2.4 GHz: 11b, 11g, 11ng, no width flag; 5 GHz: 11a, 11na, VHT, `NET80211_CBW_FLAG_HT40 \| NET80211_CBW_FLAG_VHT80`; then drop the entries the firmware table lacks |
| `cywfm_wlan.c` `cywfmWlAttach()` | `ic_htcaps`, `ic_txstream`, `ic_rxstream`, `IEEE80211_FEXT_VHT`, `ic_vht_cap` before `ieee80211_ifattach()` |
| `cywfm_wlan.c` `cywfmWlVapCreate()`, `cywfmWlNewState()` | station vap: HT and VHT flags cleared (section 4) |
| `cywfm_apcfg.c` `cywfmApSnapshot()` | width and centre from `ic_bsschan`: VHT80 → 80, centre `ic_vht_ch_freq1`; HT40U → 40, control + 2; HT40D → 40, control − 2; else 20; refusal log line names the width |
| `cywfm_ap.c` | log the chanspec sent; read `chanspec` back after `UP` and log a difference |

**Sysctls:** `hw.cywfm.ap_chanspec` (read only, the chanspec of the last start) beside `hw.cywfm.ap_channel`; `hw.cywfm.chanspecs` (read only: counts of 20/40/80 MHz chanspecs from the attach). No new tunable: the width is chosen with `ifconfig`.

**Order** (each step ends compiled on a board with 0 warnings, host tests at 100 %; nothing loaded unless the owner asks):

1. Encoder, `cywfmWlChanspec()` on top of it, define cleanup, tests. Checkpoint: build; station joins send the same chanspecs as before (the tests of `testChanspec` unchanged).
2. `cywfmWlChanspecs()` with crafted answers (count too large, odd length, 80+80, unknown band). Checkpoint: build.
3. Attach reads and the channel table; capabilities; station flags. Checkpoint: build, then (with the owner) load, `ifconfig wlan0 list chan`, station self-test.
4. `cywfmWlApChanOk()`, snapshot, plan. Checkpoint: build; board run W7-W9.

## 6. Board checks for the wide channels

All reads go through `sysctl hw.cywfm.fw_get=...` ([sysctl.md](sysctl.md)); the answer is in `dmesg`. Values in the input are little endian: band 5 GHz is `01000000`, 2.4 GHz `02000000`, chanspec `0xd826` is `26d80000`.

| No. | Probe | Outcome and meaning |
| --- | --- | --- |
| W1 | `fw_get=1` | `02000000`: layout 2, as assumed; `01000000`: layout 1, wide access points refused and station 5 GHz joins need the old layout too |
| W2 | `fw_get=nmode`, `fw_get=vhtmode` (both boards) | 1 / 1 on the Pi 4 and Pi 5: HT and VHT capabilities may be declared; errno 45 or 0 for `vhtmode` on the Zero 2 W: HT only |
| W3 | `fw_get=bw_cap+01000000`, `fw_get=bw_cap+02000000` | 5 GHz `0x7`: 20, 40, 80; 2.4 GHz `0x1` (Linux says 40 is off by default); errno 45: read `fw_get=mimo_bw_cap` |
| W4 | `fw_get=chanspecs/x` with country GB, then DE | count and words; 40 and 80 MHz entries at 36-48 and 149-161 expected; the DFS ones go to [hostap-dfs.md](hostap-dfs.md); a country change must change the list |
| W5 | `fw_get=chanspecs+00e00000` | only 5 GHz 80 MHz entries: the filter input works as Linux uses it; an unfiltered answer means the filter is ignored (harmless) |
| W6 | `fw_get=rxchain`, `fw_get=txstreams` | 1 and 1: one stream, `ic_txstream` 1; errno 45: keep 1 (single antenna on these boards) |
| W7 | access point `channel 36:ht/40`, then `fw_get=chanspec` | `0xd826` read back: the firmware took it; `0xd024` or an error: 40 MHz refused for an access point in this build |
| W8 | client board: join, `hw.cywfm.link_chan` and the join's logged chanspec, `ifconfig -v wlan0 list scan` | the client reports a 40 MHz chanspec and the element dump shows HT operation with a secondary channel above: the firmware builds the elements; 20 MHz on the client: the access point runs 20 MHz whatever was set |
| W9 | `channel 36:vht/80` and `channel 48:vht/80`, read back | `0xe02a` and `0xe32a`; client as W8 with 80 MHz; `fetch` or `iperf3` throughput against 20 MHz for a plausibility check |
| W10 | `channel 1:ht/40` | refused before any command with a log line (2.4 GHz stays 20 MHz) |
| W11 | station mode after the change, both boards | `tools/self-test.sh` passes as before; `ifconfig wlan0` shows no HT flags on the station vap |

## 7. As implemented and deviations

Written and compiled on 2026-11-29 (Pi 4, FreeBSD 15.1, 0 errors, 0 warnings), never loaded. Deviations from sections 4-6:

- **Behind a tunable.** The whole wide-channel offer (attach reads, HT/VHT capabilities, the extra table entries) is behind the loader tunable `hw.cywfm.ap_wide`, default 0, against "no new tunable" in section 5. With 0 the station side, the attach commands and the channel table are unchanged; the station vap flags are cleared in both cases (section 4).
- **Files.** The encoder, the decoder (moved from `cywfm_wllink.c`), the `chanspecs` parser and the offer rule are in the new pure file `cywfm_wlchan.c`, not in `cywfm_wllink.c` and `cywfm_wlscan.c`. Kernel glue: `cywfm_wide.c` (reads, capabilities) and `cywfm_widechan.c` (table, station flags, snapshot, read-back) instead of growing `cywfm_wlan.c` and `cywfm_apcfg.c`.
- **Capabilities fixed at the first read.** They are computed from the attach read; later reads after a country change refresh the list only.
- **`mimo_bw_cap`** values 1 or 2 give 40 MHz at 5 GHz when `bw_cap` is not answered, never 80 MHz.
- **Read-back** of `chanspec` happens after the whole start (after `SET_SSID`), not right after `UP`. It runs with `ap_wide` 0 too, since it only reads.
- **NOHOSTAP.** Entries `cywfmWlApChanOk()` refuses get `IEEE80211_CHAN_NOHOSTAP` (only with `ap_wide` 1). After the DFS decision ([hostap-dfs.md](hostap-dfs.md)) radar channels are not among them.
- **W10.** With no 2.4 GHz HT40 entry in the table, `ifconfig` refuses `channel 1:ht/40` itself; the driver's rule is a second check.
- **DFS sub-channels.** `cywfmWlApChanOk()` no longer refuses 52-144 (owner's decision, [hostap-dfs.md](hostap-dfs.md)); every sub-channel only has to be a 5 GHz channel number and free of the firmware's "not for an access point" mark.
