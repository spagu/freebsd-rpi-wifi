# Access point mode: the net80211 side

Design for attaching the FullMAC access point of the chip to net80211's hostap mode without a kernel patch. The firmware commands are in [hostap-firmware.md](hostap-firmware.md) and [hostap-firmware-security.md](hostap-firmware-security.md); what `hostapd(8)` sends is in [hostap-net80211-hostapd.md](hostap-net80211-hostapd.md). Drafted on 2026-11-29 before any run; the sections that cite a run name it.

## Marks and sources

| Mark | Meaning |
| --- | --- |
| **[S]** | read in the sources. net80211: `/usr/src/sys/net80211` of the Pi on FreeBSD `15.1-RELEASE-p7` (`releng/15.1-n283696`); `hostap.c`, `node.c`, `proto.c`, `ioctl.c`, `output.c` mean `ieee80211_hostap.c` and so on; numbers are lines of that tree. Symbols checked with `nm /boot/kernel/wlan.ko` (`T` = exported; `sys/modules/wlan/Makefile` has `EXPORT_SYMS=YES`). OpenBSD: `sys/dev/ic/bwfm.c` (`master`) |
| **[R]** | in this repo, measured or already working on a board |
| **[U]** | unverified; the test that settles it is named |

## 0. Decision

The station-mode recipe carries over: net80211 keeps the vap, its state machine, the node table, the key slots and the interface `wlanN`; the firmware does everything that is a frame on the air ([net80211-design.md](net80211-design.md), section 1) **[R]**. In hostap mode no 802.11 management frame reaches `ieee80211_input()`, so `hostap_input()` and `hostap_recv_mgmt()` never run. The driver creates and removes the nodes itself from firmware events, with exported net80211 functions, and catches every management frame net80211 wants to send at `ic_send_mgmt`. One vap at a time, station or access point.

Rejected: synthesising authentication and association request frames from the events and feeding them to `ieee80211_input()`, as OpenBSD does (`bwfm_rx_auth_ind()` 2428, `bwfm_rx_assoc_ind()` 2467, `bwfm_rx_leave_ind()` 2535) **[S]**. FreeBSD's `hostap_recv_mgmt()` would re-judge a station the firmware already accepted: an association request without `IEEE80211_CAPINFO_ESS` is refused (`hostap.c` 2175), basic-rate and 11g checks (2190-2210), shared-key authentication expects the challenge exchange in net80211 (`hostap_auth_shared()` 989), an open authentication is refused while the vap's authmode is shared (`hostap_auth_open()` 918). The event data carries no capability or listen interval field ([hostap-firmware.md](hostap-firmware.md), section 4). Every refusal would leave the firmware and net80211 disagreeing about a station.

## 1. vap creation and the state machine

### 1.1 Capabilities

- Add `IEEE80211_C_HOSTAP` to `ic_caps`: `wlan_clone_create()` refuses a mode whose `ieee80211_opcap[]` bit is missing (`ieee80211_freebsd.c` 139, table in `ieee80211.c` 78-83), and `ieee80211_media_init` adds the `IFM_IEEE80211_HOSTAP` media entries only with it (`ieee80211.c` 1913), which `hostapd` sets (`bsd_init()`) **[S]**.
- Keep `IEEE80211_C_8023ENCAP` and `IEEE80211_C_WPA` **[R]**. Do not set `IEEE80211_C_DFS`: only with it does `ieee80211_vap_setup()` set `IEEE80211_FEXT_DFS` (`ieee80211.c` 632), and only with that flag does RUN on a DFS channel become CAC (`proto.c` 2841-2851) **[S]**. Do not set `IEEE80211_C_WME`, HT or VHT caps: those only shape frames net80211 would build itself.

### 1.2 `ic_vap_create` for `IEEE80211_M_HOSTAP`

`ieee80211_vap_setup()` calls `hostap_vattach()` (`hostap.c` 93-102), which installs `iv_newstate = hostap_newstate`, `iv_input`, `iv_recv_mgmt`, `iv_recv_ctl`, `iv_deliver_data = hostap_deliver_data`, `iv_recv_pspoll` **[S]**. `ieee80211_node_vattach()` allocates the AID bitmap for `iv_max_aid` (`node.c` 178-196) **[S]**. `cywfmWlVapCreate()` then:

- accepts `IEEE80211_M_STA` or `IEEE80211_M_HOSTAP`, still one vap;
- refuses `IEEE80211_CLONE_BSSID`, `IEEE80211_CLONE_MACADDR` and a `mac` other than `ic_macaddr` in hostap mode: `ieee80211_create_ibss()` makes the BSS node with `iv_myaddr` as BSSID (`node.c` 363-366), while the firmware's BSSID is the chip's own address **[S]**;
- wraps `iv_newstate` as today; leaves `iv_input`, `iv_recv_mgmt`, `iv_recv_ctl` (never called) and `iv_deliver_data` (not called, section 4) alone;
- installs `iv_key_set`/`iv_key_delete` as today (`cywfmKeysVap()`), and the ioctl wrapper of `wlanN` always in hostap mode (section 2.4);
- clears `IEEE80211_FEXT_INACT` in `iv_flags_ext` (inherited from `ic_flags_ext`, `ieee80211.c` 563; set at `node.c` 140): otherwise `timeout_stations()` probes idle stations with a null frame and then deauthenticates them (`node.c` 2420-2470) on net80211's clock, not the firmware's **[S]**; the data path also refreshes `ni_inact` (section 4), so `ifconfig wlan0 inact` stays harmless;
- keeps `iv_reset` at the default, so `ERESTART` turns into `ENETRESET`, a full restart (`ioctl.c` 3575-3583). `iv_reset` runs in the ioctl thread with no com lock held (`ioctl.c` 3665-3669, 3576-3577) **[S]**. One request is the exception. `IEEE80211_IOC_HIDESSID` on a running BSS can send `closednet` live and return 0, behind `hw.cywfm.ap_hide_live` (default 0; `cywfm_aplive.c`). Measured once in run ap3: the firmware applied `closednet` to a BSS that is up, and the client stayed joined with no restart. Beacon and probe response were not told apart;
- keeps `IEEE80211_FEXT_SCAN_OFFLOAD` (used only for an automatic channel, 1.4).

**A channel set right after `create ... country XX` (run ap5).** In 1 of 15 vap cycles on the Pi 4 (`0.22.0-t76`), `ifconfig wlan0 channel 6` run at once after `ifconfig wlan0 create wlandev cywfm0 wlanmode hostap country GB` failed with `unknown/undefined channel number 6`. The vap then had no fixed channel, the module logged `ap: no fixed channel` and `ap_bss_failed` went from 0 to 1. The module's `channels from the firmware`, `channel table from the firmware` and `country of the firmware: GB` lines carry the same second as the error (measured, `pi4-ap5-s5-syslog.txt` lines 150-157, `pi4-ap5-s5.out` line 74). What the sources show:

- The `country` ioctl runs `ieee80211_setregdomain()`: under the com lock it calls `ic_setregdomain`, then copies the table `ifconfig` computed into `ic_channels` (`ieee80211_regdomain.c` 409-451) **[S]**. `cywfm`'s hook may not sleep there, so it only records the code and queues the country task (`cywfmCountrySetRegdomain()`, `driver/cywfm_country.c`) **[S]**. Up to `0.22.2-t78` the ioctl returned before the task had talked to the firmware and rebuilt the table.
- `ifconfig wlan0 channel 6` reads the whole table with `IEEE80211_IOC_CHANINFO`, maps the number in user space and sends `IEEE80211_IOC_CURCHAN` (`set80211channel()`, `getchannel()`, `mapchan()` in `sbin/ifconfig/ifieee80211.c`; the error text is `mapchan()`'s) **[S]**. The kernel answers `CHANINFO` with a `copyout()` of `ic_nchans` and `ic_channels` and holds no lock while it does (`ieee80211_ioctl_getchaninfo()`, `ieee80211_ioctl.c` 140-150) **[S]**. A driver lock cannot close this, because `copyout()` may sleep and net80211 takes no lock there.
- Up to `0.22.1-t77`, `cywfmWlChannelsApply()` cleared `ic_channels` and then refilled it in place, under the com lock but in several passes (`memset`, two `ieee80211_add_channel_list_*()` calls, the wide filter). A `CHANINFO` read that ran during those passes saw an empty or partly filled table. Channel 6 is in both the table `ifconfig` computed for GB and the firmware's GB table, so this is the only moment in the sequence when it can be missing **[S]**. That the failed cycle hit this moment fits the log at one-second resolution. It is not proven.

The task builds the new table in a separate buffer outside the com lock. Under the lock it compares the new table with `ic_channels` (`cywfmWlChanTableCmp()`, `driver/cywfm_wlchan.c`, host-tested):

- When every byte is equal, nothing is written.
- Otherwise it writes the entries in one copy, then the count, then clears the old tail, so a reader never sees an empty table.
- The copy cannot hide a channel whose flags, frequency and number sit at the same index in both tables. Only a rewrite that adds, removes or moves entries still can.

The log line says which case happened (`channel table from the firmware: N channels, unchanged` / `same channels, new values` / `channels added, removed or moved`). The read-only counters `hw.cywfm.chan_table_writes` and `hw.cywfm.chan_table_moves` count rewrites and moving rewrites. Compiled: no (written on a host without a FreeBSD compiler); run: no.

**Why two rewrites per create.** On the Pi 4 every create after a load logged two `channel table from the firmware` lines, 47 channels and then 45, both `channels added, removed or moved`, with `chan_table_writes` 2 and `chan_table_moves` 2 before the channel set. The firmware said `US` at load and `GB` after the create (measured, `pi4-mon4-run.txt`). The sources explain the sequence **[S]**:

- Without `hw.cywfm.country` the driver leaves `ic_regdomain` at 0. `wlan_create()` calls `setdefregdomain()`, which finds regdomain and country unset and sends FCC/US with `setregdomain_cb()` (`sbin/ifconfig/ifieee80211.c` 6037-6070, 6082-6096). `country GB` is a callback that runs after the create (`set80211country()`, 2524-2544). So one `create ... country GB` sends two `IEEE80211_IOC_REGDOMAIN` requests, US then GB, and each queues the country task once.
- `setregdomain_cb()` builds its table from `IEEE80211_IOC_DEVCAPS`, which is the driver's `ic_getradiocaps` for the country in force, cut by `regdomain.xml` (`ifieee80211.c` 545-588; `ieee80211_ioctl.c` 717). The US request gets 31 channels: `fcc` has no 5 GHz band between 48 and 149 (`lib/lib80211/regdomain.xml` 61-75). The firmware's US list has 47 (11 B + 11 G + 25 A). The GB request is built from the US list: 11 + 11 at 2.4 GHz and 24 at 5 GHz. The firmware's GB list has 13 + 13 and 19 (C1 in `docs/hardware.md`). Each rewrite adds channels in the middle of a table sorted by frequency, so both are moves.
- `ic_setregdomain` runs under the com lock (`ieee80211_regdomain.c` 409-418) and cannot talk to the firmware. The ioctl that calls it holds no lock (`ieee80211_ioctl.c` 3665-3670, 2182-2216). Drivers that accept the table as given, such as `iwn(4)`, only check and flag the channels `ifconfig` passed (`iwn_setregdomain()`, `sys/dev/iwn/if_iwn.c` 2598-2618). Their `ic_getradiocaps` does not change with the country. Here it does, because the firmware decides per country, so `DEVCAPS` cannot answer for a country the firmware has not been told yet.
- net80211 sorts the table in place on every commit (`ieee80211_chan_init()`, `ieee80211.c` 211-212) and has no flag for "listed but not permitted" (`_ieee80211.h` 167-196: `NOHOSTAP` and `NOADHOC` cover one mode each). So a country that adds a channel below the highest one moves the entries above it, whoever writes the table.

**What the module does about it [S].** The window cannot be removed from the table, but it can be kept out of userland's sight:

- `wlanN`'s ioctl handler (`cywfmKeysIoctl()`, `driver/cywfm_keys.c`) is now on every vap. After an `IEEE80211_IOC_REGDOMAIN` set it waits for the country task (`cywfmCountryDrain()`, which may sleep, with no lock held). The `country` request and the default one inside `create` return only after the firmware has the country and `ic_channels` holds its final table. A later `ifconfig wlan0 channel 6` reads that table. A reader running in another process during the request can still see the copy.
- The task sorts its new table as net80211 does (`ieee80211_sort_channels()`) before it compares, so `ieee80211_chan_init()` then moves nothing.
- `cywfmWlChanTableCmp()` takes the identity mask net80211's lookups use: the flags under `IEEE80211_CHAN_ALLTURBO`, the frequency and the number (`ieee80211_find_channel()`, `ieee80211.c` 1769-1779). The `DFS` and `PASSIVE` marks `regdomain.xml` puts on 52-140 are values, not identity. A table whose entries stay in place and only grow or shrink at the end is `channels added or removed after the kept ones` and is not counted in `chan_table_moves`. Host-tested (`tests/test_wlchan.c`, including the US and GB tables above); compiled: no; run: no.

The driver still sends both countries on the first create after a load. It could skip the US request by claiming the firmware's country at attach, as it already does for `hw.cywfm.country` (`cywfmCountryAttach()`). That would also drop the FCC power limits `ifconfig wlan0` shows when no country is given. That change in behaviour is not made here.

**Board probe [U].** 20 creates with `country GB` (load, create, read, destroy, unload), with `chan_table_writes` and `chan_table_moves` read before the create and before the channel set:

- First create after a load: writes +2 and moves +2, as before (US, then GB). The two `channel table from the firmware` lines must come before the `create` command returns. In the kit's log, both kernel lines must be older than the next command's start stamp.
- A second create in the same load, if the kit does one: writes +1 and moves +0. `ic_regdomain` is GB by then, so there is no US request. The line reads `same channels, new values`, because the firmware's GB table and `regdomain.xml`'s ETSI table differ only in marks and power.
- `ifconfig wlan0 channel 6` right after the create: 0 of 20 `unknown/undefined channel number 6`, and 0 of 20 `channel 6 up` landing on another channel (`fw_get=chanspec` 0x1006 each time). If a failure comes back with the table lines already in the log, the cause is not the table, and this explanation is wrong.

With this change the kit needs no wait for the table line. Without it (a board on `0.22.2-t78` or older), the kit must wait for the `channel table from the firmware` line of each create before it sets a channel.

### 1.3 Frames net80211 builds

- **Beacons.** net80211 never transmits a beacon: a driver builds one with `ieee80211_beacon_alloc()` and sends it itself; the default `iv_update_beacon` is `null_update_beacon` (`proto.c` 391) **[S]**. `cywfm` calls neither; the firmware beacons. `ic_newassoc` may stay `NULL` (`node.c` 2849 tests it) **[S]**.
- **Probe, authentication and association responses** exist only as answers inside `hostap_recv_mgmt()`, which never runs.
- **Everything else** goes through `IEEE80211_SEND_MGMT()` = `ic->ic_send_mgmt` (`ieee80211_proto.h` 47-48; default `ieee80211_send_mgmt` set at `proto.c` 290) **[S]**: the disassociations of `sta_disassoc()` when the vap leaves RUN (`hostap.c` 105-113), `domlme()` for `hostapd`'s deauth (`ioctl.c` 1341-1364), the response and error of `ieee80211_node_join()` (`node.c` 2797, 2851), the inactivity deauth (`node.c` 2455-2466). A per-vap `iv_send_mgmt` is under `#if 0` (`ieee80211_var.h` 555-558) **[S]**, so the override sits on the com: `cywfmWlSendMgmt()` keeps the old pointer and chains to it for a station vap (behaviour unchanged, `ic_raw_xmit` still drops); for a hostap vap it records `DEAUTH`/`DISASSOC` of a station (and an association response with a non-zero status) as a firmware kick (2.3) and returns 0 without building a frame. `ieee80211_send_mgmt()` takes its own node reference (output.c 2694-2718), so the caller's reference is not touched **[S]**. Callers hold the com lock (newstate), run in a callout (inactivity) or in an ioctl: the hook only queues and never sleeps. OpenBSD's `bwfm_send_mgmt()` (2878) also only returns 0, and so cannot remove a station **[S]**.

### 1.4 INIT to RUN

1. Interface up: `ieee80211_init()` → `ieee80211_start_locked()` (`proto.c` 1977): the first vap up runs `ic_parent` (radio `UP`, `cywfm_wlan.c`) **[R]** and, on the next pass, a hostap vap goes to SCAN (`proto.c` 2042-2052) **[S]**.
2. `hostap_newstate(SCAN)` from INIT, RUN or CAC (`hostap.c` 214-246): with `iv_des_chan` set and not radar, `ieee80211_create_ibss(vap, iv_des_chan)` (223); else a scan (`ieee80211_check_scan_current()`) whose AP scanner (`ieee80211_scan_sta.c` 1891, `ap_end()` 1833) also ends in `create_ibss` (1870) **[S]**.
3. `ieee80211_create_ibss()` (`node.c` 351-458): a new BSS node at `iv_myaddr`, SSID from `iv_des_ssid[0]`, `ni_intval = ic_bintval`, `CAPINFO_PRIVACY` when `F_PRIVACY`, `ic_bsschan`, basic rates, then `ieee80211_sta_join1()` → `ieee80211_new_state(RUN, -1)` (933) **[S]**. `ieee80211_setcurchan()` queues `ic_set_channel` (`node.c` 842-848), a no-op in `cywfm` **[R]**.
4. `ieee80211_new_state_locked()` would turn RUN into CAC only with `FEXT_DFS` (1.1). `hostap_newstate(RUN)` (263-331) authorises `iv_bss` (330), so group-addressed traffic, which uses `iv_bss` (`node.c` 2058-2060), passes **[S]**.
5. **Every `ENETRESET`** (SSID, authmode, `APPIE`, beacon interval, DTIM, and through `iv_reset` WPA, WME, hidden SSID) runs `ieee80211_init()` again while up (`ioctl.c` 3578-3583): RUN → SCAN (all stations disassociated: `hostap.c` 192-196) → `create_ibss` → RUN **[S]**. Measured:
   - `ifconfig wlan0 hidessid` on a running BSS (step v6): the client was gone for about 10 s.
   - With `driver=bsd`, `ignore_broadcast_ssid` in the `hostapd` configuration does not reach the interface: the client's scan still showed the name (step v5, 1 of 1).
   - `hostapd` clears privacy and its element about 0.6 s before it takes the interface down (step s4t, read in the `hostapd` log). Clearing privacy restarts nothing. Removing the element and setting authmode `AUTO` each restart the BSS, and the restarted BSS came up open and stayed up after `hostapd` had gone (measured, section 1.5).
   - `hostapd` causes several restarts at start as well ([hostap-net80211-hostapd.md](hostap-net80211-hostapd.md)).

**What the driver does on each change** (`cywfmApNewState()`, from the `iv_newstate` wrapper, com lock held, net80211 task: it may drop the lock and send commands inline, as `cywfmAssocNewState()` does **[R]**):

| Change | Firmware | Host |
| --- | --- | --- |
| any → RUN | snapshot under the lock, then the start ([hostap-firmware.md](hostap-firmware.md), section 2), then every group or WEP key again | `cywfmIfSetRunning(sc, true, false)`; bump `apGen` |
| RUN → SCAN or INIT | the stop (same file, section 3) | `cywfmIfSetRunning(sc, false, false)`; bump `apGen`, so queued kicks for the old BSS are dropped. net80211 then disassociates and frees every node (`hostap.c` 175-179, 192-196; `node.c` 465 at INIT) |
| RUN → RUN | nothing (no change of BSS) | none |

The snapshot for any → RUN holds, under the lock: SSID and length from `iv_bss`, channel of `ic_bsschan`, `F_PRIVACY`, `F_WPA1`/`F_WPA2`, `ni_authmode` of `iv_bss`, a copy of `iv_rsn_ie` and of `iv_wpa_ie`, `F_HIDESSID`, `F_NOBRIDGE`, `ic_bintval`, `iv_dtim_period`, and the set group and WEP keys of `iv_nw_keys`. The driver drops the lock before it sends the start. It sends the keys again because the firmware drops WEP keys at `DOWN` (same file, step 13).

A start the firmware refuses is logged and a task moves the vap to INIT (the pattern of `cywfmAssocGiveUp()`) **[R]**; the carrier stays down. The first access point code refused 5 GHz 52-144 before any command; now the firmware's channel list and marks decide, and on a radar channel the driver follows the firmware's DFS status ([hostap-dfs.md](hostap-dfs.md)) **[U]**. The station hooks `cywfmAssocNewState()` and `cywfmLinkNewState()` are not called for a hostap vap.

### 1.5 Security removed from a running BSS: `hostapd` stopping

**Measured** on the Zero 2 W as access point, `hostapd` with WPA2-PSK (logs zero-ap3-a2-syslog.txt and zero-ap3-c2-lines.txt) **[R]**. When `hostapd` stops, the log shows `BSS stopped` and about 0.3 s later `BSS started: ..., open, ssid length 10`: 5 of 5 stops in a2, 1 of 1 in c2 (for example generation 6 stopped at 86493663 ms, generation 7 started at 86493962 ms). A scan from another board listed the network with capability `E` only and no RSN element. That BSS stays up: in a2 the next `BSS stopped` comes 11 to 12 s later, at the kit's `ifconfig wlan0 destroy` (`apStarts()` in `tools/hostap-scen.sh`), with a whole second `hostapd` run in between. That second `hostapd` on the same vap printed no wait line and no `BSS started`, 5 of 5 tries with `debug` 0; `ap_bss_failed` stayed 0.

**What `hostapd` does at exit** **[S]** (FreeBSD `releng/15.1`, `contrib/wpa`; `driver_bsd.c` is `src/drivers/driver_bsd.c`). `hostapd_interface_deinit_free()` (`src/ap/hostapd.c` 3421-3439) takes the BSS apart first and the driver last:

1. `hostapd_bss_deinit_no_free()` (814-821): stations flushed, then `hostapd_clear_wep()` → `hostapd_set_privacy(hapd, 0)` (737) → `IEEE80211_IOC_PRIVACY` 0 (`driver_bsd.c` 968-973).
2. `hostapd_free_hapd_data()` (456-479) → `hostapd_deinit_wpa()` (`src/ap/wpa_auth_glue.c` 1796-1820): privacy 0 again (1807), `hostapd_set_generic_elem(hapd, "", 0)` (1813-1814) → `IEEE80211_IOC_APPIE` with length 0 (`driver_bsd.c` 673-682), then `ieee802_1x_deinit()` → `hostapd_set_drv_ieee8021x(..., 0)` (`src/ap/ieee802_1x.c` 2658-2660) → `bsd_set_ieee8021x()` → `IEEE80211_IOC_AUTHMODE` `AUTO` (`driver_bsd.c` 570-573). `IEEE80211_IOC_WPA` is not set back to 0.
3. `hostapd_cleanup_driver()` → `bsd_deinit()` (`driver_bsd.c` 1120-1129) → `bsd_ctrl_iface(drv, 0)`: `SIOCSIFFLAGS` without `IFF_UP` (297-339).

**What net80211 does with it** **[S]** (`ioctl.c` and `proto.c` of the same tree):

- `IOC_PRIVACY` only clears `IEEE80211_F_PRIVACY` and restarts nothing (`ioctl.c` 2962-2969).
- `IOC_APPIE` with length 0 frees `iv_appie_wpa`, sets `iv_rsn_ie` and `iv_wpa_ie` to NULL and returns `ENETRESET` for a hostap vap (2392-2397, 2476-2507). `IOC_AUTHMODE` `AUTO` clears `F_WPA` and returns `ENETRESET` (2886-2896). On an up vap each `ENETRESET` runs `ieee80211_init()` (3578-3583): `ieee80211_start_locked()` sets `IEEE80211_FEXT_REINIT` and queues SCAN (`proto.c` 2045-2052); the task calls `iv_newstate(INIT)` itself and then queues the SCAN again (2571-2590); SCAN → `create_ibss` → RUN.
- While that `iv_newstate(INIT)` runs, `iv_nstate` is INIT and `IEEE80211_FEXT_STATEWAIT` is set, and `ieee80211_new_state_locked()` discards every request (2727-2745). `cywfm` sends its stop inside that call with the com lock dropped (`cywfmApEnd()`, `driver/cywfm_ap.c`; the stop plan starts with a 400 ms wait, `CYWFM_WL_AP_STOP_WAIT_MS`). `hostapd`'s next requests come within that window. The down goes `SIOCSIFFLAGS` (`ioctl.c` 3636-3644) → `ieee80211_stop_locked()` (`proto.c` 2098-2119): its INIT is discarded, but `IFF_DRV_RUNNING` is cleared and the parent goes down all the same. The REINIT task then queues its SCAN (2588), the vap goes back to RUN, and the driver's snapshot finds `F_PRIVACY` clear: `cywfmWlSecOf()` (`driver/cywfm_wlkey.c` 131-141) says open, and `cywfmApStart()` starts an open BSS with the interface down.

**Answer to "transient or legitimate open AP"**: neither. The open restart is not a short gap before the down, and the interface does not stay up: it goes down (no `IFF_UP`, no `IFF_DRV_RUNNING`) while the vap and the open BSS stay in RUN until something else stops them (the destroy, 11 s later in a2). An access point configured open would not run with its interface down either.

**Why the second `hostapd` gets no WPA2 BSS** **[S]**: `bsd_init()` takes the interface down only when `IFF_UP` is set (`driver_bsd.c` 1098-1100, 318-319), and it is already clear. `bsd_set_ieee8021x()` sets WPA and authmode and brings the interface up (580-591), but `SIOCSIFFLAGS` with `IFF_UP` starts a vap only from INIT (`ioctl.c` 3624-3635); this one is in RUN, so `IFF_DRV_RUNNING` stays clear. Every later `ENETRESET`, `hostapd`'s element among them, restarts only under `IS_UP_AUTO()`, which needs `IFF_DRV_RUNNING` (`ioctl.c` 62-64, 3580). Nothing restarts, and the open BSS stays on the air while `hostapd` believes it serves WPA2. Whether the down falls inside the window is timing: with `debug` 1 the repeat did start, which fits a down that arrived after the window; the logs on disk do not show it **[U]**.

**The fix** (`0.22.0-t76`: written, host-tested, compiled for `mmcbr` and `sdiob` on the Pi 4; **measured on the Pi 4** in run ap5, below; not run on the Zero 2 W): `cywfmApBegin()` asks `cywfmWlApGateRun()` (`driver/cywfm_wlapgate.c`, kernel-independent, `tests/test_wlapcfg4.c`) before every start:

| Inputs | Answer | Driver |
| --- | --- | --- |
| vap's ifnet not up and running (`IFNET_IS_UP_RUNNING()`) | `DOWN` | no command; line `BSS not started: wlan0 is not up and running`; the give-up task moves the vap to INIT |
| a start with security took since the ifnet was last down ("held"), and the snapshot is open | `HOLD` | no command; line `BSS not restarted open`; the give-up task moves the vap to INIT |
| anything else (open from the start, secured to secured, privacy and flags set with no element yet) | `START` | as before: the plan, its waits (`NO_SSID`, `NO_IE`) and its refusals |

`cywfmWlApGateHeld()` keeps the hold: a start that took sets it to "not open"; a move out of RUN (`cywfmApEnd()`, every path: slot 0 and the second interface) keeps it while the ifnet is up and running, a restart, and clears it with the ifnet down, an explicit stop. Attach and detach clear it. Neither answer is counted in `ap_bss_failed`. With the vap in INIT, the next `ifconfig wlan0 up` or `hostapd` start brings it up from INIT, which sets `IFF_DRV_RUNNING`, so `hostapd`'s element restarts it secured again.

No tunable: an open network carrying the SSID of a WPA2 network that nobody configured is a bug. The case that changes on purpose is an administrator switching security off on a running access point (`ifconfig wlan0 -wepmode`, or a `hostapd` reload to an open configuration): the BSS stops and stays stopped until `ifconfig wlan0 down` and `up`. An access point brought up open is never held. No new lock (`cywfmApHeld` lives with `cywfmApStarted`, net80211's task only), no sleep under a mutex, one line per held or dropped start.

**Measured on the Pi 4, run ap5** (`0.22.0-t76`, `mmcbr`, WPA2-PSK, `debug` 0, no client; logs `pi4-ap5-s2-kit.log`, `pi4-ap5-s2-syslog.txt`) **[R]**: 5 fresh vaps, each with a first `hostapd` start, its stop, a repeat start and its stop.

- First starts 5 of 5, repeat starts 5 of 5. No open BSS after any of the 10 stops (0 of 10). `ap_bss_failed` 0 to 0.
- At each of the 10 stops the log has three lines: `BSS stopped`, `BSS not started: wlan0 is not up and running (net80211 dropped its stop)` and `BSS not started: wlan0 to INIT`. `BSS not restarted open` appeared 0 of 10, so only the first row of the table fired, never `HOLD`.
- The third line is the give-up task's: `cywfmApGiveUpRun()` prints it when the vap is moved to INIT (`driver/cywfm_aptry.c` 113, read in source). The table's `DOWN` row says the task runs, so the line comes with every `DOWN`.
- With `debug` 1 the runs held 6 and 7 WPA2-PSK starts and no open BSS. The kit's counts were unusable there because the starts took 24 s and 39 s, longer than the kit's 20 s window. The cause of the delay is not measured.
- The defect itself was measured only on the Zero 2 W (run ap3). On the Pi 4 the log shows the gate stopping the start, not what the module would have done without it.
- Not run: a client, a scan from another board, the Zero 2 W.

**Expected lines at a `hostapd` stop after the fix** (the measured set above has the third line too): one `BSS stopped`, then zero to two `BSS not restarted open` (one per restart that lands while the interface is up) or one `BSS not started: wlan0 is not up and running` (when net80211 dropped the down), and no `BSS started` with `open`. The next `hostapd` start prints what a first start prints (section 11 of [hostap-test-plan.md](hostap-test-plan.md)) and ends in `BSS started: ..., WPA2-PSK`.

**Board probe** (done on the Pi 4 without a scan from a second board; the Zero 2 W is open **[U]**): the `starts` row of [hostap-test-plan.md](hostap-test-plan.md), section 11, once with `hw.cywfm.debug` 0 and once with 1, and a scan from a second board started right after each `hostapd` stop. Pass: `repeat 5 of 5`, no `BSS started` line with `open` in the run's syslog, `ap_bss_failed` unchanged, no row of the test network in the scans while `hostapd` is down. An open access point brought up with `ifconfig` alone (rows 1 and 2 of section 3) still starts and joins.

### 1.6 An interface-up net80211 drops: no BSS after a fresh load

**Measured** on the Zero 2 W as access point, `0.22.1-t77`, `debug` 0, run ap6 (zero-ap6-runs.txt, run a1, start 1, lines 32-35 and 204-216) **[R]**. In 1 of 12 first `hostapd` starts after a fresh load the BSS did not start: `radio up at 100201231 ms`, `radio down at 100201285 ms` (54 ms later), `BSS not started: wlan0 is not up and running (net80211 dropped its stop)`, `BSS not started: wlan0 to INIT`, then nothing until the kit stopped `hostapd` after 8 s. `hostapd` printed `AP-ENABLED`; no error reached it. The repeat start on the same vap worked.

**The mechanism** **[S]** (FreeBSD `releng/15.1`; `proto.c` and `ioctl.c` as in section 1.5, `driver_bsd.c` and `hostapd.c` as `src/drivers/driver_bsd.c` and `src/ap/hostapd.c`):

1. The kit's `ifconfig wlan0 inet` brings the fresh vap up (`if_ethersubr.c` 1154-1164 calls `if_init`, which is `ieee80211_init()`). As the first vap up, `ieee80211_start_locked()` sets `IFF_DRV_RUNNING` and queues the parent task (`proto.c` 2003-2011); the driver's `ic_parent` sends `UP` and calls `ieee80211_start_all()` (`cywfmWlParent()`, `driver/cywfm_wlan.c`), which sets `IEEE80211_FEXT_REINIT` and asks for SCAN (`proto.c` 2045-2052).
2. Until the task has run that SCAN, `iv_nstate` still reads INIT and `IEEE80211_FEXT_STATEWAIT` is set: the REINIT pass sets `iv_nstate` to INIT (2577) and queues the SCAN again (2588) with the flag set (2899). `ieee80211_new_state_locked()` discards every request in that state (2727-2744).
3. `hostapd` takes the interface down in `bsd_init()` (`driver_bsd.c` 1098-1100 → `bsd_ctrl_iface(drv, 0)`, 297-339). The ioctl calls `ieee80211_stop_locked()` (`ioctl.c` 3636-3643): its INIT is discarded by step 2, but `IFF_DRV_RUNNING` is cleared and the parent goes down all the same (`proto.c` 2107-2116), which is the `radio down` 54 ms after `radio up`.
4. The SCAN runs, `create_ibss` asks for RUN, and the start gate (section 1.5) finds the interface down: `BSS not started: wlan0 is not up and running`. The give-up task is queued.
5. `hostapd` sets the SSID (`hostapd.c` 1568) and brings the interface up in `bsd_set_ieee8021x()` (`driver_bsd.c` 591, through `ieee802_1x_init()`, `hostapd.c` 1645). `SIOCSIFFLAGS` with `IFF_UP` starts the vap only when `iv_state` is INIT (`ioctl.c` 3631-3635). The vap is in RUN until the give-up task's INIT has run, so the up is dropped: `IFF_UP` set, `IFF_DRV_RUNNING` clear.
6. The give-up task moves the vap to INIT (`to INIT`, line 214). Nothing starts it again: every later `ENETRESET`, `hostapd`'s element among them, restarts only under `IS_UP_AUTO()`, which needs `IFF_DRV_RUNNING` (`ioctl.c` 62-64, 3580).

**Which driver step widened the window, and why a fresh load.** Not the 400 ms wait of the BSS stop: no BSS had started, and the log has no `BSS stopped` before the failure. The 400 ms itself comes from Linux (`brcmf_cfg80211_stop_ap()`, [hostap-firmware.md](hostap-firmware.md) section 3, step 1), not from a measurement here, and it is left alone. The log order points at the country task, at one-second resolution **[R]**, and the cause is inferred, not proven **[U]**:

- Step 2's window is how long the queued SCAN waits on net80211's task queue. Ahead of it sits the multicast task (`multicast filter: 1 groups ... at 100201265 ms`, 34 ms after `radio up`, line 207). Firmware commands go one at a time through the control slot (`driver/cywfm_poll.c`, lock order, `sc->pollMtx`). On the fresh load the country task was sending its own commands at the same moment (`channels from the firmware`, `channel table from the firmware: 22 channels`, `country of the firmware: US`, lines 205-208).
- Step 5's window is how long the give-up task waits. It runs on `taskqueue_thread`, the same queue as the country task (`cywfmCountrySetRegdomain()`, `driver/cywfm_country.c`), and that queue ran the country task a second time first (lines 211-213, then `to INIT` at 214).
- In the next start of the same run (start 2, lines 235-243) the channel table was written before `radio up`, and the first RUN came before `hostapd`'s down (`waits: SSID not set yet`, `to INIT`, then `radio down`). The two passes of the country task on a fresh load are the only difference the log shows.

The race does not need the country task. Any delay of the queued SCAN or of the INIT that leaves the vap outside INIT when `hostapd`'s up lands gives the same result. A down whose INIT is queued behind a RUN, followed by an up before that INIT has run, is a second way to reach it.

**Options weighed.**

- (a) Shorten or reorder the driver's stop: there is no driver stop on this path. The windows belong to net80211's task queue and to the order of `hostapd`'s ioctls.
- (c) Nothing in the driver, only a workaround in the kit: possible (`ifconfig wlan0 down` and `up` after `hostapd` has started), but every user of `hostapd` would need it.
- (b) **Chosen.** After the vap has entered INIT, the driver checks whether its interface is up but not running and starts it the way the lost ioctl would have. net80211 does the same in `ieee80211_resume_all()`: under the com lock, `!IFNET_IS_UP_RUNNING()` and a flag lead to `ieee80211_start_locked(vap)` (`proto.c` 2176-2190). `ieee80211_start_locked()` is declared in `ieee80211_proto.h` 352 and is not static (`proto.c` 1977). `ieee80211_new_state()` alone would not do: it does not set `IFF_DRV_RUNNING` and does not bring up the parent.

**The change** (written, host-tested; kernel side not compiled, not run). `cywfmApEnd()` runs for every move of the hostap vap out of RUN or into INIT, inside net80211's task with the com lock held, and the REINIT pass is one of these moves. It queues a retry check on net80211's own task queue (`ieee80211_runtask()`, `cywfmApRetryQueue()`, `driver/cywfm_aptry.c`), so the check runs after that transition. The check holds the vap with `cywfmWlVapHoldAp()` (`cywfmWlSx` shared, then the com lock: the order of the give-up task and of `driver/cywfm_aplive.c`). It reads the vap and asks `cywfmWlApGateRetry()` (`driver/cywfm_wlapgate.c`, host-tested in `tests/test_wlapcfg5.c`):

| Input | Start again when |
| --- | --- |
| the slot still holds the hostap vap | yes (no destroy, no unload) |
| `iv_state` INIT, `iv_nstate_n` 0 | yes |
| `IFF_UP` | set |
| `IFF_DRV_RUNNING` | clear |
| `IEEE80211_FEXT_RESUME` | clear (net80211 resumes a suspended vap itself) |

If all five hold, the check calls `ieee80211_start_locked()`, adds one to `hw.cywfm.ap_up_retries` and prints one line: `cywfm: ap: wlan0 is up but net80211 dropped its start (the vap was not in INIT): started again from INIT`. The start sets `IFF_DRV_RUNNING`, so the check cannot fire again until a new down clears it. There is no loop, and there are at most as many retries as downs. A check already queued covers the next move too (one `struct task`).

What it leaves as it was, as the model in `tests/test_wlapcfg5.c` checks (100 % of the lines and branches of `cywfm_wlapgate.c`):

- `hostapd` stopping (section 1.5): the interface is down, so `IFF_UP` is clear and no retry runs. There is no BSS and none open. The `HOLD` case happens with the interface up and running, and no retry runs there either. The tests of `tests/test_wlapcfg4.c` pass unchanged.
- The REINIT pass of an `ENETRESET`: the check runs before the queued SCAN (`iv_nstate_n` 1) with `IFF_DRV_RUNNING` set, so it does nothing.
- Vap destroy: `cywfmWlVapDelete()` clears the slot under `cywfmWlSx` before `ieee80211_vap_detach()`, so a check queued behind the destroy's INIT finds no vap.
- Unload: `ieee80211_ifdetach()` destroys the vaps first and then frees the task queue, whose thread runs what is still queued before it exits (`subr_taskqueue.c` 827-839). Such a check finds no vap. `cywfmApTryDetach()` has nothing to drain.
- A down that ends the burst: `IFF_UP` clear, no BSS.

No tunable: an interface that the administrator brought up, net80211 marks not running and nothing ever starts is a bug, and the fix only does what the dropped ioctl would have done. No new lock, nothing sleeps under a mutex (`ieee80211_start_locked()` only queues the parent task), and there is no log line on the data path.

**Board probe [U]**: [hostap-test-plan.md](hostap-test-plan.md), section 12, "Lost up after a fresh load".

## 2. Stations

### 2.1 Join: from `ASSOC_IND` or `REASSOC_IND`

Context: the event dispatch task of `cywfm_events.c`, its own thread; the poll thread only queues the event **[R]**. No com lock held. The task holds the vap with `cywfmWlVapHold()` (`cywfmWlSx` shared), so the vap cannot go; lock order stays `cywfmWlSx` before the com lock, as in `cywfmLinkTick()` **[R]**, and nothing under the com lock may take `cywfmWlSx`. `ieee80211_node_join()` and `ieee80211_node_leave()` take the com lock themselves (`node.c` 2805, 2998) and allocate with `M_NOWAIT` **[S]**: they are called directly from the task, nothing more needs deferring.

`cywfmApJoin(sc, vap, mac, ies, len, reassoc)`:

1. Check the event: status 0, the BSS of the current `apGen` and the vap in RUN (read under the com lock, then drop it).
2. Walk the elements with `cywfmWlApIes()` (kernel-independent, section 6): every length inside the buffer, minimum lengths (vendor 4, RSN 2, rates 1); offsets of supported rates, extended rates, RSN, WPA (`00:50:f2` type 1), WME (type 2), HT capabilities. A bad walk: kick the station, stop. Needed because `ieee80211_ies_expand()` trusts lengths ("The data blob is assumed to be well-formed", `node.c` 1153-1156) **[S]**.
3. An existing node for the address (`ieee80211_find_vap_node()`): `ieee80211_node_leave()` and `ieee80211_free_node()` first, so a reassociation starts clean (`RTM_IEEE80211_LEAVE`, then `JOIN`).
4. `ni = ieee80211_dup_bss(vap, mac)` (`node.c` 1542-1557): `ieee80211_alloc_node()` (1423: one reference, the table's, `initref` 1441, `add_node_nt` 1462, `ni_inact` set 1453-1454), then `copy_bss()` (340-348: `ni_authmode`, `ni_txpower`, `ni_vlan`), `ni_bssid`, `ieee80211_node_set_chan()` (rates of the channel). Do **not** free this reference after the join: it is the table's.
5. Rates: with a supported-rates element, `ieee80211_setup_rates(ni, rates, xrates, IEEE80211_F_DOSORT | IEEE80211_F_DOFRATE | IEEE80211_F_DONEGO | IEEE80211_F_DODEL)` (`ieee80211_input.c` 425), the flags of `hostap.c` 2190-2192; a basic-rate mismatch in the result is ignored (the firmware has accepted). Without one, the channel's rates stay.
6. `ni_capinfo = IEEE80211_CAPINFO_ESS | IEEE80211_CAPINFO_SHORT_SLOTTIME | IEEE80211_CAPINFO_SHORT_PREAMBLE`, plus `PRIVACY` when the vap has it: the real field is not in the event. With the short bits set, `ieee80211_node_join_11g()` (`node.c` 2711-2760) does not switch the vap to long slot or Barker preamble; whatever is set, `ieee80211_node_leave_11g()` undoes it with the same fields **[S]**. `ni_intval` stays 0 (net80211 does no power save, section 4).
7. `ieee80211_ies_init(&ni->ni_ies, ies, len)` (1120) and `ieee80211_ies_expand(&ni->ni_ies)` (1159): sets `ni_ies.rsn_ie`, `wpa_ie`, `wme_ie`, `htcap_ie`, as `hostap.c` 2292-2298 does for a real request. **This is where `IEEE80211_IOC_WPAIE` finds the station's RSN element** (`ioctl.c` 154-205) for `hostapd` **[S]**.
8. `ni->ni_flags |= IEEE80211_NODE_ASSOCID`, as `hostap_auth_open()` does: no unicast leaves for the node until it has an AID (`output.c` 412-421) **[S]**. No `IEEE80211_NODE_AREF`: no extra reference was taken.
9. Open network or static WEP (`F_WPA` clear and authmode not 802.1X): `ieee80211_node_authorize(ni)` (`node.c` 232), as `hostap_auth_open()` does for authmode other than 802.1X **[S]**. WPA: the node stays unauthorised until `MLME_AUTHORIZE`.
10. `ieee80211_node_join(ni, reassoc ? IEEE80211_FC0_SUBTYPE_REASSOC_RESP : IEEE80211_FC0_SUBTYPE_ASSOC_RESP)` (`node.c` 2780-2860): AID from the bitmap (`ni_associd = aid | 0xc000`, `iv_sta_assoc++`), `node_join_11g`, `ieee80211_node_setuptxparms()`, `ieee80211_ratectl_node_init()`, the response through `ic_send_mgmt` (swallowed), `ieee80211_notify_node_join()` → `RTM_IEEE80211_JOIN` (`REJOIN` for a reassociation) **[S]**. With all AIDs taken it sends the response with `IEEE80211_STATUS_TOOMANY` and leaves the node (2798-2800): the hook kicks the station in the firmware.

**What a join logs (compiled for `mmcbr` and `sdiob` on the Pi 4 in `0.22.2-t78`, not run).** Two lines, `station joined: aid, stations, security, authorised or waiting` and `join request: rates, element bytes, elements`. Before the split it was one line of up to about 170 characters.

The arm64 kernel buffers `printf()` output in `PRINTF_BUFR_SIZE` 128 bytes (`sys/arm64/conf/std.arm64` 56) and hands out each full buffer at once (`putbuf()` flushes at 2 bytes left or at a newline, `sys/kern/subr_prf.c` 454-475 of releng/15.1). A longer line leaves in pieces, and another thread's line can come between them **[S]**. Measured: in run ap6 the `hostapd unauthorised a station` line came right after `...waiting for h` in 14 of 14 join lines read, the rest of the join line on a line of its own (zero-ap6-runs.txt). Each line now stays under 126 characters; the AID and the station count are at most 2007, so the longest join line is 98 characters and the longest request line 106.

Not done: `ieee80211_deliver_l2uf()` (the 802.11F layer-2 update frame for bridges) is `static` (`nm`: `t`) **[S]**; a bridge learns the station from its first frame instead. The AID net80211 gives is its own, not the firmware's: `ifconfig wlan0 list sta` shows net80211's **[U]** whether they ever agree.

### 2.2 Leave: from `DEAUTH_IND`, `DISASSOC_IND`, `DEAUTH`, `DISASSOC`

`cywfmApLeave(sc, vap, mac)` in the same task: `ni = ieee80211_find_vap_node()` (+1); no node (already removed, for instance after our own kick): nothing. Else, if `ni != vap->iv_bss`, `ieee80211_node_leave(ni)` (`node.c` 2971-3020: authenticator, AID cleared, `iv_sta_assoc--`, `leave_11g`, `ieee80211_sta_leave()` → `ic_node_cleanup` (removes the pairwise key, `iv_key_delete` → a `wsec_key` removal that may fail harmlessly) and `RTM_IEEE80211_LEAVE`, then `node_reclaim()` drops the table reference, 2238-2265), then `ieee80211_free_node(ni)` (−1). This is the reference pattern of `setmlme_dropsta()` and `domlme()` (`ioctl.c` 1341-1395) **[S]**.

### 2.3 Kick: host-initiated removal

`ic_send_mgmt` (1.3) puts `{address, reason, apGen}` into a small queue under a leaf mutex (the shape of the key queue in `cywfm_keys.c` **[R]**) and enqueues a task; the task sends `SCB_DEAUTHENTICATE_FOR_REASON` (201) built by `cywfmWlScbVal()` **[R]**, skipping entries of an older `apGen`. net80211 removes the node itself right after (`domlme()`, `sta_disassoc()`); the firmware's later `DEAUTH` event then finds no node.

### 2.4 Authorisation

**`UNAUTHORIZE` at every join.** `hostapd`'s 802.1X state machine enters `DISCONNECTED` for each new station and closes the port there (`setPortUnauthorized()`, `eapol_auth_sm.c` 234 of releng/15.1), which reaches the driver as `MLME_UNAUTHORIZE` (`ieee802_1x_set_authorized()` → `hostapd_set_authorized()`, `ieee802_1x.c` 123; `bsd_set_sta_authorized()`, `driver_bsd.c` 1147-1149) **[S]**. Run ap6 logged it after every WPA2 join (zero-ap6-runs.txt). It is expected and says nothing, so `cywfm: ap: hostapd unauthorised a station` is logged only with `hw.cywfm.debug` 1; `authorised` is still logged. Not compiled.

`MLME_AUTHORIZE`/`UNAUTHORIZE` change only `IEEE80211_NODE_AUTH` and `ni_inact_reload` (`node.c` 232-256, `ioctl.c` 1466-1486); no driver method is called **[S]**. The data path reads the flag (section 4). If the WPA2-PSK board test shows that the firmware wants `SET_SCB_AUTHORIZE` (121) ([hostap-firmware.md](hostap-firmware.md), section 5, **[U]**), the wrapper of `wlanN`'s ioctl handler (the mechanism of `cywfmKeysIoctl()`, run on the Zero 2 W for the 802.11w group key, [net80211-design.md](net80211-design.md) section 9 **[R]**) lets `ieee80211_ioctl()` run first and, on success of an `IEEE80211_IOC_MLME` set with `im_op` `AUTHORIZE` or `UNAUTHORIZE`, queues 121 or 122 for `im_macaddr`. No privilege check of its own: net80211's has passed.

## 3. hostapd

See [hostap-net80211-hostapd.md](hostap-net80211-hostapd.md): every request with its handler, the routing socket messages, EAPOL in both directions, and a WPA2 join end to end. The points that shape the driver: the security `hostapd` wants reaches net80211 only as the RSN element in `iv_appie_wpa`/`iv_rsn_ie` (the cipher requests are compiled out), keys arrive through `iv_key_set` with the station's address, removals through `ic_send_mgmt`, authorisation through no hook at all, and `hostapd` reads the station's element from `ni_ies` after `RTM_IEEE80211_JOIN`.

## 4. Data path

### 4.1 Receive

`cywfmDataInput()` keeps its header checks; for a hostap vap it hands the packet to `cywfmApInput()` (inside the network epoch, no lock held, poll thread):

1. Group-addressed source: drop.
2. `ni = ieee80211_find_vap_node(&ic->ic_sta, vap, eh->ether_shost)` (node table mutex): none → drop, new counter `rx_drop.no_node`. A data frame may overtake its `ASSOC_IND`, which waits in the event task: the first DHCP request may be lost and is resent **[U]** how often.
3. `cywfmWlApRxPass(authorised, eapol)`: an authorised node passes everything, an unauthorised one EAPOL only (`rx_drop.port`), the rule of `hostap_input()` 757-786 **[S]**.
4. `ni->ni_inact = ni->ni_inact_reload` (as `hostap.c` 509), `ni_stats.ns_rx_data`, `ns_rx_bytes` (for `IEEE80211_IOC_STA_STATS`).
5. `ieee80211_vap_deliver_data(vap, m)` (`ieee80211_freebsd.c` 1253-1260), as in station mode **[R]**; `ieee80211_free_node(ni)`.

**Intra-BSS bridging.** `hostap_deliver_data()` bridges in the host when `IEEE80211_F_NOBRIDGE` is clear: it copies group frames back out and sends unicast for an authorised station straight back (`hostap.c` 377-416) **[S]**. If the firmware also forwards (`ap_isolate` 0, [hostap-firmware.md](hostap-firmware.md), section 6), group frames would reach the stations twice. Design: the firmware bridges; `cywfm` maps `F_NOBRIDGE` (`ifconfig wlan0 -apbridge`) to `ap_isolate` 1 at BSS start and bypasses `hostap_deliver_data()`. Fallback if the firmware does not forward: `ap_isolate` 1 always and `vap->iv_deliver_data(vap, ni, m)` instead of step 5, which keeps the stock bridge. The probe of section 7 decides.

### 4.2 Transmit

`ieee80211_start_pkt()` already finds the node: group-addressed → `iv_bss`; unicast → the station's node, none → dropped (`node.c` 2041-2083, `output.c` 401-416) **[S]**. `cywfmWlTransmit()` adds for a hostap vap `cywfmWlApTxPass(ni == iv_bss, authorised, M_EAPOL)`: a unicast frame other than EAPOL to an unauthorised station is dropped (`tx_drop.port`), because with `C_8023ENCAP` net80211 does no such check **[S]**. Per-node `ns_tx_data`, `ns_tx_bytes`. The 802.3 frame then goes to the existing queue; the firmware picks the station by destination address ([hostap-firmware.md](hostap-firmware.md), section 6).

- **Power save.** net80211 queues for a sleeping station only when `IEEE80211_NODE_PWR_MGT` is set (`output.c` 136-152), which only `ieee80211_node_pwrsave()` sets from received 802.11 frames: never here. `iv_set_tim` is never called. Nothing to switch off; the firmware buffers **[U]**.
- **Aggregation.** No HT caps: `IEEE80211_NODE_AMPDU_TX` is never set, no ADDBA is built (`output.c` 202-205) **[S]**.
- **Key gate.** The pairwise-key gate of `cywfm_ifnet.c` is one for all stations **[R]**: a key for one station holds every station's new packets until it is in the chip (at most `CYWFM_KEY_DRAIN_MS`, 200 ms). Accepted for WPA2-PSK.

## 5. WEP in hostap mode

- **From `ifconfig`:** `wepmode on` (`IEEE80211_IOC_WEP`) sets `F_PRIVACY`; `wepkey n:...` (`IEEE80211_IOC_WEPKEY`) fills `iv_nw_keys[n-1]` and calls `iv_key_set`, which already queues WEP group slots with the primary flag on `iv_def_txkey` **[R]** (`cywfm_keys.c`); `weptxkey` changes `iv_def_txkey` with no hook; `authmode open|shared|auto` sets `ni_authmode` of `iv_bss` and restarts (`ioctl.c` 2858-2896) **[S]**. `authmode open` clears `F_PRIVACY` (`ioctl.c` 2877-2878), so `wepmode on` must come after it, as in station mode ([net80211-design.md](net80211-design.md), section 8) **[R]**.
- **At BSS start:** `cywfmWlSecOf()` gives WEP; `SET_AUTH` 0, 1 or 2 from `ni_authmode`; all WEP keys again after `UP`, the transmit key primary (security file) **[U]** on this firmware.
- **Stations:** authorised at join (2.1 step 9); shared-key challenge and response run in the firmware; `AUTH_IND` (4) is logged with its `auth_type`.
- **From `hostapd`** (`wep_key0` without WPA): `set_privacy`, `set_key` with `WPA_ALG_WEP`, broadcast address and index → `iv_nw_keys[index]` (`ioctl.c` 1205-1212), and `set_ieee8021x` disabled → `AUTHMODE AUTO` (`driver_bsd.c` 570-573) **[S]**: `hostapd`'s `auth_algs` never reaches net80211, the firmware runs open and shared together.

## 6. Proposal

### 6.1 New files

| File | Kernel | Responsibility | Exports |
| --- | --- | --- | --- |
| `driver/cywfm_wlap.c`, `.h` | no, host-tested in `tests/test_wlap.c` (as `cywfm_wlkey.c`) | element walk of an association request; pass rules; firmware settings of a BSS start from the vap's values (reusing `cywfmWlSecOf()`, `cywfmWlRsnSecurity()`, `cywfmWlSecurity()`, `cywfmWlChanspec()`, `cywfmWlSsidJoinParams()`); channel allowed; event kind | `cywfmWlApIes()`, `cywfmWlApRxPass()`, `cywfmWlApTxPass()`, `cywfmWlApConfig()`, `cywfmWlApChanOk()`, `cywfmWlApEventKind()` (join, rejoin, leave, log only) |
| `driver/cywfm_ap.c` | yes | BSS lifecycle: snapshot, start, stop, keys again, `apGen`, give-up task | `cywfmApNewState()`, `cywfmApAttach()`, `cywfmApDetach()`, `cywfmApGen()` |
| `driver/cywfm_apsta.c` | yes | stations: events to nodes, kick queue and task, authorisation request | `cywfmApEvent()`, `cywfmApSendMgmt()`, `cywfmApAuthorize()`, `cywfmApStaAttach()`, `cywfmApStaDetach()` |
| `driver/cywfm_apdata.c` | yes | receive and transmit checks of 4.1 and 4.2, node statistics | `cywfmApInput()`, `cywfmApTxAdmit()` |

### 6.2 Changes in existing files

| File | Function | Change |
| --- | --- | --- |
| `cywfm_wlan.c` | `cywfmWlAttach()` | `IEEE80211_C_HOSTAP`; after `ieee80211_ifattach()` keep `ic_send_mgmt`, set `cywfmWlSendMgmt`; `cywfmApAttach()`, `cywfmApStaAttach()` (detach likewise) |
| `cywfm_wlan.c` | `cywfmWlVapCreate()` | accept hostap, refuse other addresses, clear `FEXT_INACT` (1.2) |
| `cywfm_wlan.c` | `cywfmWlNewState()` | hostap: `cywfmIfSetRunning(sc, RUN, false)`, `cywfmApNewState()`; station: as today |
| `cywfm_wlan.c` | `cywfmWlTransmit()` | `cywfmApTxAdmit()` for a hostap vap |
| `cywfm_datapath.c` | `cywfmDataInput()` | hostap vap: `cywfmApInput()` after the header checks |
| `cywfm_event.h`, `cywfm_event.c` | defines, `cywfmEventName()` | `AUTH_IND` 4, `ASSOC_IND` 8, `REASSOC_IND` 10, `MIC_ERROR` 17, `AP_STARTED` 64, `DFS_AP_STOP` 65, `DFS_AP_RESUME` 66 |
| `cywfm_evhandlers.c` | `cywfmEvTable`, `cywfmEvAssoc()` | the new events; 5, 6, 11, 12, 16 go to `cywfmApEvent()` when the vap is hostap |
| `cywfm_assoc.c` | `cywfmAssocEvent()` | return at once for a hostap vap; `cywfmAssocWepKeys()` moves to `cywfm_keys.c` for both users (no second copy) |
| `cywfm_keys.c` | `cywfmKeysVap()`, `cywfmKeysIoctl()` | wrapper also for hostap; MLME authorise → `cywfmApAuthorize()` |
| `cywfm_data.h`, `cywfm_ifnet.c` | drop reasons, sysctls | `rx_drop.no_node`, `tx_drop.port` |
| `cywfm_var.h`, `driver/Makefile`, `tests/Makefile` | prototypes, `apGen`, `SRCS`, `test_wlap` | new files |

### 6.3 Order, each step ending with a build on a board (15.1, 0 warnings) and the host tests at 100 % of the new file

**Open network.** (1) `cywfm_wlap.c` with tests: element walk against crafted and malformed blobs, pass rules, settings for open, channel rule. (2) Event numbers, names, table, mask; AP events only logged. (3) Caps, vap create, newstate branch, BSS start and stop, `ic_send_mgmt` hook that only swallows. Checkpoint: `ifconfig wlan0 create wlandev cywfm0 wlanmode hostap ssid T46 channel 6 up`, beacon seen from the second board. (4) Join and leave from events, kick queue. (5) Data path. Board test of 7.

**WPA2-PSK.** (1) `cywfmWlApConfig()` from `iv_rsn_ie` (WPA2-PSK CCMP only; `wme_bss_disable` per the security file), group key after each start. (2) Authorisation path (only if needed), `WPAIE` read back. (3) Several clients, leave, module reload in AP mode. Build, board test with `hostapd`.

**WEP.** (1) WEP settings, `SET_AUTH` from authmode, keys after `UP`. (2) Build; the WEP test of [net80211-design.md](net80211-design.md), section 8, between two boards (one AP, one client).

**WPA-PSK with TKIP and WPA/WPA2 mixed.** Compiled for `mmcbr` on 15.1 with 0 warnings. Run on 2026-11-30 ([hostap-test-plan.md](hostap-test-plan.md) sections 9 and 10):

- TKIP only and mixed with TKIP started a BSS. No client joined, and no scan showed a real beacon of the TKIP network.
- Mixed with CCMP in both elements joined 1 of 1.

Steps:

1. `cywfmWlApSecurity()` also reads `hostapd`'s WPA element (`iv_wpa_ie`, copied at the snapshot). TKIP only comes from it or from the RSN element of a mixed network ([hostap-firmware-security.md](hostap-firmware-security.md), sections 1 and 3).
2. Keys of a hostap vap: TKIP MIC halves as `hostapd` gave them, TKIP group keys copied and sent again after each start (`cywfm_keys.c`, `cywfm_keygroup.c`). Nothing changes in net80211 handling: `F_WPA1` was already copied, a WPA1 station's element reaches `ni_ies.wpa_ie` through `ieee80211_ies_expand()` (2.1 step 7), and `hostapd` reads it with `IEEE80211_IOC_WPAIE`.
3. Board test between two boards: [hostap-test-plan.md](hostap-test-plan.md), section 8.

## 7. Risks

**Places that might force a kernel patch.** None found that does; each has a fallback in the module:

| Place | Why stock net80211 does not help | Fallback |
| --- | --- | --- |
| authorisation | no driver method (2.4) | ioctl wrapper (works) |
| removing a station | no per-vap `iv_send_mgmt` (`#if 0`) | `ic_send_mgmt` of the com, chained for station mode |
| creating a node without frames | `hostap_recv_mgmt()` unreachable; `ieee80211_deliver_l2uf()` static | exported `dup_bss`, `setup_rates`, `ies_init`, `ies_expand`, `node_authorize`, `node_join`, `node_leave`, `find_vap_node`, `free_node` (all `T` in `wlan.ko`) **[S]**; no l2uf |
| inactivity | net80211 ages on its own clock | `FEXT_INACT` off, `ni_inact` refreshed; firmware ages **[U]** |
| DFS | CAC is net80211's (`ieee80211_dfs.c`) | no `C_DFS`; the firmware's DFS, followed by the driver ([hostap-dfs.md](hostap-dfs.md)) |

**Settled only on a board** (test in brackets):

1. The RSN element the firmware puts in its beacon must match `hostapd`'s byte for byte: the station compares message 3 with the beacon **[U]**. Not a net80211 matter; if they differ, the WPA2-PSK step needs firmware settings that reproduce `hostapd`'s element (security file). [Client `wpa_supplicant -d` shows both elements; a mismatch ends message 3.]
2. Whether the firmware forwards between stations and what reaches the host (4.1). [Two clients ping each other, `ap_isolate` 0; `hw.cywfm.rx_packets` on the AP.]
3. Whether `SET_SCB_AUTHORIZE` is needed (2.4). [WPA2-PSK ping after message 4 without it.]
4. Event fields of the `_IND` events, and that `ASSOC_IND` data are the request elements. [Log status, reason, auth type, length and a hex dump with `hw.cywfm.ev_dump`.]
5. `rx_drop.no_node` at a join (4.1). [Ten joins, counter and first DHCP lease time.]
6. Restarts during `hostapd` start keep the group key in the chip (1.4). [`hostapd -d`: the key line; after the last restart a client must decrypt group traffic: `ping` to the broadcast address.]
7. Idle stations: removed by the firmware or kept. [Idle client 10 min; events 5 or 6.]
8. Automatic channel (`iv_des_chan` any): a firmware scan before the BSS exists. The open-network step requires a channel. [`ifconfig ... channel any`, `dmesg`.]
9. Station mode after AP mode without a reload. [Destroy the hostap vap, create a station vap, run `tools/self-test.sh`.]
10. 15.0: only the 15.1 tree was read **[U]**. [Build on 15.0.]

## 8. Is access point mode feasible on stock GENERIC?

Yes, on what the sources show. Creating a hostap vap depends only on `IEEE80211_C_HOSTAP` (1.1); net80211 builds no beacon and sends nothing on its own that cannot be caught at `ic_send_mgmt` or `ic_raw_xmit` (1.3); without `C_DFS` the vap goes INIT → SCAN → RUN with a fixed channel and no CAC (1.4); every node function needed is exported from `wlan.ko` (2.1); and the data path is the station path already in use, `ic_transmit` with `C_8023ENCAP` and `ieee80211_vap_deliver_data()` **[R]**. What remains open is on the firmware side (beacon up, `ASSOC_IND` contents, forwarding), not in net80211.
