# Station and access point at once

Design for a second interface on one chip: `wlan0` stays a client of the upstream network while `wlan1` serves its own clients. It builds on the single-vap access point of [hostap-firmware.md](hostap-firmware.md) and [hostap-net80211.md](hostap-net80211.md). The inventory of this driver's one-vap assumptions and the step-by-step plan are in [multi-vap-driver.md](multi-vap-driver.md). Nothing here has run on a chip.

## Marks and sources

| Mark | Meaning |
| --- | --- |
| **[L]** | Linux `drivers/net/wireless/broadcom/brcm80211/brcmfmac`, `master` from git.kernel.org: `cfg80211.c`, `cfg80211.h`, `core.c`, `core.h`, `fweh.c`, `fweh.h`, `fwil.c`, `fwil_types.h`, `bcdc.c`, `p2p.c`, `feature.c`, `common.c`, `fwsignal.c` |
| **[O]** | OpenBSD `sys/dev/ic/bwfm.c` (`master`) |
| **[S]** | FreeBSD 15.1 sources, `/usr/src/sys/net80211` on the Pi (`15.1-RELEASE-p7`); `proto.c` means `ieee80211_proto.c` and so on, numbers are lines of that tree. `ifconfig` from the public `releng/15.1` mirror (`sbin/ifconfig/ifieee80211.c`). Exports checked with `nm /boot/kernel/wlan.ko` |
| **[R]** | this repo (code or a board run) |
| **[U]** | unverified; section 6 names the probe |

## 0. Decision

Feasible on stock GENERIC, no kernel patch. Station on bsscfg 0 / interface 0 (the existing path), access point on bsscfg 1 / interface 1 created with `interface_create`. Both on one channel: the access point follows the station. net80211's multi-vap state coupling (section 2.2) would stop the access point every time the station leaves RUN or scans from a non-INIT state; the driver absorbs those calls in its `iv_newstate` wrapper, with exported functions only. What only a chip can settle: whether `interface_create` works on both firmwares, and what the firmware does to the access point when the station joins on another channel (section 6). The driver avoids the second by stopping and restarting the access point itself.

## 1. Firmware side

### 1.1 Creating the second interface

- **Route.** Linux `brcmf_cfg80211_add_iface()` sends station and AP types to `brcmf_apsta_add_vif()`, and only P2P types to `brcmf_p2p_add_vif()` **[L]**. A plain AP beside a station never uses `p2p_ifadd`, `p2p_disc` or `apsta 1`. Linux sends `apsta 1` only in `brcmf_p2p_set_firmware()` (DOWN, `apsta` 1, UP, for the P2P device) **[L]**. `cywfm` needs no P2P.
- **`interface_create`** is a **GET_VAR** (262), not a set: the name, NUL, then the request structure, on interface 0 without a `bsscfg:` prefix (`brcmf_cfg80211_request_ap_if()`) **[L]**. Linux tries version 1, then version 2, each blindly. If both fail it reads the version (a bsscfg integer query of `interface_create` with input 0) and sends version 3 only if the answer is 3 **[L]**. The answer to a successful request is not used; the IF event confirms.

| Version | Size | Layout (little endian, natural alignment) | Type field |
| --- | --- | --- | --- |
| 1 | 20 | 0 `ver` (16), 4 `flags` (32), 8 MAC (6), 16 `wlc_index` (32) | in `flags`: `0x1` AP, `0x0` station |
| 2 | 20 | 0 `ver`, 2 pad, 4 `flags`, 8 MAC, 14 `iftype` (8), 15 pad, 16 `wlc_index` | `iftype` 1 AP, 0 station |
| 3 | 28 | 0 `ver`, 2 `len`, 4 `fixed_len`, 6 `iftype` (8), 7 `wlc_index` (8), 8 `flags`, 12 MAC, 18 BSSID (6), 24 `if_index` (8), 25 pad (3) | as version 2 |

`flags` bit `0x2` (`WL_INTERFACE_MAC_USE`) makes the firmware take the MAC of the request **[L]**. For an AP, version 1 sends `flags` `0x3` and versions 2 and 3 send `flags` `0x2` **[L]** (`cfg80211.c` 270-312). Which version these firmwares take is unknown **[U]** (probe B1).

- **Older fallback.** When all versions fail, Linux sends a SET_VAR of `bsscfg:ssid` on interface 0 with 40 bytes: bsscfg index (32), SSID length 5, SSID `ssidN`. The index is the first free slot of 0-15 that is not 1, because "bsscfgidx 1 is reserved for legacy P2P" (`brcmf_get_first_free_bsscfgidx()`), so the AP gets bsscfg 2 there **[L]**. The station has no fallback **[L]**. `cywfm` implements the fallback only if B1 shows that no version is taken.
- **Wait.** Linux waits up to 1500 ms (`BRCMF_VIF_EVENT_TIMEOUT`) for the IF event with action ADD; a timeout gives `EIO` **[L]**.
- **Which bsscfg.** The station stays on the primary (bsscfg 0, interface 0) and the AP is the added one, as in Linux, where `wlan0` is the primary and `add_iface` makes the AP **[L]**. The firmware chooses the indexes for `interface_create`. Expected: interface 1, bsscfg 1 **[U]** (B1). The driver takes both from the IF event and never assumes them.
- **MAC address.** Linux derives the second address from the primary with `brcmf_set_vif_sta_macaddr()`: OR `0x02` (locally administered) into byte 0, then XOR byte 3 with `0xa0` on the first call and `0xc0` on the next, alternating **[L]**. An AP always gets the derived address. The firmware echoes the address in the IF event's `addr` field (event message offset 24), and Linux takes it from there for the netdev (`brcmf_add_if()`) **[L]**. Linux never writes `cur_etheraddr` for a secondary interface **[L]**. Reading back `bsscfg:cur_etheraddr` with index 1 shows whether the firmware took the address **[U]** (B2).
- **Removal.** SET_VAR `bsscfg:interface_remove` with the bsscfg index and no data, sent on the secondary's own interface index, then a wait of 1500 ms for IF action DEL (`brcmf_cfg80211_del_apsta_iface()`). Linux sends `mpc 1` first and no DOWN (`brcmf_cfg80211_del_iface()`) **[L]**.

### 1.2 The IF event (54)

The data after the 48-byte event message is 5 bytes: `ifidx`, `action` (1 add, 2 del, 3 change), `flags` (`0x1` NOIF), `bsscfgidx`, `role` (0 station, 1 AP, 2 WDS, 3 P2P GO, 4 P2P client) (`struct brcmf_if_event`, `fweh.h` 279) **[L]**. Linux handles it in `brcmf_fweh_handle_if_event()`, which does the following **[L]**:

- ignores NOIF events that are not for a P2P device;
- refuses `ifidx` or `bsscfgidx` ≥ 16;
- on ADD calls `brcmf_add_if()`, which fills `iflist[bsscfgidx]` and `if2bss[ifidx] = bsscfgidx` and takes the address;
- refuses an ADD for interface 0 that would replace the primary ("ignore IF event").

Event 54 is not in `cywfm`'s mask. Its name is in `cywfmEventName()` (`cywfm_event.c` 48) **[R]**.

### 1.3 Addressing every command

| Path | Where the index goes | Source |
| --- | --- | --- |
| command (ioctl) | BCDC command header, `flags` bits 12-15 (`BCDC_DCMD_IF_MASK` `0xf000`) = interface index; Linux puts `ifp->ifidx` there for every command, prefixed or not (`brcmf_fil_cmd_data()`, `brcmf_proto_bcdc_msg()`) | **[L]**; `cywfmBcdcBuild()` writes 0, `cywfmBcdcParse()` reads it back (`CYWFM_BCDC_IF_MASK`) **[R]** |
| per-BSS variable | `bsscfg:` (7 bytes, no NUL) + name + NUL + bsscfg index (32 bits LE) + value; the plain name for bsscfg 0 (`brcmf_create_bsscfg()`, `fwil.c` 249), and the interface index in the header as above | **[L]** |
| data, transmit | BDC header byte 2 (`flags2`) bits 0-3 = interface index (`brcmf_proto_bcdc_hdrpush()`) | **[L]**; `cywfmDataTxFrame()` writes 0 **[R]** |
| data, receive | the same nibble selects the interface through `if2bss` (`brcmf_proto_bcdc_hdrpull()`); unknown index: dropped | **[L]**; `cywfmBdcParse()` reads it, nobody uses it **[R]** |
| events | event message byte 46 `ifidx`, byte 47 `bsscfgidx`; Linux routes every event except IF by **`bsscfgidx`** (`iflist[emsg.bsscfgidx]`, `brcmf_fweh_event_worker()`) | **[L]**; `cywfmEventParse()` fills `ifIdx`, `bssIdx` and `bcdcIf`, nobody uses them **[R]** |

The variables Linux sends with the prefix on a secondary are `wsec_key`, `wsec`, `wpa_auth`, `auth`, `mfp`, `ssid`, `bss`, and `interface_remove`. It sends plain names, carried only by the header index, for `chanspec`, `mpc`, `closednet`, `apsta`, and `arp_ol`/`arpoe`/`ndoe` (`brcmf_cfg80211_start_ap()`, `brcmf_configure_wpaie()`) **[L]**. `cywfm` copies this split. Whether the firmware would also accept every per-BSS name with the header index alone is **[U]** and is not relied on.

**What `cywfm` sends, and where it must go once two interfaces exist:**

| Sender | Commands and variables | Scope |
| --- | --- | --- |
| join (`cywfmAssocSend()`) | `DOWN`, `SET_INFRA`, `SET_AUTH`, `SET_WPA_AUTH`, `SET_WSEC`, `SET_PM`, `roam_off`, `mfp`, `wpaie`, `UP`, `join`, `SET_SSID` | station interface; `DOWN`/`UP` act on the whole radio and must not be sent while the AP runs (1.5) |
| leave (`cywfmAssocLeave()`) | `DISASSOC` (52) | station interface |
| after association | `assoc_info`, `assoc_req_ies`, `assoc_resp_ies` | station interface |
| keys (`cywfmKeyRun()`, `cywfmKeysGroupSend()`) | `wsec_key` | the vap's interface, prefixed for the AP |
| scan (`cywfmScanCurchan()`, `cywfmScanAbort()`) | `UP`, `escan`, `SCAN` (50) | station interface (global in effect) |
| link (`cywfmLinkRead()`) | `GET_RSSI`, `GET_PHY_NOISE`, `GET_RATE`, `chanspec`, `qtxpower` | station interface |
| AP start and stop (`cywfm_wlapcfg.c` plan) | `mpc`, offloads, `SET_REGULATORY`, `SET_BCNPRD`, `SET_DTIMPRD`, `DOWN`, `apsta`, `SET_INFRA`, `SET_AP`, `chanspec`, `UP`, security, `SET_SSID`, `closednet`, `ap_isolate`, `wme_bss_disable` | AP interface; on bsscfg 1 without `DOWN` and `apsta 0` (1.4) |
| stations (`cywfm_apkick.c`) | `SCB_DEAUTHENTICATE_FOR_REASON` (201), `SET_SCB_AUTHORIZE` (121/122) | AP interface |
| global | `event_msgs`, `country`, `GET_VALID_CHANNELS`, `mcast_list`, `allmulti`, radio `UP`/`DOWN` of `ic_parent`, firmware init | interface 0. Linux sets `event_msgs` on the primary only **[L]**; `mcast_list` per interface **[U]** |

### 1.4 Starting and stopping the AP on bsscfg 1

`brcmf_cfg80211_start_ap()` sends `DOWN` and `apsta 0` only when `ifidx == 0 || (!RSDB && !MCHAN)` **[L]**. Both chips list `mchan` **[R]**, so for an AP on interface 1 Linux sends neither, and sends everything else of the table in [hostap-firmware.md](hostap-firmware.md), section 2, through the AP's interface: `SET_INFRA` 1, `SET_AP` 1, `chanspec`, `UP`, security, `SET_SSID` **[L]**. The `bss` variable (`{bsscfgidx, enable}`) is used only for P2P GO, never for a plain AP **[L]**. `brcmf_cfg80211_stop_ap()` does not tell a secondary from the primary: it sends empty `SET_SSID`, `DOWN`, `SET_AP` 0, `UP` on the AP's interface **[L]**. That `DOWN` would stop the station's link too **[U]**. For bsscfg 1, `cywfm` stops with the empty `SET_SSID` alone and leaves `SET_AP` as it is until `interface_remove` (probe B6).

### 1.5 Channels, mchan, roaming, power

- **One channel.** `brcmf_setup_ifmodes()` advertises STA+AP with `num_different_channels = 1 + (rsdb || (p2p && mchan))`, and the second channel is only for the STA+P2P combination. STA ≤ 1 and AP ≤ 1 share one channel **[L]**. `BRCMF_FEAT_MCHAN` ("multi-channel for concurrent P2P") is used only there and in the start condition of 1.4 **[L]**. So `mchan` does not mean an AP and a station on two channels.
- **Station moves.** Linux has no code for an AP that should follow the station, and no CSA. The only text on it is a P2P comment: start the virtual interface on the primary's current channel (`p2p.c` 2091) **[L]**. What the firmware does with a running AP when the station joins another channel (moves the AP, refuses the join, or drops the AP) is **[U]** (B7). **Design:** the driver does not leave this to the firmware. A station join on a channel other than the AP's first stops the AP's BSS, and the AP is restarted on the station's channel once the station reaches RUN (section 3.3).
- **Roaming.** `roam_off` is set by Linux on the primary only (`brcmf_dongle_roam()`) **[L]**. `cywfm` sends `roam_off 1` with every join by default (`hw.cywfm.roam_off`) **[R]**. While an AP exists, the driver sends 1 whatever the sysctl says, because a firmware roam changes the channel under the AP.
- **`mpc`.** It is set per call on the interface given. The AP start sends 0 and the stop and interface removal send 1, with no bookkeeping across interfaces (`brcmf_set_mpc()`) **[L]**. `mpc` 0 from the AP start stays until the AP stops; the station path never sends `mpc` **[R]**.
- **Power save.** Linux has no AP-specific handling of `SET_PM` (`brcmf_cfg80211_set_power_mgmt()`) **[L]**. `cywfm` sends `SET_PM hw.cywfm.pm` (default 0) on each join **[R]**. While an AP exists, the driver sends 0: a sleeping station radio would miss its own clients. Whether the firmware refuses PM anyway is **[U]**.
- **Flow control.** A second interface needs no firmware signalling: with the default `fcmode` 0, Linux sends no `tlv`, and transmit goes `brcmf_proto_txdata(ifidx)` → header with that index (`fwsignal.c`, `bcdc.c` 333-350) **[L]**. The SDPCM credit and the fifo mask stay shared by both interfaces **[R]**.

### 1.6 Chips and pitfalls

| | Pi 4 / Pi 5 (CYW43455, 7.45.286) | Zero 2 W (43430 family, 7.45.96.s1) |
| --- | --- | --- |
| `cap` | `ap sta ... p2p proptxstatus mchan p2po ...`, no `mbss`, no `rsdb` **[R]** | same words, no `mbss`, no `rsdb` **[R]** |
| build tag | no `apsta`, no `p2p` (has `wfds`) **[R]** | `p2p`, `mchan`, `apsta` **[R]** |
| `interface_create` | **[U]** B1 | **[U]** B1; RAM is smaller, a refusal with an out-of-memory status is possible **[U]** |
| bands | 2.4 and 5 GHz **[R]** | 2.4 GHz only **[R]** |

Linux has no quirk for 43430 or 4345 about `apsta` or `interface_create`. The `feature.c` quirks clear `mbss` for 4330 and 43362 only **[L]**.

**Pitfalls:**

- **Bring-up order.** Linux states no required order **[L]**. net80211 imposes one (2.2).
- **Station disconnect.** A station disconnect must not reach the AP: no `DOWN` from the station path.
- **Stop delay.** Linux waits 400 ms before stopping an AP ("deauths outstanding") **[L]**. The existing stop keeps that wait.

## 2. FreeBSD net80211 side

### 2.1 Several vaps on one com

- `wlan_clone_create()` checks only that the mode is in `ic_caps`. It passes `icp_macaddr` when `IEEE80211_CLONE_MACADDR` is set, else `ic_macaddr` (`freebsd.c` 139-157) **[S]**. `ifconfig` sets `IEEE80211_CLONE_BSSID` only with the clone option `bssid` and `CLONE_MACADDR` only with `wlanaddr` (`ifieee80211.c` 6116-6124, 6167, 6384) **[S]**, so by default both vaps would get the chip's address.
- `ieee80211_vap_setup()` copies `ic_macaddr` into `iv_myaddr` (`ieee80211.c` 577) and sets `IEEE80211_FEXT_UNIQMAC` for either clone flag (615) **[S]**. `ieee80211_vap_attach()` takes the `mac` argument as the interface's address, and `iv_myaddr` follows a later `ifconfig ether` (`freebsd.c` 1131, 1221-1222) **[S]**.
- **`ic_vap_create` must:**
  - allow exactly two combinations: no vap + one STA or HOSTAP (bsscfg 0, unchanged); and one STA + one HOSTAP (bsscfg 1). It refuses a second vap when the first is HOSTAP, two STAs, two APs, monitor, WDS, IBSS and mesh;
  - for the second vap, derive the address as Linux does (1.1), or take `wlanaddr` if it is unicast and locally administered;
  - create the firmware interface before `ieee80211_vap_attach()`, then pass the address the IF event confirms as `mac`, so that `iv_myaddr` is the AP's BSSID (`ieee80211_create_ibss()` uses `iv_myaddr`, `node.c` 363-366) **[S]**;
  - accept `IEEE80211_CLONE_BSSID` for the second vap, since its address is unique anyway;
  - not allow a change of the AP's address after creation.
- `ic_opmode` is read in `proto.c` 1571 (WME) and `node.c` 2913 (11g slot), neither of which matters without `C_WME` **[S]**. The driver sets it to HOSTAP while an AP vap exists.

### 2.2 The single-channel coupling (15.1, exactly)

net80211 runs one state task per vap, but `ieee80211_new_state_locked()` and `ieee80211_newstate_cb()` look at the other vaps:

1. **Counting (`proto.c` 2755-2766).** Every other vap in RUN or above counts as running. Every one in SCAN, AUTH, ASSOC or CAC counts as scanning **[S]**.
2. **INIT → SCAN (2784-2826).** If another vap is scanning, the request is dropped with `IEEE80211_FEXT_SCANWAIT` set and `return 0`; no task runs (2789-2798). If another vap is running, a STA stays SCAN and any other mode is turned into **RUN** (2801-2812) **[S]**.
3. **hostap INIT → RUN** (`hostap.c` 263-273) calls `ieee80211_create_ibss(vap, ic_curchan)`. That is the channel the station set, not `iv_des_chan`. `create_ibss` then queues RUN → RUN through `ieee80211_sta_join1()` (`node.c` 861-935) **[S]**. So net80211 already puts the AP on the station's channel.
4. **SCAN forced from a non-INIT state** (`newstate_cb`, `proto.c` 2593-2603, "XXX not always right, assumes ap follows sta") calls `markwaiting()` (2415-2437). It does two things to every other vap not in INIT **[S]**:
   - it calls **`iv_newstate(vap, INIT, 0)` directly**, without the task;
   - it then sets `SCANWAIT`.
5. **On RUN of the scanning vap** (2671), `wakeupwaiting()` (2446-2495) clears `SCANWAIT` and calls `iv_newstate(vap, STA ? SCAN : RUN, 0)` directly (2488) **[S]**.
6. **The station state machine.** Direct calls are not deferred, so the AP's deferred path sees RUN → RUN and only clears `OACTIVE` (2627-2660) **[S]**.

The station goes to SCAN from a non-INIT state often:

- `cywfmAssocGiveUp()` after a failed join (AUTH → SCAN) and the link-loss and roam handling (RUN → SCAN) in `cywfm_assoc.c` **[R]**;
- net80211's own failures (`sta.c` 174, 1019, 1135, 1843) **[S]**;
- a channel `ioctl` on a running vap (`ioctl.c` 2044) **[S]**.

Each time, stock net80211 runs `hostap_newstate(INIT)` on the AP vap. That disassociates every station through `ic_send_mgmt`, resets the BSS (`hostap.c` 167-187) **[S]**, and makes `cywfmApNewState()` stop the firmware BSS **[R]**. If the station never reaches RUN again, the AP stays down.

**Telling the direct calls apart.** `iv_newstate` has exactly four callers: `markwaiting` (2432), `wakeupwaiting` (2488), the REINIT path (2583, after `iv_nstate = INIT`) and the normal path (2609, after `iv_nstate = nstate` from the queue) **[S]**. `iv_nstate` is written only in `newstate_cb` and not when a change is queued (2880-2901) **[S]**. Hence **a call with `nstate != vap->iv_nstate` comes from `markwaiting` or `wakeupwaiting`**, and a `markwaiting` call is the one with `nstate == INIT`.

**What the driver does in `cywfmWlNewState()`** (com lock held, net80211 task):

| Call | Driver action |
| --- | --- |
| `INIT`, `nstate != iv_nstate`, vap in RUN (parked by the other vap's SCAN) | **absorb**: set the driver's `parked` flag on that interface, return 0 without the parent and without any firmware command; `iv_state` stays RUN, nodes and BSS stay |
| the other vap's own `SCAN` (normal path, right after `markwaiting`, 2609) | for every parked interface: clear `IEEE80211_FEXT_SCANWAIT` and `parked`, so `wakeupwaiting()` never touches it |
| hostap `RUN` with `nstate != iv_nstate` (a real deferred start being woken, iv_state INIT) | pass to the parent; the BSS start waits for the RUN → RUN of `create_ibss` (3.3) |
| everything else | unchanged |

Absorbing is safe for net80211: the other vap's scan uses only its own vap and the firmware's scan offload. `ic_set_channel` is a no-op **[R]**. With `IEEE80211_FEXT_SCAN_OFFLOAD` set, `scan_start` puts no station into power save (`scan_sw.c` 656-658) and the scan's return to `ic_bsschan` only calls `ic_set_channel` (831-836) **[S]**. Only one vap scans per com (`ss_vap`, `scan.c` 233-254) **[S]**, and an AP with a channel set or a running station never scans (2 and 3 above).

**What stays as net80211 does it (accepted, documented):**

- **AP up while the station is in SCAN, AUTH or ASSOC.** The AP waits (`SCANWAIT`) until the station reaches RUN, then starts on its channel. With no upstream network the AP does not come up. Bringing the AP up first, or while the station is associated, avoids the wait.
- **The AP's `channel` setting.** It is used only while no station runs (`hostap.c` 214-224). With a running station the AP takes the station's channel, and the driver logs the difference.
- **A channel change on the AP** while the station runs (`ioctl.c` 2031, "XXX need state machine for other vap's to follow") is not supported. The station is parked (absorbed) and the AP restarts on its new channel; the firmware's answer is **[U]**.

No deadlock: an absorbed call sends nothing and keeps the lock. Firmware commands are sent only in the vap's own normal path, which drops and retakes the com lock as in the single-vap driver **[R]**. The driver uses `ieee80211_new_state_locked()` under the lock and `ieee80211_new_state()` from tasks, both exported **[S]**. `ieee80211_csa_startswitch()` is exported too, but it drives beacons that net80211 builds, which `cywfm` does not use **[S]**.

## 3. Proposal (summary; details per file in [multi-vap-driver.md](multi-vap-driver.md))

### 3.1 Data

`struct cywfmIf sc->ifs[CYWFM_IF_MAX]` (2), indexed by firmware interface index. Each entry holds the vap, the `ifp`, the role (none, STA, AP), `ifIdx`, `bssIdx`, the MAC, and the state that is one-per-softc in the single-vap driver: `ifRunning`, `portOpen`, the key gate, its own transmit queue, the held EAPOL frame (station only), and `parked`. A pure map `cywfmWlIfMap` (bsscfg → interface and back, sizes 16) routes events by `bssIdx` and data by BDC index. Entry 0 always exists once a vap exists.

### 3.2 Pure, host-tested (new `driver/cywfm_wlif.c`, `.h`; `tests/test_wlif.c`)

- `cywfmWlIfVar()`: the `bsscfg:` encoding (plain for 0, the name limit checked).
- `cywfmWlIfCreate()`: `interface_create` versions 1, 2, 3.
- `cywfmWlIfEventParse()`: IF event data, length, action, role and index range.
- `cywfmWlIfMac()`: the derived address.
- The map functions.

Changed pure functions:

- `cywfmBcdcBuild()` takes `ifIdx`, checked to be at most 15 (`tests/test_bcdc.c`).
- `cywfmDataTxFrame()` takes `ifIdx` (`tests/test_data.c`).
- `cywfmFwProbeParse()` learns `<request>@<n>`: bsscfg `n` for variables, interface `n` for commands (`tests/test_fwprobe.c`).

### 3.3 Behaviour

1. **Create.** The second `ic_vap_create` sends `interface_create` (v1, v2, then the version read) with the derived MAC and waits 1500 ms for IF ADD. It does not hold `cywfmWlSx`: the event task signals a condition under a leaf mutex. It fills `ifs[ifidx]` from the event and attaches the vap.
2. **Delete.** It sends `bsscfg:interface_remove` on the AP interface and waits for IF DEL. At module unload the event task has already stopped (`cywfmWlDetach()` comment) **[R]**, so it does not wait there.
3. **Station join with an AP present.** No `DOWN`/`UP` (`join_down` treated as 0, `cywfmInfraSet` true), `roam_off` 1, `SET_PM` 0. If the join's channel differs from the AP's, the AP BSS is stopped first, inline: generation bumped, kicks of the old BSS dropped **[R]**.
4. **Station enters RUN.** If the AP vap is in RUN and its firmware BSS is stopped or on another channel, a task queues AP `INIT` then AP `SCAN`. Item 2 of 2.2 turns that SCAN into RUN on `ic_curchan`, so the AP restarts on the station's channel. Clients must associate again: there is no CSA.
5. **AP BSS start.** It runs after the parent `hostap_newstate`, on the first RUN whose `iv_bss` came from `create_ibss`. The INIT → RUN call itself starts nothing, because there `iv_bss` is still the old node. The plan for bsscfg 1 drops `DOWN` and `apsta 0`, and the stop is the empty `SET_SSID` only.
6. **Events.** Routed by `bssIdx` through the map; an unknown index is logged and dropped. IF events go to the creation code. Data: receive by BDC index, transmit with the vap's index.

### 3.4 Order and size

Step 0 introduces the index everywhere with index 0 only. Each step after it compiles and keeps single-vap station and single-vap AP mode unchanged. The steps, the first board stop and the size estimate (about 1300 lines over 25 files, a third of them tests) are in [multi-vap-driver.md](multi-vap-driver.md), section 3.

## 4. Constraints for the README

- **One radio.** Both interfaces share one channel, the station's. The AP starts on it and moves with the station: it restarts and its clients associate again. Off-channel scans of the station take air time from the AP **[U]**.
- **Throughput, in principle.**
  - Traffic a client sends upstream crosses the air twice on the same channel (client to board, board to upstream access point), so at most about half the air time of a single link is left for it, before contention.
  - Every forwarded packet also crosses the SDIO bus twice, and both interfaces share one transmit credit window and one flow-control mask.
- **Supported.** One station plus one access point (station `wlan0` created first, AP `wlan1`). Also, unchanged: one station alone, or one access point alone.
- **Not supported.** Two access points (no `mbss`), two stations, an access point created before the station, monitor, WDS, IBSS and mesh, a different channel for the AP while the station runs, a changed address on the second interface.
- **Behaviour.** The AP comes up when the station is associated, or at once if it was up before the station started.

## 5. Risks

| Risk | Answer |
| --- | --- |
| net80211's `markwaiting` stops the AP on every station rescan (2.2) | absorbed in the wrapper by the `iv_nstate` test, `SCANWAIT` cleared; 15.1 re-read on the board before step 4; 15.0 compared from the public `releng/15.0` mirror in summary only, no difference found ([multi-vap-driver.md](multi-vap-driver.md), section 5) **[U]** |
| firmware refuses `interface_create` (version, memory on the 43430) | B1 per chip; fallback `bsscfg:ssid` (bsscfg 2) |
| `DOWN` anywhere kills both links | removed from the join and the bsscfg-1 stop; `ic_parent` sends `DOWN` only when no vap runs **[R]** |
| station joins on another channel | the driver stops and restarts the AP (3.3); B7 shows whether the firmware would have coped |
| events or data with an unexpected index | step 0 logs every event and frame whose index is not 0 before anything is routed |

## 6. Board checks

Read-only probes need no new code and run with the module loaded and no `wlan` interface. `interface_create` is a **read** in the firmware's sense but **creates** an interface: never send it through `fw_get`. A `bsscfg:...` text is not a read. The `:` makes `fw_get` parse it as a write, and the hex check refuses it, so the `@n` form of step 0 is needed for bsscfg reads.

| # | Probe | Outcomes |
| --- | --- | --- |
| A1 | `sysctl hw.cywfm.fw_get=apsta` | 1: concurrent mode on by default; 0: needs `apsta 1` (with `DOWN`, before any join) if B1 fails; errno 45: unknown name on this build (the Pi 4 tag has no `apsta`) |
| A2 | `fw_get=mpc`, `fw_get=roam_off`, `fw_get=85` (`GET_PM`) | defaults the AP start and the join overwrite |
| A3 | `fw_get=csa` | errno 45: no firmware channel switch; else a later CSA option exists |
| A4 | `fw_get=bss+00000000` | an answer: the `bss` variable exists (its meaning **[U]**); errno 45: not on this build |
| A5 | after step 0: `fw_get=ssid@0`, `fw_get=ssid@1`, `fw_get=cur_etheraddr@1` | `@0` equal to the plain read: the prefix encoding works; `@1` an error (expected: bad or not found bsscfg): no bsscfg 1 before creation |
| B1 | step 3, `ifconfig wlan1 create wlandev cywfm0 wlanmode hostap` with `wlan0` associated | log: which `interface_create` version was taken (firmware status of each), the IF event (`ifidx`, action 1, `bsscfgidx`, role 1, address), time to it; a refusal of all versions: try `bsscfg:ssid`; an out-of-memory status on the Zero 2 W: not possible there |
| B2 | after B1: `fw_get=cur_etheraddr@1`, `fw_get=ssid@1` | the derived address: the firmware took it; another address: use the event's |
| B3 | during B1: `ping -i 0.2` to the upstream router, `hw.cywfm.ctl_fw_errors`, events | no loss and no LINK down on bsscfg 0: creation does not disturb the station |
| B4 | `ifconfig wlan1 destroy` | IF action 2 within 1500 ms, station still associated; `fw_get=ssid@1` an error again |
| B5 | step 5, `wlan1 up` with `wlan0` associated, open network | beacon seen from the second board on the station's channel (`ifconfig wlan0 list scan` there); `chanspec@1` equals `chanspec@0`; events of the AP carry `ifIdx` 1 and `bssIdx` 1; data from its client carries BDC index 1 (logged in step 0) |
| B6 | `wlan1 down` | the empty `SET_SSID` on interface 1 stops the beacon (second board), the station link stays; if the beacon stays, the stop needs `bss@1` 0 or `interface_remove` |
| B7 | upstream access point moved to another channel, AP up | with the driver's stop and restart: AP back on the new channel after the station's RUN, clients join again. Once, with the restart disabled (debug): what the firmware does alone (beacon moves, join refused, AP silent) |
| B8 | upstream access point switched off for 60 s | station SCAN loop, AP keeps beaconing (absorbed), no `ap_bss_failed`; upstream back: station RUN, AP untouched if on the same channel |
| B9 | AP up while `wlan0` has no network | AP waits; comes up within one join of the station appearing |
| B10 | `hw.cywfm.pm=2` with the AP up | the join sends 0 (log); then once with the override disabled: whether the firmware accepts PM on the station while an AP runs |
| B11 | client of `wlan1` downloads through `wlan0` (`fetch`, 60 s), then the same through `wlan0` alone | the ratio for the README; `flow_stops`, `tx_queue_peak` |
| B12 | all of the above on the Pi 4 and on the Zero 2 W | per-chip answer for 1.6 |
