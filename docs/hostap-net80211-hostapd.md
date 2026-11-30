# Access point mode: what hostapd(8) asks of net80211

Companion to [hostap-net80211.md](hostap-net80211.md), item 3 there. Every request `hostapd` sends through its BSD back end in access point mode, what net80211 does with it, and how it reaches `cywfm`. Written on 2026-11-29 without a run.

Marks as in the main file: **[S]** read in the sources, **[R]** measured in this repo, **[U]** unverified. `driver_bsd.c` is `contrib/wpa/src/drivers/driver_bsd.c` of `releng/15.1` (1889 lines, public source mirror, read 2026-11-29); `ioctl.c`, `node.c`, `output.c` are `sys/net80211/ieee80211_*.c` of the 15.1 tree on the Pi (`15.1-RELEASE-p7`, `releng/15.1-n283696`).

## Build facts

- `/usr/sbin/hostapd` is installed on the 15.1 board **[R]** (`ls`, 2026-11-29). It is built with `CONFIG_DRIVER_BSD` (`usr.sbin/wpa/Makefile.inc`, line 32) **[S]**.
- `IEEE80211_IOC_APPIE` is defined (`/usr/include/net80211/ieee80211_ioctl.h`, line 698), so the block of `bsd_configure_wpa()` that would send `MCASTCIPHER`, `MCASTKEYLEN`, `UCASTCIPHERS`, `KEYMGTALGS` and `RSNCAPS` is compiled out (`driver_bsd.c` 455-555, `#ifndef IEEE80211_IOC_APPIE`) **[S]**. net80211's `iv_rsn` therefore stays at its defaults: the only description of the security `hostapd` wants is the element it sends with `APPIE`.
- `SIOCS80211NWID` and `SIOCS80211CHANNEL` do not exist in FreeBSD's `sys/sockio.h` (0 matches on the board) **[S]**, so the `IEEE80211_IOC_SSID` and `IEEE80211_IOC_CHANNEL` branches are used (`driver_bsd.c` 210, 668).
- The access point operations table (`driver_bsd.c` 1860-1889) has no `get_inact_sec`, `poll_client`, `set_ap`, `send_mlme`, `set_countermeasures` (that one is station only) and nothing for beacon or probe response elements **[S]**.

## Requests, in the order of the operations table

| `hostapd` function (`driver_bsd.c` line) | Request | net80211 handler (line) | What net80211 does | Reaches `cywfm` through | `cywfm` does |
| --- | --- | --- | --- | --- | --- |
| `bsd_init` (1069) | `l2_packet_init(ifname, ETH_P_EAPOL)` | — | — | — | nothing: EAPOL goes through bpf on `wlanN` (below) |
| `bsd_init` → `bsd_ctrl_iface(0)` (297) | `SIOCGIFFLAGS`, `SIOCSIFFLAGS` without `IFF_UP` | `ieee80211_ioctl()` (3588) | interface down: vap to INIT | `iv_newstate` | stops the BSS |
| `bsd_init` → `bsd_set_mediaopt` (252) | `SIOCSIFMEDIA` with `IFM_IEEE80211_HOSTAP` | `ieee80211_media_change()` (`ieee80211.c` 2189) | only `iv_des_mode`; the entry exists only with `IEEE80211_C_HOSTAP` (`ieee80211.c` 1913) | — | sets `IEEE80211_C_HOSTAP` |
| `hapd_set_ssid` = `bsd_set_ssid` (196) | `IEEE80211_IOC_SSID` | 2782 | `iv_des_ssid[0]`, `ENETRESET` | `iv_newstate` (restart, main file 1.4) | SSID from `iv_bss->ni_essid` at start |
| `set_freq` = `bsd_set_freq` (635) | `SIOCSIFMEDIA` mode 11g, 11b or 11a (11ng, 11na, VHT5G when HT or VHT is configured), then `IEEE80211_IOC_CHANNEL` | `media_change`; `setchannel` (2063) → `setcurchan` (2000) | `iv_des_mode`; `iv_des_chan`; if up and running: `ieee80211_new_state(SCAN)` | `iv_newstate` | channel from `ic_bsschan` at start. No HT or VHT media entries exist (no HT caps): `ieee80211n=1` in `hostapd.conf` is expected to fail here **[U]** |
| `set_privacy` (968) | `IEEE80211_IOC_PRIVACY` | 2962 | `IEEE80211_F_PRIVACY`, no restart | — | read at the next start |
| `set_ieee8021x` (563), WPA on | `IEEE80211_IOC_WPA` (558) | 2995 | `F_WPA1`/`F_WPA2`, `ERESTART` → `iv_reset` (3575), default answer `ENETRESET` | `iv_newstate` | restart |
| same, then | `IEEE80211_IOC_AUTHMODE` `IEEE80211_AUTH_WPA` (585) | 2858 | sets `F_PRIVACY`, `ni_authmode` of `iv_bss` = `IEEE80211_AUTH_8021X`, `ENETRESET` | `iv_newstate` | stations start unauthorised |
| same, then | `bsd_ctrl_iface(1)`: `IFF_UP` | `ieee80211_init()` | INIT → SCAN → RUN (main file 1.4) | `ic_parent`, `iv_newstate` | radio up, BSS start |
| `set_ieee8021x`, WPA off (570) | `IEEE80211_IOC_AUTHMODE` `IEEE80211_AUTH_AUTO` | 2858 | clears `F_WPA`, authmode auto | `iv_newstate` | WEP: firmware `auth` 2 (main file 5) |
| `set_generic_elem` = `bsd_set_opt_ie` (673) | `IEEE80211_IOC_APPIE`, `i_val` = `IEEE80211_APPIE_WPA` | `setappie_locked()` (2440) | stores `iv_appie_wpa`, splits it into `iv_wpa_ie` and `iv_rsn_ie`; `ENETRESET` in access point mode | `iv_newstate` (restart) | reads `iv_rsn_ie` for `wsec`, `wpa_auth`, `mfp`, `wme_bss_disable`, and `iv_wpa_ie` for WPA-PSK and WPA/WPA2 mixed (`wpa=1`, `wpa=3`) ([hostap-firmware-security.md](hostap-firmware-security.md)) |
| `set_key` = `bsd_set_key` (342), group key | `IEEE80211_IOC_WPAKEY`: address `ff:ff:ff:ff:ff:ff`, `ik_keyix` = index, `RECV`, `XMIT`, `GROUP`, `DEFAULT` | `setkey()` (1170) | `iv_nw_keys[index]`, `ieee80211_crypto_setkey()`, `set_deftxkey()` | `iv_key_set` | `wsec_key` as today (`cywfm_keys.c`) |
| `set_key`, pairwise key | `IEEE80211_IOC_WPAKEY`: station address, `IEEE80211_KEYIX_NONE`, `RECV` and `XMIT` | `setkey()` 1187-1203: node of the address, `ENOENT` without one | `ni_ucastkey`, `wk_macaddr` = station | `iv_key_set` | `wsec_key` with the station as peer (`cywfmKeyQueue()` takes `wk_macaddr`) |
| `set_key` with no cipher → `bsd_del_key` (266) | `IEEE80211_IOC_DELKEY` by address or index | `delkey()` (1252) | `ieee80211_node_delucastkey()` or `crypto_delkey()` | `iv_key_delete` | `wsec_key` removal |
| `get_seqnum` (976) | `SIOCG80211` `IEEE80211_IOC_WPAKEY` | `getkey()` (73) | returns `wk_keytsc`: 0, net80211 counts nothing for a key the hardware encrypts | — | nothing; RSC 0 in message 3 **[U]** that every client accepts it |
| `flush` (1017) | `IEEE80211_IOC_MLME` `DEAUTH` to `ff:ff:ff:ff:ff:ff` | `setmlme_dropsta()` (1367) iterates, `domlme()` (1341) per station | `IEEE80211_SEND_MGMT(DEAUTH)`, `ieee80211_node_leave()` | `ic_send_mgmt` | removes each station in the firmware |
| `sta_deauth` (1046), `sta_disassoc` (1054) | `IEEE80211_IOC_MLME` `DEAUTH` / `DISASSOC`, one address | `setmlme_common()` (1397, hostap case) | as above, `ENOENT` without a node | `ic_send_mgmt` | as above |
| `sta_set_flags` = `bsd_set_sta_authorized` (1132) | `IEEE80211_IOC_MLME` `AUTHORIZE` / `UNAUTHORIZE` | `setmlme_common()` 1466-1486 | `ieee80211_node_authorize()` / `unauthorize()` (`node.c` 232-256): only `IEEE80211_NODE_AUTH` and the inactivity reload | no hook: the ioctl wrapper of `wlanN` | data path reads `IEEE80211_NODE_AUTH`; `SET_SCB_AUTHORIZE` (121) only if a run shows it is needed |
| `read_sta_data` (1028) | `IEEE80211_IOC_STA_STATS` | `getstastats()` (210) | copies `ni_stats` | — | counts `ns_rx_data`, `ns_rx_bytes`, `ns_tx_data`, `ns_tx_bytes` in its data path |
| `bsd_new_sta` (595), on `RTM_IEEE80211_JOIN` or `REJOIN` (848-853) | `SIOCG80211` `IEEE80211_IOC_WPAIE` (`struct ieee80211req_wpaie`) | `getwpaie()` (154): compatibility form, the RSN element overwrites the WPA one (186-193) | `ni_ies.wpa_ie`, `ni_ies.rsn_ie` of the node | — | fills `ni_ies` from `ASSOC_IND` (main file 2.1) |
| `hapd_send_eapol` = `bsd_send_eapol` (623) | `l2_packet_send()` | bpf write → `if_output` → `ieee80211_vap_transmit()` (`output.c` 494) | below | `ic_transmit` | below |
| `hapd_get_ssid` (175) | `SIOCG80211` `IEEE80211_IOC_SSID` | `get80211` (793) | — | — | — |

Routing socket messages read by `bsd_wireless_event_receive()` (787) in access point mode **[S]**: `RTM_IEEE80211_JOIN` and `REJOIN` → `bsd_new_sta()`; `LEAVE` → `drv_event_disassoc()`; `MICHAEL` → Michael failure (TKIP countermeasures); `ASSOC`, `REASSOC`, `DISASSOC` and `SCAN` are ignored when `drv->is_ap`. net80211 sends `JOIN` (new association, `resp` = association response) or `REJOIN` from `ieee80211_node_join()` → `ieee80211_notify_node_join()` (`ieee80211_freebsd.c` 830-848), and `LEAVE` from `ieee80211_node_leave()` → `ieee80211_sta_leave()` (`node.c` 1075-1081) → `ieee80211_notify_node_leave()` (`ieee80211_freebsd.c` 851-866) **[S]**.

Not issued in access point mode **[S]**: `IEEE80211_IOC_TXPARAMS`, the cipher and key management requests above, `APPIE` for beacon or probe response frames, `IEEE80211_IOC_INACTIVITY`, `COUNTERMEASURES`, any request for station inactivity. `hostapd_drv_get_inact_sec()` returns 0 when the driver has no `get_inact_sec` (`src/ap/ap_drv_ops.h` 190-196), so `ap_handle_timer()` (`src/ap/sta_info.c` 562-585) always finds the station active and never times it out **[S]**. Idle stations are left to the firmware **[U]**.

## EAPOL in both directions

- **Out** (`hostapd` → station): bpf write on `wlanN` → `ieee80211_vap_transmit()` (`output.c` 494, vap must be in RUN) → `ieee80211_start_pkt()` → `ieee80211_find_txnode()` by destination (`node.c` 2041-2083; unicast without a node: dropped, `is_tx_nonode`) → associd check (`output.c` 412-421: a node with `IEEE80211_NODE_ASSOCID` and associd 0 is dropped) → `ieee80211_vap_pkt_send_dest()` → `ieee80211_classify()` marks `M_EAPOL` (`output.c` 1227) → `ic_transmit` with the node in `rcvif` **[S]**. With `IEEE80211_C_8023ENCAP` no encapsulation and no key check runs (`output.c` 272, 309) **[S]**, so the port check for an unauthorised station is the driver's (main file 4.2). The node exists before `hostapd` sends message 1, because `RTM_IEEE80211_JOIN` comes from `ieee80211_node_join()`.
- **In** (station → `hostapd`): the firmware hands up 802.3 with the station as source ([hostap-firmware.md](hostap-firmware.md), section 6) → `cywfmApInput()` passes EAPOL of an unauthorised node → `ieee80211_vap_deliver_data()` (`ieee80211_freebsd.c` 1253) → `if_input` → bpf → `l2_packet`. How `l2_packet` on FreeBSD reads (`l2_packet_freebsd.c`, pcap) was not read **[U]**; the station side of `cywfm` already delivers EAPOL to `wpa_supplicant` the same way **[R]**.
- **Compared with station mode:** there the port is one flag for the one access point (`sc->portOpen`, opened when the pairwise key is in the chip) and an EAPOL frame that comes before RUN is held (`cywfm_eapol.c`) **[R]**. In access point mode the vap is in RUN before any station exists, so nothing is held, and the port is per node: `IEEE80211_NODE_AUTH`, set by `MLME_AUTHORIZE` after message 4, not by the key.

## A WPA2 join end to end

1. At start `hostapd` sets SSID, channel, privacy, `WPA` 2, `AUTHMODE` WPA, `APPIE` (RSN element), interface up, and the group key; each restart request re-runs the BSS start (main file 1.4). The order of these calls inside `hostapd_setup_bss()` was not read **[U]**; the driver must not depend on it.
2. Firmware `ASSOC_IND` → `cywfm` creates the node with the station's elements and calls `ieee80211_node_join()` → `RTM_IEEE80211_JOIN`.
3. `hostapd`: `IEEE80211_IOC_WPAIE` for the address, then its own checks of the element, `DELKEY` of the old pairwise key, messages 1 and 3 out through bpf, messages 2 and 4 in.
4. `WPAKEY` pairwise → `iv_key_set` → `wsec_key` with the station address; then `MLME_AUTHORIZE` → `IEEE80211_NODE_AUTH`; all traffic passes.
5. A station that leaves: firmware `DEAUTH_IND` or `DISASSOC_IND` → `ieee80211_node_leave()` → key removal through `iv_key_delete`, `RTM_IEEE80211_LEAVE` → `hostapd` forgets it.
