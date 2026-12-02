# net80211 attachment of the FullMAC chip

Design for iterations 9b to 11. The chip runs scanning, authentication, association and roaming in its firmware. The host sends commands and receives events; the WPA2 4-way handshake runs on the host because firmware 7.45.286 has no supplicant ([hardware.md](hardware.md), run D2). Decided from the sources listed at the end.

## Decision

`cywfm` attaches to net80211 as a **station-only FullMAC driver** with its own small glue in the module. `ifconfig wlan0 create wlandev cywfm0`, `wpa_supplicant` and `dhclient` work unchanged. The fallback (an Ethernet interface with a private control path, section 6) is not needed.

Everything below uses only what stock FreeBSD exports. Checked on the machine (`15.0-RELEASE-p13`): `ieee80211_vap_deliver_data`, `ieee80211_vap_ifp_check_is_running`, `ieee80211_sta_join`, `ieee80211_scan_done`, `ieee80211_new_state` and `ieee80211_crypto_set_supported_hardware_ciphers` are in `kernel` or `wlan.ko`; `IEEE80211_C_8023ENCAP` is in the installed headers, and the `releng/15.0` `ieee80211_output.c` honours it (lines 272, 309). `wpa_supplicant` is installed. No kernel rebuild, no net80211 patch.

The generic FullMAC layer of `b1nc0d3x/bwfm-driver` (`ieee80211_fullmac.c`, 2904 lines, BSD-2-Clause) is the closest prior art and runs on stock 15.1. It is not taken over: about 1200 of its lines are access point, SAE and private ioctl support that the first release does not need. Its station logic and its notes on firmware quirks are the reference for the scan and join code.

## 1. Prior art: who hands scanning or association to firmware

| Driver | Scan | Association | Hooks overridden | Scan results |
| --- | --- | --- | --- | --- |
| FreeBSD `ipw(4)` | `ic_scan_start` sends one broadcast scan; `ic_scan_curchan` and `ic_scan_mindwell` are no-ops ("all channels are scanned at once"); end by `ieee80211_scan_done` on the firmware's scan-complete | `iv_newstate` turns AUTH into ASSOC and sends the whole join (ESSID, BSSID, WPA IE from `iv_appie_wpa`); RUN comes from net80211's own handling of the association response that the firmware passes up | `iv_newstate`, `ic_scan_*`, `ic_set_channel`, `ic_raw_xmit` (drops), `ic_transmit`, `ic_parent` | firmware passes raw beacons, driver calls `ieee80211_input` |
| FreeBSD `iwi(4)` | `ic_scan_curchan` sends a firmware scan of all channels, `ic_scan_end` aborts it | `iv_newstate` AUTH sends the join; firmware notifications call `ieee80211_new_state` (AUTH ok: ASSOC, ASSOC ok: RUN, failure: SCAN); the driver sets `ni_associd` itself | as `ipw`, plus WME | raw beacons, `ieee80211_input` |
| OpenBSD `bwfm(4)` | `newstate(SCAN)` starts an escan and returns without the parent, so the stack does not hop channels | `newstate(AUTH)` sends the join and returns without the parent; event AUTH ok: ASSOC, ASSOC ok: RUN; failures and link loss: begin a scan | `ic_newstate`, `ic_send_mgmt` (no-op), `ic_set_key`, `ic_delete_key` | a fake beacon built from each escan BSS, then `ieee80211_input` |
| `b1nc0d3x` `bwfm` (FreeBSD) | `IEEE80211_FEXT_SCAN_OFFLOAD`, `ic_scan_start` starts the escan, `ic_scan_curchan` and `mindwell` no-ops, results into the scan cache directly, end by `ieee80211_scan_done` | `iv_newstate` on AUTH or ASSOC queues the join; ASSOC ok (no LINK on 7.45.x before the handshake) moves to RUN | `iv_newstate`, `iv_key_set`, `iv_key_delete`, `iv_reset`, `ic_scan_*`, `ic_vap_create`, `ic_raw_xmit` | `scanparams` filled by hand, `ss_ops->scan_add` |

No FreeBSD in-tree driver sets `IEEE80211_FEXT_SCAN_OFFLOAD` or `IEEE80211_C_8023ENCAP` or installs keys in hardware through `iv_key_set`; the pattern is still the `ipw`/`iwi` one, with the BSD `bwfm` drivers for the chip specifics.

## 2. What carries over from `bwfm(4)`

- **Carries over:** the command sequences (escan parameters, join parameters, `wsec_key` layout, `wpa_auth`/`wsec` values), the event-to-state rules (AUTH and ASSOC results, link loss restarts the scan), the cipher numbers, the rule that every command goes to interface 0, and the validation of escan results (counts, lengths, IE offset and length inside the BSS record).
- **Does not carry over:** OpenBSD runs the 4-way handshake inside net80211 (`ieee80211_eapol_key_input`), FreeBSD leaves it to `wpa_supplicant`, which reads EAPOL through bpf on `wlan0`. OpenBSD skips the parent `newstate` for SCAN and AUTH; FreeBSD's scan module and `ieee80211_sta_join` expect `sta_newstate` to run, so `cywfm` chains to it (as `iwi` and `b1nc0d3x` do) and suppresses the frames by dropping them in `ic_raw_xmit`. OpenBSD fills the channel list from fixed tables; `cywfm` asks the firmware (section 3).

## 3. Mapping table

Command numbers are the BCDC `dcmd` codes (`driver/cywfm_bcdc.h`); a quoted name is a firmware variable (`GET_VAR` 262 / `SET_VAR` 263). Event numbers as in the event mask.

| net80211 request | Hook in `cywfm` | Firmware commands | Completed by |
| --- | --- | --- | --- |
| attach: bands, channels, MAC | load, after stage `events` | `cur_etheraddr`; `GET_VALID_CHANNELS` (217): the first word of the buffer is its capacity (64 numbers), the answer a count and the 20 MHz channel numbers; with a capacity of 0 the firmware refuses with `ENOBUFS`. Checked on the machine: 11 channels at 2.4 GHz, 25 at 5 GHz. Fixed lists of `bwfm(4)` as fallback. `GET_BANDLIST`, `chanspecs`, `nmode` and `vhtmode` are not needed while no HT or VHT capability is advertised | answers; then `ieee80211_ifattach` |
| vap create / destroy | `ic_vap_create`, `ic_vap_delete` | none (one station vap only, `EINVAL` for more or another mode) | none |
| interface up / down | `ic_parent` | `UP` (2) / `DOWN` (3) | answer |
| scan start | `ic_scan_start` records the request; first `ic_scan_curchan` sends it | `UP` (2), `escan` start (version 1, action 1, sync ID, all channels, SSID of the request or broadcast, active if the scan is active) | event 69 status 0 (success): `ieee80211_scan_done(vap)` |
| scan result | none | none | event 69 status 8 (partial): each BSS checked and turned into a scan entry, `ieee80211_add_scan` |
| scan cancel | `ic_scan_end` while the firmware scan runs; also a firmware scan without an end after 10 s | `SCAN` (50) with scan parameters of one channel `0xffff`, as `brcmfmac` does. No abort error is logged, but the end event after an abort has not been observed (**unverified**) | event 69 with another sync ID, or after the cleanup: ignored |
| channel set | `ic_set_channel` | none: the firmware picks the channel of the BSS | none |
| join (`MLME_ASSOC` from `wpa_supplicant`, or `ifconfig ssid`) | `iv_newstate` to AUTH, from a task | `DOWN` (3), `SET_INFRA` (20) = 1, `SET_AUTH` (22) = 0 (static WEP: 0, 1 or 2 and `SET_WSEC` 1, section 8), `wpaie` = RSN IE from `iv_appie_wpa` (WPA only), `SET_WPA_AUTH` (165) = `0x80` WPA2-PSK or 0, `SET_WSEC` (134) = 4 AES or 0, `mfp` only with `hw.cywfm.mfp=1` (section 9), `UP` (2), `join` (SSID, BSSID, chanspec of the scan entry); `SET_SSID` (26) when `join` is refused | event 3 (auth) ok, then event 7 (assoc) ok: `ieee80211_new_state(RUN)`; event 0, 3 or 7 failed: `ieee80211_new_state(SCAN)`; event 3, 7 or 9 with status 6 (unsolicited): ignored, the join goes on ([join events](#join-events)) |
| key set (`IEEE80211_IOC_WPAKEY`, `IEEE80211_IOC_WEPKEY`) | `iv_key_set`, deferred to a task | `wsec_key` (164 bytes: index, length, 32 key bytes, algo, flags, peer address); pairwise: index 0, flags 0, address of the AP, no `SET_SCB_AUTHORIZE` (121): traffic passed without it in iteration 10a; group: index of the key, flag primary (`0x2`), zero address; algo 4 AES-CCM, 2 TKIP; static WEP (section 8): index of the slot, zero address, primary flag on the transmit key only, algo 1 WEP-40, 3 WEP-104; 802.11w group key (section 9): index 4 or 5, primary flag, algo 4 | answer of the command |
| key delete | `iv_key_delete`, deferred | `wsec_key` with algo 0 and the same index, flags and address | answer |
| disconnect (`MLME_DISASSOC`, interface down, new join) | `iv_newstate` from RUN, AUTH or ASSOC to INIT or SCAN | `DISASSOC` (52) | event 11 or 16 (link down) that follows is ignored: the state already left RUN |
| loss of the AP | none | none | events 5, 6 (deauth), 11, 12 (disassoc), 16 with link down: `ieee80211_new_state(SCAN)`; net80211 sends the disassociation message on the routing socket that `wpa_supplicant` listens to |
| regulatory domain (iteration 11) | `ic_setregdomain` (com lock held: the code is recorded and a task does the rest; `wlanN`'s ioctl handler waits for that task, so the request returns with the final channel table, [hostap-net80211.md](hostap-net80211.md) 1.2); `hw.cywfm.country` at attach | `country` variable (12 bytes: abbreviation, revision -1, country code), then `GET_VALID_CHANNELS` again | answer; the firmware's country read back and logged |
| signal, noise, rate (iteration 11) | `ic_node_getrssi`, `ic_node_getsignal` (read a cache), `ni_txrate`; a task reads the firmware every `hw.cywfm.link_ms` while in RUN | `GET_RSSI` (127) dBm, `GET_PHY_NOISE` (135) dBm, `GET_RATE` (12) in 500 kbit/s, `chanspec` variable | a failed or zero answer leaves the value unknown; leaving RUN clears the cache |

Event 0 (join result) also arrives for open networks. On the machine (iteration 10a, WPA2) the order was authentication, association, link up, join result, all before the handshake, so the report of `b1nc0d3x` (link up only after the handshake) does not hold for this firmware; RUN follows event 7 either way. `iv_newstate` runs in the net80211 task and may sleep; the join therefore runs inline there, with the com lock dropped as `iwi` does. A handler of the event task may call `ieee80211_new_state`, which is itself deferred.

### Join events

Which event ends a join in AUTH is one pure function, `cywfmEventJoinVerdict()` (`driver/cywfm_event.c`, host test `testJoinVerdict()` in `tests/test_event.c`), called from `cywfmAssocEvent()` (`driver/cywfm_assoc.c`):

| Event | Status 0 (success) | Status 6 (unsolicited) | Any other status (fail, timeout, no networks, abort, no ack, ...) |
| --- | --- | --- | --- |
| 3 authentication | nothing, the association follows | ignored: counted in `hw.cywfm.join_unsolicited`, logged `cywfm: join: authentication status 6 (unsolicited) ignored, the join goes on (N so far)` | join failed: SCAN at once |
| 7 association, 9 reassociation | RUN | ignored, as for event 3 | join failed: SCAN at once |
| 0 join result | nothing | join failed | join failed |

The join timeout of 8 s stays armed through an ignored event, so a join that the firmware drops silently after one still ends. The quick failure for real refusals and timeouts stays as it was (`wpa_supplicant` retries at once on the disassociation message).

Why: on the Pi 4 the firmware sent `authentication status 0` about 65 ms after the join, `authentication status 6` 11 to 12 ms later, and `association status 0` 19 to 20 ms after that. Without the rule the module took the second authentication event as a failed join (`join failed: authentication status 6 (unsolicited)`) and queued SCAN. The association event still found the vap in AUTH and queued RUN, but the move to SCAN ran first and sent `DISASSOC`; the firmware then reported `link lost: disassociation, reason 8` and `link lost: link, reason 2` in RUN, the module left again, and `wpa_supplicant` had to start over on the other band. What status 6 stands for inside the firmware is not documented in either reference driver; both name it `UNSOLICITED` and nothing more (`bwfmreg.h` **[O]**, `fweh.h` **[L]**). What they do with it:

- OpenBSD `bwfm(4)` (`bwfm_rx_event()`, `bwfm_rx_event_cb()` in `sys/dev/ic/bwfm.c`) **[O]**: a successful authentication moves the state from AUTH to ASSOC, a failed one starts a new scan only while the state is still AUTH, so a later authentication event of any status no longer ends the join; an association event with status `UNSOLICITED` is dropped before the event task.
- Linux `brcmfmac` (`brcmf_notify_connect_status()`, `brcmf_is_linkup()`, `brcmf_is_nonetwork()` in `cfg80211.c`) **[L]**: in station mode no handler is registered for the authentication and association events at all; a connect ends on a successful `SET_SSID` (link up), a `SET_SSID` with any other status or a `LINK` with status "no networks" (failed), or a deauthentication, disassociation indication or link down.

The rule here is the narrower one: only status 6 of events 3, 7 and 9 is ignored; the module still acts on every other failed authentication or association event as before, which keeps the quick retry described above.

The "ignored" path is compiled and host-tested. Not measured: a run that shows one such event with the join going on to `RUN`. `hw.cywfm.join_unsolicited` counts them; it stayed 0 over more than 200 joins on the Pi 4 in the first-join runs.

**First join after a load.** On the Pi 4 and the Pi 5 the first join after a load often fails at its first attempt, with an authentication timeout or an authentication frame the access point does not acknowledge, and a retry joins; the Zero 2 W did not show it (measured). A capture on channel 11 of 28 Pi 4 loads shows the first authentication request with sequence number 38 in 25 of 27 loads, because the firmware's counter restarts at every load, and in 11 of 13 failures that request is acknowledged by the access point and not answered; the retry has a higher number and is answered. A second capture of 40 loads agrees: the access point stayed silent in 12 of 15 loads whose first number equalled the last one it had answered in the load before, and in 2 of 25 otherwise. In 3 of its 17 failures the access point did answer, 7 times, and the board never acknowledged. A second join sent by the driver about 1 s after the timeout was tried as an experiment and is not in the tree: the access point answered it in 8 of 8 loads, the board received the answer in 2 of 8, and the share of loads joining without a retry from `wpa_supplicant` did not move (14 of 20 against 11 of 20), while the attempt of `wpa_supplicant` about 3.3 s later joined 6 of 6. That the board does not receive for a few seconds after a failed first attempt is inferred from this, not measured. What fits the silent access point (inferred, the access point's inside is not observable): the access point drops a retransmit-flagged authentication whose number equals the one it last answered for the station. Ruled out: the disassociation at unload (on the air in 26 of 26 unloads), `leave_wait_ms`, and the fields of the join request against Linux `brcmfmac` (only the BSSID differs). The counts, the capture and the separate 5 GHz case from the Pi 4's position are in [boards.md](boards.md#pi-4-and-pi-5-first-join-after-a-load-02210-t87).

## 4. WPA2 path (handshake on the host)

- **Transmit.** `ic_caps` includes `IEEE80211_C_8023ENCAP`: net80211 skips its 802.11 encapsulation and hands `ic_transmit` the Ethernet frame with the node reference in `m_pkthdr.rcvif`. `cywfm` releases the node and puts the frame into the existing transmit queue unchanged. EAPOL frames from `wpa_supplicant` (type `0x888e`) take the same path. The check that drops frames for a node without association ID sits inside the encapsulation branch and does not run; `cywfm` still sets `ni_associd` (from `assoc_info`, else 1). `ic_transmit` must return 0 after it consumed the frame (a returned error made net80211 free it twice in `b1nc0d3x`).
- **Receive.** A packet from the data channel goes to `ieee80211_vap_deliver_data(vap, m)` with `rcvif` set to the vap interface: 802.3 straight into `wlan0`, no conversion. `wpa_supplicant` reads EAPOL through bpf. Until the node is authorized, only EAPOL is passed up; other packets are dropped and counted. Events on the data channel stay dropped.
- **Keys.** `ieee80211_crypto_set_supported_hardware_ciphers(ic, AES_CCM | TKIP | TKIPMIC)`, so net80211 neither encrypts nor adds a Michael MIC in software. `iv_key_alloc` stays the net80211 default; `iv_key_set` and `iv_key_delete` copy the key into a queue entry (no sleep under net80211 locks) and return success in net80211's convention (non-zero); a task sends the command. The pairwise key is sent only after the transmit queue is empty, so message 4 of the handshake leaves unencrypted. Key bytes never reach the log; debug output prints index, algo and length only.
- **Cipher modules.** net80211 loads `wlan_ccmp` or `wlan_tkip` when a key of that cipher is first created; the module depends on `wlan` only.
- **Not offered in the first release:** 802.11w (stock net80211 has no key slots 4 and 5; behind `hw.cywfm.mfp`, section 9), WPA3-SAE (section 9), WPA1-TKIP beyond what falls out of the key path, power save (`PM` stays 0 unless `hw.cywfm.pm` is set; measured in section 9, "Power save"), roaming decisions by the host. Static WEP is written (section 8) but not compiled and not run on a board.

## 5. Changes to the module

| Part | Change |
| --- | --- |
| `cywfm0` Ethernet interface | replaced by the net80211 com `cywfm0`; transmit queue, credits and flow control stay in `cywfm_datapath.c` |
| `hw.cywfm.scan` | removed, `ifconfig wlan0 scan` replaces it |
| event queue | entries of 256 bytes cannot hold a BSS record (up to 2048 bytes in `bwfm(4)`); done by entries of 2048 bytes, handled in place |
| new files | `cywfm_wlan.c` (attach, vap, state machine), `cywfm_scan.c` rewritten for the scan hooks, `cywfm_wlscan.c` (BSS record to a probe response that `ieee80211_parse_beacon` reads, channel list; kernel-independent, host-tested), `cywfm_wlkey.c` (`wsec_key` and join parameter builders, host-tested) |
| `hw.cywfm.join` | removed in iteration 10a: `wpa_supplicant` joins through net80211 |
| new files (10a) | `cywfm_assoc.c` (join from `iv_newstate`, events to states, join timeout), `cywfm_keys.c` (key hooks, key queue and task, key gate) |
| module | `MODULE_DEPEND(cywfm, wlan, 1, 1, 1)`; the module has no newbus device, which net80211 does not require (checked on the machine: `ifconfig wlan0 create wlandev cywfm0` finds the com by `ic_name`) |

Escan results are bytes from the air: the converter checks every length against the record, rejects a record without SSID or rates, caps SSID at 32 and the rate set at 15 bytes, and walks the IEs with a minimum length per element (as `b1nc0d3x` does, because `sta_add` copies without checks).

## 6. Fallback not taken

An Ethernet interface with a private control path (the earlier `cywfm0` Ethernet interface plus sysctls for scan, join and keys) would cost: no `ifconfig wlan0` scan or status, no `wpa_supplicant` (its BSD driver speaks net80211 ioctls only), so a supplicant of our own or a new `wpa_supplicant` driver back end, and no `rc.conf` `wlans_` integration. More work than the glue, for a worse result. Kept only as the state of the code if the net80211 attachment fails on the machine.

## 7. Risks found

- **ISCAN_DISCARD.** net80211 drops scan results until the first `ic_scan_curchan` call of a scan has returned. Sending the escan from that call (not from `ic_scan_start`) keeps every result; `b1nc0d3x` instead bypasses the check by calling the scan module directly.
- **Channel hopping.** Settled from `ieee80211_scan_sw.c`: the stock `scan_curchan` arms the timer that moves net80211 to the next channel; an `ic_scan_curchan` that arms none (as in `ipw(4)`) keeps net80211 on the first channel until `ieee80211_scan_done`, which moves `ss_next` to the end. No result is lost to a walk. A firmware scan of all channels took about 2.5 s on the machine (17 scans in 45 s, back to back).
- **Scans without end.** While a station finds no network to join, net80211 restarts its scan as soon as one ends; an explicit `ifconfig wlan0 scan` during such a scan returns at once with the cache (`EINPROGRESS` inside, net80211's behaviour for every driver).
- **Scan cache after leaving.** A move to INIT flushes the cache, after which `MLME_ASSOC` from `wpa_supplicant` fails with `ENOENT` (`b1nc0d3x`). Leave to SCAN, not INIT, when the AP goes away.
- **Firmware quirks reported by `b1nc0d3x` for 7.45.x (verify with the join code):** `DOWN`/`UP` around `wsec` and `wpa_auth`; `wpaie` must equal the RSN IE of `wpa_supplicant` byte for byte; reading `assoc_info` and the association IEs after event 7, else the firmware drops the link; joins closer than 1 s apart wedge the bus; the regulatory blob must be loaded (done).
- **Found on the machine in iteration 10a.**
  - Data frames carry 0 in the BCDC version bits (events and control answers carry 2), so the data path does not check them.
  - A function 2 read that ends inside a 32-bit word returned wrong last bytes (message 3 of the handshake failed its MIC); reads cover whole words.
  - net80211 of 15.0 does not load cipher modules on demand: the module depends on `wlan_ccmp` and `wlan_tkip`.
  - Without reading `assoc_info` after event 7 the link held, but the firmware could stop the data path after association (flow control `0xff`, nothing received) until the station left. Reading `assoc_info` plus `assoc_req_ies` and `assoc_resp_ies` after event 7 prevents it ([hardware.md](hardware.md), runs B1 to B6).
  - Since 10b each join also sends `PM` 0 and `roam_off` 1 (a roam by the firmware would need a new handshake; a successful roam event moves the station to SCAN), `ic_update_mcast` fills `mcast_list` and `allmulti`, and `sup_wpa` is not sent (7.45.286 refuses it).
- **Polling latency.** Every command costs about 15 ms at `poll_ms=10`; a WPA2 join is about 12 commands, under 0.2 s.
- **A-MPDU.** No HT capability that asks net80211 for transmit aggregation is advertised: it would send ADDBA action frames through `ic_raw_xmit`, which drops them. The firmware aggregates on its own.

### Flow control stall: what the module reads, and the guard

The case: on the Pi 4 the firmware set the flow control mask to `0xff` after a join and kept it for 30 minutes, until `service netif restart wlan0` joined again.

**What the module reads.** The mask and the credit window come from byte 4 and byte 5 of the software header of every frame that passes the header checks, on every channel: control answers, events, data, glom descriptors and frames of headers only (an empty payload is still dispatched, `cywfmRxDispatch()` in `cywfm_frame.c`). Subframes of an aggregate take the superframe's mask and window (`cywfm_glomrx.c`). A mailbox word with bit 2 (`HMB_DATA_FC`) carries a mask in bits 24-31 (`cywfm_poll.c`). Only a header the checks refuse is not read, and it is counted in `rx_errors`. The interrupt status bits 4 and 5 (`I_HMB_FC_STATE`, `I_HMB_FC_CHANGE`) are acknowledged and otherwise not used.

**What the capture shows.** `rx_errors` and `rx_glom` were 0, so every frame of the 30 minutes reached the dispatch and set the mask. `flow_starts` stayed 0 and no second mask line was logged, so every frame carried the same `0xff`: event-channel frames without payload and the control answers of the link statistics. The last mailbox word was the one of the load (`0x40002`, device ready), so no mailbox word came after it. The module did not miss a release. The firmware's counters point to the radio side: its `txframe` and `rxframe` equal the module's `tx_packets` and `rx_data`, and `rxbeaconmbss` covers only the time from the association to the stop, while `rxbeaconobss` (other networks) kept rising. From the moment of the stop the firmware took no beacon of its own access point any more and reported no event for it. Why is not known: an access point that changed channel and a firmware that left the channel are both possible, and the capture cannot tell them apart.

**What the reference drivers do.** [L] `brcmf_sdio_hdparse()` takes the mask from the header of every frame except a subframe of an aggregate (the superframe's header counts) and keeps the window with the same limit of 0x40; `brcmf_sdio_hostmail()` takes it from a mailbox word with `HMB_DATA_FC`. Linux also keeps `fcstate` from `I_HMB_FC_STATE` and `I_HMB_FC_CHANGE` and sends no data while it is set, a gate the module does not have (it stops less, never more). Data goes out only for precedences not in the mask (`brcmu_pktq_mdeq(&bus->txq, ~bus->flowcontrol, ...)`), so a mask of `0xff` holds all data in Linux too. The watchdog (`brcmf_sdio_bus_watchdog()`) polls the card, reads the console and idles the clock; it has nothing for a mask that stays set. With the default `fcmode` 0, `brcmf_fws_init()` returns before it sends `tlv`, so firmware signalling (`proptxstatus`) is off, as in the module; `bus:txglom` concerns aggregates on receive only. [O] `bwfm(4)` reads only the window (`maxseqnr`) from the header, never the mask, and leaves the interrupt status bits of flow control alone (`/* XXX fc state */`). Neither driver sends the firmware anything this module does not that could release it: the mailbox answer is `SMB_INT_ACK` in all three, and `SMB_NAK` and frame control only end a bad read.

**The guard (`cywfm_fcstall.c`, `cywfm_fcguard.c`).** After each round the poll thread checks four things: `hw.cywfm.fc_stall_ms` is not 0, the primary interface is a station in RUN, its transmit queue holds a packet, and the mask has the bit of the precedence the data path uses (2, for priority 0). When all four have held without a break for `fc_stall_ms` (default 10000), the guard fires once. It logs `flow control stall: mask ... for ... ms with ... packets queued, tx ... rx ..., flow stops ... starts ...; re-joining (stall N)`, counts `hw.cywfm.fc_stalls`, and puts a task on the event queue. The task moves the station from RUN to SCAN, the path a firmware link down event takes, and logs `link lost: flow control stall`: the module sends the disassociation, net80211 reports it, and `wpa_supplicant` joins again. The clock starts when the last of the four begins to hold, so a stop that began during a join counts from RUN on. An idle link, a link that is down, an access point on the primary interface and a station before RUN never fire. The guard is armed again only after one of the four has stopped holding. An access point on the second interface shares the mask but is not watched; the station's re-join moves it as any re-join does. Re-reading `assoc_info` is not tried first: it is read in every join, and it prevents the stall at the join (section 7), it does not end a running one. The default of 10 s is far above the stops under TCP, which last milliseconds. While the mask holds the data the poll thread waits `poll_ms`, not `poll_tx_ms` (`cywfmDataPollWait()`).

**Still unknown.** Why the firmware stops hearing its access point without telling the host. Whether sending while `I_HMB_FC_STATE` is set has any effect. Whether a re-join releases the flow every time. Nothing is known about the Zero 2 W or the Pi 5; the guard never ran there.

With `hw.cywfm.debug` 1, the module prints the name of each EAPOL-Key message it receives or sends until the pairwise key is installed (`cywfmDataEapolKeyName()`, host-tested in `tests/test_data.c`), with the flow control mask, and one line of interface state (running, port open, key gate, packets queued and flushed, EAPOL kept, mask) at leaving RUN, entering RUN, a join sent and a stall guard fire. They come from the state change and the join, not from the data path. Open: whether the `btc_mode` of 0 the firmware reports, against 1 in the NVRAM file, has a part in the stall ([bt-coex.md](bt-coex.md)).

## 8. Static WEP

**Compiled and host-tested.** The kernel-independent part (`driver/cywfm_wlkey.c`) runs in the host tests (`tests/test_wlkey.c`, 100% of its lines). The WEP joins (below) associated, 7 of 7 together with the joins that carry a WPA vendor element.

### What the join sends

A join is static WEP when the vap has privacy and neither WPA flag (`ifconfig wlan0 wepmode on`, or `wpa_supplicant` with `key_mgmt=NONE` and `wep_key0`). `cywfmWlSecOf()` makes that decision, for the join and for the port.

| Step | Command or variable | Value | Source of the fact |
| --- | --- | --- | --- |
| authentication | `SET_AUTH` (22) | 0 open system, 1 shared key, 2 automatic; from `ni_authmode` (`ifconfig wlan0 authmode open\|shared\|auto`, `wpa_supplicant` `auth_alg`) | OpenBSD `bwfmreg.h` `BWFM_C_SET_AUTH` and `BWFM_AUTH_OPEN`, `BWFM_AUTH_SHARED_KEY`, `BWFM_AUTH_AUTO`; the same values in Linux `brcmf_set_auth_type()` |
| key management | `SET_WPA_AUTH` (165) | 0 | `WPA_AUTH_DISABLED` in Linux `brcmu_wifi.h`; OpenBSD `bwfm_connect()` for WEP |
| ciphers | `SET_WSEC` (134) | 1 | `WEP_ENABLED` in Linux `brcmu_wifi.h`, `BWFM_WSEC_WEP` in OpenBSD `bwfmreg.h` |
| element | `wpaie` | empty (length 0) | no RSN or WPA element in a WEP network; the empty value clears the element of an earlier WPA join (below) |
| keys, after `UP` | `wsec_key` per WEP key of the vap | index of the slot (0-3), length 5 or 13, algo 1 (WEP-40) or 3 (WEP-104), flags `0x2` on the transmit key only, zero address | algo values: `CRYPTO_ALGO_WEP1`, `CRYPTO_ALGO_WEP128` in Linux `brcmu_wifi.h`, `BWFM_CRYPTO_ALGO_WEP1`, `BWFM_CRYPTO_ALGO_WEP128` in OpenBSD `bwfmreg.h`; primary flag on the key of a WEP connect, sent before the join: Linux `brcmf_set_sharedkey()` |
| join | `join`, else `SET_SSID` | as for every join | section 3 |

The other settings of a join (`DOWN`, `SET_INFRA`, `SET_PM`, `roam_off`, `UP`) are unchanged. A WEP join without a transmit key (`iv_def_txkey` not 0-3, or an empty slot) is refused before any command, with `cywfm: join: WEP network without a transmit key`.

### Keys outside the join

`iv_key_set` takes WEP keys too: a WEP key sits in one of the four group slots and goes out like a group key, with the primary flag when its slot is the transmit key. A WEP key outside the slots, or with a length other than 5 or 13 bytes, is refused (net80211 then fails the ioctl). `ieee80211_crypto_set_supported_hardware_ciphers()` now includes `IEEE80211_CRYPTO_WEP`, so net80211 does no WEP in software, and the module depends on `wlan_wep`.

Why the join sends the keys again: `IEEE80211_IOC_WEPTXKEY` changes `iv_def_txkey` without a driver hook, and `wpa_supplicant` may name the transmit key after the key itself. So the primary flag is right only at the join. A change of `weptxkey` while associated reaches the firmware at the next join. OpenBSD `bwfm(4)` instead sets the primary flag on every WEP key; that may also work, it was not chosen.

### Port and handshake

A WEP network has no handshake. In RUN all packets pass, as on an open network (`cywfm_wlan.c`). The key gate of the pairwise key is not used.

### Order of `ifconfig` arguments

`authmode open` clears privacy in net80211 (`ieee80211_ioctl.c`, `IEEE80211_IOC_AUTHMODE` clears `IEEE80211_F_PRIVACY|IEEE80211_F_WPA` for open). `wepmode on` must come after it, as in the procedure below; `authmode open wepkey ...` without a later `wepmode on` leaves privacy off. A key of 7 bytes is refused by the module (`key: index 0, 7 bytes refused`); 5 and 13 bytes are accepted.

### Unverified

- That compiles on FreeBSD 15.0 too (only 15.1 was tried).
- That firmware 7.45.286 (Pi 4) and 7.45.96.s1 (Zero 2 W) take `SET_AUTH` 1 and 2 and the WEP keys after `UP`, and keep keys sent by `iv_key_set` over `DOWN` and `UP`.
- That `ni_authmode` of the node net80211 joins holds the `authmode` the user set.
- That data flows encrypted and decrypted by the firmware (`hw.cywfm` counters rise, ping works).
- That firmware 7.45.x takes an empty `wpaie` and then sends no WPA element: measured on the Pi 5 (below); not run as a station on the Pi 4 and the Zero 2 W. If the firmware refuses it, the join goes on and the module logs `join: element of an earlier join not cleared, errno N`. Linux sends `wpaie` with a NULL value and length 0 on every connect without a WPA or RSN element and ignores the answer (`brcmf_cfg80211_connect()`, `cfg80211.c` lines 2446-2465 of the copy read) **[L]**.

### The WPA element of an earlier join

The firmware keeps the `wpaie` of an earlier join. After a WPA-TKIP join, a later join to a WEP network with no element set still carried the TKIP element in its association request, with no module reload in between; the access point saw a WPA element in it. DOWN and UP before the join (`join_down` 1) do not clear the firmware's copy, and neither does destroying and creating `wlan0`. Neither `wpa_supplicant` nor net80211 puts the element there: what they hand over (`iv_appie_wpa`) is never sent for a join without a handshake.

`cywfmWlIe()` (`driver/cywfm_wlkey.c`, host-tested) gives the element of a WPA or WPA2 join and length 0 for any other join. `cywfmAssocSend()` sends `wpaie` on every join, so each join sets or clears the element to match its own security. Measured on the Pi 5 as station against the Zero 2 W as access point: a TKIP join, then a WEP join in the same loaded module. The WEP request is 24 bytes shorter and carries no WPA element, and the access point's join line shows none.

### The element in the request and in message 2 of 4

Sources read: FreeBSD `releng/15.1` (`contrib/wpa`, `sys/net80211`), Linux `brcmfmac` and OpenBSD `master`. **[S]** FreeBSD source, **[L]** Linux, **[O]** OpenBSD, **[U]** unverified; line numbers are those of the files read.

**Measured** (Zero 2 W as access point with `hostapd` without WMM, Pi 5 as station with `wpa_supplicant`, both on this driver, `0.22.4-t81`): the first WPA2 join after each load of the station's module was refused once and joined on the retry, 15 of 15 loads over four runs, 15 to 21 s to connected (about 3 s without the refusal). `hostapd` logged `WPA IE from (Re)AssocReq did not match with msg 2/4` and removed the station with reason 2 right after the association; `wpa_supplicant` then ignores the BSSID for 10 s and scans. The request of the first attempt carries RSN capabilities `0x000c`; `wpa_supplicant`'s element and the request of the retry carry `0x0000`. With `wmm_enabled=1` in `hostapd` the first attempt joined. WPA-TKIP, WEP and open joins to the Zero 2 W's access point are not refused.

**What the bytes mean.** The last two bytes of a 22-byte RSN element are its capabilities. `0x000c` sets bits 2-3, the PTKSA replay counter field, to 3: 16 replay counters; the GTKSA field (bits 4-5) stays 0, one counter (`RSN_NUM_REPLAY_COUNTERS_16` 3, `src/common/wpa_common.h` 153-156; OpenBSD `IEEE80211_RSNCAP_PTKSA_RCNT_MASK` 0x000c, `ieee80211.h` 583) **[S]**.

**Who compares, and how strictly.** `hostapd` checks message 2 against the element it stored from the request with `wpa_compare_rsn_ie()`: equal length and equal bytes, nothing else outside FT (`wpa_common.c` 2861-2895); on a difference it logs that line and disconnects with `WLAN_REASON_PREV_AUTH_NOT_VALID` (2) (`src/ap/wpa_auth.c` 3836-3851) **[S]**. It stored the element `cywfm` handed up: the access point side copies the elements of the firmware's `ASSOC_IND` into `ni_ies` unchanged (`cywfmApNode()`, `driver/cywfm_apjoin.c`), and `hostapd` reads them with `IEEE80211_IOC_WPAIE` (`bsd_new_sta()`, `driver_bsd.c` 595-619; `ieee80211_ioctl_getwpaie()`, `ieee80211_ioctl.c` 154-205) **[S]**.

**(a) Who writes `0x000c`.** Not `wpa_supplicant` and not the station driver. `wpa_supplicant` sets 16 PTKSA replay counters only when it thinks the connection uses WMM (`rsn_supp_capab()`, `src/rsn_supp/wpa_ie.c` 108-125), and on FreeBSD it decides that from a WMM element in the scan entry alone (`wpa_supplicant.c` 2112-2117: `connection_set` is never set without request elements). The scan row of the test network has no WMM element: its only vendor element is `00:10:18` type 2, not `00:50:f2` type 2. The access point side did not ask for WMM either: the firmware read back `wme_bss_disable` 1 while the BSS ran, which `cywfm` sends only when `hostapd`'s RSN element has no replay counter bits (`driver/cywfm_wlapsec.c` 249-250). So `wpa_supplicant` built `00 00`, and the station driver passed those bytes on: `wpaie` is `iv_appie_wpa` as `wpa_supplicant` set it (`wpa_driver_bsd_associate()`, `driver_bsd.c` 1356-1371; `cywfmAssocCopy()` and `cywfmAssocSend()`, `driver/cywfm_assoc.c`) **[S]**. That leaves the station's firmware, which builds the request from `wpaie`: it writes `0x000c` into the first request after a load. A firmware that sets the field for its own WME support fits this and fits the two results that agree: a router that announces WMM makes `wpa_supplicant` write `0x000c` itself, and so does `wmm_enabled=1` in `hostapd`. Why it writes the field in the first request and not in the retry is not known; no firmware source or Linux comment documents the rule **[U]**. OpenBSD's net80211 copies the access point's replay counter fields into the station's element (`ieee80211_add_rsn_body()`, `ieee80211_output.c` 1161-1171, with `ni_rsncaps` from the beacon, `ieee80211_input.c` 2069) **[O]**; here the access point announced none, so the firmware does not follow that rule.

**(b) Why the second attempt joins.** The sources do not say. On FreeBSD `wpa_supplicant` never learns the request's elements: `driver_bsd.c` turns `RTM_IEEE80211_ASSOC` into `EVENT_ASSOC` with no data (827-831), so `wpa_supplicant_event_associnfo()`, the code that would take the RSN element from the request (`events.c` 3455-3466), never runs (`events.c` 4186) **[S]**. Message 2 carries `sm->assoc_wpa_ie` (`wpa.c` 1012-1013), the default element made again for every attempt (cleared in `wpas_start_assoc_cb()`, `wpa_supplicant.c` 4208; made in `wpa_supplicant_set_suites()`, 2136) **[S]**, and the driver sent the same 22 bytes both times. So the bytes on the air change between the attempts (`0x000c`, then `0x0000`), and the driver cannot tell why. The 15 to 21 s to connected fit the 10 s for which `wpa_supplicant` ignores a BSSID after a failed attempt plus a scan.

**(c) Linux and OpenBSD.** Linux `brcmfmac` reads `assoc_info`, then `assoc_req_ies` (`brcmf_get_assoc_ies()`, `cfg80211.c` 6468-6515), and reports those bytes with the connect result (`conn_params.req_ie`, `cfg80211_connect_done()`, 6715-6721). `wpa_supplicant` then takes the RSN element of the request for message 2 (`events.c` 3455-3466). Whatever the firmware put on the air goes into message 2, and the question never comes up **[L]**. OpenBSD `bwfm(4)` gives the firmware the element its own net80211 builds (`bwfm.c` 2003-2006) and sends message 2 from the same builder (`ieee80211_send_4way_msg2()`, `ieee80211_pae_output.c` 336-346) **[O]**. It never compares with the request either. If the firmware changes a bit, OpenBSD sends a message 2 that differs from the request, just as `cywfm` does.

**Why no fix in the driver** (the rejoin below only works around it). The element in message 2 is built in userland from the element `wpa_supplicant` generated, and no FreeBSD interface hands it the request's element: `IEEE80211_IOC_WPAIE` on a station returns the elements of the node it names, which for the access point's address are the beacon's (`ieee80211_ioctl.c` 170-201) **[S]**, and the station side of `driver_bsd.c` never asks. The driver has no documented way to change the firmware's bytes, and putting `0x000c` into `wpaie` would only move the difference into message 2. A real fix needs either `wpa_supplicant` (pass the request's elements with `EVENT_ASSOC`, as Linux does, from a new or extended ioctl) or a documented firmware setting. Both are open; neither is in this tree.

**The firmware variable `wpa_cap`.** Measured on the Pi 5 as station, 3 loads, read only: `wpa_cap` reads `0x8c` after the load, `0xc` after the refused first attempt and `0xc` after the retry. Its low bits are the `0x000c` of the first request; `0x80` is the MFPC bit of the RSN capabilities. `wme` reads `0xffffffff`, `wme_bss_disable` 0 throughout, and `wpaie` cannot be read (errno 22). Moving `wpaie` before the authentication settings changed nothing, 3 of 3 still refused. No public driver sets `wpa_cap`: the Broadcom `bcmdhd` copy read (Rockchip kernel `develop-5.10`, `wl_cfg80211.c`, `wl_cfgvif.c`, `wl_cfgp2p.c`, `include/wlioctl.h`) has no `wpa_cap` at all. It sends `mfp` on connect only when the value differs from the firmware's (`wl_cfg80211_set_mfp()`, `wl_cfg80211.c` 4916-4984), and on the access point it sets `wme_bss_disable` from the replay counter bits of the RSN element (`wl_cfgvif.c` 2021-2039). Linux `brcmfmac` (`cfg80211.c`, `master`) and OpenBSD `bwfm.c` have no `wpa_cap` either **[L]** **[O]**. Where the firmware takes `wpa_cap` from, and what clears `0x80`, is not known **[U]**.

**Writing `wpa_cap`.** Measured on both chips, 5 of 5 loads: the firmware refuses a write of `wpa_cap` in the join (firmware error -1, errno 5), and the variable reads `0x8c` after a load and `0xc` after the first join with no write at all, so the driver does not write it.

**What the request check does (host-tested, compiled for `mmcbr` and `sdiob` on the Pi 4, run on the Pi 5).** After an association, `cywfmAssocInfo()` reads `assoc_req_ies` and hands those bytes to `cywfmWlReqIeCompare()` (`driver/cywfm_wlreqie.c`, 100 % of lines and branches in `tests/test_wlreqie.c`). That function finds the RSN or WPA element the way `wpa_supplicant` would (`events.c` 3455-3466) and compares it with the `wpaie` of the join. `assoc_info` gives the request length, 133 at the station against 129 received at the access point: the length counts the request's fixed fields (4 bytes, 10 for a reassociation). `assoc_req_ies` holds the elements alone, from byte 0, and the firmware fills the rest of the buffer with zeros, so the walk starts at byte 0 and the first RSN or WPA element counts. With none, the elements must fill the length exactly; a buffer the driver had to cut is not readable. A difference is logged and counted in `hw.cywfm.join_ie_differs`: `cywfm: join: request has RSN capabilities 0x000c, wpa_supplicant's element 0x0000` when only the capabilities differ, else `cywfm: join: request element against wpa_supplicant's: element differs`. Open and WEP joins are not checked. With `join_ie_rejoin` 0 (the default) nothing changes on the air or in the handshake. The check runs once per association, in the event task, with no lock and no sleep of its own (the element of the join is kept in `cywfmJoinIe`, written before the `join` command, read after the association event that command brings). On the Pi 5 the first attempt after each load logged `request has RSN capabilities 0x000c, wpa_supplicant's element 0x0000`, and `join_ie_differs` read 1 after each load.

**The rejoin (`hw.cywfm.join_ie_rejoin`, default 0; host-tested, compiled for `mmcbr` and `sdiob` on the Pi 4, run on the Pi 5 against the Zero 2 W as access point).** With 1, the driver does not tell net80211 about a WPA or WPA2 association whose request check found `CAPS` or `OTHER` (the kinds counted in `join_ie_differs`). It leaves the access point and sends the same join once more, so that the handshake runs on the second request, which the measurements show carries `wpa_supplicant`'s element. The cost is a leave, a wait for the link down of the association left, a settle of 500 ms, a pause of 1000 ms after the join's `UP` and a second association.

- *Where.* The check already runs before net80211 hears of the association: event 7, `cywfmAssocInfo()`, the check, then `ieee80211_new_state(RUN)` (`cywfmAssocEvent()`, `driver/cywfm_assoc.c`). The decision sits between the check and that call; the open and WEP path is the same as before.
- *How.* `cywfmAssocRejoin()` arms the join timeout again and asks net80211 for AUTH. net80211 runs AUTH to AUTH through `iv_newstate` like any change (`ieee80211_newstate_cb()`, `ieee80211_proto.c` 2609) and `sta_newstate()` sends nothing for it with argument 0 (`ieee80211_sta.c` 344-356) **[S]**. `cywfmAssocNewState()` sees a leave and a join: the `DISASSOC` of every leave (reason 3), then the wait (`cywfmAssocRejoinWait()`: the link down of the association left, at most 1000 ms after the leave, then 500 ms), then the same join from the node net80211 still holds, with `DOWN`/`UP` and a pause of at least 1000 ms after the `UP` (the larger of 1000 ms and `hw.cywfm.join_wait_ms`, which stays bounded at 2000 ms; `cywfmWlRejoinUpWaitMs()`, `driver/cywfm_wlreqie.c`; ordinary joins keep `join_wait_ms`, default 0), power save, `roam_off`, `wpaie` and the 1 s spacing of any join, and the join timeout armed after it. A kept EAPOL frame (message 1 of the association left, `driver/cywfm_eapol.c`) is dropped between the two. When the change is discarded or the join cannot be sent, the timeout moves the station to SCAN, as for any failed join.
- *Once.* Joins are numbered when their `join` command goes out. The association of the number after the one left is the rejoin's own and is reported whatever its check says, with one line when it still differs. No second rejoin comes before an association is reported: when the rejoin's join fails, the next join is an ordinary one (`cywfmWlRejoinWant()`, `driver/cywfm_wlreqie.c`, `tests/test_wlreqie.c`).
- *Events of the association left.* Every event that the event task handles in AUTH while the newest join number is still the one left belongs to the association left (`cywfmWlRejoinEvent()`). Its link down is noted and ends the wait, with the line `cywfm: join: link down of the association left, the rejoin follows`; its join events (authentication, association, reassociation, `SET_SSID`) and link up are ignored with one line. The firmware events carry no join number, so the wait and the settle are what keep a late event of the association left from counting for the rejoin.
- *The access point.* It sees an association, a disassociation from the station, and a new association. `hostapd` removes the station on the leave (`RTM_IEEE80211_LEAVE` to `hostapd_notif_disassoc()`, `driver_bsd.c` 844-847, `drv_callbacks.c` 961-1033) and starts a new handshake on the join; this driver's access point side leaves a known station before it joins it again (`cywfm_apjoin.c`) **[S]**.
- *Measured* (`0.22.6-t83`, Pi 5 station, Zero 2 W as `hostapd` access point without WMM, WPA2, channel 1, `join_ie_rejoin` 1; loads interleaved so that drift hits every setting; a timeout is one join that ended with authentication or association status 2).
  - Pause after the `UP`. On `0.22.5-t82`, tunables only, groups of 4 to 6 loads: `join_down` 0, `join_wait_ms` 300, `leave_disassoc` 0 and `roam_off` 0 did not stop the timeouts, and `leave_disassoc` 0 is clearly worse (4, 4, 2, 4 timeouts in 4 loads: no `DISASSOC` goes out, the link down arrives about 2 s after the leave, past the 1000 ms bound). Then 8 loads each in rotated order: loads without a timeout, defaults 3 of 8 (8 timeouts), `roam_off` 0 2 of 8 (12), `join_wait_ms` 1000 7 of 8 (1), both 7 of 8 (1). Then 20 loads each:

    | | defaults | `join_wait_ms` 1000 |
    | --- | --- | --- |
    | loads without a timeout | 7 of 20 | 14 of 20 |
    | loads where the rejoin's join timed out | 13 of 20 | 4 of 20 |
    | timeouts | 29 | 10 |
    | of them: first join, rejoin's join, later joins | 1, 13, 15 | 3, 4, 3 |

    The pause helps the rejoin's join and not the first join. `0.22.6-t83` applies it to the rejoin's join only.
  - `0.22.6-t83` against `0.22.5-t82`, defaults, 10 loads each, alternating:

    | | `0.22.6-t83` | `0.22.5-t82` |
    | --- | --- | --- |
    | loads without a timeout | 8 of 10 | 3 of 10 |
    | loads where the rejoin's join timed out | 2 of 10 | 7 of 10 |
    | timeouts | 2 | 23 |
    | time to connect | about 4.9 s in the 8 clean loads, 8.3 and 8.4 s in the other two | 3.9 s clean, 6.9 to 51.7 s otherwise |
    | rejoin fired once | 10 of 10 | 10 of 10 |
    | rejoin's join sent after the leave (median) | 1972 ms | 952 ms |
    | extra association events logged by the access point | 0 | 6 |

    The access point removed the station 0 times in 23 runs. Fisher exact test on loads without a timeout: 0.07 two-sided, so 10 loads do not prove it alone; it agrees with the 20-load result above. The seconds of this comparison are computed from kernel time stamps (about 0.3 s), not from the supplicant log. Control, `0.22.6-t83` with `join_ie_rejoin` 0, 3 loads: 16, 15 and 15 s, no timeout, so ordinary joins are unchanged.
  - Facts that held in every run. Every timed-out authentication ends 764 to 813 ms after the join was sent, a time reported by the firmware. No scan and no other command runs between the leave and the rejoin's join (read from a `debug` 1 load: the leave, a disassociation event with reason 8, a link down with reason 2, then the join's 10 requests). For nearly every timed-out association attempt the access point logged the association: it answered and the station did not hear it. A first join can time out too. The cause is not known.
  - Result: `join_ie_rejoin` stays off by default. Measured on `0.22.11-t88` over 30 loads, the Pi 5 against the Zero 2 W's `hostapd` without WMM: a median of 4.9 s to connected with it on (19 of 20 loads within 8 s) against 15.55 s without it (0 of 10 within 8 s). Other access points and the other two boards as station were not run ([boards.md](boards.md#pi-5-as-station-zero-2-w-as-access-point-02211-t88)).
  - Station on the defaults (`join_ie_rejoin` 0), home network (`0.22.5-t82`): ping 19 of 20 on the Pi 5 and 20 of 20 on the Zero 2 W.
  - Pi 4 as station, `0.22.5-t82`, first join on 5 GHz channel 36, 20 loads alternating: defaults against `join_wait_ms` 1000, the first join timed out in 5 of 10 against 7 of 10 loads, timeouts 7 against 17, mean time to connect 4.9 s against 13.0 s. The pause does not help the Pi 4's first join, so `join_wait_ms` stays 0 ([boards.md](boards.md#pi-4-first-join-and-join_wait_ms-0225-t82)).
- *Not run.* The Pi 4 on `0.22.6-t83` (compiled for `mmcbr` and `sdiob`, not loaded); the rejoin against an access point other than `hostapd` on the Zero 2 W; the Pi 4 and the Zero 2 W as stations against an access point without WMM.
- *Counters and lines.* `join_ie_rejoins`; `cywfm: join: request element differs from wpa_supplicant's; leaving and joining again`; `cywfm: join: rejoin after the link down (N ms after the leave) and 500 ms settle`; `cywfm: join: rejoin without a link down of the association left after 1000 ms`; `cywfm: join: the rejoin's join failed; the next join is an ordinary one`. With `leave_disassoc` 0 no `DISASSOC` goes out and the access point sees only the second association.

### Board test procedure

The access point must be set to WEP, 40-bit (or 104-bit) key, open system authentication, on a channel the board can use. Use a made-up test key, not the key of a real network. A second run with shared key authentication if the access point offers it.

```
# on the board, module loaded as usual (docs/boards.md), no wpa_supplicant running
kldstat | grep -E 'wlan_wep|cywfm'
ifconfig wlan0 create wlandev cywfm0
ifconfig wlan0 ssid TESTNET authmode open wepmode on weptxkey 1 wepkey 1:0x0123456789 up
ifconfig wlan0                     # status: associated, "privacy ON deftxkey 1"
dhclient wlan0
ping -c 20 <default router>
dmesg | grep cywfm | tail -30
sysctl hw.cywfm
```

104-bit: `wepkey 1:0x0123456789abcdef0123456789` (26 hex digits). Shared key: `authmode shared`. With `wpa_supplicant` instead of `ifconfig`:

```
network={
	ssid="TESTNET"
	key_mgmt=NONE
	wep_key0=0123456789
	wep_tx_keyidx=0
	auth_alg=OPEN
}
```

What to look for in `dmesg`:

- `cywfm: install group key 0 (WEP-40) ...: errno 0` after `wepkey` (one line per key).
- `cywfm: join: WEP key 1 (transmit), 5 bytes: errno 0` once per join.
- `cywfm: join started: WEP, authentication 0, channel N` (1 for shared, 2 for automatic).
- `cywfm: join: association status 0 after N ms` and no `join failed`, `settings refused` or `no association after 8000 ms`.

What to look for in `sysctl hw.cywfm`: `tx_packets` and `rx_packets` rise during the ping; `rx_drop.port` stays 0 (a rise means the port did not open for WEP); `ctl_fw_errors` and the other `tx_drop` and `rx_drop` counters stay where they were before the join. A wrong key should still associate with open system authentication (no key check there) but give no DHCP lease; with shared key authentication a wrong key should end in `join failed: authentication status ...`.

## 9. WPA3-SAE and 802.11w

Reconnaissance without a board: the two firmware files on disk, the FreeBSD `releng/15.0`, `releng/15.1` and `main` sources, OpenBSD `bwfm(4)`, Linux `brcmfmac` and `b1nc0d3x/bwfm-driver`. The Zero 2 W chip then answered the firmware questions ("What the Zero 2 W chip answers"); the rest did not run on a chip.

### Decision

**WPA3-SAE is not possible with FreeBSD 15.0 or 15.1 as shipped, whatever the module does.** The base system's `wpa_supplicant` is built without SAE, and its `driver_bsd.c` back end has no way to run SAE through a driver. Re-read for 15.2, `stable/15`, `main` and the port: from `wpa_supplicant` 2.12 on, SAE is compiled in, but `driver_bsd.c` still has no SAE path, so the result is the same ("FreeBSD after 15.1" below). The module cannot supply either. The chosen route for later is SAE in `wpa_supplicant` with the authentication frames passed through the module (external authentication): it is the only route the Pi 4 firmware names. It needs a changed `wpa_supplicant` first. The Zero 2 W chip offers neither route (its answers, below).

**802.11w (management frame protection), which WPA3 requires, is possible in the module alone.** The firmware signs and checks protected management frames itself; net80211 never has to know the integrity group key (IGTK). The module takes that key from `wpa_supplicant` before net80211 refuses it and puts it into the chip. No kernel patch. This part is implemented behind `hw.cywfm.mfp` (default 0, off). It compiles for 15.1 with 0 warnings; part 1 of the board procedure ran on the Zero 2 W, the Pi 4 and the Pi 5 (see "802.11w part 1 and power save" at the end of this section).

### What the firmware files show

`strings` over the two files of `tools/firmware.list` (sums checked by `tools/fetch-firmware.sh`):

| | Pi 4, `brcmfmac43455-sdio`, 7.45.286 | Zero 2 W, `brcmfmac43436s-sdio`, 7.45.96.s1 |
| --- | --- | --- |
| build tag | `43455c0-roml/43455_sdio-pno-aoe-pktfilter-pktctx-wfds-mfp-dfsradar-wowlpf-noclminc-clm_min-obss-obssdump-swdiv-gtkoe-roamprof-txbf-ve-extsae-dpp-sr-okc-bpd` | `43430a1-roml/sdio-g-pool-p2p-pno-pktfilter-keepalive-aoe-mchan-proptxstatus-wepso-ob-bcol-tka-wpf-monitor-idsup-idauth-apsta-mfp-noplmt-ndoe-rssiindur-clm_ss_siso-bcol-gtr-ak_disassoc-bdprb-sdiorxenhance-extsae-mxp` |
| capability words (the run of space-terminated words that the `cap` answer is built from) | `ap sta wme 802.11d 802.11h rm cqa cac dualband ampdu ampdu_tx ampdu_rx amsdurx amsdutx radio_pwrsave btamp p2p proptxstatus mchan p2po anqpo vht-prop-rates dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp sae_ext fbt` | `ap sta wme 802.11d 802.11h rm cac ampdu ampdu_tx ampdu_rx amsdurx amsdutx radio_pwrsave p2p proptxstatus mchan p2po anqpo dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp ndoe extsae` |
| names around SAE and 802.11w | `extauth_enable`, `extsae_transition_mode`, `mgmt_frame`, `sae_external_auth_timeout`, `extsae_pwe`, `mfp_doiovar_patch`, `bip`, messages "MFP Capable", "MFP Required", "invalid sta MFP setting cap: 0x%02x,wpa_auth: 0x%02x", "unsupported BIP type" | `bip`, `rsnxe` |
| `sae_password`, `sae ` as a word, `wpa3`, `auth_status`, `event_msgs_ext` | absent | absent |

What this proves and what it does not:

- **No firmware SAE on either chip.** Neither list has the word `sae`, which Linux `brcmfmac` takes as SAE inside the firmware (`feature.c`, `{ BRCMF_FEAT_SAE, "sae " }`). SAE inside the firmware also needs the firmware's own supplicant (`brcmfmac` sets `sup_wpa` 1 for it), and 7.45.286 refuses `sup_wpa` (run D2, [hardware.md](hardware.md)). The Zero 2 W build tag has `idsup`, so its `sup_wpa` may answer; that was not tried.
- **External SAE on the Pi 4 firmware:** the word `sae_ext` is the one `brcmfmac` maps to `BRCMF_FEAT_SAE_EXT` ("SAE authentication handled by user-space supplicant"), and the names of the transmit variable (`mgmt_frame`) and of the external authentication settings are in the file.
- **The Zero 2 W firmware says `extsae`, not `sae_ext`.** `brcmfmac` looks for `sae_ext` and would not see it (its substring search would instead find `sae ` inside `extsae `, by accident). Whether `extsae` means the same interface is **unknown**.
- **802.11w:** both lists have `mfp`. `brcmfmac` and OpenBSD set the variable `mfp`; both firmware files have the `bip` name.
- **Absence proves nothing.** Both firmware images are RAM patches over code in the chip's ROM (`-roml`): names the module uses every day (`join`, `escan`, `wsec_key`, `assoc_info`, `wpaie`, `cap`) are not in either file. So `sae_password`, `auth_status` or `mgmt_frame` on the Zero 2 W may still exist. Only the chip's answer settles it: `hw.cywfm.fw_get=cap` and a `fw_get` of each name (board procedure below). The words of the table are the ones the RAM image can add; the ROM may add more. For the Zero 2 W the chip has answered (next section); the Pi 4 column is still read from the file only.

### What the Zero 2 W chip answers

Firmware 7.45.96.s1, module loaded, no `wlan0`, FreeBSD 15.1. `hw.cywfm.fw_get=cap`: 448 bytes, the whole text in the kernel log, the same in 5 loads:

```
ap sta wme 802.11d 802.11h rm cac ampdu ampdu_tx ampdu_rx amsdurx radio_pwrsave p2p proptxstatus mchan p2po anqpo dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp ndoe extsae
```

That is the list read from the file above less one word, `amsdutx`: the ROM adds no word. Each name with `fw_get`:

| Name | Answer |
| --- | --- |
| `mfp` | 1, before any join and with `hw.cywfm.mfp=0` (the module sent none) |
| `wpa_auth` | 0 |
| `wsec` | `0x200` |
| `sup_wpa` | 0 (the variable answers on this chip; setting it was not tried) |
| `sae_password`, `mgmt_frame`, `auth_status`, `extsae_pwe`, `extauth_enable`, `extsae_transition_mode`, `bip`, `rsnxe` | firmware error -23 (unsupported), errno 45 |
| `event_msgs_ext` | firmware error -37, errno 5 |

What it settles:

- **`mfp`:** the chip lists `mfp` and the `mfp` variable answers, so the module's `mfp` setting has a variable to go to. Whether a join with it and an IGTK at index 4 or 5 works is not settled: the access point at hand offers no 802.11w.
- **`sae`:** absent. This chip has no SAE inside the firmware.
- **`sae_ext` / `extsae`:** `sae_ext` is absent, `extsae` is there, but every variable of external SAE the module would need (`mgmt_frame`, `auth_status`, `extsae_pwe`, `extauth_enable`) is unsupported, and `event_msgs_ext` is refused. So whatever `extsae` stands for on this build, the external SAE interface of `brcmfmac` is not reachable through it. On the Zero 2 W, SAE is not possible through either route, whatever FreeBSD's `wpa_supplicant` learns. The Pi 4 (`sae_ext` in the file) is not read yet.

### What the Pi 4 chip answers

Read on the Pi 4 Model B, FreeBSD 15.1, firmware 7.45.286, through `hw.cywfm.fw_get` of the running boot module, associated to a WPA2 network. No load, no join.

| Variable | Answer |
| --- | --- |
| `extauth_enable` | supported, reads 0 |
| `extsae_transition_mode` | supported, reads 1 |
| `mfp` | supported, reads 0 |
| `wpa_auth`, `wsec` | `0x80`, `0x6` (the running WPA2 join) |
| `sae_password`, `sae`, `wpa3`, `sup_wpa` | unsupported (errno 45) |
| `mgmt_frame`, `auth_status`, `extsae_pwe`, `bip`, `rsnxe` | unsupported on a read (errno 45) |
| `event_msgs_ext` | errno 5 |
| `cap` | errno 55 in the first read: the answer does not fit the 128 bytes that module version reads. Read with a later module: `ap sta wme 802.11d 802.11h rm cac ampdu ampdu_tx ampdu_rx amsdurx radio_pwrsave p2p proptxstatus mchan p2po anqpo dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp ndoe extsae` (the file's word list without `amsdutx`). |

- **SAE in the firmware:** not offered. `sae_password` is unknown to this chip too.
- **External SAE:** the firmware has the switch (`extauth_enable`), which the Zero 2 W firmware does not. This is the first answer from a chip that the route exists on the Pi 4.
- **Not settled:** `mgmt_frame` and `auth_status` are refused on a read. They are written, never read, in `brcmfmac`, so the refusal may only mean "no read". A write was not tried in this read (writes: the two sections below).
- **Pi 5:** not read. The board uses the same firmware file as the Pi 4, so the same answers are expected; the board was off the network.

#### Second read, and writes

Module of this branch built on the Pi 4 (15.1, 0 warnings), loaded in place of the boot module, no interface, no join. Two passes; each ended in a reboot onto the boot module.

- **`cap` from the chip:** `ap sta wme 802.11d 802.11h rm cqa cac dualband ampdu ampdu_tx ampdu_rx amsdurx radio_pwrsave btamp p2p proptxstatus mchan p2po anqpo vht-prop-rates dfrts txpwrcache stbc-tx stbc-rx-1ss epno pfnx wnm bsstrans mfp sae_ext fbt`. `mfp` and `sae_ext` are there, `sae` is not.
- **`extauth_enable`:** reads 1 after a load, takes a write of 0 and of 1 and reads back each.
- **`mfp`:** reads 1 after a load.
- **`mgmt_frame`:** a write of 4 zero bytes halted the firmware in one run (`mailbox 0x40012`, "the firmware reports a halt (trap)"); every command after it timed out until the unload. The value reaches the firmware after the name and a NUL, at the length given (read in source, `cywfmBcdcVar()` in `driver/cywfm_bcdc.c`). That halt was not reproduced in any later 4-byte write, in any interface state. Which writes halt the firmware is measured [below](#which-writes-of-mgmt_frame-halt-the-firmware-measured-02211-t88). An unknown name written the same way gives "unsupported" and no halt, so the name is handled by this firmware.
- **`extsae_pwe`, `sae_password`:** unsupported on a write too.
- **`auth_status`:** not settled in this run. The probe write did not reach the chip: the sysctl cut its own text at byte 31 to bound the name, which here fell inside the hex value, and the odd remainder was refused (errno 22). Fixed in the module of the next section.

#### Writes with the Linux structures

The module built on the Pi 4 (15.1, 0 warnings), four detached passes, each a fresh load and a reboot onto the boot module afterwards. No join.

The layouts come from Linux `drivers/net/wireless/broadcom/brcm80211/brcmfmac/cyw/fwil_types.h` (`struct brcmf_auth_req_status_le`, `struct brcmf_mf_params_le`) and `cyw/core.c` (`brcmf_cyw_mgmt_tx()`, `brcmf_cyw_external_auth()`), `torvalds/linux` master. Neither structure is packed, so the offsets below assume natural alignment, as the compiler gives them there:

- `auth_status`, 60 bytes: flags (16 bits; 1 start, 2 abort, 3 fail, 4 success), peer address (6), SSID length (32 bits, at offset 8), SSID (32), PMKID (16). Linux writes it once, with "success" or "fail", when `wpa_supplicant` reports the end of SAE.
- `mgmt_frame`, 32 bytes and the body: version (32 bits; Linux leaves 0), dwell time in ms (32 bits; Linux 4000), body length (16 bits), frame control (16 bits), channel (16 bits), destination (6), BSSID (6), 2 bytes of padding, packet id (32 bits, at offset 28), then the frame body without its 24-byte header. Linux sends authentication frames only this way, on the primary interface, so the name goes without a `bsscfg:` prefix.

| Pass | Radio | Written | Answer |
| --- | --- | --- | --- |
| A | down (no `wlan0`) | `nosuchvar`, 4 and 60 zero bytes (control) | firmware error -23 (unsupported), errno 45, both |
| A | down | a name of 33 bytes (control of the fix) | refused by the module, errno 22, nothing sent |
| A | down | `auth_status`, 60 zero bytes | **accepted**, status 0; `extauth_enable` reads 1 after it |
| A | down | `auth_status`, 4 zero bytes | firmware error -24 (bad length), errno 22; no halt |
| B | down | `mgmt_frame`, 32 bytes: dwell 100 ms, body length 0, frame control `0x00b0` (authentication), channel 1, destination and BSSID all zero, packet id 1 | **halt** (`mailbox 0x40012`, trap); later commands time out |
| C | up (`wlan0` up, `roaming manual`, made-up SSID, no carrier) | as B | **halt** |
| D | up, as C | as B with a 6-byte body (algorithm 3 = SAE, sequence 1, status 0), body length 6 | **halt** |

What it settles:

- **`auth_status` is supported for writing**, and the firmware checks its length: 60 bytes pass, 4 bytes get "bad length". The size of the Linux structure is right for 7.45.286. Whether all-zero flags did anything inside the firmware is not known; no event came back.
- **`mgmt_frame` halted the firmware in passes B, C and D**: with no `wlan0`, and with `wlan0` up and no carrier, with no body or a minimal one. No status code comes back, so the firmware gives no hint whether the format is wrong or the state is. A later run narrowed it down (next section): the halt needs a value of about 12 bytes or more and an interface that was never created or is not associated. A write of this variable is still no probe, because with `recover` 0 every halt costs a reload.
- **What could have gone on air:** in B, C and D at most one authentication frame (24-byte header, no body in B and C, 6 bytes in D) to the all-zero address on channel 1. No station has that address. Whether the firmware transmitted before it halted is not known.
- **Still open:** whether `mgmt_frame` works after the firmware itself asks for external authentication (event 187 during a join to a SAE network with `extauth_enable` 1), which is when Linux uses it, or needs a version other than 0 on this build. That needs a WPA3 network and a join path that does not exist on FreeBSD yet (section above).

#### Which writes of `mgmt_frame` halt the firmware (measured, `0.22.11-t88`)

Pi 4, 15.1, `mmcbr`. Each try is a fresh load, a state, the write and 6 s of waiting; 3 tries per cell. "Header" is the 32-byte structure above with the values of pass B, cut to the length. Halts per tries:

| Value bytes | no `wlan0` since the load, zeros | same, header | `wlan0` created and down, zeros / header | `wlan0` up, zeros / header |
| --- | --- | --- | --- | --- |
| 4, 8 | 0 of 6 | 0 of 6 | 0 of 6 / 0 of 6 | 0 of 6 / 0 of 6 |
| 9 | 0 of 3 | not run | not run | not run |
| 10, 11 | 2 of 6 | not run | not run | not run |
| 12 | 6 of 6 | 2 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |
| 16, 24 | 6 of 6 | not run | 0 of 6 / 0 of 6 | 1 of 6 / 0 of 6 |
| 32 | 3 of 3 | 3 of 3 | 0 of 3 / 0 of 3 | 0 of 3 / 0 of 3 |

- With no `wlan0` created since the load, zeros of 12 bytes and more halt the firmware (15 of 15) and values up to 9 bytes get firmware error -27 (no memory), errno 12, with no halt. The edge lies at 10 to 11 bytes (1 of 3 each).
- After `ifconfig wlan0 create wlandev cywfm0 country GB` the same writes halted it once in 72 tries. That try had `wlan0` up while a join was being retried and never succeeded, which matches passes C and D above (up, no carrier). No try on an associated interface halted.
- Zeros and the header behave alike, so the contents of the frame do not decide.
- The halt reads `trap: mailbox 0x40012, type 0x4 epc 0x1c115a pc 0x1c115a; down`. The way back is `kldunload cywfm; kldload cywfm`, or `recover` 1, which restarted the chip in 3 of 3 halts.
- Not known: what the firmware reads from the 12th byte on when no interface exists. The per-length rows are in [boards.md](boards.md#pi-4-unload-against-reads-mgmt_frame-monitor-and-the-stall-count-02211-t88).

### The two routes

| | SAE in the firmware | SAE in `wpa_supplicant`, frames through the driver |
| --- | --- | --- |
| firmware | `sae` capability, the firmware supplicant (`sup_wpa` 1), `sae_password` (16-bit length, 128 bytes), `wpa_auth` `0x40000`, `mfp` 2 | `sae_ext` capability; events 187 (request to authenticate), 188 (an authentication frame from the access point), 189 and 190 (transmit status), enabled through `event_msgs_ext` because the 144-bit `event_msgs` mask the module sets ends at event 143; frames sent with `mgmt_frame`; the result with `auth_status` (flags, peer, SSID, PMKID); `extsae_pwe` for hash-to-element; `wpa_auth` `0x40000`, `mfp` 2 (Linux `cyw/core.c`, `cyw/fwil_types.h`) |
| this firmware | not offered (above) | Pi 4: `extauth_enable` answers on the chip and `auth_status` takes a 60-byte write; `mgmt_frame` halts the firmware outside an external authentication. Zero 2 W: not offered (`mgmt_frame`, `auth_status`, `extsae_pwe`, `extauth_enable` unsupported, `event_msgs_ext` refused) |
| driver | pass the password, set the variables, report the result | the four events, a transmit path for authentication frames, the status back to the firmware; 802.11w as below |
| `wpa_supplicant` | built with SAE; the driver must declare SAE offload (`WPA_DRIVER_FLAGS2_SAE_OFFLOAD_STA`) and receive the password with the association | built with SAE; the driver must declare SAE (`WPA_DRIVER_FLAGS_SAE`), deliver `EVENT_EXTERNAL_AUTH` and received frames, transmit frames and take the external authentication status |
| FreeBSD 15.0 and 15.1 | neither: `usr.sbin/wpa/Makefile.inc` defines `CONFIG_IEEE80211W` but not `CONFIG_SAE`; only `libwpacommon` gets `-DCONFIG_SAE` (`usr.sbin/wpa/src/common/Makefile`); `sme.c` and `sae.c` are not built into `wpa_supplicant`; `config.c` parses `key_mgmt=SAE` only under `CONFIG_SAE`, so a configuration with it is rejected. `driver_bsd.c` (15.0, 15.1 and `main`) has no SAE or external authentication code at all, offers the key management `WPA`, `WPA-PSK`, `WPA2`, `WPA2-PSK` only, and `wpa_supplicant.c` removes SAE from the choice when the driver declares neither flag | |
| net80211 | nothing new | no request, event or routing message for external authentication or for management frame transmit in `ieee80211_ioctl.h` (15.0, 15.1). `b1nc0d3x` adds `RTM_IEEE80211_EXTAUTH`, `RTM_IEEE80211_MGMT_RX`, `IEEE80211_IOC_MGMT_TX` and `IEEE80211_IOC_EXTAUTH_STATUS` in its own layer; a module could answer such requests from a wrapper of the interface's ioctl handler, but the numbers would have to be agreed with FreeBSD and `driver_bsd.c` taught to use them |

**Chosen for later: SAE in `wpa_supplicant` (external authentication).** Reasons: it is the only route the Pi 4 firmware names (the Zero 2 W offers none), the 4-way handshake stays in `wpa_supplicant` as it is, and the password never enters the module. It waits for a `wpa_supplicant` with SAE and external authentication over a net80211 interface. That is a FreeBSD userland change, not a module change.

### FreeBSD after 15.1

Read from `freebsd/freebsd-src` (`releng/15.1` at 15.1-RELEASE-p7, `releng/15.2` at 15.2-RC1, `stable/15`, `main` at 16.0-CURRENT), `freebsd/freebsd-ports` `security/wpa_supplicant`, and upstream `hostap` (`w1.fi/cgit/hostap`). Reading only, nothing built or run.

| Where | `CONFIG_SAE` in `wpa_supplicant` | `sme.c` built (`CONFIG_SME`) | `driver_bsd.c` |
| --- | --- | --- | --- |
| `releng/15.1` (2.11) | no: `usr.sbin/wpa/Makefile.inc` has no `-DCONFIG_SAE`; `usr.sbin/wpa/src/common/Makefile` defines it for `libwpacommon` only and does not build `sae.c` | no | no SAE |
| `main`, since `71e72c9e91c4` ("wpa: Update to 2.12", 2026-08-11) | yes: `Makefile.inc` adds `-DCONFIG_SAE` (with `CONFIG_LIBWPA`, `NEED_AP_MLME`); `src/common/Makefile` builds `sae.c` and `dragonfly.c` | no: `usr.sbin/wpa/wpa_supplicant/Makefile` lists no `sme.c` and nothing defines `CONFIG_SME` | no SAE; the last change is `26e7dea8e0eb` (2026-11-26, scan levels in dBm) |
| `stable/15`, merged as `3e4c62b92093` (2026-10-13); `releng/15.2` the same | yes, same lines | no | no SAE |
| port `security/wpa_supplicant` 2.12, since `28460afd5dd5` (2026-08-10) | yes: the Makefile writes `CONFIG_SAE=y` with the comment "SAE and ENC_ASSOC are always required" | no: upstream `src/drivers/drivers.mak` sets `NEED_SME` for `CONFIG_DRIVER_NL80211` only, not for `CONFIG_DRIVER_BSD` | the port's `files/patch-src_drivers_driver__bsd.c` changes interface flags and logging, no SAE |
| upstream `hostap` `src/drivers/driver_bsd.c` | none | none | no SAE; last change `581e44303389` (2026-07-28, init callback prototype) |

In every `driver_bsd.c` above, `wpa_driver_bsd_get_capa()` offers the key management `WPA`, `WPA-PSK`, `WPA2`, `WPA2-PSK`, sets no `WPA_DRIVER_FLAGS_SAE` and no `WPA_DRIVER_FLAGS2_SAE_OFFLOAD_STA`, and the ops table has no `send_mlme` and no `send_external_auth_status`. The routing socket handler knows `RTM_IEEE80211_ASSOC`, `REASSOC`, `DISASSOC`, `SCAN`, `LEAVE`, `JOIN`, `REJOIN`, `REPLAY`, `MICHAEL`, nothing for authentication frames. `sys/net80211/ieee80211_ioctl.h` of `main` has no request or message for external authentication or management frame transmit either; its last change is `99fda13f1c4a` (2026-08-19, key ioctls).

What it changes, read from the 2.12 sources in `contrib/wpa` and not run:

- **Verified in the source:** from 15.2 (and in the port) `config.c` parses `key_mgmt=SAE` (that branch is under `CONFIG_SAE`, section 9 table), so the configuration of board procedure step 5 is no longer refused at load. `wpa_supplicant_set_suites()` (`wpa_supplicant.c`) then removes every SAE AKM from the selection because the driver declares neither flag, and `EVENT_EXTERNAL_AUTH` in `events.c` calls `sme_external_auth_trigger()`, which without `CONFIG_SME` is the empty inline of `sme.h`.
- **Inferred:** a WPA3-only network is still not joined (no key management left); a WPA2/WPA3 mixed network joins as WPA2 as before. The reason for the build change looks like 2.12 needing SAE to build (the port's comment), not SAE support for BSD drivers.

So nothing after 15.1 unblocks SAE on these boards. What would, follows.

### What userland lacks for external SAE

Written as material for a FreeBSD report (problem report or a mail to the wireless list); the owner sends it. It describes the interface of `hostap` 2.12 as in `contrib/wpa`, and the facts about these chips from the reads above. Nothing in it was built.

**The case.** A FullMAC chip runs scanning, association and the data path in firmware and leaves the 4-way handshake to `wpa_supplicant` (as `cywfm` does for WPA2). For SAE (IEEE 802.11-2020 12.4, built on the Dragonfly exchange of RFC 7664) the firmware also leaves the authentication frames to the host: it stops a join at the authentication step, asks the host to run SAE, sends and receives the Authentication frames (algorithm number 3) the host gives it, and takes the result back before it associates. `hostap` calls this external authentication; Linux carries it over nl80211 (`NL80211_CMD_EXTERNAL_AUTH`, frame transmit and receive). FreeBSD has no equivalent between `wpa_supplicant` and net80211.

**1. Build (`usr.sbin/wpa`, and the port).** `CONFIG_SAE` is there since 2.12. Missing: `sme.c` in `usr.sbin/wpa/wpa_supplicant/Makefile` and `-DCONFIG_SME`. `sme_external_auth_trigger()`, `sme_external_auth_mgmt_rx()` and `sme_send_external_auth_status()` live there; without it they are empty stubs. Inferred from reading `wpa_supplicant.c`: `CONFIG_SME` does not change the path of a driver that does not set `WPA_DRIVER_FLAGS_SME`, which `driver_bsd.c` does not, so the existing WPA2 path should stay as it is. In the port the same through `NEED_SME` for the BSD driver.

**2. `driver_bsd.c`, capabilities.** In `wpa_driver_bsd_get_capa()`, when the interface says it can (item 4): `WPA_DRIVER_FLAGS_SAE`, `WPA_DRIVER_CAPA_KEY_MGMT_SAE` (and `_SAE_EXT_KEY` if the chip offers it), not `WPA_DRIVER_FLAGS_SME`: association stays in the driver. These flags are what `wpa_supplicant_set_suites()` checks before it keeps SAE.

**3. `driver_bsd.c`, operations and events.**

| `hostap` interface (`src/drivers/driver.h`) | Direction | What it carries | Needed from net80211 |
| --- | --- | --- | --- |
| `associate()` with `key_mgmt_suite` SAE | down | as for WPA2, the RSN element with AKM 8 (or 24), MFPR set; `wpa_driver_bsd_associate()` would have to pass it unchanged | nothing new: `IEEE80211_IOC_APPIE` and `IEEE80211_MLME_ASSOC` as for WPA2 |
| `EVENT_EXTERNAL_AUTH` (`struct external_auth`) | up | action start or abort, BSSID, SSID, AKM suite; optional PMKID, ciphers, RSNXE | a routing message (new `RTM_IEEE80211_*` type) with at least action, BSSID, SSID, AKM |
| `EVENT_RX_MGMT` with an Authentication frame | up | the whole frame (24-byte header and body); `events.c` hands it to `sme_external_auth_mgmt_rx()` when the driver sets `WPA_DRIVER_FLAGS_SAE` and not `WPA_DRIVER_FLAGS_SME` | a routing message carrying a received management frame, or another channel for it |
| `send_mlme()` | down | an Authentication frame built by `sme.c` (commit and confirm) | a request that hands a management frame to the driver in station mode (a new `IEEE80211_IOC_*`) |
| `send_external_auth_status()` (`struct external_auth`) | down | status code, BSSID, SSID, PMKID of the new PMKSA | a request with these fields (a new `IEEE80211_IOC_*`) |
| `EVENT_TX_STATUS` for the sent frame | up | whether the frame was acknowledged | optional; not read in `sme.c` for this path (not checked further) |

After the status, the association and the 4-way handshake run as for WPA2-PSK, with the PMK that SAE produced (`wpa_supplicant` keeps it as a PMKSA entry). IEEE 802.11w is mandatory with SAE in WPA3, so the IGTK path of the next section is part of it.

**4. net80211 / ioctl plumbing.** The new numbers belong in `sys/net80211/ieee80211_ioctl.h`, so that `driver_bsd.c` can use them with any driver. In the kernel net80211 would only pass them: two requests down to a driver method (or to the driver's own ioctl handler) and two messages up, which the driver posts (as `ieee80211_notify_*` does for the existing messages). A capability bit that a driver sets when it offers external authentication (an `IEEE80211_C_*` or `IEEE80211_FEXT_*` flag, visible through `IEEE80211_IOC_DEVCAPS` (98); `IEEE80211_IOC_DRIVER_CAPS` (36) is gone, `ieee80211_ioctl.h` on `main` line 657 says "36 was IEEE80211_IOC_DRIVER_CAPS", and `driver_bsd.c` reads the capabilities with `IEEE80211_IOC_DEVCAPS`, `wpa_driver_bsd_get_capa()` 1572-1640 on `main`) lets `driver_bsd.c` decide item 2. A SoftMAC driver would not use any of it: there net80211 builds the Authentication frames, and SAE in net80211 itself is a separate and larger change. Prior art for the names and layout: `b1nc0d3x/bwfm-driver` defines `RTM_IEEE80211_EXTAUTH`, `RTM_IEEE80211_MGMT_RX`, `IEEE80211_IOC_MGMT_TX` and `IEEE80211_IOC_EXTAUTH_STATUS` in its own layer (section 9 table above); they are not in FreeBSD.

**5. What the module would then do (Pi 4 and Pi 5 only; the Zero 2 W firmware has no route).** From the chip reads above and the Linux `brcmfmac/cyw` code; nothing of this is implemented:

- set the capability bit of item 4 when `cap` lists `sae_ext`;
- before a join with AKM 8: `extauth_enable` 1, `wpa_auth` `0x40000`, `mfp` 2 (the refusal "WPA3-SAE is not supported" in `cywfmWlRsnSecurity()` goes); `extsae_pwe` for hash-to-element is unsupported on 7.45.286, so hunting-and-pecking only, unless a later firmware answers it;
- enable events 187 to 190 through `event_msgs_ext` (the 144-bit `event_msgs` ends at 143; on the Pi 4 a read of `event_msgs_ext` gives errno 5, a write was not tried);
- event 187: post the external authentication message (BSSID, SSID, AKM); event 188: post the received Authentication frame; events 189 and 190: the transmit status, if item 3 carries it;
- the transmit request: write `mgmt_frame` (32-byte header and the body, layout above), only inside an external authentication the firmware started, since a write outside one halts the firmware when the interface is absent or not associated;
- the status request: write `auth_status` (60 bytes, flags 4 success or 3 fail, peer, SSID, PMKID); the 60-byte length is accepted by 7.45.286;
- `extsae_transition_mode` (reads 1) for WPA2/WPA3 mixed networks: what it changes is not known.

**What to ask FreeBSD, in short:** whether an external authentication interface between net80211 and `driver_bsd.c` (items 2 to 4) and `sme.c` in the base build (item 1) would be taken; and which form the routing messages and requests should have. The decision and the work in FreeBSD are theirs; the module would follow whatever numbers are agreed.

### 802.11w without a kernel patch

What stock net80211 (15.0 and 15.1) lacks:

- Key slots 4 and 5. `ieee80211_ioctl_setkey()` and `ieee80211_ioctl_delkey()` refuse a group key index of `IEEE80211_WEP_NKID` (4) or more with `EINVAL`. `wpa_supplicant` installs the IGTK at index 4 or 5 (`driver_bsd.c`, `bsd_set_key()`: `IEEE80211_CIPHER_BIP_CMAC_128`, the index as given, broadcast address, the IPN in `ik_keyrsc`). The result is "Failed to configure IGTK" and a failed handshake for any network that negotiates 802.11w.
- A BIP cipher. The cipher numbers exist (`IEEE80211_CIPHER_BIP_CMAC_128` = 8), `ieee80211_crypto.c` names a module `wlan_bip_cmac` for it, but `sys/modules/Makefile` of 15.0 and 15.1 builds no such module.
- What `main` has on this (read in `freebsd/freebsd-src`): `a2d087b67e14` (Adrian Chadd, 2026-06-30, D57799) makes the CCMP/GCMP AAD of protected management frames follow 802.11-2020, so the software CCMP path can decrypt MFP frames; with the other, not yet merged diffs of that review it is part of negotiating MFP for `ath(4)`. `99fda13f1c4a` (section 10) is the key ioctl API, not MFP. Neither admits key index 4 or 5: `ieee80211_ioctl.c` on `main` still returns `EINVAL` for `kid >= IEEE80211_WEP_NKID` (line 96 and others), and `sys/modules/Makefile` builds no `wlan_bip_cmac`. D48172, named in the backlog for this work, is "net80211: add macros for testing if a channel is defined", not MFP.

What a FullMAC chip allows: the firmware does BIP itself. `brcmfmac` installs the IGTK as an ordinary `wsec_key` entry at index 4 or 5 with algorithm AES-CCM (`cfg80211.c`, `brcmf_cfg80211_add_key()`, case `WLAN_CIPHER_SUITE_AES_CMAC`); `b1nc0d3x` does the same. So the key never has to be in net80211.

What the module sets, with `hw.cywfm.mfp=1`:

- `IEEE80211_CRYPTO_BIP_CMAC_128` among the hardware ciphers. `driver_bsd.c` then reports BIP to `wpa_supplicant` (`WPA_DRIVER_CAPA_ENC_BIP`), which needs it before it applies the global `pmf=1` (`wpas_get_ssid_pmf()`). `ieee80211w=1` or `2` in a network block asks for 802.11w without that check, which is why such a network fails at the IGTK.
- A wrapper of `wlanN`'s ioctl handler that takes `IEEE80211_IOC_WPAKEY` and `IEEE80211_IOC_DELKEY` for index 4 and 5 (cipher BIP-CMAC-128, 16 bytes), checks the same privilege net80211 checks (`PRIV_NET80211_VAP_MANAGE`), and queues a `wsec_key` entry with index 4 or 5, algorithm AES-CCM, the primary flag and no address, as `brcmfmac` does. Everything else goes on to `ieee80211_ioctl()` unchanged.
- Per join: `mfp` 0, 1 or 2 from the RSN capabilities of the element `wpa_supplicant` gave (MFPR: 2, MFPC: 1, neither: 0), as `brcmfmac` reads them (`brcmf_set_key_mgmt()`); sent after `wpa_auth` and `wsec`, the order of OpenBSD `bwfm(4)`. With `hw.cywfm.mfp=0` the module sends no `mfp`, as before.
- `wpa_auth` `0x8000` (WPA2-PSK-SHA256, `bwfmreg.h`) when that element names AKM 6, which `wpa_supplicant` picks with 802.11w and `key_mgmt=WPA-PSK-SHA256`; `0x80` for AKM 2 as before.

OpenBSD `bwfm(4)` sends `mfp` 0 on every join and has no SAE and no IGTK path (`bwfm.c`, `bwfm_connect()`). OpenBSD's net80211 has no SAE.

### Changes (802.11w part; compiled on the Zero 2 W, `mfp=1` not run)

- `driver/cywfm_wlkey.c`: `cywfmWlRsnSecurity()` reads the RSN element: AKM, MFPC, MFPR, with the truncation rules of 802.11-2020 9.4.2.24 (a missing field takes its default); returns `wpa_auth` and `mfp`; an SAE AKM (8, 9, 24, 25) is refused. `cywfmWlKey()` takes index 4 and 5. Host tests in `tests/test_wlkey.c`.
- `driver/cywfm_assoc.c`: a join with an SAE element stops with "WPA3-SAE is not supported" instead of sending a WPA2 setting the firmware would refuse. With `hw.cywfm.mfp=1` the join takes `wpa_auth` from the element and sends `mfp`; with 0 it sends what it sent before.
- `driver/cywfm_keys.c`: `hw.cywfm.mfp`, BIP among the hardware ciphers, the ioctl wrapper and the IGTK queue entry.
- `driver/cywfm_ctl.c`: `hw.cywfm.fw_get` reads up to 448 bytes and logs a text longer than the sysctl shows whole, so the `cap` answer (about 300 bytes) can be read from `dmesg`.

Not implemented, because nothing on FreeBSD 15 could use it: the external SAE events, `mgmt_frame`, `auth_status`, `event_msgs_ext`, `extsae_pwe`.

### Kernel patch

None for 802.11w. None in the kernel for SAE either, if a module may define its own requests; but SAE needs a changed `wpa_supplicant` (built with `CONFIG_SAE`, which 15.2 and the port now are, with `sme.c`, which they are not, and a `driver_bsd.c` with external authentication over net80211), which this module cannot supply. A stable interface for that would be a net80211 header change in FreeBSD.

### Open questions

1. Pi 4: whether `mgmt_frame` is accepted during an external authentication the firmware started (event 187), or needs another version number. Outside one, a write of 12 bytes or more halts the firmware when no `wlan0` was created or the interface is not associated. `cap`, `extauth_enable` and `auth_status` are answered above.
2. Zero 2 W: what `extsae` means. The other names of this question are answered: none of them works there.
3. Whether `wsec_key` index 4 or 5 with AES-CCM installs the IGTK on 7.45.286 and 7.45.96.s1 as on the chips `brcmfmac` runs, and whether the receive IPN must be set (`brcmfmac` sets it from the key sequence; the module leaves it 0).
4. Whether `mfp` must come before `wpa_auth` or with the radio down on these builds.
5. Whether 7.45.286 accepts `wpa_auth` `0x8000`.
6. Whether a WPA2/WPA3 mixed network that requires 802.11w for WPA2 stations (some do) joins with `hw.cywfm.mfp=1`.
7. For SAE: whether FreeBSD wants an external authentication interface in net80211 and `driver_bsd.c` at all; nothing in 15.1, 15.2-RC1, `stable/15`, `main` or upstream `hostap` points to one. The questions for that report are in "What userland lacks for external SAE".

### What `mfp` reads in the join

With `ieee80211w=1` the join line reads `mfp 1` against an access point that offers nothing, because the supplicant's own RSN element carries MFPC and the module sends `mfp` from that element. An access point with RSN capabilities `0x000c` (MFPC 0, MFPR 0) shows no more than that a plain WPA2 join does not break with `hw.cywfm.mfp=1`.

### Board procedure

1. Read-only, module loaded, no `wlan0` needed: `sysctl hw.cywfm.fw_get=cap`, then `dmesg | grep 'fw_get cap whole text'` (the whole word list; look for `mfp`, `sae`, `sae_ext`, `extsae`, `idsup`). Then each of `mfp`, `wpa_auth`, `sae_password`, `mgmt_frame`, `auth_status`, `extsae_pwe`, `event_msgs_ext`: `sysctl hw.cywfm.fw_get=<name>; sysctl hw.cywfm.fw_get`. Errno 45 means the firmware does not know the name. Write down the answer per board; this answers open questions 1 and 2.
2. Regression with `hw.cywfm.mfp=0` (the default): the usual WPA2-PSK run (`tools/self-test.sh`). The join lines in `dmesg` must read as before and no `mfp` line may appear.
3. `kenv hw.cywfm.mfp=1` before `kldload`. Access point set to WPA2-PSK with 802.11w "optional" (MFPC). `wpa_supplicant.conf`:

   ```
   network={
   	ssid="test-network"
   	psk="made-up-passphrase"
   	key_mgmt=WPA-PSK WPA-PSK-SHA256
   	ieee80211w=1
   }
   ```

   Expect in `dmesg`: `cywfm: join: wpa_auth 0x80, mfp 1` (or `0x8000` if the access point offers PSK-SHA256), then `install group key 4 (AES-CCM)` or `5`; `wpa_supplicant -d` must not print "Failed to configure IGTK". `sysctl hw.cywfm.mfp` reads 1; `hw.cywfm.ctl_fw_errors` must not rise during the join.
4. Same with `ieee80211w=2` and the access point set to 802.11w "required": `mfp 2`.
5. Access point set to WPA3-SAE only, then to WPA2/WPA3 mixed (transition mode), the network as in step 3 with `key_mgmt=WPA-PSK WPA-PSK-SHA256 SAE`. The base `wpa_supplicant` of 15.0 and 15.1 refuses a configuration with the word `SAE` (it is built without SAE): remove it there. From 15.2 (`wpa_supplicant` 2.12) the word parses but SAE is dropped at selection (section "FreeBSD after 15.1"), so it may stay. The WPA3-only network then cannot be joined (expected); the mixed network must join as WPA2 (`wpa_auth 0x80` or `0x8000`), with `mfp 1` when the access point announces MFPC.
6. With a `wpa_supplicant` built with `CONFIG_SAE` (the base system's from 15.2, or the port), on the WPA3-only network: `dmesg` shows `cywfm: join: WPA3-SAE is not supported` if it ever offers SAE through `driver_bsd.c`; it should not, because the driver declares no SAE.
7. Reload the module three times and restart the access point once in the setup of step 3: the IGTK is installed again after each new handshake (`install group key 4` or `5` per join).

### 802.11w part 1 and power save

Part 1 is `hw.cywfm.mfp=1` with `ieee80211w=1` in a copy of the supplicant's configuration (the module reads the supplicant's RSN element, not the access point's offer). Measured on the Zero 2 W, the Pi 4 and the Pi 5.

- Against an access point without 802.11w no key goes into slot 4 or 5, and `ctl_fw_errors` stays 0.
- On the Pi 4 at 5 GHz, against an access point that offers protected management frames, the group key for them went into slot 4 or 5 with errno 0 on firmware 7.45.286. That is the answer to open question 3 for the install; that protected management frames then flow in both directions was not tested, and the module leaves the receive IPN 0 (also open question 3).
- Not tried: a network that requires 802.11w (`ieee80211w=2`, `mfp 2`), `wpa_auth` `0x8000` (open question 5), the mixed network of open question 6, WPA3.

#### Power save (`hw.cywfm.pm`)

The firmware's 802.11 power save, sent with each join (0 off, 1 maximum, 2 fast). The default is 0: on the Zero 2 W, the Pi 4 and the Pi 5, `pm` 1 raised the round-trip time several times over and cut the TCP rate towards the board, and `pm` 2 cost a few milliseconds (a tail of 100 ms and more on the Zero 2 W). The power drawn at each setting was not measured.

## 10. FreeBSD `main`: the 128-bit key ioctl API

Read from `freebsd/freebsd-src` (`main` at `__FreeBSD_version` 1600032, `stable/15` at 1502501, `releng/15.2`, `releng/15.1` at 1501000, `releng/15.0` at 1500068) and review D58384. Reading only; nothing compiled against `main`, nothing run.

### The commit

`99fda13f1c4a` exists and is what was reported: Adrian Chadd, 2026-08-19, "net80211: migrate the ioctl API to a 128 bit specific API + use key API", D58384 (closed by the commit while still "Needs Review"; bz requested changes). It touches `sys/net80211/ieee80211_ioctl.c` and `sys/net80211/ieee80211_ioctl.h` only, and depends on `db4d6f76407c` (same day, "net80211: add key get/set methods", D58705) and `a653fd5560cf` (2026-06-09, `IEEE80211_KEYBUF_128_SIZE`).

**Read in the source:**

| What | 15.0, 15.1 | `main` after `99fda13f1c4a` |
| --- | --- | --- |
| `struct ieee80211req_key` | `ik_keydata[IEEE80211_KEYBUF_SIZE+IEEE80211_MICBUF_SIZE]` (16 + 16) | `ik_keydata[IEEE80211_IOCTL_KEYBUF_SIZE+IEEE80211_IOCTL_MICBUF_SIZE]`, new defines 16, 8+8, TX 8, RX 8: the same 32 bytes, same layout, same `sizeof` |
| ioctl numbers (`IEEE80211_IOC_WPAKEY`, `DELKEY`, `WEPKEY`) | none | unchanged; `ieee80211_ioctl.h` gains the four defines and nothing else |
| `ieee80211_ioctl_setkey()` | `wk_keylen` capped at 16, `ik_keylen` bytes copied into `wk_key` | TKIP: `ik_keylen` below 32 is `EINVAL`, key, TX MIC and RX MIC set through `ieee80211_crypto_set_key_data()`, `_set_key_txmic_data()`, `_set_key_rxmic_data()`; other ciphers through `_set_key_data()`, whose `false` for more than 16 bytes is not checked |
| `IEEE80211_IOC_WEPKEY` get and set, `ieee80211_ioctl_getkey()` | direct `wk_key` copies | the copy and set methods, a length check before the copy |
| `struct ieee80211_key` (`ieee80211_crypto.h`) | `wk_key[16+16]`, `wk_txmic` = `wk_key`+16, `wk_rxmic` = `wk_key`+24 | the same; only the comment "TODO: deprecate direct access" |
| `iv_key_alloc`, `iv_key_set`, `iv_key_delete` (`ieee80211_var.h`) | none | unchanged |
| compat | none | `IEEE80211_KEYBUF_SIZE` and `IEEE80211_MICBUF_SIZE` stay as aliases of the `_128_` names ("temporary"); `struct ieee80211_wepkey` is deleted (`62c1865c9aae`) |
| key accessors | 15.0: none; 15.1: `ieee80211_crypto_get_key_data()`, `_get_key_len()`, `_get_key_txmic_data()`, `_get_key_rxmic_data()` (`77b1e4f32f31` on `main`, merged to `stable/15` as `5307e19a7c86` at 1500507) | also the set and copy methods of `db4d6f76407c` |

`__FreeBSD_version` was not bumped for it: `main` reads 1600020 from `f77fa28422ee` (2026-08-12) through `99fda13f1c4a`, and 1600021 from `51c30180ea48` (2026-08-27).

**Read, effect inferred:** in `main`'s `ieee80211_crypto.h`, `ieee80211_crypto_set_key_txmic_data()` and `_set_key_rxmic_data()` clear `k->wk_key` (8 bytes) instead of `k->wk_txmic` or `k->wk_rxmic` before the copy. `ieee80211_ioctl_setkey()` calls them after `_set_key_data()`, so for a TKIP key installed with `IEEE80211_IOC_WPAKEY` the first 8 bytes of the temporal key end up zero. No later commit on `main` touches the file (checked at `4227d7d43720`). For any driver that would break TKIP; the review says CCMP, TKIP and WEP were tested, which this reading does not explain. Re-read at `main` `4227d7d43720`: the claim holds as stated, the two setters have no other caller, CCMP, GCMP and WEP keys never pass through them, and no fix, PR, review comment or list reply was found. Draft report for the owner to file: [freebsd-bug-tkip-mic-setters.md](freebsd-bug-tkip-mic-setters.md).

### Not in 15.x

`stable/15` and `releng/15.2` (15.2-RC1) carry none of `99fda13f1c4a`, `db4d6f76407c`, `a653fd5560cf`, `62c1865c9aae`: the last change to `ieee80211_ioctl.c` there is `da8f27de4f73` (rssi type) and `ieee80211_crypto.h` is the same as in `releng/15.1`. The commit has no "MFC after" line and the review mentions no merge. Inferred: not in 15.2; a later merge to `stable/15` is not announced.

### What it means for the module

Grep of `driver/`:

- `driver/cywfm_keys.c`, `cywfmKeyQueue()` (`iv_key_set`, `iv_key_delete`): reads `k->wk_key`, `wk_keylen`, `wk_macaddr`, `wk_cipher->ic_cipher`; TKIP as 32 bytes from `wk_key` (key, TX MIC, RX MIC). Compiles unchanged (inferred from the headers): the fields and the layout are the same. With the clearing above, on `main` the firmware would get a TKIP key with 8 zero bytes and TKIP traffic would fail (inferred, not run); CCMP and WEP are not affected.
- `driver/cywfm_keys.c`, `cywfmKeyIgtkRequest()` (the ioctl wrapper, `hw.cywfm.mfp=1`): `sizeof(struct ieee80211req_key)`, `ik_keyix`, `ik_type`, `ik_keylen`, `ik_keydata`, `struct ieee80211req_del_key`. Unchanged on `main`; the IGTK never reaches `ieee80211_ioctl_setkey()`.
- `driver/cywfm_assoc.c` (static WEP at the join): `wk_cipher`, `wk_keylen`, `wk_key` of slots 0 to 3. Unchanged.
- No use of `IEEE80211_KEYBUF_SIZE`, `IEEE80211_MICBUF_SIZE`, `ieee80211_wepkey`, `iv_key_alloc`, `wk_txmic`, `wk_rxmic`.

Other changes on `main` since 15.1, by diff of the headers the module includes (`ieee80211_var.h` and what it pulls in, `ieee80211_input.h`, `ieee80211_regdomain.h`, `ieee80211_ioctl.h`) and the `sys/net80211` log; **not compiled**:

- `96eaa6857ffe` (also `stable/15` as `da8f27de4f73`, so 15.2): `net80211_rssi_t` for `ic_node_getrssi`, `ic_node_getsignal`, `iv_input`, `se_rssi`. It is `typedef int8_t`, so `cywfmLinkGetRssi()` and `cywfmLinkGetSignal()` (`driver/cywfm_link.c`) still match; `ieee80211_add_scan()` is unchanged.
- `4672ad1f1609` (also `stable/15`): `SYSCTL_NODE_CHILDREN()` removed; not used in `driver/`.
- `41356c80179c`: inlined `m_pullup()`; not called in `driver/`.
- `83f5b5c2eeba` (2026-10-13): `__FreeBSD_version` bump for a changed packet header layout; the module must be built against the kernel it loads into, as always.
- Everything else read (`ieee80211_ht.h`, `ieee80211_ratectl.h`, `ieee80211_radiotap.h`, documentation, WEP transmit and CCMP AAD fixes in `ieee80211_crypto.c`) adds or fixes without touching what the module uses.

Not read: the rest of the kernel interfaces the module uses (`if_t`, SDIO and `mmc`, `taskqueue`, `firmware(9)`, bus and FDT). So "compiles on `main`" is not established.

### A change that builds on 15.0, 15.1 and `main` (plan, not made)

No change is needed for the commit itself. Two optional steps:

1. Read keys through the accessors, which `77b1e4f32f31` asks of drivers that take the MIC from behind `wk_key`, where they exist:

   ```c
   #if __FreeBSD_version >= 1501000
   	/* key, TX MIC, RX MIC through net80211's accessors (15.1, main) */
   	memcpy(buf, ieee80211_crypto_get_key_data(k), 16);
   	memcpy(buf + 16, ieee80211_crypto_get_key_txmic_data(k), 8);
   	memcpy(buf + 24, ieee80211_crypto_get_key_rxmic_data(k), 8);
   #else
   	memcpy(buf, k->wk_key, 32);	/* 15.0: no accessors */
   #endif
   ```

   1501000 is `releng/15.1`; `stable/15` has the accessors from 1500507, so a 15-STABLE kernel between the two would take the old branch, which is also correct there. On `main` the layout is the same, so this only guards against a later key size change.
2. TKIP on `main`: nothing in the module, because the key is already wrong when `iv_key_set` sees it. A version check cannot single out the commit: 1600020 covers `main` before and after it, and `>= 1600021` would also cover a later fix. The way out is the fix in FreeBSD; until then TKIP on `main` is listed as broken, not worked around.
## 11. Access point mode

Written and compiled on a FreeBSD 15.1 board with no warnings; it runs on the Zero 2 W with open and WPA2 networks ([hostap-test-plan.md](hostap-test-plan.md) section 9). A hostap vap (`ifconfig wlan0 create wlandev cywfm0 wlanmode hostap`) takes the place of the station vap; the firmware beacons and answers authentication and association requests, net80211 keeps the state machine and the node table, and the driver makes and removes the nodes from firmware events. Design: [hostap-net80211.md](hostap-net80211.md) (net80211 side) and [hostap-net80211-hostapd.md](hostap-net80211-hostapd.md) (what `hostapd(8)` sends); firmware: [hostap-firmware.md](hostap-firmware.md) and [hostap-firmware-security.md](hostap-firmware-security.md); board session: [hostap-test-plan.md](hostap-test-plan.md). Code: `driver/cywfm_ap.c` and `cywfm_apcfg.c` (BSS start and stop), `cywfm_aptry.c` (start attempt, give-up task, a failed `SET_SSID` during a start), `cywfm_apsta.c` and `cywfm_apjoin.c` (events to nodes), `cywfm_apkick.c` (station removal, `ic_send_mgmt` hook, authorisation), `cywfm_apdata.c` (per-station port rules), on the kernel-independent `cywfm_wlap*.c`. Station mode is unchanged: every hostap branch is guarded by the vap's mode, and the access point events are in the firmware's mask only while a BSS runs. Tunables and counters: [sysctl.md](sysctl.md) (`ap_*`, `tx_drop.port`, `rx_drop.no_node`).

WPA-PSK with TKIP (compiled for `mmcbr` on 15.1; TKIP only and mixed start a BSS): the access point also offers WPA-PSK with TKIP and WPA/WPA2 mixed when `hostapd.conf` asks for it (`wpa=1`, `wpa=3`); TKIP is deprecated and never a default, and WPA2 alone stays CCMP only. The TKIP key of a hostap vap goes to the firmware with its MIC halves as `hostapd` gave them, a station's swapped as before ([hostap-firmware-security.md](hostap-firmware-security.md), section 3). Michael failures are logged only, no countermeasures (same file, section 6).

## Sources

FreeBSD `main` and `releng/15.0` `sys/net80211`, `sys/dev/ipw/if_ipw.c`, `sys/dev/iwi/if_iwi.c`; OpenBSD `sys/dev/ic/bwfm.c`, `bwfmreg.h`; `b1nc0d3x/bwfm-driver` `sys/net80211/ieee80211_fullmac.c`, `sys/dev/bwfm/bwfm.c` (not built). For section 8: OpenBSD `sys/dev/ic/bwfm.c` (`bwfm_connect()`, `bwfm_set_key_cb()`) and `bwfmreg.h`; Linux `drivers/net/wireless/broadcom/brcm80211/include/brcmu_wifi.h` and `brcmfmac/cfg80211.c` (`brcmf_set_auth_type()`, `brcmf_set_sharedkey()`, `brcmf_cfg80211_add_key()`); for the writes in section 9: Linux `torvalds/linux` master, `brcmfmac/cyw/fwil_types.h` (blob `669564382e32`) and `brcmfmac/cyw/core.c` (blob `e43cbd1fc732`); FreeBSD `releng/15.0` `sys/net80211/ieee80211_ioctl.c` (`IEEE80211_IOC_WEP`, `WEPKEY`, `WEPTXKEY`, `AUTHMODE`); for "FreeBSD after 15.1" and "What userland lacks for external SAE": `freebsd/freebsd-src` `releng/15.1`, `releng/15.2`, `stable/15` and `main` `usr.sbin/wpa/Makefile.inc`, `usr.sbin/wpa/src/common/Makefile`, `usr.sbin/wpa/wpa_supplicant/Makefile`, `contrib/wpa/src/drivers/driver_bsd.c`, `driver.h`, `drivers.mak`, `contrib/wpa/wpa_supplicant/wpa_supplicant.c`, `events.c`, `sme.c`, `sme.h`, `sys/net80211/ieee80211_ioctl.h`; `freebsd/freebsd-ports` `security/wpa_supplicant/Makefile` and `files/`; `w1.fi/cgit/hostap` `src/drivers/driver_bsd.c` log; IEEE 802.11-2020 12.4 (SAE), RFC 7664 (Dragonfly); for section 10: `freebsd/freebsd-src` commits `99fda13f1c4a`, `db4d6f76407c`, `a653fd5560cf`, `62c1865c9aae`, `77b1e4f32f31`, `8d36ec1c9c5b`, `96eaa6857ffe`, `4672ad1f1609`, the `sys/net80211` log of `main` and `stable/15`, the `ieee80211_ioctl.c` log of `releng/15.1` and `releng/15.2`, `sys/net80211/*.h` of `main`, `stable/15`, `releng/15.1`, `releng/15.0`, `sys/sys/param.h` at those branches and commits; review D58384. Reading only; no code copied.
