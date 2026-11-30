# Access point mode: the board test plan

The ordered checklist for the session that settles what [hostap-firmware.md](hostap-firmware.md), [hostap-firmware-security.md](hostap-firmware-security.md), [hostap-net80211.md](hostap-net80211.md) and [hostap-net80211-hostapd.md](hostap-net80211-hostapd.md) leave open. Written on 2026-11-29.

**First run on 2026-11-30, with other roles and channel than planned (section 9):** open, WPA2, TKIP only, WEP and mixed ran. Wide channels, DFS and the second interface (sections 6 and 7) did not.

State before that run:

- The kit `tools/hostap-test.sh` (with `tools/hostap-roles.sh`) was tested on a host with stub commands only (`tests/test_hostap_test.sh`).
- The access point code of the module (`driver/cywfm_ap*.c`) was compiled on a 15.1 board with no warnings and never loaded.

Switches and reads:

- Variants the specifications leave open can be switched at the board without a rebuild: `hw.cywfm.ap_bssid_bcast`, `ap_sec_vars`, `ap_wme_off_always`, `ap_regulatory`, `ap_evcheck`, `ap_scb_authorize` ([sysctl.md](sysctl.md), Tunables; read at each BSS start or event, so `sysctl` while loaded is enough).
- The module's state reads as `hw.cywfm.ap_*` (Read-only values).
- The diagnostic reads of `hw.cywfm.fw_get` ([sysctl.md](sysctl.md), Commands) were built on a 15.1 board (0 errors, 0 warnings). The first sends to a chip are in section 9 (`sta_info`, command 159 with 772 bytes).

## 1. Boards and roles

| Role | Board | Why |
| --- | --- | --- |
| access point | Pi 4 (CYW43455, firmware 7.45.286) | Same chip and firmware as the Pi 5, so one run covers both; the only board with 5 GHz for a later pass. Its station joins are the unreliable ones (the first join after a load fails in 38 of 80 loads), so it should not be the client whose joins measure the access point |
| client | Zero 2 W (43436, 2.4 GHz only) | Joins within 2 s in every run so far ([boards.md](boards.md)): a failed join then points at the access point. 2.4 GHz only: the test channel is 6 |
| second pass, swapped (optional) | Zero 2 W as access point, Pi 4 as client | Covers the other firmware (7.45.96.s1) |
| third board (optional) | any second client, for example the Pi 5 | Only for the questions that need two stations (F17, F19) |

**Access.** Both boards lose their Wi-Fi link for the test: on the access point `wlan0` becomes the access point, on the client it joins the test network instead of the home network. Neither board has another network link, so both are driven from their **serial console** ([serial-console.md](serial-console.md), `tools/serial-run.py`), or over Ethernet where a cable is connected. The kit refuses to remove an existing `wlan0` without `-y` for this reason. Never start it from an ssh session that runs over `wlan0`.

**Test network.** Name `cywfm-test` (the kit's default; pick any, it is masked in all output), channel 6, addresses `192.0.2.1/24` (access point) and `192.0.2.2/24` (client) from the documentation range of RFC 5737: no router, no DHCP server, nothing routed to the home network. The base system has no DHCP server, so the client's `-d` (DHCP) is only for a run where one was set up on the access point; this plan uses static addresses.

**Files kept outside the repository** (they hold the passphrase or key), for example in `/root`:

```
# /root/hostapd-test.conf (access point, WPA2-PSK, CCMP only, no 802.11n: N5)
interface=wlan0
driver=bsd
ctrl_interface=/var/run/hostapd
ssid=cywfm-test
hw_mode=g
channel=6
wpa=2
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
wpa_passphrase=<8 to 63 characters>

# /root/wpa-test.conf (client)
ctrl_interface=/var/run/wpa_supplicant
network={
	ssid="cywfm-test"
	key_mgmt=WPA-PSK
	proto=RSN
	pairwise=CCMP
	group=CCMP
	psk="<the same passphrase>"
}
```

WEP keys: one file per key, hex digits only, 10 for WEP-40 and 26 for WEP-104 (`/root/wep40.key`, `/root/wep104.key`), the same file on both boards.

**What the kit prints.** One time-stamped line per step, to the console and to `/tmp/cywfm-hostap-ap.log` or `-sta.log`; network names, MAC addresses and IPv4 addresses other than the two test addresses (shown as `<ap>`, `<sta>`) are masked. `-D` writes the `hostapd -d` or `wpa_supplicant -dd` log to `/tmp/cywfm-hostap-*.log`, and `-x N` the hex of the next N event frames to `/tmp/cywfm-hostap-evdump.txt`: both contain the network name and addresses and stay out of the repository. At the end the kit stops what it started, destroys its `wlan0`, unloads the module it loaded (not with `-k`), loads the booted one again and brings the old `wlan0` back with `service netif start wlan0`; the last line says `passed` or how many steps failed.

## 2. Before the session

1. On each board: the module with the access point code built from the same commit in a directory of its own (`make` in `driver/`, 0 warnings), for example `/root/t46/cywfm.ko`; the repository's `tools/` copied next to it. `make test` passed on the host.
2. Both serial consoles open, logged in as root. `uname -a` and `sysctl hw.cywfm.version` noted.
3. The configuration and key files of section 1 in `/root` on the right board.

## 3. The session, in order

Each step starts the access point first, then the client within its watch time (`-t`). "Q" names the questions of section 4 a step answers.

| # | Board | Command | Q | Pass when |
| --- | --- | --- | --- | --- |
| 1 | AP | `sh tools/hostap-test.sh ap -y -m /root/t46/cywfm.ko -k -c GB -t 1500` | F1-F7, F11, F12, F16, F21, F22 | `vap running`, the `fw_get ... (at load)` and `(running)` lines read, `stations: 1` for each join of step 2 |
| 2 | client | `sh tools/hostap-test.sh sta -y -m /root/t46/cywfm.ko -c GB -j 10 -t 10` | F3, F6, F8, F10, N3 | the scan row of the test network, 10 joins, 20 of 20 pings each, `rx_drop.no_node` on the AP noted |
| 3 | client | `kenv hw.cywfm.pm=2`, `sh tools/hostap-test.sh sta -y -m /root/t46/cywfm.ko -c GB -t 600`, `kenv -u hw.cywfm.pm`, while step 1 still watches (or a new step 1) | F15, F18, N14 | the station stays in `stations:` for 10 idle minutes, or an event says why it went |
| 4 | AP | `ifconfig wlan0` (from step 1's restore): station mode back on the kept module; then `sh tools/self-test.sh` | F23 | the restore line says `associated`; self-test passes |
| 5 | AP | three times: `sh tools/hostap-test.sh ap -y -t 120` (module stays loaded) with step 2 at `-j 1` each time | S8, F23 | each start beacons and takes the client; each restore associates |
| 6 | AP | `sh tools/hostap-test.sh ap -y -m /root/t46/cywfm.ko -k -S wpa -f /root/hostapd-test.conf -D -x 20 -t 600` | S1, S4, S5, S7, F13, N6-N9 | `hostapd` up, the client completes the handshake, `ping to <sta> after an ARP broadcast` passes |
| 7 | client | `sh tools/hostap-test.sh sta -y -m /root/t46/cywfm.ko -S wpa -f /root/wpa-test.conf -D -j 3` | S4, F13, N3 | `wpa_state=COMPLETED`, 20 of 20 pings, `element mismatch: 0` |
| 8 | AP, client | WEP-40, open system: `ap -y -S wep -f /root/wep40.key -t 300` and `sta -y -S wep -f /root/wep40.key -j 3`; then the same with `wep104.key` | S7, S9 | joins and pings with both key lengths |
| 9 | AP, client | WEP shared key: `ap -y -S wep -f /root/wep40.key -A shared -t 300`, `sta -y -S wep -f /root/wep40.key -A shared` | S2 | join and pings; the `authentication indication` line shows the authentication type |
| 10 | AP | `ifconfig wlan0 create wlandev cywfm0 wlanmode hostap`, `ifconfig wlan0 ssid cywfm-test channel 52 up`, `dmesg \| tail`, `ifconfig wlan0 destroy` (Pi 4 only); section 6 has the checks | F21 | the `per_chan_info` and DFS lines of section 6 (D3-D6); the channel is no longer refused |
| 11 | AP | as 10 with `channel any` | N11 | a logged refusal or a firmware scan; no hang |
| 12 | AP | step 6 with `ieee80211n=1` added to the `hostapd` file | N5 | expected: `hostapd` fails at start (no HT media); confirms the file of section 1 |
| 13 | third board | two clients at once, one pinging the other; `sysctl hw.cywfm.rx_packets` on the AP before and after | F17, F19 | see F19 |
| 14 | any | the module built on a 15.0 board | N13 | 0 errors, 0 warnings |
| 15 | AP, client | a restart on purpose: during step 6 change the SSID (`ifconfig wlan0 ssid <other>`) or restart `hostapd`; `sysctl hw.cywfm.ev_dropped` before and after, with step 7 joining at the start | S8 | after `BSS stopped` the next start logs `BSS started`, not `SET_SSID failed or the BSS stopped during the steps` (a `SET_SSID before start attempt N sent its SET_SSID: ignored` line is fine); `ev_dropped` does not rise during the joins at the start |

The second pass (roles swapped) repeats steps 1, 2, 6 and 7.

## 4. Open questions, the probe that answers each, and what the answer means

Sources: **F** [hostap-firmware.md](hostap-firmware.md) (section in brackets), **S** [hostap-firmware-security.md](hostap-firmware-security.md), **N** [hostap-net80211.md](hostap-net80211.md) and [hostap-net80211-hostapd.md](hostap-net80211-hostapd.md); "risk n" is item n of the "settled only on a board" list in section 7 of hostap-net80211.md.

| ID | Question | Probe (step: line of the kit) | Outcomes and what each means for the code |
| --- | --- | --- | --- |
| F1 | Defaults at load of `apsta`, `mpc`, `maxassoc`, `ap_isolate`, `closednet`, `wme_bss_disable`, `mfp`, `wsec` (8.1) | 1: `fw_get <name> (at load)` | a value: noted, the stop sequence writes `wme_bss_disable` and `mfp` back to it; errno 45: the firmware does not know the name, the start and stop sequences must not send it |
| F2 | `SET_AP` 1 taken on both firmwares; are `DOWN` and `apsta` 0 needed (2, 8.2) | 1: `vap running`, `GET_AP (running)` word 1 and `GET_AP (down)` word 0; module log of the start | all as expected: the Linux order stays; a firmware error on a step: its status names the step to drop or move. the module logs it as `start step N failed: <name>` (`apsta` is a soft step: the start goes on). Skipping `DOWN` needs a change in `cywfmWlApConfig()`; there is no switch for it |
| F3 | `SET_SSID` with an all-zero or a broadcast BSSID (2, 8.3) | 1: module log of the start; 2: the scan row | beacons with zero: keep it; refused or no beacon: `sysctl hw.cywfm.ap_bssid_bcast=1` and start again (BSSID `ff:ff:ff:ff:ff:ff`); if that beacons, make it the default |
| F4 | Which event confirms the BSS: 0, 16 or 64 (2, 8.3) | 1: event lines between `hostap vap created` and `vap running` | the one that comes: the access point code may log or wait for it; none: carrier on when the commands succeed, as Linux |
| F5 | `chanspec` read back after `UP` (2, 8.4) | 1: `fw_get chanspec (running)` | `0x1006` on channel 6: the layout of `cywfmWlChanspec()` holds for an access point; another value: decode it and fix the encoding for this mode |
| F6 | Beacon interval and DTIM defaults (2, 8.4) | 1: `GET_BCNPRD`, `GET_DTIMPRD (running)`; 2: `beacon interval` of the scan row | noted; if they differ from net80211's `ic_bintval` and `iv_dtim_period`, the start sends `SET_BCNPRD`/`SET_DTIMPRD` |
| F7 | `status`, `reason`, `auth_type`, `ifIdx`, `bssIdx` of events 4, 5, 6, 8, 10, 12; risk 4 (4, 6, 8.5) | 1, 2, 9: the event lines (the access point code must log all five fields and the data length); `-x` dump for the raw frame | status and reason 0 on a join: `hw.cywfm.ap_evcheck=1` (status 0, the default) stays; other values: set `ap_evcheck` to what is seen (2 reason 0, 3 both, 0 neither; a refused join logs `join not taken`); ifIdx and bssIdx 0: one BSS as designed |
| F8 | `DEAUTH_IND` reason is the station's 802.11 reason code (4) | 2: the event line when the client leaves | a reason such as 3 or 8: it is the code and goes to the log as such |
| F9 | `DEAUTH` (5) when the access point removes a station, after command 201 or by itself (4) | 6: `hostapd_cli -i wlan0 deauthenticate <station>` (address from `ifconfig wlan0 list sta`), then the event line | event 5 after the kick: `cywfmApLeave()` finds no node, as designed; no event: nothing to do; a station still listed: command 201 did not act |
| F10 | `ASSOC_IND` data are the request elements; risk 4 (4) | 1 with `-x 20`: in `/tmp/cywfm-hostap-evdump.txt` (private) the data after the 48-byte message start with element 0 (SSID) of the network's length | yes: `cywfmEventStaIes()` and the element walk stay; 4 bytes of capability and listen interval first: the elements start at offset 4, change `cywfmEventStaIes()` and its test |
| F11 | `GET_ASSOCLIST` with a capacity of 80 (5, 8.6) | 1: `fw_get GET_ASSOCLIST, capacity 80` | word = number of stations: the list can be used; errno: the firmware wants another capacity, the list is not used and the events stay the only source |
| F12 | `sta_info` `ver` and `len`; offsets past 72 (5, 8.6) | 1: `sta_info +000` (ver 16 bits, len 16 bits) and the rows | version 3 or later: counters at 52-72 can be read; `len` gives the size to check before reading; the association ID at 152 only with version 4 |
| F13 | Command 121 needed for traffic after the handshake; risk 3 (5, 8.7) | 6, 7: pings after `COMPLETED` without 121; `sta_info` flags (`+008`) bit `0x20` | pings pass: 121 is not sent (design as is, `hw.cywfm.ap_scb_authorize=0`); pings fail with keys in: `sysctl hw.cywfm.ap_scb_authorize=1`, join again (the `hostapd authorised a station` line is followed by `station authorised (command 121 ...)`); if that passes, make it the default |
| F14 | `maxassoc`; what one station too many gets (5) | 1: `fw_get maxassoc`; `PRUNE` (23) is in the mask | the limit is noted; the overflow itself needs limit + 1 clients: **open** with two or three boards |
| F15 | Firmware ages idle stations, reports with `DEAUTH`; risk 7 (5) | 3: 10 idle minutes | event 5 or 6: the firmware ages, nothing to add; the station stays: nothing ages it (net80211's inactivity is off by design), noted as a limit |
| F16 | Events of the access point carry interface 0 and BSS 0 (6) | with F7 | as F7 |
| F17 | A sleeping station stops the fifo for everyone (6) | 13 with one client in power save: `hw.cywfm.flow_stops` on the AP | stops rise and the other station's pings stall: a per-station queue is needed (later task); otherwise none |
| F18 | Buffering for stations in power save is the firmware's (6, N 4.2) | 3 with `hw.cywfm.pm` 2 (fast power save) on the client; the AP's pings 20 s after the join; `sta_info` flag `0x100` | pings answered while the flag is set: the firmware buffers, net80211 needs nothing |
| F19 | `ap_isolate` default; frames bridged by the firmware reach the host; risk 2 (6, 8.8) | F1 value; 13: client A pings client B, AP `rx_packets` before and after | the firmware forwards and the AP's counter does not move: `F_NOBRIDGE` maps to `ap_isolate` 1 (design); the counter moves by the pings: also bypass net80211's bridge or drop duplicates; nothing forwarded: `ap_isolate` 1 always and net80211 bridges (fallback of 4.1) |
| F20 | 40 MHz on the Zero 2 W (7) | not probed: 2.4 GHz stays 20 MHz on both chips | none |
| F21 | A radar channel follows the firmware (replaces an earlier refusal) | 10, then section 6 (D rows) | `DFS: chanspec ... is a radar channel` and `dfs_status` lines; the data gate opens only on `in service` |
| F22 | `wme_bss_disable` and `mfp` after a stop (3) | 1: `(at load)` and `(before stop)` lines; 4: self-test | same as at load after the stop, and station joins work: nothing to reset; changed: the stop writes back the values of F1 |
| F23 | Station mode after access point mode without a reload; risk 9 (8.9) | 4, 5: restore line `associated`, `tools/self-test.sh` | passes: no reload needed; fails: the stop sequence misses a step (compare with the station join's own `DOWN`, `SET_INFRA`, `SET_AUTH`, `UP`) |
| S1 | Command and variable interchangeable for `auth`, `wsec`, `wpa_auth` (1) | 1, 6: `GET_AUTH`, `GET_WSEC`, `GET_WPA_AUTH` beside the variable `wsec` | equal values: either may be used to set them; different: `hw.cywfm.ap_sec_vars=1` (variables, the Linux form), and make it the default |
| S2 | WEP shared key with `auth` 1 (1, 5.4) | 9: join, the `authentication indication` line | join and type 1 in the event: `SET_AUTH` follows `ni_authmode`; refused: shared key is not offered |
| S3 | Meaning of `wsec` `0x200` at rest (1) | 1: `fw_get wsec (at load)` | noted only; the code always writes the whole value |
| S4 | The firmware's RSN element matches `hostapd`'s; risk 1 (2) | 7: `element mismatch` count; the scan row's `RSN<...>`; 6: the `hostapd -d` log (private) | 0: the settings of section 1 suffice; above 0: compare the replay counter bits; `hw.cywfm.ap_wme_off_always=1` tries `wme_bss_disable` 1 (`mfp` 0 is always sent for WPA2) |
| S5 | A group key with no station associated is taken; risk 6 (3) | 6: `hostapd -d` key lines; `ping to <sta> after an ARP broadcast` | the ping passes after `hostapd`'s restarts: the group key survives them; fails: the key is sent again after each BSS start (already in the design: check that it runs) |
| S6 | TKIP Michael key order for an access point (3) | section 8, K3-K5: pings both ways, ARP broadcasts from the access point, `MIC error` event lines | traffic passes and no `MIC error` line: the order of [hostap-firmware-security.md](hostap-firmware-security.md), section 3, holds; see section 8 for the other outcomes |
| S7 | `wsec` read back after `UP` and after each key (5.2) | 6, 8: `fw_get wsec (running)` and `(before stop)` | the cipher bits are set: as designed; missing: write `wsec` after each key as Linux does |
| S8 | Stop and start three times without a reload, keys in place each time (5.5) | 5 (open) and 8 run twice | each start takes the client: as designed |
| S9 | WEP keys sent again after `UP` (3) | 8 and 5 with WEP | joins after each start: as designed |
| N3 | `rx_drop.no_node` at a join; risk 5 (4.1) | 2: `counters:` line on the AP after 10 joins; the pings of each join | 0 or rare: as designed; often, with lost first pings: data must wait for the `ASSOC_IND` handler (change in `cywfm_apdata.c`) |
| N5 | `ieee80211n=1` in `hostapd.conf` fails (hostapd file, `set_freq`) | 12 | fails at start: document that the configuration must leave 802.11n out |
| N6 | Clients accept a receive sequence counter of 0 in message 3 (hostapd file) | 7 | the handshake completes: accepted by this client; other clients are not covered |
| N7 | EAPOL reaches `hostapd` through bpf on `wlanN` (hostapd file) | 6: handshake completes | as designed |
| N8 | Order of `hostapd`'s calls and the number of BSS restarts at its start (hostapd file) | 6: module log of BSS starts beside the `hostapd -d` log | noted; more than a few restarts: consider ignoring restarts that change nothing (later task) |
| N2 | net80211's AID and the firmware's (2.1) | 1: `ifconfig wlan0 list sta` AID beside `sta_info` (version 4: offset 152) | noted only |
| N11 | Automatic channel; risk 8 (1.4) | 11 | refused or a scan and a BSS: noted; a hang: refuse `channel any` in the first version |
| N13 | 15.0 sources; risk 10 | 14 | builds: 15.0 kept; errors: fix or drop 15.0 for AP mode |
| N14 | net80211 does not remove an idle station (`FEXT_INACT` off) (1.2) | 3 | the station stays past `ifconfig wlan0 inact` (default 300 s): as designed |

## 6. Wide channels and DFS channels (prepared, never run)

The code for wide and DFS channels (`driver/cywfm_wlchan.c`, `cywfm_wide.c`, `cywfm_widechan.c`, `cywfm_wldfs.c`, `cywfm_apdfs.c`) was compiled on the Pi 4 with 0 errors and 0 warnings and never loaded. Pi 4 as access point, country GB (then DE for W4), client as in section 1 but on 5 GHz: the Pi 5 (the Zero 2 W has no 5 GHz band). Probes read with `sysctl hw.cywfm.fw_get=...` ([sysctl.md](sysctl.md)). Little-endian inputs: band 5 GHz `01000000`, chanspec `0xd034` (52) `34d00000`.

**Check first, in this order:** (1) with the default `hw.cywfm.ap_wide=0`, station mode on both boards (`tools/self-test.sh`, W11), (2) the attach lines with `ap_wide=1` (`cywfm: wide: layout ...`, `chanspecs ...`, `com capabilities ...`, `channel table ...`), (3) on channel 52: **no beacon on the client during the first minute after the start**, then the `dfs_status` lines.

| No. | Probe | Outcome and meaning |
| --- | --- | --- |
| W1 | `fw_get=1` | `02000000`: chanspec layout 2, as assumed; `01000000`: layout 1, `ap_wide` offers nothing wide (logged `layout 1`) |
| W2 | `fw_get=nmode`, `fw_get=vhtmode` (both boards) | 1 / 1 on the Pi 4: HT and VHT; the attach line `offered: HT yes, 40 MHz yes, VHT 80 MHz yes` must agree |
| W3 | `fw_get=bw_cap+01000000` | `0x7`: 20, 40, 80; errno 45: the attach line shows `mimo_bw_cap` instead, and no 80 MHz is offered |
| W4 | `fw_get=chanspecs/x` with GB, then DE | count and words; `hw.cywfm.chanspecs` and the `channel table ... removed` line change with the country |
| W5 | `fw_get=chanspecs+00e00000` | only 5 GHz 80 MHz entries: the filter input works; the module sends an all-zero filter either way |
| W6 | `fw_get=rxchain` | 1: one stream, as `ic_txstream` 1 |
| W7 | `kenv hw.cywfm.ap_wide=1`, load, access point `channel 36:ht/40` | log `chanspec 0xd826 sent, 0xd826 read back`; another value read back: the firmware runs another width |
| W8 | client board: join, `hw.cywfm.link_chan`, `ifconfig -v wlan0 list scan` on the client | the client reports a 40 MHz chanspec and HT operation with the secondary channel above: the firmware builds the elements |
| W9 | `channel 36:vht/80` and `channel 48:vht/80` | `0xe02a` and `0xe32a` sent and read back; client as W8 at 80 MHz |
| W10 | `channel 1:ht/40` | `ifconfig` refuses it (no 2.4 GHz HT40 entry in the table); the driver would refuse it too |
| W11 | station mode with `ap_wide` 0 and 1, both boards | `tools/self-test.sh` passes as before; `ifconfig wlan0` shows no HT flags on the station vap; only `ifconfig wlan0 list chan` lists more entries with 1 |
| D1 | `fw_get=245` | spectrum management mode, noted (the module sends none) |
| D2 | `fw_get=242` | radar detector: 1 on; 0: the firmware may switch it on at the start, see D6 |
| D3 | access point `channel 52 up` (20 MHz, `ap_wide` 0 is enough) | log `channel 52: per_chan_info 0x...` with bit `0x8`, then `DFS: chanspec 0xd034 is a radar channel`; `hw.cywfm.ap_dfs_state` `cac` |
| D4 | during D3: `fw_get=dfs_status/x` | 12 bytes, state 1 (CAC); errno 45: the log says `dfs_status state -1 (unsupported by the firmware)` and the gate opened at once: the firmware's state cannot be followed; `state -2 (not read)` (timeout, other error, short answer): the gate stays closed and `ap_cac_max` ends the start |
| D5 | client: `ifconfig wlan0 scan` every 5 s from the start of D3 | **no beacon of the test network for at least 60 s** (the CAC); a beacon earlier: the firmware does not wait; stop the session and report it |
| D6 | D3 continued | `dfs_status state 2 at N s`, `in service after N s: data gate open`, N at least 60; client joins and pings |
| D7 | as D3 on 124 (GB, DE) | a longer wait (about 600 s); `ap_cac_max` 660 must cover it |
| D8 | radar simulation | prepared only: needs `SET_RADAR` 2 (243), a write `fw_get` refuses; no write path in this module |
| D9 | real radar | not possible here (lab with a radar signal generator) |
| D10 | after a stop: `channel 52 up` again | per_chan_info `0x10` (inactive): refused with `the firmware does not permit it`; later allowed again |

## 7. A second interface beside the station (prepared, never run)

The checks B1-B12 of [multi-vap.md](multi-vap.md), section 6, in the order to run them. One board with the module (station `wlan0` associated with the upstream network, a `ping -i 0.2` to the upstream router running throughout), the second board as client and as beacon watcher (`ifconfig wlan0 scan`). Every log line named here is in [sysctl.md](sysctl.md), Logging. `wlan1` always gets a fixed `channel`; its value is not used while the station runs (the access point takes the station's channel at 20 MHz).

| # | Step | Expected, and what else means |
| --- | --- | --- |
| B1 | `ifconfig wlan1 create wlandev cywfm0 wlanmode hostap` with `wlan0` associated | `interface_create version N` lines, `event interface add`, `second interface created ... after N ms`, `hw.cywfm.iface_ver`, `iface_ifidx`, `iface_bsscfg`; every version refused: the `bsscfg:ssid` fallback is needed (not written); an out-of-memory status on the Zero 2 W: not possible there |
| B2 | after B1: `fw_get=cur_etheraddr@1`, `fw_get=ssid@1` | the derived address (also in `cur_etheraddr of bsscfg N`): the firmware took it; another address: the vap uses the event's |
| B3 | during B1: the ping, `hw.cywfm.ctl_fw_errors`, events | no loss, no LINK down on bsscfg 0, `ctl_if_mismatch` and `rx_drop.no_if` 0 |
| B4 | `ifconfig wlan1 destroy` | `interface_remove ... errno 0`, `second interface removed: IF event after N ms` (within 1500), the station still associated; `fw_get=ssid@1` an error again. Create `wlan1` again for the next rows |
| B4w | `wlan1` with WPA2 (`hostapd`, a client joined) destroyed while `wlan0` is associated with WPA2 | the station keeps its group key: ping and ARP still work (`arp -d -a`, then a ping of the gateway), no `wsec_key` delete logged for bsscfg 0 (`hw.cywfm.debug=1`: every key delete names `@N` of the second interface), no `key: ... dropped` line before the `interface_remove` |
| B5 | `ifconfig wlan1 ssid T54 channel 1 up` (open) with `wlan0` associated | the BSS starts on the station's channel at 20 MHz, the client joins and pings, the station's ping goes on; the lines are listed under the table |
| B5w | as B5 with `hostapd` (WPA2-PSK, CCMP) on `wlan1` and `wpa_supplicant` (WPA2) on `wlan0` | `install pairwise key ... errno 0` and `install group key ... errno 0` after each handshake (a key the firmware refuses on the second interface shows as `set wsec_key@N: firmware error ...`); the client completes the handshake and pings; the station's link stays; `hostapd`'s restarts at its start give `parked ... absorbed` and `unparked` lines for `wlan0`, not a disconnect |
| B6 | `ifconfig wlan1 down` | `BSS stopped`: the empty `SET_SSID` alone on interface N stops the beacon at the second board, the station stays; the beacon stays: the stop needs `bss@1` 0 or `interface_remove` (to be written) |
| B10 | `sysctl hw.cywfm.pm=2`, then a station rejoin (`ifconfig wlan0 down up`) with `wlan1` up | `join beside the access point ... PM 0, roam_off 1`; once with `hw.cywfm.ap2_sta_override=0`: whether the firmware takes PM 2 on the station while the access point runs (`fw_get=85`) and the client keeps its pings |
| B7 | upstream access point moved to another channel, `wlan1` up with a client | the access point follows the station to the new channel and the client joins again; lines and counters are listed under the table |
| B8 | upstream access point switched off for 60 s | the station's SCAN loop with `wlan1: state RUN -> INIT ... parked ... absorbed` and `unparked` lines, the beacon of the `T54` network stays, no `ap_bss_failed`; upstream back: the station's `RUN`, `follow check: station RUN ... nothing to do` when on the same channel |
| B9 | `wlan0` with no network (wrong SSID), then `wlan1 up` | the access point waits (`SCANWAIT`, no `BSS started`); the station given the right SSID: `woken by the station's RUN (wakeupwaiting)`, then `INIT to RUN: the start waits ...` and `BSS started` on the station's channel |
| B11 | the client of `wlan1` fetches through `wlan0` for 60 s, then the same through `wlan0` alone | the ratio for the README; `flow_stops`, `tx_queue_peak` |
| B12 | all rows on the Pi 4 and on the Zero 2 W | per-chip answers for [multi-vap.md](multi-vap.md) 1.6 |

**B5 in detail.**

- `ap: second interface: chanspec 0x.... on bsscfg 0 (station) ... channel C at 20 MHz (the station's ...)`, no `start step N failed`, `BSS started`, and `chanspec ... sent, ... read back` equal.
- The beacon of the `T54` network on the station's channel at the second board; `fw_get=chanspec@1` equals `chanspec@0`; `ap: event` lines with `bssIdx` 1.
- The client joins and pings the board; the station's ping goes on; no `event ... dropped`.

**B7 in detail.**

- Expected: `join beside the access point: channel N, access point channel M (running): ... join on another channel: access point stopped`, `BSS stopped`, the station's `RUN`, `follow check: station RUN, ... restart on the station's channel`, `hw.cywfm.ap2_follows` +1, a new `BSS started` on N. The client joins again.
- A join to the new channel that fails (wrong PSK upstream): `follow check: station SCAN, ...: the station's join ended without RUN: restart on the access point's channel`, `ap2_restores` +1, `channel M at 20 MHz (station not in RUN: the access point's own ...)`, the beacon back on M.
- Once with `ap2_follow=0`: the join line ends `ap2_follow=0: nothing would start it again`, and the BSS is not stopped.
- Once with `ap2_stop_on_move=0`: what the firmware does alone (beacon moves, join refused, access point silent).

Also once: `ifconfig wlan1 ether 02:00:00:00:00:01` while `wlan1` is down, then `up`: `address ... is not ..., the one the firmware took` and `the interface's address was changed: refused`; putting the old address back makes `up` work. And `ifconfig wlan0 destroy` while `wlan1` runs: `station removed while wlan1 exists`, the access point keeps its beacon.

## 8. WPA-PSK with TKIP between two boards (prepared; run once with other roles, section 9)

The code for TKIP (`driver/cywfm_wlapsec.c`, `cywfm_wlkey.c`, `cywfm_keys.c`, `cywfm_keygroup.c`) was compiled for `mmcbr` on the Pi 4 (15.1, 0 errors, 0 warnings) and first loaded on 2026-11-30 (section 9). It lets the access point offer WPA-PSK (WPA1) with TKIP and WPA/WPA2 mixed; WPA2-only networks stay CCMP only. TKIP is deprecated (IEEE 802.11-2012 and later) and only ever offered because `hostapd.conf` asks for it (`wpa=1` or `wpa=3`); never use it outside this test. No access point here offers TKIP, so this is also the first run of the station's TKIP path.

**Both ends are this driver** on chips of the same firmware family (Pi 4: CYW43455, 7.45.286; Zero 2 W: 43436, 7.45.96.s1). A pass shows that the module's access point and its station agree with each other, and that each firmware takes the key order the module sends; it does not show interworking with another TKIP implementation. Write that into the run's results.

**Roles and access.** Pi 4 as access point, driven from its serial console (FTDI adapter, `tools/serial-run.py`; its only network link is `wlan0`, which the test takes); Zero 2 W as client, from its own serial console (PL2303 adapter). Channel 6, country GB, addresses `192.0.2.1` and `192.0.2.2` as in section 1. Never start either side from ssh over `wlan0`.

**Files** (in `/root`, outside the repository; the passphrase only there):

```
# /root/hostapd-tkip.conf (access point, WPA-PSK, TKIP)
interface=wlan0
driver=bsd
ctrl_interface=/var/run/hostapd
ssid=cywfm-test
hw_mode=g
channel=6
wpa=1
wpa_key_mgmt=WPA-PSK
wpa_pairwise=TKIP
wpa_group_rekey=120
wpa_passphrase=<8 to 63 characters>

# /root/hostapd-mixed.conf: the same with (T73: one pairwise cipher, the same
# in both elements; wpa_pairwise=TKIP with rsn_pairwise=CCMP is refused at the start)
wpa=3
wpa_pairwise=TKIP
rsn_pairwise=TKIP

# /root/wpa-tkip.conf (client)
ctrl_interface=/var/run/wpa_supplicant
network={
	ssid="cywfm-test"
	key_mgmt=WPA-PSK
	proto=WPA
	pairwise=TKIP
	group=TKIP
	psk="<the same passphrase>"
}

# /root/wpa-mixed-rsn.conf: the same with proto=RSN, pairwise=TKIP, group=TKIP
# /root/wpa-tkip-bad.conf: wpa-tkip.conf with a wrong psk
```

`hostapd` takes TKIP as its default `wpa_pairwise` and copies it into `rsn_pairwise` when that is unset, so the files name both ciphers explicitly.

**Steps.** Access point first, then the client within its watch time; the module of both boards from the same commit (`/root/t62/cywfm.ko`), `tools/` next to it.

| # | Board | Command | Pass when |
| --- | --- | --- | --- |
| K1 | AP | `sh tools/hostap-test.sh ap -y -m /root/t62/cywfm.ko -k -c GB -S wpa -f /root/hostapd-tkip.conf -D -x 20 -t 1200` | `BSS started: ... WPA-PSK ...`, no `start step N failed`; `ap: group key N (TKIP), 32 bytes: errno 0` after the start; `sysctl hw.cywfm.fw_get=wsec` shows the TKIP bit `0x2` (other bits as at load, F1/S3), `fw_get=wpa_auth` `0x4` |
| K2 | client | `ifconfig wlan0 scan` before the join | the row of `cywfm-test` shows a `WPA<...>` element and no `RSN<...>` |
| K3 | client | `sh tools/hostap-test.sh sta -y -m /root/t62/cywfm.ko -c GB -S wpa -f /root/wpa-tkip.conf -D -j 3` | each join `wpa_state=COMPLETED key_mgmt=WPA-PSK pairwise_cipher=TKIP group_cipher=TKIP`, `element mismatch: 0`; client log `install pairwise key 0 (TKIP) ... errno 0` and `install group key N (TKIP) ... errno 0`; AP log the pairwise key of the station with errno 0; 20 of 20 pings each join |
| K4 | AP | during K3: `arp -d -a`, then `ping -c 20 192.0.2.2` | 20 of 20: the access point's ARP request is a group frame under the TKIP group key, so this checks the group MIC order on both ends; `ping to <sta> after an ARP broadcast` passes in the kit |
| K5 | both | leave K3 joined for 5 minutes with `ping -i 1 192.0.2.1` running on the client, then K4 again | `hostapd -d` shows two or more group rekeys (`wpa_group_rekey=120`), each followed on the AP by `install group key M (TKIP) ... errno 0` with M alternating; no lost run of pings longer than 2 s around a rekey; K4 passes after the last one |
| K6 | client | `sh tools/hostap-test.sh sta -y -S wpa -f /root/wpa-tkip-bad.conf -D -j 1` | no `COMPLETED`; `hostapd -d` reports message 2 with an invalid MIC; no pairwise key installed on the AP; the AP's `stations:` falls back to 0; then K3 with `-j 1` passes again |
| K7 | both | the `event mask` line at each load and `grep "MIC error" /var/log/messages` on both boards during K3-K6, K8 and a WPA2-CCMP run (section 3) | N one more than with a module from before event 17 joined the station mask, no `MIC error` or countermeasure line, the joins as in K3 |
| K8 | AP, client | K1 with `/root/hostapd-mixed.conf`; K2; K3 with `wpa-tkip.conf`, then with `wpa-mixed-rsn.conf` | the scan row shows both `WPA<...>` and `RSN<...>`; `fw_get=wpa_auth` `0x84`, `wsec` `0x2`; both joins report TKIP/TKIP; with `wpa_pairwise=TKIP`, `rsn_pairwise=CCMP` the start is refused (measured, 1 of 1, step m3a of section 10; the failure it replaces was measured, run `v4b`); pings and K4 for each |

**K7 in detail.** Read the station's `event mask: N events on` line at each load. Throughout K3-K6 and K8, and on a WPA2-CCMP run (section 3), run `grep "MIC error" /var/log/messages` on both boards and read the `wpa_supplicant -d` and `hostapd -d` logs. Pass: N is one more than with a module from before event 17 joined the station mask, on the same board; no `MIC error` line, no `Michael MIC failure` or `TKIP countermeasures` line in either daemon, the joins as in K3. This checks that the new mask bit and handler change nothing while no failure comes.

The countermeasures themselves cannot be checked here: a Michael failure needs a frame with a wrong MIC, both firmwares compute it, and the base system has no tool to send a bad one. Without an attacker or a test-only key switch (not written), the path from `MIC_ERROR` to `RTM_IEEE80211_MICHAEL` stays compiled, never run ([hostap-firmware-security.md](hostap-firmware-security.md), section 6).

**What a failure means.**

- `start step N failed` on `wsec` or `wpa_auth` (K1): the firmware refuses the value; note the status and stop.
- K2 shows no element, or an RSN element for `wpa=1`: the firmware does not build the WPA element from these values; compare with Linux, which sends `wsec` with `0x40` added.
- K3 ends at message 3 with an element mismatch: the firmware's WPA element differs from `hostapd`'s; keep the `wpa_supplicant -dd` lines of both elements (private).
- Handshake completes, keys installed with errno 0, but unicast pings fail and the AP logs `MIC error` events: the pairwise MIC order is wrong on one side.
  - AP events point at the client's transmit MIC (the station path swaps; doubt below).
  - No events on the AP but failures on the client point at the access point's order.
  - Each such event is also reported (`reported to net80211`), so the second one within 60 s starts the countermeasures: `hostapd` deauthenticates every station with reason 14, `wpa_supplicant` deauthenticates and ignores the access point for 60 s.
  - A link that drops a minute after the handshake with `TKIP countermeasures` in a daemon log is this case. It is also the only way this plan can see the countermeasures run. Keep both logs.
- Unicast passes, K4 fails: the group MIC order (AP's group key sent unswapped, client's group key swapped twice, once by `wpa_supplicant` and once by the module).
- K8 shows only one element with `0x84`: the firmware does not do mixed mode with both bits; Linux would send `0x04` only (WPA element). Report it; a switch for that is a follow-up, not in this test.

**Doubt about the station side, for this run.** `cywfmWlKey()` swaps the MIC halves of every TKIP key of a station, the group key included, as Linux does for a station; `wpa_supplicant` has already swapped both. That gives the firmware the PTK and GTK order, consistent with the reading of section 3 of the security file, but it was never run against any TKIP network.

**After the run.** The results go into [hostap-firmware-security.md](hostap-firmware-security.md) (marks **[U]** to **[R]** with the run file); the log as `data/pi4-t62-run.txt` and `data/zero2w-t62-run.txt` after masking names and addresses; private files stay in `/root`. Both boards back to their booted module.

## 5. After the session

Write the results into the specifications (marks **[U]** become **[R]** with the run file), keep the kit's logs as `data/<board>-t46-run.txt` after checking them for names and addresses, and keep the private files (`hostapd`, `wpa_supplicant` and event dumps) out of the repository. The access point board is left with the test module and its station `wlan0` (`-k`): reboot it, or unload and load the booted module, to return to the booted state.

## 9. First run, 2026-11-30: Zero 2 W as access point, Pi 5 as client

Not the roles of section 1: the Zero 2 W was the access point (FreeBSD 15.1, GENERIC, `mmcbr`), the Pi 5 the client (FreeBSD 15.0, GENERIC, `mmcbr`), channel 1 instead of 6, country GB. Both boards ran the same module, with `wlan_xauth` loaded on the access point for `hostapd`. The Pi 4 took no part. Every row below is measured; the logs are named in [boards.md](boards.md#raspberry-pi-zero-2-w) and the run key of [test-matrix.md](test-matrix.md) (d13, e7). Nothing here ran with the module of section 10.

| Step of this plan | Result |
| --- | --- |
| 1, 2: open network, join and pings | joined in about 3 s; pings from the access point 246 and 243 of 300 answered (pings 0.2 s apart), from the client 241 of 300; nothing lost from the client to the access point, 18 to 20% lost from the access point to the client. The kit's 20 of 20 step fails (19 of 20). The driver's counters are clean; the firmware's entry of the client at the access point counts 171 transmit failures in 300 frames. Cause open |
| 6, 7: WPA2-PSK through `hostapd` | handshake `COMPLETED`, CCMP; the same loss; TCP 19.9 Mbit/s towards the client, 25.4 from it. A wrong passphrase: `invalid MIC in msg 2/4`, not joined (1 of 1); K6, the same check for TKIP, did not run |
| K1: TKIP only, access point | `BSS started` as WPA-PSK, group key 1 (TKIP) with errno 0, `wsec 0x2`, `wpa_auth 0x4`: passed. Group rekey every 60 s with no client: 8 of 8, alternating keys 1 and 2, no `MIC error` line |
| K2, K3: TKIP only, client | the Pi 5 did not find the network, 0 of 4; K3 not reached. The reading "scan aborted or busy in the same runs" was an error of the test kit (section 10); the cause is not separated |
| K8: mixed, `wpa_pairwise=TKIP`, `rsn_pairwise=CCMP` | the client sees both elements and associates, then stops at message 3 of 4 with `IE in 3/4 msg does not match with IE in Beacon/ProbeResp`: the failure K3 lists. The firmware's beacon lists TKIP and CCMP in both elements. The module refuses this start (measured, 1 of 1 in section 10); CCMP in both elements ran in that run (1 of 1) |
| 8, 9: static WEP | 40-bit open and 104-bit shared key: BSS started, the Pi 5 did not find the network, 0 of 2. 40-bit shared and 104-bit open not run |
| Not in the plan | station removal: firmware status -14 in 6 of 6 (10 of 10 with status 0 in section 10), the client came back 1 of 3 (open) and 0 of 1 (hidden SSID); stop and start of the access point 10 of 10; vap destroy and create 0 of 1; `kldunload` with the vap up 2 of 2; `fw_get=159/772+80000000` 772 bytes |

Left open by this run: the cause of the loss (the roles were not swapped and the boards were not moved), TKIP and WEP against a client that finds the network, K4 and K5 with a client, 5 GHz, steps 10 to 15 and sections 6 and 7. Section 10 is that run.

## 10. Retest, 2026-11-30: Zero 2 W as access point, Pi 5 as client, one run with the roles swapped

Same boards, channel and country as section 9, the same module on both, a Pi 4 as a third board that scanned and ran a passive hold. Every row is measured; counts, logs and the reading of each step are in [boards.md](boards.md#raspberry-pi-zero-2-w) and the run key of [test-matrix.md](test-matrix.md) (d14, e8, b11).

| Step | Result |
| --- | --- |
| F9, kicks and removals (step k3), WPA2 | 10 of 10 removals answered with firmware status 0 (5 by `ifconfig mac:kick`, 5 by `hostapd_cli deauthenticate`); the client left and came back 10 of 10. `ap_kicks` read 11: it counts every command 201, here also one removal after a handshake timeout |
| Client leave and a wrong passphrase (step h4) | leave 3 of 3 with firmware status 0; the wrong passphrase never completed, removal reason 15 with status 0 |
| First start under hostapd (step s2) | wait line 5 of 5, BSS started 5 of 5, but `ap_bss_failed` rose at each first start (empty SSID counted as too long); fixed afterwards, compiled, not run |
| K8, mixed (steps m3a, m3b, m3c) | different lists refused before any command 1 of 1; CCMP in both elements joined in 3 s, 1 of 1, no element mismatch; TKIP in both elements: the client never listed the network, 0 of 2 |
| K2, K3, 8, 9: TKIP only and WEP 104-bit (steps s4t, s4w, s4x, s8, q7) | no scan of the Pi 5 or the Pi 4 showed a real beacon; `scan_refused` of the Pi 5 rose by up to 156 per scan; the joins did not run. Open; planned: repeat with `debug=1` on the observer, which prints the refusing stage |
| Hidden SSID (steps v5, v6) | `ignore_broadcast_ssid` in the hostapd configuration does nothing with `driver=bsd`; `ifconfig wlan0 hidessid` works and restarts a running BSS (the client was gone for about 10 s in run d14; 4 s and 3.5 s in run ap6, `ap_gen` 1 to 3); kicks 3 of 3 and vap destroy and create 3 of 3 came back |
| Vap destroy and create (steps v5, v6) | 6 of 6 back, after 5 to 90 s |
| Transmit loss, roles swapped (step r6) | Pi 5 as access point, open: 273 and 282 of 300 pings answered; the lost frames were the Zero 2 W's in both directions. The loss follows the Zero 2 W's transmitter in both roles. Cause open |
| Pi 5 scan (step sc1) | 24 of 24 scans ended; the earlier "not ended or busy" reading was a kit error |
| Pi 4 passive hold | 839 of 840 pings over 70 minutes, `fc_stalls` 0, `flow_stops` 1 unchanged, `rx_seq_lost` 0 |

Left open: the cause of the Zero 2 W's transmit loss, the TKIP and WEP joins, 5 GHz, 40 and 80 MHz, DFS, a second interface, K4 to K6, TCP rates.

### Kit changes after the board run of 2026-11-30

The tester's report of the run with `tools/hostap-test.sh` found four faults in the kit. They are fixed in the kit and host-tested with stub commands (`tests/test_hostap_klog.sh`); not run on a board.

| Finding | Change in the kit |
| --- | --- |
| With `hw.cywfm.debug=1` the `dmesg` ring overflowed and the kit counted 0 of 5 starts that `/var/log/messages` held 5 of 5 times; starts took up to 13 s against the 8 s wait | Kernel lines are read from the syslog file by a byte offset, the ring only when the file is unreadable; the wait after a start is 20 s while `hw.cywfm.debug` is on (`CYWFM_START_WAIT` and `-t` still win) |
| In `-X starts` the repeat start (second hostapd start on the same vap) logged no `BSS started` line in 5 of 5 tries; a driver defect fixed elsewhere | Per try: `started as <security>: yes` or `no`. Apart from that, `open BSS after hostapd stop: N of M` counts the stops after which a `BSS started ... open` line appeared, so the next run measures the fix |
| `-t` ended the BSS before a step that another person's schedule fixed | `-w seconds` holds the BSS up after the scenario; the dead-man limit includes it |
| The first kick line showed `ap_kicks` already at 1 | `kick: ap_kicks before: N` is printed before kick 1 |

### Kit changes after run ap5 (Pi 4 as access point, no client, 2026-11-30)

Six faults found by the tester, fixed in the kit and host-tested with stub commands (`tests/test_hostap_ap5.sh`); not run on a board. The option table and the lines are in [development.md](development.md), "Access point runs with the test kit".

| Finding | Change in the kit |
| --- | --- |
| `-H` in a plain run left the SSID visible (`closednet` 0, no `hidessid` line) | `hidessid` is set before the BSS start; `kick` and `vapcycle` still set it after the client came |
| `-X vapcycle` failed at once with no client | `-N`: a cycle counts when `BSS started` was logged, and no station line is printed |
| Starts took 24 s and 39 s with `hw.cywfm.debug` 1; a late `BSS started` landed in the next try and shifted every count | The wait is polled once a second up to 8 s (60 s with debug); the stop of a try waits for its last line (`BSS not started: <if> to INIT`), so a late line stays with its try and is reported as late |
| `ifconfig wlan0 channel 6` refused once in 15 creates and reported as `BSS start refused` | Own line `channel set failed: <text>`, up to 3 tries 1 s apart, `channel set retries: N` at the end, and a distinct failure after three refusals |
| The two `BSS not started` lines after each stop looked like failures | `-X starts` counts them: `gate lines after stop: not-up N, to-INIT N, not-restarted-open N` |
| A reused tag was refused without saying what to remove | The refusal prints the exact `rm` line for the `.dead` and `.done` files; nothing is removed by the kit |

### Kit changes after run ap6 (Zero 2 W as access point, Pi 5 as client, 2026-11-30)

Six faults found by the tester in 15 runs, fixed in the kit and host-tested with stub commands (`tests/test_hostap_ap6.sh`); not run on a board. The option table and the lines are in [development.md](development.md), "Access point runs with the test kit".

| Finding | Change in the kit |
| --- | --- |
| `head: illegal byte count -- 0` 8 to 16 times a run: the kernel log read asked for 0 bytes when nothing new had come | No call when there are no new bytes; the host stub `head` refuses 0 as FreeBSD does |
| Join 2 of `-j 2` failed with `Failed to add interface wlan0`: the supplicant of join 1 still held its control socket after the fixed 2 s | The kit polls until the process and its socket file are gone (`CYWFM_SUP_WAIT`, 20 s); a supplicant that stays is its own failure and is killed with `-9` |
| One first start took 18 s on the Zero 2 W (1 of 12) against the 8 s limit | Limit 30 s (60 s with debug); each start prints its time and `-X starts` names the slowest |
| A second board could not scan while hostapd was down | `CYWFM_STOPHOLD` seconds after each hostapd stop in `-X starts`; the dead-man counts it |
| The `-D` hostapd log was appended across runs, so rekey counts mixed runs | Truncated at the start of each run; named by the tag with `-g` |
| Any lost ping failed a join; 5 to 15 % loss is the baseline of the Zero 2 W and Pi 5 link, so 11 of 11 join runs ended `1 FAILED` | `-P percent`, the least answered share (default 100, the old strictness); `pings N of M` is always printed |

## 11. Running the rows with the kit

Sections 9 and 10 ran with the tester's own board scripts. Their scenarios are now options of `tools/hostap-test.sh` ([development.md](development.md), "Access point runs with the test kit"), and this section gives the command for each row. The commands are written and host-tested with stub commands (`tests/test_hostap_scen.sh`).

Status of the rows in this form:

- Ran on the Pi 4 as access point without a client (run ap5, `0.22.0-t76`, section 12): the open start, `starts`, `-C 36` and `mixedcc`.
- Ran there from a patched copy of the kit: `vapcycle` and the hidden SSID.
- Every other row has not run in this form.

Each run needs the owner's consent for the board whose network it takes, and every board is driven from its serial console or detached, as in section 1.

Set-up for every command below: `CYWFM_PSK` holds an invented test passphrase of 8 to 63 characters, never the owner's home passphrase. `-W` writes the hostapd or wpa_supplicant file from it with mode 600 and removes it at the end, so the files of section 1 are needed only for configurations `-W` has no variant for. Add `-g <tag>` to every run whose console can be lost: after `-t` plus 900 s (`-G` changes that) a dead-man puts the board back on its home network, and each tag works once. The country is GB unless `CYWFM_COUNTRY` says otherwise. After a killed run: `sh tools/hostap-test.sh home -m /boot/modules/cywfm.ko` (add `CYWFM_XAUTH_OFF=1` to unload `wlan_xauth` as well).

| Row | Access point | Client | Pass when |
| --- | --- | --- | --- |
| 1, 2 open, plain | `ap -y -m ... -k -t 1500` | `sta -y -m ... -j 10` | as in section 3 |
| step 1 of section 10, transmit loss | `ap -y -X ping300 -t 900 -g p1` | `sta -y -X ping300 -g p1c` | per direction 300 of 300 (`CYWFM_LOSS_PCT` 0); the log has the counters, the firmware entry's `tx_pkts`, `tx_failures`, `rx_ucast_pkts` change and the `tcpdump` counts. Role swap (r6): the same two commands with the boards exchanged |
| 6, 7 WPA2 | `ap -y -S wpa -W wpa2 -D -x 20 -t 600` | `sta -y -S wpa -W wpa2 -D -j 3` | `wpa_state=COMPLETED`, 20 of 20 pings, `element mismatch: 0` |
| K1 to K5 TKIP | `ap -y -S wpa -W tkip -D -t 1200` | `sta -y -S wpa -W tkip -D -j 3` | as in section 8 |
| K6 wrong passphrase | the K1 command | `sta -y -S wpa -W tkipbad -D` (WPA2: `-W wpa2bad`) | the client run ends with `FAIL: join 1: pings lost`; that is the pass: no `COMPLETED`, `invalid MIC` in the access point's `hostapd -d` log, the access point run itself passes |
| K8 mixed, refused | `ap -y -W mixedrefused -X starts -n 1 -t 30` | none | `starts: first 1 of 1`: the module refused the start (`BSS start refused`), no `BSS started` |
| K8 mixed, both elements the same | `ap -y -S wpa -W mixedcc -t 120` or `-W mixedtt` | `sta -y -S wpa -W wpa2 -D` for `mixedcc`; `-W rsntt` and `-W tkip`, one run each, for `mixedtt` | joins as in section 8, `element mismatch: 0` |
| 8, 9 WEP | unchanged | unchanged | as in section 3 |
| F9 and the removals (step k3) | `ap -y -S wpa -W wpa2 -X kick -n 10 -t 300 -g k1` | `sta -y -S wpa -W wpa2 -D -t 600 -g k1c` | 10 removal lines with firmware status 0 (5 by `mac:kick`, 5 by `hostapd_cli deauthenticate`), the station listed again after each; the line `kick: 10 issued, N removal lines, ap_kicks +N` shows the same N twice (N above 10 means hostapd removed a station itself after a handshake timeout) |
| hidden SSID (steps v5, v6) | `ap -y -S wpa -W wpa2 -H -X kick -n 3 -t 300`, then `-H -X vapcycle -n 3 -t 300` | `sta -y -S wpa -W wpa2hid -D -t 600` | 3 of 3 removals with status 0 and 3 of 3 vap cycles with the station back; the log shows `hidessid` after the start and after each create |
| vap destroy and create (sections 9 and 10) | `ap -y -S wpa -W wpa2 -X vapcycle -n 3 -t 300` | as the removals | `vapcycle: station back 3 of 3` |
| first starts under hostapd (step s2) | `ap -y -S wpa -W wpa2 -X starts -n 5`, once with `hw.cywfm.debug` 0 and once with 1 | none; for section 12 a second board with `sta -y -X scan -n 3 -j 0` right after each `hostapd` stop | `starts: first 5 of 5, repeat 5 of 5`, `ap_bss_failed` unchanged, wait counts and syslog as listed under the table |
| beacon seen by a third board (q7, s4t) | `ap -y -S wpa -W wpa2 -X starts -n 1 -t 30`, then `-W tkip`, then `-W mixedtt` | `sta -y -X scan -n 3 -j 0` on the observer, started within the 30 s | `scans +1` for each scan, `rows of the test network` above 0 while the BSS is up; the kit counts the scan by the module's counter |
| scan count (step sc1) | none | `sta -y -X scan -n 3 -j 0` | `scans +1` three times; `scan_busy` and `scan_refused` change is printed |

For the first-starts row:

- `ap_bss_failed` unchanged; the kit reports a rise as a failure.
- `waits +0` to `+2` per first start and `+0` or `+1` per repeat, either wait text (see below).
- No `BSS started` with `open` in the syslog of the run (section 12).

**The wait lines of a first start.** Two measurements gave two different counts.

- Run of 2026-11-30 (zero-ap3-a2-syslog.txt): `BSS start waits: SSID not set yet` in 5 of 5 starts with `hw.cywfm.debug` 1 and `BSS start waits: element not delivered yet` in 5 of 5 with `debug` 0, never both in one start.
- Run ap6, 2026-11-30, `0.22.1-t77`, `debug` 0: both texts in one first start. The kit reported `waits +2` in 7 of the 8 first starts numbered 2 to 5 of its two `starts` blocks (the other one `+1`; the tester counted 8 of 9 with a third block). The syslog of each shows this order (zero-ap6-runs.txt, start 2 at 20:04:16): `radio up`, `BSS start waits: SSID not set yet`, `wlan0 to INIT`, `radio down`, `radio up`, `BSS start waits: element not delivered yet`, `BSS started`.

Why, read in the code **[S]**:

- `cywfmWlApCheck()` (`driver/cywfm_wlapcfg.c` 119-129) tests the SSID length before the security, so one move into RUN prints at most one wait line. Which one depends on what the vap holds when net80211's task reaches RUN.
- A first start on a fresh vap moves into RUN twice. The kit's `ifconfig wlan0 inet` (`apStarts()`, `tools/hostap-scen.sh`) brings the vap up before `hostapd` runs, and that RUN finds no SSID (the first wait).
- `hostapd` sets the SSID (`src/ap/hostapd.c` 1568), takes the interface down in `bsd_init()` (`driver_bsd.c` 1099) and up again in `bsd_set_ieee8021x()` (591, reached through `ieee802_1x_init()` 1645), and delivers its element after that (`hostapd_setup_wpa()` 1650). The second RUN has the SSID and waits for the element (the second wait), or prints nothing when the element is already in by the time the task takes its snapshot.
- With `debug` 1 the kit's RUN is slower and lands inside the start's count, and the later RUN finds the element already set. That timing is read from the code, not shown in a log **[U]**.

Expected counts: a first start on a fresh vap 2 (1 when the kit's RUN comes after `hostapd` set the SSID, 0 when the element is also in by then). A repeat on a vap that stays (only `hostapd` restarts) 1, `element not delivered yet` (measured: `waits +1` in every repeat of run ap6). Each line is a wait that the next RUN ends, not a failure, and the kit's pass does not depend on the number.

Not in the kit:

- the client's leave and reconnect through `wpa_cli disconnect` and `reconnect` (step h4) and the client's state line per second (step k3);
- ten `hostapd` stop and start cycles with a client present (the kit's `starts` restarts hostapd once per fresh vap, with no client);
- the host side of the campaigns (copy the scripts to the boards, start both sides, wait for the other board, fetch the logs, compare the boards' clocks), which depends on the addresses and serial helper of the tester's own set-up.

A run with a tag appends `<tag> <role> finished` to `/tmp/cywfm-hostap-progress.txt`, which such a waiter can poll.

## 12. Open network after `hostapd` stops (2026-11-30)

**Measured** on the Zero 2 W as access point with WPA2-PSK (zero-ap3-a2-syslog.txt, zero-ap3-c2-lines.txt): at each `hostapd` stop, `BSS stopped` and about 0.3 s later `BSS started: ..., open, ssid length 10`, 5 of 5 in a2 and 1 of 1 in c2. A scan from another board listed the network with capability `E` and no RSN element. The open BSS stayed up until the kit destroyed the vap, 11 to 12 s later. The second `hostapd` start on the same vap gave no `BSS started` in 5 of 5 with `debug` 0, and `ap_bss_failed` stayed 0.

**Cause, read in the sources** ([hostap-net80211.md](hostap-net80211.md), section 1.5): at exit `hostapd` sets privacy 0, removes its element and sets authmode `AUTO` (`src/ap/wpa_auth_glue.c` 1807-1820, `src/drivers/driver_bsd.c` 570-573, 673-682), then takes the interface down (`driver_bsd.c` 1120-1129). Removing the element restarts the BSS (`ieee80211_ioctl.c` 2497-2507, 3578-3583). While the driver's stop runs inside that restart with the com lock dropped, net80211 discards the down's INIT (`ieee80211_proto.c` 2727-2745) but still clears `IFF_DRV_RUNNING` (2108-2111). The restart goes on to RUN, and the driver started what the vap then held, an open network. The next `IFF_UP` does nothing for a vap that is not in INIT (`ieee80211_ioctl.c` 3631-3635), and without `IFF_DRV_RUNNING` no element restarts it (62-64, 3580). That is why the second `hostapd` got no WPA2 BSS.

**Fix** (`0.22.0-t76`: written, host-tested, compiled for `mmcbr` and `sdiob` on the Pi 4; measured on the Pi 4, below; not run on the Zero 2 W): the start gate `cywfmWlApGateRun()` in `driver/cywfm_wlapgate.c` (tests in `tests/test_wlapcfg4.c`, 100 % of lines and branches), called from `cywfmApBegin()`. No start while the vap's interface is not up and running; no open restart of a BSS that ran with security until the interface has been down. Both move the vap to INIT through the give-up task without counting a failure.

**Measured on the Pi 4, run ap5** (`0.22.0-t76`, `mmcbr`, no client, [boards.md](boards.md#pi-4-access-point-without-a-client-run-ap5-0220-t76); logs `pi4-ap5-s2-kit.log`, `pi4-ap5-s2-syslog.txt`, `pi4-ap5-s3-kit.log`):

- With `debug` 0: first starts 5 of 5, repeat 5 of 5, an open BSS after `hostapd` stopped 0 of 10, `ap_bss_failed` 0 to 0.
- At each of the 10 stops the syslog has `BSS stopped`, `BSS not started: wlan0 is not up and running (net80211 dropped its stop)` and then `BSS not started: wlan0 to INIT`; `BSS not restarted open` 0 of 10. The last line is the give-up task's (`cywfmApGiveUpRun()`, `driver/cywfm_aptry.c` 113, read in source), so the pass lines below are one to three lines, not zero to two.
- With `debug` 1: 6 and 7 WPA2-PSK starts in two runs, none open. The kit's counts are unusable there: the starts took 24 s and 39 s, past its 20 s window, and the cause is not measured.
- Rows 1 and 2 (open from `ifconfig` alone) started 1 of 1 and twice on one vap 2 of 2, with no client to join.
- Not measured: the scans of a second board while `hostapd` is down, the Zero 2 W (where the defect was seen), and the defect itself on the Pi 4.

**Probe for the board session, done in part (above) [U]**: the `starts` row of section 11 with `debug` 0 and with 1, and a second board scanning right after each `hostapd` stop. Pass: `repeat 5 of 5`; no `BSS started` with `open` in the syslog; after each stop one `BSS stopped` followed by `BSS not restarted open` or `BSS not started: wlan0 is not up and running`, then `BSS not started: wlan0 to INIT` (measured: 10 of 10 stops had the second and the third line, none the first); `ap_bss_failed` unchanged; the scans list no row of the test network while `hostapd` is down. Rows 1 and 2 (an open access point from `ifconfig` alone) must still start and join.

### Lost up after a fresh load (run ap6, `0.22.1-t77`; fix not run)

**Measured** on the Zero 2 W (zero-ap6-runs.txt, run a1, start 1): 1 of 12 first `hostapd` starts after a fresh load gave no BSS. The log shows `radio up`, `radio down` 54 ms later, `BSS not started: wlan0 is not up and running`, `BSS not started: wlan0 to INIT` and then nothing, while `hostapd` printed `AP-ENABLED`. Read in the sources ([hostap-net80211.md](hostap-net80211.md), section 1.6): `hostapd`'s down landed while the start's SCAN was still queued, so net80211 discarded its INIT, and `hostapd`'s up landed while the vap was not yet back in INIT, so net80211 dropped it.

**Fix** (written, host-tested in `tests/test_wlapcfg5.c`; kernel side not compiled, not run): after each move of the access point vap into INIT, a check on net80211's task queue starts a vap whose interface is up but not running. It counts each such start in `hw.cywfm.ap_up_retries` and logs `is up but net80211 dropped its start (the vap was not in INIT): started again from INIT`.

**Probe [U]**: the `starts` row of section 11 on the Zero 2 W with a fresh load before each block (`ap -y -S wpa -W wpa2 -X starts -n 5`, `debug` 0), at least 6 blocks, so at least 30 first starts after a load. Read `hw.cywfm.ap_up_retries` before and after each block.

- Pass: `first N of N` in every block; for every rise of `ap_up_retries` the syslog has one `is up but net80211 dropped its start` line, followed by `BSS started: ..., WPA2-PSK` within the kit's limit; no `BSS started` with `open`; `ap_bss_failed` unchanged.
- The fix worked if a block shows a retry line and still passes. A failed first start with `to INIT` and no retry line means the vap was left in a state the check does not cover. Keep its syslog lines from `radio up` on.
- A retry line between a `hostapd` stop and the next start is a failure: after a stop the interface is down and the check must not start anything. The stop lines of `0.22.0` in this section must stay as they are.

## 13. Scan of TKIP and WEP networks, `ap_hide_live`, counters (runs ap3 and ap4, 2026-11-30)

**ap3** (Zero 2 W access point, Pi 5 station and observer, Pi 4 passive scanner; [boards.md](boards.md)). Measured:

- 5 of 5 WPA2 starts in each of two runs, `ap_bss_failed` 0 to 0, one wait line per start at most (section 11).
- The Pi 5 joined WPA2 after 13 s, ping 7 of 20. 3 kicks, `ap_kicks` 1 to 4.
- `ap_hide_live` 1 applied `closednet` on the running BSS with the client joined.
- The open BSS after a `hostapd` stop (section 12) was measured in the same run. `ctl_fw_errors` 0 to 0 over 20 `fw_get=counters/x` reads.
- Scans of the Pi 5 listed none of the TKIP-only (0 of 7), TKIP `nmode 0` (0 of 6), WEP-40 (0 of 8) or mixed-TKIP (0 of 8) networks: every record was refused with `no channel`.

Not run: K2 to K5 and K8.

**ap4, commit 13d4bd7** (the scan channel taken from the chanspec; Zero 2 W access point, Pi 5 observer with a fresh vap per scan). Measured:

- TKIP only, WEP-40 open and mixed TKIP/TKIP listed 3 of 3 each with `scan_refused` +0.
- A WPA-TKIP join 1 of 1 and a WEP-40 join 1 of 1, 3 s each, ping 18 of 20 each. So K2 and K3 ran once, in part: the join and 20 pings, not the rekey and ARP checks of K4 and K5.

Not run: 104-bit and shared-key WEP, a join to the mixed-TKIP network, TCP.
