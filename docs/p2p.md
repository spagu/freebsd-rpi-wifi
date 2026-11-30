# P2P (Wi-Fi Direct)

Whether `cywfm` can offer Wi-Fi Direct on FreeBSD: what the firmware of the two chips has, what FreeBSD 15.1 lacks in the kernel and in userland, and what could be offered without changing either. From sources only; nothing here ran on a chip.

## Marks and sources

| Mark | Meaning |
| --- | --- |
| **[S]** | FreeBSD 15.1 kernel (`15.1-RELEASE-p7`), `sys/net80211`. Numbers are lines of that tree. `action.c` means `ieee80211_action.c`, and so on |
| **[W]** | FreeBSD userland from `freebsd/freebsd-src`: `releng/15.1` at `bb03631fe3b7` and `main` at `4227d7d43720`. `contrib/wpa` is `hostap` 2.11 on 15.1. Port `security/wpa_supplicant` from `freebsd/freebsd-ports` at `8a6b778f8375` |
| **[L]** | Linux `drivers/net/wireless/broadcom/brcm80211/brcmfmac`, `master` at `4f069ab1ec24`: `p2p.c`, `p2p.h`, `fweh.h`, `fwil_types.h`, `feature.c`, `cfg80211.c`. Facts about the firmware only |
| **[O]** | OpenBSD `sys/dev/ic/bwfm.c`, `bwfmreg.h`, `master` at `264cada888a0` |
| **[R]** | this repo: code, firmware files of `tools/firmware.list`, or a board run named |
| **[U]** | unverified; section 6 names the probe |

## 0. Decision

**No P2P in `cywfm`, and no driver code for it in this task.** FreeBSD 15.1 has no P2P anywhere: net80211 has no P2P interface type, no way for userland to send or receive public action frames, no listen on another channel, and no P2P power save. The base `wpa_supplicant` and `hostapd` are built without P2P, and `driver_bsd.c` has none of the operations P2P needs. Nothing on FreeBSD would call P2P code in the module, so there is nothing to write. The chips have the firmware side (section 1); the missing parts are FreeBSD's (sections 2 and 3). Section 5 holds the material for a report to FreeBSD, for the owner to send.

What works without P2P (section 4): a Wi-Fi Direct device that also speaks plain Wi-Fi can join the module's existing access point, and the module's station may be able to join a P2P group as a legacy client **[U]**. Neither needs anything new in the module.

## 1. What the firmware offers

| | Pi 4 / Pi 5 (CYW43455, 7.45.286) | Zero 2 W (43430 family, 7.45.96.s1) |
| --- | --- | --- |
| `cap` words | `p2p`, `mchan`, `p2po`, `anqpo`, from the chip **[R]** | `p2p`, `mchan`, `p2po`, `anqpo`, from the chip **[R]** |
| build tag | `wfds`, no `p2p` **[R]** | `p2p`, `mchan`, `apsta` **[R]** |
| P2P names in the RAM image (`strings`) | `p2p_attach`, `p2p_enab`, `p2p_process_prbreq_ext`, `p2p_bss_upd_register`, `p2p_assoc_upd_register`, `p2p_tsf_upd_register`, `p2p_intr_register`, `mchan_*` **[R]** | only `p2p`, `p2po`, `mchan`, `apsta`, `interface_create` **[R]** |
| variables Linux uses (below) | not in the file; as for `join`, they may be in ROM **[U]** (P1) | the same **[U]** (P1) |

Both lists are in [net80211-design.md](net80211-design.md), section 9. `brcmfmac` takes `p2p` as `BRCMF_FEAT_P2P` and `mchan` as `BRCMF_FEAT_MCHAN` (`feature.c` 39-40) **[L]**. `p2po` and `anqpo` (P2P and ANQP offload) are not used by `brcmfmac` at all **[L]**. OpenBSD has no P2P: `bwfmreg.h` names events 55 and 72 (712, 726) and `bwfm.c` uses neither **[O]**.

### 1.1 What `brcmfmac` does with it

Facts about the firmware interface, from `p2p.c` and `fwil_types.h` **[L]**. Names are firmware variables sent with `GET_VAR`/`SET_VAR`; "bsscfg" means the `bsscfg:` prefix of [multi-vap.md](multi-vap.md), section 1.3.

| Step | Variable or event | Payload | Where |
| --- | --- | --- | --- |
| prepare | `DOWN`, `apsta` 1, `UP`, `p2p_disc` 0, then `p2p_da_override` (the P2P device address, 6 bytes) | | `brcmf_p2p_set_firmware()`, 456-477 |
| discovery interface | `p2p_disc` 1 on the primary; the firmware answers with IF event 54 (action ADD); `p2p_dev` read back gives its bsscfg index | | `brcmf_p2p_create_p2pdev()`, 2171-2240 |
| discovery state | `p2p_state`, bsscfg, on the discovery bsscfg | `struct brcmf_p2p_disc_st_le`: state (8 bits: 0 scan, 1 listen, 2 search), chanspec (16), dwell in ms (16), not packed | 99-122, 568-577 |
| search | `p2p_scan`, bsscfg | type `'E'` and escan parameters, SSID `DIRECT-` | 125-140, 780 |
| listen | `p2p_state` 1 with a channel and dwell; event 55 (`P2P_DISC_LISTEN_COMPLETE`) at the end | | `fweh.h` 78 |
| probe requests heard | event 72 (`P2P_PROBEREQ_MSG`); event 44 (`PROBREQ_MSG`) | the frame | `fweh.h` 68, 92 |
| action frame out | `actframe`, bsscfg | `struct brcmf_fil_af_params_le`: channel (32), dwell (32), BSSID (6), 2 pad, then destination (6), length (16), packet id (32), up to 1800 bytes of body | `fwil_types.h` 229-242; `p2p.c` 1582 |
| action frame result | events 59 (`ACTION_FRAME`), 60 (`ACTION_FRAME_COMPLETE`), 70 (`ACTION_FRAME_OFF_CHAN_COMPLETE`); `actframe_abort` | | `fweh.h` 81, 82, 90; `p2p.c` 1311 |
| action frame in | event 75 (`ACTION_FRAME_RX`) | the frame body | `fweh.h` 95 |
| group interface | `p2p_ifadd` on the primary, `p2p_ifupd` to change, `p2p_ifdis`, `p2p_ifdel` | `struct brcmf_fil_p2p_if_le`: address (6), type (16: 0 client, 1 GO, 2 GO with dynamic beacon, 3 device), chanspec (16) | `fwil_types.h` 204-221; `p2p.c` 2101, 2138, 2151, 2161 |
| roles in the IF event | 3 P2P GO, 4 P2P client | | `fweh.h` 196-197; named in `cywfmWlIfRoleName()` **[R]** |
| GO start | `bss` (`{bsscfg index, enable}`) instead of `SET_SSID` | | `cfg80211.c` 5481, 5566 |
| P2P elements | `vndr_ie`, bsscfg, per frame type (beacon, probe response, probe request, association) | | `cfg80211.c` 4915-5069 |

`brcmfmac` sets no notice of absence and no opportunistic power save: `p2p.c` and `cfg80211.c` have no `noa`, `ctwindow` or `opp_ps` **[L]**. Whether the firmware runs them on its own for a GO is unknown **[U]**.

The module has the infrastructure a P2P interface would use: `interface_create`, the IF event, bsscfg-prefixed variables and the interface index in commands, data and events ([multi-vap-driver.md](multi-vap-driver.md)). A P2P group interface would come from `p2p_ifadd` rather than `interface_create`, and bsscfg 1 is the one Linux keeps for "legacy P2P" ([multi-vap.md](multi-vap.md), 1.1) **[L]**.

## 2. What FreeBSD lacks: the kernel (net80211, 15.1)

| Piece P2P needs | What 15.1 has | Where **[S]** |
| --- | --- | --- |
| interface types for P2P device, GO, client | none. The operating modes are IBSS, STA, WDS, AHDEMO, HOSTAP, MONITOR, MBSS; `IEEE80211_OPMODE_MAX` is MBSS + 1. A GO would have to be a HOSTAP vap and a client a STA vap; a P2P device (discovery without a BSS) has no mode at all | `_ieee80211.h` 84-92 |
| P2P anywhere | three comments that name it as future work ("off-channel P2P STA/AP", "STA+STA multi-channel operation (eg p2p)", "When net80211 grows p2p") | `proto.c` 922, 1228, 1781 |
| public action frames received | `ieee80211_recv_action()` dispatches BA, HT, self-protected, mesh, vendor and VHT; public (category 4) goes to `recv_inval` and is dropped. A STA vap takes action frames only in RUN; a HOSTAP vap drops them from a node it does not know ("unknown node"), which every peer in P2P discovery is | `action.c` 239-290; `sta.c` 2022-2038; `hostap.c` 2375-2394 |
| public action frames sent | `ieee80211_send_action()` has the same six categories, none public | `action.c` 128-158 |
| frames to and from userland | no ioctl to send a management frame and no routing message carrying a received one. The routing messages are `RTM_IEEE80211_ASSOC` (100) to `RTM_IEEE80211_RADIO` (116); the last ioctl number is `IEEE80211_IOC_IC_NAME` (210) | `ieee80211_freebsd.h` 649-665; `ieee80211_ioctl.h` 752 |
| raw transmit through `bpf(4)` | exists: `ieee80211_output()` takes an `AF_IEEE80211` frame from a bpf write, but only on a vap that is up, running and not scanning (the request carries no channel or dwell time), and hands it to `ic_raw_xmit`. `cywfm` drops every such frame (`cywfmWlRawXmit()`, `cywfm_wlan.c` 403-412 **[R]**): the firmware sends its own management frames and has no transmit path for a whole 802.11 frame except `actframe` | `output.c` 744-794 |
| listen on a channel for a time (remain on channel) | none. The only off-channel dwell is the background scan's fixed 150 ms | `scan_sw.c` 73-81, 351-356 |
| probe requests to userland | none. A STA vap discards probe requests ("not handled"); P2P listen must answer them with a P2P probe response | `sta.c` 2039-2046 |
| P2P elements in frames | `IEEE80211_IOC_APPIE` stores extra elements for beacons (HOSTAP and IBSS only), probe responses, probe requests, association request and response, and the WPA/RSN blob. That is the one piece that exists. A FullMAC driver must copy them to the firmware itself | `ioctl.c` 2440-2481 |
| notice of absence, opportunistic power save, CTWindow | none: no such word in `sys/net80211` | (grep of `absence`, `noa`, `ctwindow`, `oppps`: empty) |
| a capability bit for P2P | none among `IEEE80211_C_*` (`_ieee80211.h` 472-505) or `IEEE80211_FEXT_*` (`ieee80211_var.h` 676-703) | |

`main` is the same for the operating modes (`_ieee80211.h` 84-92) and has no P2P, frame transmit or listen request in `ieee80211_ioctl.h` **[W]**.

## 3. What FreeBSD lacks: userland

| Piece | What is there | Where **[W]** |
| --- | --- | --- |
| base `wpa_supplicant` build | `usr.sbin/wpa/Makefile.inc` 32-66 and 68-93 define no `CONFIG_P2P` and no `CONFIG_AP`; `usr.sbin/wpa/wpa_supplicant/Makefile` 13-39 builds no `p2p_supplicant.c`, no `ap.c`, and `usr.sbin/wpa/src/Makefile` 1-16 builds no `src/p2p` library. `offchannel.c` is built (28) but has nothing to call in `driver_bsd.c` | 15.1 and `main` alike |
| base `hostapd` build | the same `Makefile.inc`, no `CONFIG_P2P` (`usr.sbin/wpa/hostapd/Makefile` 11-15) | |
| port `security/wpa_supplicant` 2.12 | `P2P` is an option (`OPTIONS_DEFINE`, line 46), off by default (`OPTIONS_DEFAULT`, 48-54). Switched on it writes `CONFIG_P2P=y` (179-182) and `CONFIG_AP=y` (187) | port Makefile |
| `driver_bsd.c` capabilities | `wpa_driver_bsd_get_capa()` copies `drv->capa`, which sets `WPA_DRIVER_FLAGS_AP` from `IEEE80211_C_HOSTAP` and nothing for P2P (`driver_bsd.c` 1614-1615, 1771-1777). `wpas_p2p_init()` returns at once without `WPA_DRIVER_FLAGS_P2P_CAPABLE` (`p2p_supplicant.c` 4898), so even a port built with P2P offers none on a BSD interface | 15.1; `main` the same (1619, 1639) |
| `driver_bsd.c` operations | the ops table (`driver_bsd.c` 1855-1889) has none of `send_action`, `remain_on_channel`, `cancel_remain_on_channel`, `probe_req_report`, `if_add`, `set_ap`, `set_ap_wps_ie`, `send_mlme`, `set_p2p_powersave` (`driver.h` 4021, 4057, 4071, 4087, 3873, 3524, 3965, 3370, 4175). `main` adds only a `p2p_mode` argument to `wpa_driver_bsd_init()` (1683), unused; the argument is not a FreeBSD change but comes from upstream hostap `ebffcffd7a74` ("P2P2: Set P2P mode (R1 vs. R2) in the driver", committed 2024-11-25, it changes `driver_bsd.c` with every other driver); `releng/15.1` `driver_bsd.c` has no `p2p_mode` | |
| events | `driver_bsd.c` posts none of `EVENT_RX_MGMT`, `EVENT_TX_STATUS`, `EVENT_REMAIN_ON_CHANNEL`, `EVENT_RX_PROBE_REQ` (`driver.h` 5404-5446); its routing socket handler knows only the `RTM_IEEE80211_*` messages of section 2 | |
| extra elements from `hostapd` | `hostapd_set_ap_wps_ie()` returns 0 when the driver has no `set_ap_wps_ie` (`ap_drv_ops.c` 250-256), and the P2P elements go only that way (127-131). `driver_bsd.c` passes only the WPA/RSN blob (`set_generic_elem` → `IEEE80211_APPIE_WPA`, 673-680, 1888) | |

So a P2P GO cannot be made from `hostapd(8)` on FreeBSD either: it has no P2P code, and nothing but the WPA/RSN elements reaches net80211 from it.

## 4. What could be offered without a kernel or userland change

- **A GO as an ordinary access point with P2P elements: no.** It would need P2P elements in the beacon and probe response. `hostapd(8)` on FreeBSD cannot produce them (section 3), and `cywfm` copies none of `iv_appie_beacon` or `iv_appie_proberesp` to the firmware (only `iv_appie_wpa`, `cywfm_assoc.c` 138 **[R]**). Copying them through `vndr_ie` would be module code with no caller, so it is not written. A P2P device would also expect GO negotiation or invitation action frames, which nothing on FreeBSD sends.
- **An access point named `DIRECT-xy...` without P2P elements** is an ordinary access point. P2P devices see it as a plain network, not as a group. The module's access point mode ([hostap-firmware.md](hostap-firmware.md)) already gives that, and a renamed SSID adds nothing. No user.
- **Joining a phone's P2P group as a legacy client.** A P2P group owner also serves clients that do not speak P2P, with WPA2-PSK (Wi-Fi P2P Technical Specification, legacy clients); some phones show the group's SSID and passphrase for that. The module's station path would join it like any WPA2 network, through `wpa_supplicant`, with no change **[U]** (P3).
- **A Wi-Fi Direct device joining the module's access point.** It does so as a plain station; this is the access point mode as it is.
- **Reading P2P state from the chip** (`p2p_dev`, `p2p_disc`) through `hw.cywfm.fw_get` is a probe for the board session (P1), not a feature.

Neither of the two working cases needs a new tunable, sysctl or code path.

## 5. Material for a report to FreeBSD

Written for a problem report or a mail to the wireless list, as in [net80211-design.md](net80211-design.md), section 9 ("What userland lacks for external SAE"); the owner sends it. Nothing in it was built.

**The case.** FullMAC chips run P2P discovery, listen, action frame exchange on another channel and the GO's beacon in firmware, and leave the P2P protocol (device discovery, GO negotiation, provisioning, invitation, service discovery) to `wpa_supplicant`. `hostap` carries this over its driver interface; Linux maps it to nl80211. FreeBSD 15.1 and `main` have no path for it: section 2 (kernel) and section 3 (userland) list the gaps with file and line.

**1. Build.** `CONFIG_P2P` and `CONFIG_AP` in `usr.sbin/wpa/Makefile.inc`; `p2p_supplicant.c`, `p2p_supplicant_sd.c`, `ap.c` and the `src/p2p` library in the build; the port's `P2P` option exists already. Without item 2 a build with P2P changes nothing (`wpas_p2p_init()` returns early), so the build can follow the driver work.

**2. `driver_bsd.c`.** `WPA_DRIVER_FLAGS_P2P_CAPABLE` (and `_P2P_CONCURRENT` when a STA and a P2P interface may run together) set from a net80211 capability bit; then the operations:

| `hostap` interface (`src/drivers/driver.h`) | Direction | Needed from net80211 |
| --- | --- | --- |
| `send_action()` (frequency, wait time, destination, source, BSSID, body) | down | a request that hands a management frame to the driver, with a channel and a dwell time, in any state (also without a BSS) |
| `remain_on_channel()`, `cancel_remain_on_channel()`; `EVENT_REMAIN_ON_CHANNEL`, `EVENT_CANCEL_REMAIN_ON_CHANNEL` | down, up | a listen request (channel, duration) and its start and end messages |
| `probe_req_report()`; `EVENT_RX_PROBE_REQ` | down, up | received probe requests passed up while listening |
| `EVENT_RX_MGMT` (public action frames) | up | a routing message, or another channel, carrying a received management frame; `ieee80211_recv_action()` would pass category 4 instead of dropping it |
| `EVENT_TX_STATUS` | up | whether the sent frame was acknowledged |
| `if_add()` with `WPA_IF_P2P_DEVICE`, `_GO`, `_CLIENT` | down | creating such a vap from `wpa_supplicant`, or a documented `ifconfig wlan create` with a P2P flag |
| `set_ap()` / `set_ap_wps_ie()` | down | `IEEE80211_IOC_APPIE` exists for beacon and probe response; `driver_bsd.c` would have to use it for WPS and P2P elements |
| `set_p2p_powersave()` | down | notice of absence and opportunistic power save for a GO, if the driver offers them (optional) |

**3. net80211.** The new request and message numbers in `sys/net80211/ieee80211_ioctl.h` and `ieee80211_freebsd.h`, passed to a driver method; a capability bit visible through `IEEE80211_IOC_DEVCAPS`; a P2P device vap, or a documented way to run discovery from a STA vap without a BSS. A SoftMAC driver would need net80211 to do the listen itself; a FullMAC driver only passes the requests to the firmware. Items 2 and 3 overlap with the external authentication interface for SAE (`send_mlme`, `EVENT_RX_MGMT`, `EVENT_TX_STATUS`): one frame transmit and receive path in net80211 would serve both.

**4. What the module would then do (both chips list `p2p`).** Section 1.1: `apsta` 1 and `p2p_da_override`, the discovery bsscfg from `p2p_disc` 1, `p2p_state` for listen and search, `actframe` for `send_action()`, events 55, 59, 60, 70, 72, 75 for the messages up, `p2p_ifadd` for GO and client vaps, `vndr_ie` for the elements, `bss` to start the GO.

**What to ask FreeBSD, in short:** whether P2P over net80211 and `driver_bsd.c` is wanted at all, and if so whether the frame transmit/receive and listen requests of items 2 and 3 should have one shared form with the SAE external authentication interface. The decision and the work are theirs; the module would follow whatever numbers are agreed.

## 6. Unverified, and the probes

All reads, for a board session with the owner's consent; nothing here writes to the chip.

| Item | Probe |
| --- | --- |
| P1: the P2P variables are in ROM on both chips | module loaded, no `wlan0` needed: `hw.cywfm.fw_get` of `p2p_dev`, `p2p_disc`, `p2p_state`, `apsta`. Errno 45 means the firmware does not know the name; any other answer means it does. No `set` |
| P2: notice of absence run by the firmware for a GO | not probed: there is no GO to run |
| P3: the station joins a phone's P2P group as a legacy client | phone in Wi-Fi Direct group mode showing SSID and passphrase; `wpa_supplicant.conf` with that network; the usual join and `ping` of [hostap-test-plan.md](hostap-test-plan.md) style. Only if the owner has such a phone |
