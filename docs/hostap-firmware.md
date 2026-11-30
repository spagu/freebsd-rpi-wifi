# Access point mode: the firmware side

Specification of the firmware commands, variables, events and payloads that `cywfm` needs to run the chip as an access point. Security (open, WEP, WPA2-PSK, WPA-PSK with TKIP and WPA/WPA2 mixed, keys, the RSN and WPA elements) is in [hostap-firmware-security.md](hostap-firmware-security.md). The net80211 side is in [hostap-net80211.md](hostap-net80211.md). Written on 2026-11-29 without a board: nothing here ran on a chip.

## Sources and marks

Every statement carries one mark:

| Mark | Meaning |
| --- | --- |
| **[L]** | from the Linux driver `drivers/net/wireless/broadcom/brcm80211/brcmfmac` (`master`, read from git.kernel.org on 2026-11-29): `cfg80211.c`, `fwil.c`, `fwil.h`, `fwil_types.h`, `fweh.h`, `feature.c`, `fwsignal.c`, `common.c`, `core.c`, `include/brcmu_wifi.h` |
| **[O]** | from the OpenBSD driver `sys/dev/ic/bwfm.c`, `bwfmreg.h` (`master` of the source mirror, read on 2026-11-29) |
| **[R]** | from this repo, measured on a board (file named) |
| **[U]** | unverified: to be checked on the chip, with the probe given |

Facts only, no code taken over. Command numbers are the BCDC `dcmd` codes (`driver/cywfm_bcdc.h`); a quoted name is a firmware variable sent with `GET_VAR` (262) or `SET_VAR` (263). All payloads little endian unless said otherwise; integers are 32 bits.

## 1. Which BSS configuration is the access point

- Both reference drivers run the access point on the primary interface, BSS configuration 0, interface index 0. OpenBSD has no other interface at all (`bwfm_hostap()`) **[O]**. Linux uses bsscfg 0 when `hostapd` runs on the primary `wlan0`: `brcmf_cfg80211_change_iface()` sends nothing for a change to AP, and `brcmf_cfg80211_start_ap()` does the work on that interface **[L]**.
- A second BSS configuration (`interface_create`, or `bsscfg:ssid` with a new index, then event `IF` 54) is only needed for a station and an access point at the same time (`brcmf_apsta_add_vif()`, `brcmf_cfg80211_request_ap_if()`) **[L]**. The access point role does not need it.
- A variable addressed to a bsscfg other than 0 has the form `bsscfg:<name>` NUL, then the index (32 bits), then the value; for bsscfg 0 Linux sends the plain name (`brcmf_create_bsscfg()` in `fwil.c`) **[L]**. With bsscfg 0 only, `cywfm` keeps the plain names and interface index 0 in the BCDC header, as today.
- On bsscfg 0 Linux sends `DOWN` and `apsta` = 0 before `SET_AP` whenever the interface index is 0, whatever the chip offers (`brcmf_cfg80211_start_ap()`) **[L]**. So the chip runs as an access point only, with no station beside it. OpenBSD never sends `apsta` **[O]**.
- Capabilities: both chips answer `cap` with `ap sta ...`; neither list has `mbss` or `rsdb`; both have `mchan` and `802.11h`; only the Pi 4 list has `dualband` ([net80211-design.md](net80211-design.md), section 9) **[R]**. Linux sends `mbss` only when `cap` names it, so it would not send it here **[L]**.

## 2. Bringing the access point up

The Linux order (`brcmf_cfg80211_start_ap()`) **[L]**, with OpenBSD (`bwfm_hostap()`) beside it **[O]**:

| Step | Command or variable | Value | Linux | OpenBSD |
| --- | --- | --- | --- | --- |
| 1 | `mpc` | 0 (radio must not power down while no station is associated) | yes, first | yes, after security |
| 2 | `arp_ol`, `arpoe`, `ndoe` | 0 (ARP and neighbour offload off) | yes (`brcmf_configure_arp_nd_offload()` in `core.c`) | 0 at every init (`bwfm_init()`) |
| 3 | `SET_REGULATORY` (47) | 1 when the beacon should carry a country element, else 0; only if `GET_REGULATORY` (46) answers | yes | no |
| 4 | `SET_BCNPRD` (76) | beacon interval in TU | when set by the user | no (firmware default) |
| 5 | `SET_DTIMPRD` (78) | DTIM period in beacons | when set by the user | no |
| 6 | `DOWN` (3) | 1 | yes | no (the radio stays up) |
| 7 | `apsta` | 0 | yes | no |
| 8 | `SET_INFRA` (20) | 1 | yes | yes |
| 9 | `SET_AP` (118) | 1 | yes | yes |
| 10 | `chanspec` | the 16-bit chanspec in a 32-bit word; Linux: "firmware 10.x requires setting channel after enabling AP and before bringing interface up" | yes | yes |
| 11 | `UP` (2) | 1 | yes | yes |
| 12 | security | `auth`, `wsec`, `mfp`, `wpa_auth`, `wme_bss_disable` (security file) | after `UP` | before step 1, radio up |
| 13 | WEP keys | `wsec_key` per key; "On DOWN the firmware removes the WEP keys" | after `UP` (`brcmf_cfg80211_reconfigure_wep()`) | from the key hook |
| 14 | `SET_SSID` (26) | join parameters with the SSID: this starts the BSS ("create softap") | yes | yes |
| 15 | `closednet` | 1 hidden SSID, 0 visible | yes | yes |
| 16 | `vndr_ie` | extra vendor elements for beacon, probe response, association response (below) | yes | no |

OpenBSD also sends `SET_PM` (86) = 0 (constantly awake) in access point mode at init (`bwfm_init()`) **[O]**; `cywfm` already sends `SET_PM` 0 by default (`hw.cywfm.pm`).

**`SET_SSID` payload** (Linux `struct brcmf_join_params`, 52 bytes; the repo's `cywfmWlSsidJoinParams()` builds the same layout):

| Offset | Size | Field | Value for an access point |
| --- | --- | --- | --- |
| 0 | 4 | SSID length | 1-32 |
| 4 | 32 | SSID | zero padded |
| 36 | 6 | BSSID | Linux: all zero (`memset`) **[L]**; OpenBSD: `ff:ff:ff:ff:ff:ff` **[O]**. Disagreement, **[U]**: try zero first |
| 42 | 2 | padding | 0 |
| 44 | 4 | number of chanspecs | 0 (the channel comes from `chanspec`) |
| 48 | 2 | chanspec | 0 |

OpenBSD sends 48 bytes (no chanspec slot) **[O]**.

**Chanspec.** The repo builds the 802.11ac layout (channel in bits 0-7, 20 MHz `0x1000`, 5 GHz `0xc000`, `cywfmWlChanspec()`), and joins on both chips succeed with it: `chanspec 0x100b` on the Zero 2 W in `data/zero2w-t40-run.txt` **[R]**. A join may fall back to a scan when the chanspec is wrong; for an access point the value matters more. **[U]** probe: after the BSS is up, `sysctl hw.cywfm.fw_get=chanspec` must read back the value sent.

**Beacon and DTIM defaults.** Unknown **[U]**. `GET_BCNPRD` (75) and `GET_DTIMPRD` (77) are commands: `sysctl hw.cywfm.fw_get=75` and `=77`. Probe from the client board as well: `ifconfig wlan0 list scan` shows the beacon interval (`INT`) of the access point.

**Vendor elements (`vndr_ie`)** (`brcmf_vndr_ie()`, `brcmf_vif_set_mgmt_ie()`) **[L]**: 4 bytes command `add` or `del` with NUL, 32-bit count (1), 32-bit packet flags (beacon `0x1`, probe response `0x2`, association response `0x4`), then the element itself (ID 221, length, OUI, data). Linux passes only vendor elements and skips the WPA (`00:50:f2` type 1) and WME (type 2) ones: the firmware builds the beacon and probe response itself, SSID, rates, RSN and WMM included. The access point role needs no vendor element (no WPS).

**Which event confirms the BSS.** Neither driver waits for one after `SET_SSID`; Linux reports carrier on as soon as the commands succeed **[L]**. Candidates: `SET_SSID` (0), `LINK` (16) with flag up, `AP_STARTED` (64) **[U]**: put all three into the mask and log them.

## 3. Taking it down, back to station mode without a reload

| Step | Linux `brcmf_cfg80211_stop_ap()` **[L]** | OpenBSD `bwfm_stop()` **[O]** |
| --- | --- | --- |
| 1 | wait 400 ms ("most likely deauths outstanding") | — |
| 2 | `closednet` 0 (bsscfg 0 only) | — |
| 3 | `SET_SSID` with all-zero join parameters (stops the BSS) | same |
| 4 | `DOWN` 1 | same |
| 5 | `SET_AP` 0 | same |
| 6 | `SET_REGULATORY` back to the value read at start | `SET_INFRA` 0 |
| 7 | `UP` 1 | same |
| 8 | `vndr_ie` `del` for each element set | `SET_PM` 2 (fast power save) |
| 9 | `mpc` 1, offloads back on | `mpc` 1 |

`apsta` is not restored by Linux; its station mode works after that **[L]**. The station join of `cywfm` already sends `DOWN`, `SET_INFRA` 1, `SET_AUTH`, `SET_WPA_AUTH`, `SET_WSEC`, `SET_PM`, `UP` on every join (`cywfm_assoc.c`), so a join after step 7 sets the station security again. `wme_bss_disable` and `mfp` are not reset by either driver **[U]**: read them at load (`fw_get=wme_bss_disable`, `fw_get=mfp`) and write those values back at stop.

## 4. Events while the access point runs

Event numbers from Linux `fweh.h` and OpenBSD `bwfmreg.h`, which agree. The 48-byte event message is decoded by `cywfmEventParse()`; the station's address is the `addr` field (offset 24) in both drivers **[L][O]**.

| Event | No. | Meaning in access point mode | Linux | OpenBSD |
| --- | --- | --- | --- | --- |
| `AUTH_IND` | 4 | a station authenticated | not enabled | enabled; turned into a fake open-system authentication request for net80211; data not used (`bwfm_rx_auth_ind()`) |
| `ASSOC_IND` | 8 | a station associated; event data = the elements of its association request (after the capability and listen interval fields), `datalen` bytes | `cfg80211_new_sta()` with those elements, only when `reason` is 0 (`brcmf_notify_connect_status_ap()`) | fake association request with those elements (`bwfm_rx_assoc_ind()`) |
| `REASSOC_IND` | 10 | as 8, reassociation; data holds the elements only, no current-AP field | as 8 | as 8, an all-zero current-AP address inserted |
| `DEAUTH_IND` | 6 | the station sent a deauthentication; `reason` = its 802.11 reason code **[U]** | `cfg80211_del_sta()` | fake deauthentication (`bwfm_rx_leave_ind()`) |
| `DISASSOC_IND` | 12 | the station sent a disassociation | `cfg80211_del_sta()` | fake disassociation |
| `DEAUTH` | 5 | the access point itself removed the station (after command 201, or by its own decision **[U]**) | `cfg80211_del_sta()` | not enabled in this mode |
| `DISASSOC` | 11 | own disassociation | not handled in AP mode | not enabled |
| `LINK` | 16 | reason 4 (`LINK_BSSCFG_DIS`): a secondary BSS went down | used for secondary interfaces only | not enabled |
| `MIC_ERROR` | 17 | TKIP Michael failure, flag `0x04` for the group key; `cywfm` (in the station mask, both roles) passes it to `ieee80211_notify_michael_failure()` while a TKIP group key is held ([hostap-firmware-security.md](hostap-firmware-security.md), section 6) | enabled (all modes) | — |
| `EAPOL_MSG` | 25 | — | — | enabled, no handler |
| `AP_STARTED`, `DFS_AP_STOP`, `DFS_AP_RESUME` | 64, 65, 66 | defined (DFS: the access point stopped or resumed because of radar) | defined in `fweh.h`, not enabled | defined in `bwfmreg.h` (720-722), not handled |

- **Status and reason.** Linux tests `reason == 0` for `ASSOC_IND`, calling it `BRCMF_E_STATUS_SUCCESS`; OpenBSD reads neither field **[L][O]**. What the firmware puts in `status`, `reason` and `auth_type` for the `_IND` events is **[U]**: log all three (the repo's `cywfmEvAssoc()` log line already prints status, reason and address).
- **Mask.** The mask of `cywfm` (`cywfmEvTable` in `cywfm_evhandlers.c`) has 0, 3, 5, 6, 7, 9, 11, 12, 16, 19, 26 and 69 **[R]**, and 17. For access point mode add 4, 8, 10, and for diagnosis 64, 65, 66 and `PRUNE` (23, the station limit question of section 5). All fit the 18-byte `event_msgs` mask; `cywfmEventMaskAp()` (`cywfm_event.c`) sets exactly these bits on top of a mask. In AP mode, 5, 6, 11, 12 and 16 must go to the access point code, not to the station state machine `cywfmAssocEvent()`.
- **Size.** Association request elements are bytes from the air; check `datalen` against the queue entry (2048 bytes, `CYWFM_EV_DATA_MAX`) and walk them with the same checks as escan results.

## 5. Stations

| Action | Command or variable | Payload | Source |
| --- | --- | --- | --- |
| list | `GET_ASSOCLIST` (159), a get | in: count = capacity (32 bits); out: count, then count addresses of 6 bytes | Linux sets capacity 128 (`BRCMF_MAX_ASSOCLIST`) **[L]**; OpenBSD does not use it **[O]** |
| details | `sta_info` (`GET_VAR`) | in: the 6-byte address right after the name and NUL; out: `struct brcmf_sta_info_le` | `brcmf_cfg80211_get_station()` **[L]**, `bwfm_update_node()` **[O]** |
| remove | `SCB_DEAUTHENTICATE_FOR_REASON` (201), a set | 12 bytes: reason code (32 bits), address, 2 bytes of padding | `brcmf_cfg80211_del_station()` **[L]**; OpenBSD has no way to remove a station **[O]**; the repo's `cywfmWlScbVal()` builds this layout. With 10 bytes the firmware answered status -14 in 6 of 6; with these 12 it answered status 0 in 10 of 10 and the client left each time (run d14, measured) |
| authorise | `SET_SCB_AUTHORIZE` (121), a set | 6-byte address | Linux, when `hostapd` marks the station authorised (`brcmf_cfg80211_change_station()`) **[L]**; OpenBSD never **[O]** |
| unauthorise | `SET_SCB_DEAUTHORIZE` (122) | 6-byte address | Linux, as above **[L]** |

- **Control frame size.** The command form of `fw_get` takes an answer of up to 8192 bytes (`CYWFM_FWPROBE_OUT_MAX`, as the control path, `CYWFM_CTL_RX_MAX`). A list of 128 addresses (772 bytes) fits: `sysctl hw.cywfm.fw_get=159/772+80000000` (capacity 128 in the first word). Read from a chip on the Zero 2 W (2026-11-30, run t43e): accepted, 772 bytes **[R]**. Whether the firmware accepts a capacity below its own maximum is **[U]**.
- **`sta_info` layout** (Linux struct, natural alignment; check `ver` and `len` of the answer before reading further) **[L]**: 0 `ver` (16), 2 `len` (16), 4 `cap` (16), 8 `flags`, 12 `idle` (seconds since the last packet), 16 address, 24 rate count, 28 rates (16 bytes, 500 kbit/s units, top bit basic), 44 `in` (seconds associated), 48 listen interval (ms); version 3 and up: 52 `tx_pkts`, 56 `tx_failures`, 60 `rx_ucast_pkts`, 64 `rx_mcast_pkts`, 68 `tx_rate`, 72 `rx_rate` (kbit/s; OpenBSD has seen `0xffffffff` during association). Flags: `0x8` authenticated, `0x10` associated, `0x20` authorised, `0x100` in power save, `0x2` WMM, `0x2000` HT, `0x100000` VHT, `0x4000` statistics valid. Offsets past 72 (association ID at 152 in version 4 and up) depend on 64-bit alignment in the firmware: **[U]**.
- **When authorising is needed.** Not settled. OpenBSD runs WPA2 access points without it **[O]**; the station side of `cywfm` passes traffic without it ([net80211-design.md](net80211-design.md), section 3) **[R]**. **[U]** probe: after the 4-way handshake, ping the client without command 121; read bit `0x20` of `sta_info`. Send 121 only if traffic does not pass.
- **Station limit.** Neither driver sets or reads one. `maxassoc` is a firmware variable name used elsewhere **[U]**: `sysctl hw.cywfm.fw_get=maxassoc`. What the firmware does with one station too many (refusal in the association response, event `PRUNE` 23 or nothing) is **[U]**.
- **Ageing.** `SET_SCB_TIMEOUT` (158) is defined in Linux `fwil.h`, never sent **[L]**. Whether the firmware removes idle stations by itself and reports it with `DEAUTH` (5) is **[U]**.

## 6. Data path in access point mode (SDIO, SDPCM, BCDC)

- **Interface index.** 0 in the BCDC data header both ways, for bsscfg 0 (Linux puts the interface's index there; OpenBSD has only 0) **[L][O]**. Events from the access point carry interface index 0 and bsscfg 0 **[U]**: the repo parses both fields (`ifIdx`, `bssIdx`).
- **Addressing.** The host sends 802.3 frames; the destination address selects the station, a group address goes to all stations with the group key **[L]** (no per-station field anywhere in the BCDC path). Frames from stations arrive as 802.3 with the station as source **[L][O]**.
- **EAPOL.** Through the data path in both directions, type `0x888e`, as in station mode **[L][O]**. Linux waits until no 802.1X frame is pending before each `wsec_key` (`brcmf_netdev_wait_pend8021x()` in `send_key_to_dongle()`) **[L]**; `cywfm` already empties the transmit queue before a pairwise key **[R]**.
- **Flow control.** Without firmware signalling (`proptxstatus`, enabled only by the `tlv` variable, `brcmf_fws_attach()` in `fwsignal.c`), Linux has no per-station credits or power-save handling on the host: its default `fcmode` is 0, none (`common.c`) **[L]**. `cywfm` does not set `tlv` and skips the signal words through the BDC data offset **[R]**. The only gates stay the SDPCM credit and the per-precedence fifo mask, shared by all stations: a slow or sleeping station that fills the firmware's buffers may stop the fifo for everyone **[U]**; watch `hw.cywfm` flow stop counters with two clients, one asleep.
- **Power save.** Without signalling, buffering for stations in power save and delivery of group frames after the DTIM beacon are done by the firmware **[U]**; the `sta_info` flag `0x100` shows a sleeping station **[L]**.
- **Intra-BSS forwarding.** `ap_isolate`: 0 lets the firmware bridge frames between associated stations itself, 1 stops it (comment in `brcmf_cfg80211_change_bss()`) **[L]**; OpenBSD does not set it **[O]**. Default value **[U]**: `fw_get=ap_isolate`. Whether bridged frames (unicast between stations, and group frames from a station) also reach the host is **[U]**; the answer decides whether net80211's own bridging must be off (see [hostap-net80211.md](hostap-net80211.md)). Probe: two clients, `ap_isolate` 0, ping from one to the other, count `hw.cywfm` received packets on the access point.
- **Receive port gate.** The repo drops everything but EAPOL before the pairwise key (`CYWFM_RXD_PORT`) with one gate for the one access point **[R]**; in access point mode the gate must be per station.

## 7. Limits

| | Pi 4 and Pi 5 (CYW43455, 7.45.286) | Zero 2 W (43436, 7.45.96.s1) |
| --- | --- | --- |
| bands | 2.4 and 5 GHz (`dualband`) **[R]**; station mode lists 11 and 25 channels **[R]** | 2.4 GHz only (no `dualband`) **[R]** |
| width | the module offers 20 MHz, and 40 and 80 MHz at 5 GHz with `hw.cywfm.ap_wide=1` ([hostap-wide-dfs.md](hostap-wide-dfs.md)) **[R]**; Linux would set 40 and 80 MHz through `chanspec` **[L]** | 20 MHz in the module **[R]**; 40 MHz **[U]** |
| DFS channels | the firmware build has `dfsradar` and `cap` has `802.11h` **[R]**; Linux then declares DFS offload and marks radar channels (from `per_chan_info`, bit `0x8` radar, `0x20` passive) as radar and no-initiate (`brcmf_construct_chaninfo()`, `brcmf_setup_wiphy()`) **[L]**; how the firmware runs the channel availability check and reports `DFS_AP_STOP` is **[U]**. The firmware decides ([hostap-dfs.md](hostap-dfs.md)) | — |
| stations | `maxassoc` **[U]** | `maxassoc` **[U]** |
| other | `cap` lacks `mbss`, `rsdb`: one BSS | single stream (`clm_ss_siso` in the build tag) **[R]** |

## 8. Open questions only a chip can answer

1. Defaults at load, read-only: `fw_get` of `apsta`, `mpc`, `maxassoc`, `ap_isolate`, `closednet`, `wme_bss_disable`, `mfp`, `wsec`. Errno 45 means unknown name.
2. Whether `SET_AP` 1 is taken on both firmwares, and whether step 6 (`DOWN`) and step 7 (`apsta` 0) are needed.
3. `SET_SSID` with a zero or a broadcast BSSID; which event (0, 16, 64) confirms the BSS.
4. `chanspec` read back after `UP`; beacon interval and DTIM seen from the client board.
5. `status`, `reason`, `auth_type`, `ifIdx`, `bssIdx` of events 4, 5, 6, 8, 10, 12.
6. Whether `GET_ASSOCLIST` takes a capacity of 80; `sta_info` `ver` and `len`.
7. Whether command 121 is needed for traffic after the handshake.
8. Whether frames bridged by the firmware reach the host; the default of `ap_isolate`.
9. A return to station mode after stop, without a reload: a WPA2 join must work as before.

`hw.cywfm.fw_get` read variables without an input buffer only. It also takes `sta_info+<address in hex>` and the get commands by number, `75`, `77`, `117` and `159/772+80000000`, and refuses every command number that is not a get ([sysctl.md](sysctl.md), Commands); not run on a chip yet. The probes are in [hostap-test-plan.md](hostap-test-plan.md).
