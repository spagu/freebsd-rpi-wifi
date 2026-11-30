# Station and access point at once: the driver

Companion to [multi-vap.md](multi-vap.md): section 1 lists every place in `cywfm` that assumes one vap or one firmware interface; sections 2 and 3 give the changes and the order of work. State of the code when written: the single-vap tree with steps 0-3 (section 4) and steps 4-6 (section 5) added, and with the access point files (`cywfm_ap*.c`) still being revised; function names, not line numbers, are the reference. Marks as in [multi-vap.md](multi-vap.md); everything here is **[R]** (read in this repo) unless marked.

## 1. Inventory: one vap, one interface

### 1.1 The vap pointer and its users

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_var.h` | `struct cywfmSoftc` | `vap`, `ifp`, `ifRunning`, `portOpen`, `txGate`, `txGateLeft`, `txQ`, `eapolHeld`, `eapolHeldAt` once per softc | move into `struct cywfmIf ifs[CYWFM_IF_MAX]`; `fcMask`, `dataStats` stay global (the chip's) |
| `cywfm_ifnet.c` | `cywfmIfInit()`, `cywfmIfSetVap()` | one vap set or cleared; clearing flushes the one queue | take an interface index; clear only that entry |
| `cywfm_ifnet.c` | `cywfmIfSetRunning()`, `cywfmIfPortOpen()` | leaving RUN flushes **all** queued packets | per interface: the station leaving RUN must not drop the AP's packets |
| `cywfm_ifnet.c` | `cywfmIfRunning()` | returns the one vap for the receive path | `cywfmIfRunning(sc, ifIdx, &portOpen)` |
| `cywfm_ifnet.c` | `cywfmIfEnqueue()`, `cywfmIfTxNext()`, `cywfmIfTxPending()`, gate functions | one `txQ`, one key gate | one queue and gate per interface; `cywfmIfTxNext()` alternates between them and returns the index with the packet |
| `cywfm_ifnet.c` | `cywfmTxFlush()`, `cywfmIfTxCount()`, `cywfmIfTxRefused()` | counts on `sc->ifp` | the `ifp` of the packet's interface |
| `cywfm_wlan.c` | `cywfmWlVapHold()` | returns `sc->vap` | `cywfmWlVapHold(sc, ifIdx)` plus `cywfmWlVapHoldRole(sc, role)`; same `cywfmWlSx` |
| `cywfm_wlan.c` | `cywfmWlVapCreate()` | `!TAILQ_EMPTY(&ic->ic_vaps)` refuses a second vap; `ic_opmode = opmode` | the two allowed combinations (multi-vap.md 2.1); the second vap creates the firmware interface first; `ic_opmode` HOSTAP while an AP exists |
| `cywfm_wlan.c` | `cywfmWlVapDelete()` | `cywfmIfSetVap(sc, NULL)` | clear the vap's entry; AP on interface 1: `interface_remove`, IF DEL wait unless detaching |
| `cywfm_wlan.c` | `cywfmWlNewState()` | per-mode branch only | the park absorption of multi-vap.md 2.2; AP start after the parent (multi-vap.md 3.3 item 5) |
| `cywfm_wlan.c` | `cywfmWlTransmit()` | `cywfmIfEnqueue(sc, m)` without an index | the index of `ni->ni_vap` |
| `cywfm_wlan.c` | `cywfmWlChannelsApply()` | `TAILQ_FIRST(&ic->ic_vaps)`, "one vap at most" | every vap must be in INIT; flush and re-resolve `iv_des_chan` for each |
| `cywfm_wlan.c` | `cywfmWlDetach()` | none | `ieee80211_ifdetach()` removes both vaps; no IF event wait (event task already stopped) |

Callers of `cywfmWlVapHold()` and what they mean by "the vap":

| File | Function | Means | Becomes |
| --- | --- | --- | --- |
| `cywfm_evhandlers.c` | `cywfmEvApMode()` | "the one vap is hostap" | removed: routing by `bssIdx` (1.2) |
| `cywfm_assoc.c` | `cywfmAssocEvent()`, `cywfmAssocTimedOut()` | the station | the STA entry |
| `cywfm_scan.c` | `cywfmScanFinish()`, `cywfmScanAdd()` | the vap that scans | the STA entry; an AP vap never asks `cywfm` to scan while a station exists (multi-vap.md 2.2); `cywfmScanCurchan()` already uses `ss->ss_vap` |
| `cywfm_link.c` | `cywfmLinkTick()` | the station in RUN | the STA entry |
| `cywfm_ap.c` | `cywfmApGiveUpRun()` | the AP | the AP entry |
| `cywfm_apsta.c` | `cywfmApEvent()` | the AP | called only for the AP's `bssIdx`; holds the AP entry |

### 1.2 Events

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_event.c` | `cywfmEventParse()` | fills `ifIdx`, `bssIdx`, `bcdcIf`; no one reads them | unchanged; step 0 logs a non-zero value once per type |
| `cywfm_event.h`, `cywfm_event.c` | defines, `cywfmEventMaskAp()` | no `CYWFM_E_IF` (54) define; the name exists in `cywfmEventName()` | `CYWFM_E_IF` 54 always in the mask (creation can happen in either mode) |
| `cywfm_evhandlers.c` | `cywfmEvDispatch()`, `cywfmEvAssoc()` | every event to the one state machine; `cywfmEvAssoc()` picks AP or station by the vap's mode | look up `ev.bssIdx` in the map: STA entry → `cywfmAssocEvent()`; AP entry → `cywfmApEvent()`; IF → `cywfmIfaceEvent()`; unknown → log, drop. Scan results: no change (they belong to the scanning interface, always 0) |
| `cywfm_evhandlers.c` | `cywfmEventMask()` | one mask, AP bits added while the BSS runs | unchanged (`event_msgs` is global, Linux sets it on the primary **[L]**); the AP stop must keep the station mask, which it does |
| `cywfm_events.c` | `cywfmEvInput()`, queue | none | no change; the queue holds `ifIdx`/`bssIdx` already |

### 1.3 Data path

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_data.c` | `cywfmBdcParse()` | reads `ifIdx` | unchanged |
| `cywfm_data.c` | `cywfmDataTxFrame()` | "interface 0, no data offset": `bdc[2] = 0` | `ifIdx` argument into bits 0-3 of byte 2 |
| `cywfm_data.c` | `cywfmDataRxPacket()` | returns offset and length only | also return the BDC `ifIdx` |
| `cywfm_datapath.c` | `cywfmDataInput()` | one vap from `cywfmIfRunning()`; hostap vs station by `iv_opmode` | pick the entry by the BDC index through the map; unknown index → new `rx_drop.no_if`; the rest unchanged per role |
| `cywfm_datapath.c` | `cywfmTxData()` | `cywfmIfTxNext()` → one queue | gets the index with the packet and passes it to `cywfmDataTxFrame()`; credit and `fcMask` stay shared |
| `cywfm_apdata.c` | `cywfmApInput()`, `cywfmApTxAdmit()`, `cywfmApTxDone()` | already per vap | no change |
| `cywfm_eapol.c` | `cywfmEapolHold()`, `cywfmEapolRun()`, `cywfmEapolRelease()`, `cywfmEapolForget()` | `sc->vap` is a station; `cywfmEapolHold()` is reached when `cywfmIfRunning()` returned NULL | per STA entry; an EAPOL frame for interface 1 before its RUN is dropped (an AP is in RUN before any EAPOL) |

### 1.4 Keys

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_keys.c` | `struct cywfmKeyOp`, `cywfmKeyQueue()`, `cywfmKeyPut()` | no interface in the entry | `ifIdx`, `bssIdx` from the vap's entry |
| `cywfm_keys.c` | `cywfmKeyRun()` | `cywfmVarSet(sc, "wsec_key", ...)`; a pairwise key opens the one port and gate | `cywfmVarSetIf(sc, ifIdx, bssIdx, "wsec_key", ...)` (prefixed for bsscfg ≠ 0, as Linux `send_key_to_dongle()` **[L]**); port and gate of that interface |
| `cywfm_keys.c` | `cywfmKeysIoctl()`, `cywfmKeysVap()` | per vap already | no change |
| `cywfm_keygroup.c` | `cywfmKeysGroupSend()` | `wsec_key` on interface 0 | an interface argument (WEP join on 0, AP start on the AP's) |

### 1.5 Commands and control path

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_bcdc.c` | `cywfmBcdcBuild()` | "Interface index 0" in the flags | `ifIdx` argument, refused above 15 |
| `cywfm_bcdc.c` | `cywfmBcdcVar()` | plain name, NUL, value | unchanged; the `bsscfg:` form is a new pure builder (`cywfmWlIfVar()`) |
| `cywfm_ctl.c` | `cywfmCtlCall()` and the `cywfmVar*`, `cywfmCmd*` wrappers | interface 0 | `cywfmCtlCallIf(sc, ifIdx, ...)`; the old names stay as index-0 wrappers, so no caller changes in step 0; `cywfmVarSetIf()`, `cywfmVarGetIntIf()`, `cywfmCmdSetIntIf()` take `ifIdx` and `bssIdx`. The answer's `ifIdx` (already parsed) is compared and a mismatch logged |
| `cywfm_fwprobe.c`, `cywfm_fwget.c` | `cywfmFwProbeParse()` | always interface 0; `bsscfg:` text is taken for a write | `@<n>` suffix: variables with the `bsscfg:` encoding for `n`, commands with interface `n`; `interface_create` and `interface_remove` refused by name |

### 1.6 Station path

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_assoc.c` | `cywfmAssocSend()` | `DOWN`/`UP` around the join (`hw.cywfm.join_down`, `cywfmInfraSet`); `SET_PM hw.cywfm.pm`; `roam_off hw.cywfm.roam_off` | while an AP interface exists: no `DOWN`/`UP`, PM 0, `roam_off` 1; a join channel other than the AP's first stops the AP BSS (`cywfmApStopFor()`, new) |
| `cywfm_assoc.c` | `cywfmAssocNewState()`, `cywfmAssocLeave()`, `cywfmAssocInfo()` | interface 0 | interface 0 (the station keeps bsscfg 0); no change |
| `cywfm_assoc.c` | `cywfmAssocEvent()` | returns at once when the vap is hostap | reached only for the STA entry; that test goes |
| `cywfm_assoc.c` | `cywfmAssocGiveUp()` | `ieee80211_new_state(SCAN)` | unchanged: the park absorption makes it harmless for the AP |
| `cywfm_link.c` | `cywfmLinkRead()`, `cywfmLinkTick()`, `cywfmLinkNewState()` | the one vap; sysctls `link_*` describe "the" association | station only; `link_chan` stays the station's channel; the AP channel is `ap_channel` |
| `cywfm_scan.c` | `cywfmScanCurchan()`, `cywfmScanAbort()` | `UP` then `escan` on interface 0 | unchanged (the firmware scans for the radio) |
| `cywfm_mcast.c` | `cywfmMcastUpdate()` | `mcast_list` of the com on interface 0 | unchanged; whether the AP's clients need it on interface 1 is **[U]** |

### 1.7 Access point code

| File | Function | Assumes | Must change |
| --- | --- | --- | --- |
| `cywfm_ap.c` | globals `cywfmAp`, `cywfmApUp`, `cywfmApGenNo`, `cywfmApChan` | one BSS | unchanged (one AP at most) plus the AP's `ifIdx`/`bssIdx` |
| `cywfm_ap.c` | `cywfmApNewState()`, `cywfmApStart()` | start before the parent, from the vap's `iv_bss` | start after the parent on the RUN that follows `create_ibss` (multi-vap.md 3.3 item 5) |
| `cywfm_apcfg.c`, `cywfm_wlapcfg.c` | `cywfmApRun()`, `cywfmWlApConfig()`, `cywfmWlApConfigStop()` | all steps on interface 0, `DOWN` and `apsta 0` in the start, `DOWN`/`SET_AP 0`/`UP` in the stop | a `secondary` flag in the plan: start without `DOWN` and `apsta 0`; stop = `closednet 0` skipped (bsscfg 0 only in Linux **[L]**), empty `SET_SSID`, `mpc 1`, saved values back; per-BSS names prefixed (multi-vap.md 1.3); `cywfmApRun()` sends on the AP interface |
| `cywfm_apkick.c` | `cywfmApCmdSend()`, `cywfmApKickNow()`, `cywfmApSendMgmt()` | interface 0; the `ic_send_mgmt` hook decides by the node's vap | the AP interface; the hook is already per node, no change there |
| `cywfm_apsta.c` | `cywfmApEvent()` and the join/leave helpers | the held vap is the AP | the AP entry |
| `cywfm_ap.c` | `cywfmApVapCheck()` | refuses `CLONE_BSSID` and a MAC other than `ic_macaddr` | unchanged for an AP on bsscfg 0; skipped for the second vap |

## 2. New code

### 2.1 Pure files (host-tested, 100 % of lines)

| File | Contents | Test |
| --- | --- | --- |
| `driver/cywfm_wlif.c`, `.h` (new) | `cywfmWlIfVar(buf, size, name, bssIdx, val, valLen, &len)`; `cywfmWlIfCreate(buf, size, ver, ap, mac, &len)` for versions 1-3; `cywfmWlIfEventParse(data, len, &ifev)` (5 bytes; action 1-3, role, indexes < 16, NOIF flag); `cywfmWlIfMac(primary, n, out)`; `struct cywfmWlIfMap` with `cywfmWlIfMapInit()`, `Add()`, `Del()`, `ByBss()`, `ByIf()` | `tests/test_wlif.c`: each version's bytes against hand-built buffers, prefix with index 0 and 1, name too long, every bad event (short, index 16, action 0 and 4), MAC derivation from a universal and a local address, map add/replace/delete |
| `cywfm_bcdc.c` | `cywfmBcdcBuild()` with `ifIdx` | `tests/test_bcdc.c`: index 0 gives the bytes of the single-vap driver, index 1 bits 12-15, 16 refused |
| `cywfm_data.c` | `cywfmDataTxFrame()` with `ifIdx`, `cywfmDataRxPacket()` returns it | `tests/test_data.c` |
| `cywfm_fwprobe.c` | `@n` parsing; create/remove names refused | `tests/test_fwprobe.c` |
| `cywfm_wlapcfg.c` | secondary start and stop plans | `tests/test_wlapcfg.c`: no `DOWN`, no `apsta`, prefixed names |

### 2.2 Kernel files

- **`driver/cywfm_iface.c` (new, about 200 lines)**:
  - the interface table (`cywfmIfaceAttach()`, `Detach()`);
  - `cywfmIfaceCreate(sc, ap, mac, &ifIdx, &bssIdx)` (versions in Linux order, wait on a condition with 1500 ms timeout, under a leaf mutex);
  - `cywfmIfaceRemove()`;
  - `cywfmIfaceEvent()` (the IF handler from the event task);
  - `cywfmIfaceByBss()`, `cywfmIfaceByIf()`.
- **`cywfm_var.h`**: `struct cywfmIf`, `CYWFM_IF_MAX` 2, the new prototypes.
- **The park logic** sits in `cywfmWlNewState()`. If `cywfm_wlan.c` passes 200 lines of new code, it moves to a new `cywfm_wlstate.c`. It holds:
  - `cywfmWlParked()`, the `nstate != iv_nstate` test;
  - `cywfmWlUnpark()`, which clears `SCANWAIT` on parked entries, called from the scanning vap's own SCAN;
  - `cywfmWlFollow()`, a task that queues AP `INIT` and `SCAN` when the station reaches RUN on a channel other than the AP's running BSS.

## 3. Order of work

Every step:

- builds on the Pi 4 under 15.1 with 0 warnings;
- passes the host tests at 100 % of the changed pure files;
- passes `tools/self-test.sh` (single station) and the single-AP checks of [hostap-test-plan.md](hostap-test-plan.md), unchanged.

| Step | Content | Behaviour change | State |
| --- | --- | --- | --- |
| 0 | `ifIdx` in `cywfmBcdcBuild()`, `cywfmDataTxFrame()`, `cywfmDataRxPacket()`; `cywfmCtlCallIf()` and `*If` wrappers; `struct cywfmIf` with entry 0 only, `sc->vap`/`ifp`/queue/gate/EAPOL moved into it, all callers through index 0; log once per event type when `ifIdx` or `bssIdx` ≠ 0, once per data direction when the BDC index ≠ 0 | none | done, compiled, not run |
| 0b | `@n` in `fw_get` | new probe form only | done, compiled, not run |
| 1 | `cywfm_wlif.c` and tests; `CYWFM_E_IF` define and mask bit; IF events logged | event 54 logged | done, compiled, not run (mask bit: see section 4) |
| 2 | per-interface queues and gates; receive by BDC index through the map (only 0 mapped) | none with one vap | done, compiled, not run |
| 3 | `cywfm_iface.c`; second vap create and delete (STA then HOSTAP), MAC derivation; the vap stays down (its `iv_newstate` refuses RUN with a log line) | a second interface exists, no BSS on it | done, compiled, not run |
| 4 | the park absorption, unpark, follow task; station join rules with an AP (no `DOWN`, PM 0, `roam_off` 1, stop AP on a channel change) | only with two vaps | done, compiled, not run (section 5) |
| 5 | AP on interface 1: secondary plan, prefixed keys, kicks on interface 1, events by `bssIdx`, AP start after the parent | open AP beside the station | done, compiled, not run (section 5) |
| 6 | WPA2 on both; README, CHANGELOG, `docs/sysctl.md` (new `rx_drop.no_if`, `@n`) | none | done, compiled, not run; address change refused (section 5) |

**First board stop: after step 3.** Load the module, associate `wlan0`, `ping` the router, create `wlan1` in hostap mode without `up`. Look at:

- the IF event: action, `ifidx`, `bsscfgidx`, role, address;
- which `interface_create` version was taken;
- `fw_get=cur_etheraddr@1`;
- no ping loss and no LINK event on bsscfg 0;
- `ifconfig wlan1 destroy` and its DEL event.

Stop there and adjust the table and indexes to what the chip says before writing step 4 (probes B1-B4 in [multi-vap.md](multi-vap.md), section 6).

### Size (honest estimate)

| Part | Files | Lines |
| --- | --- | --- |
| pure code | `cywfm_wlif.c`/`.h` (new), `cywfm_bcdc.c`, `cywfm_data.c`/`.h`, `cywfm_fwprobe.c`, `cywfm_wlapcfg.c`/`.h`, `cywfm_event.h` | about 300 |
| tests | `test_wlif.c` (new), `test_bcdc.c`, `test_data.c`, `test_fwprobe.c`, `test_wlapcfg.c` | about 400 |
| kernel | `cywfm_iface.c` (new), `cywfm_var.h`, `cywfm_ifnet.c`, `cywfm_datapath.c`, `cywfm_wlan.c` (+ `cywfm_wlstate.c`), `cywfm_ctl.c`, `cywfm_keys.c`, `cywfm_keygroup.c`, `cywfm_eapol.c`, `cywfm_evhandlers.c`, `cywfm_assoc.c`, `cywfm_scan.c`, `cywfm_link.c`, `cywfm_ap.c`, `cywfm_apcfg.c`, `cywfm_apkick.c`, `cywfm_apsta.c`, `cywfm_fwget.c`, `Makefile`s | about 600 |
| total | about 25 files, 2 new kernel and 2 new pure files | about 1300 |

Step 0 alone is about 250 lines, mostly mechanical. Steps 3 and 4 together are about 400.

### Risky parts

- **The park absorption (step 4).** It depends on the exact callers of `iv_newstate` in 15.1 (four, multi-vap.md 2.2). A change in net80211 breaks it silently, so the test must be re-read against each release (15.0 is not read yet). A wrong guess leaves net80211 thinking the AP runs while the firmware's BSS is down, or the reverse.
- **The firmware's channel behaviour (B7) and the stop without `DOWN` (B6).** Both are unknown, and every wrong guess costs a reload.
- **`interface_create` on the Pi 4.** Its build tag has no `apsta`, so the firmware may lack the feature; only the chip can answer. The Zero 2 W may lack the memory.
- **Per-interface queues (step 2).** They touch the data path that every run depends on; the earlier throughput runs must be repeated after it.

## 4. Steps 0-3 as written

Compiled on the Pi 4 with FreeBSD 15.1-RELEASE-p7 GENERIC after each step, 0 errors and 0 warnings each time; never loaded, never run. Pure files at 100 % of lines: `cywfm_bcdc.c`, `cywfm_data.c`, `cywfm_fwprobe.c`, `cywfm_wlif.c`, `cywfm_wlifmap.c` (`cywfm_event.c` unchanged).

**Single vap unchanged.** Index 0 goes into every command header and data header, which gives the bytes of before (`tests/test_bcdc.c`, `tests/test_data.c` compare with headers captured from the old code). The IF event bit enters the mask only with the first second-interface request. With one vap, slot 0 is the only queue the transmit side serves, the receive side maps index 0 to slot 0, the key path takes slot 0, and the event dispatch drops nothing (no second bsscfg is mapped or reserved).

**Deviations from the design and choices it left open:**

| Where | Design | As written | Why |
| --- | --- | --- | --- |
| event mask | `CYWFM_E_IF` always in the mask | in the table with a flag `iface`; set in the mask with the first `interface_create` (`sc->evIfOn`) and kept until unload | a single-interface run sends the mask of before |
| `cywfmWlIfVar()` | plain name for bsscfg 0 | always the prefix; the plain name is the caller's choice (`CYWFM_WLIF_PLAIN` in `cywfm_ctlvar.c`) | `fw_get=ssid@0` must test the prefix encoding (probe A5) |
| `*If` wrappers | `cywfmVarSetIf()`, `cywfmVarGetIntIf()`, `cywfmCmdSetIntIf()` | `cywfmVarGetIf()`, `cywfmVarSetIf()`, `cywfmCmdGetIf()` | no caller of the other two yet; `cywfm_ctl.c` split, the variable helpers are in `cywfm_ctlvar.c` |
| `fw_get` `@n` | bsscfg `n` for variables, interface `n` for commands | as designed; a variable goes on interface 0, the prefix carries the bsscfg; `@n` stands at the end of the text (`cur_etheraddr/x@1`) | the probes A5 and B2 run before and after the interface exists |
| `sc->ifs[]` | indexed by firmware interface index | indexed by slot (0 primary, 1 second); `sc->ifMap` (`cywfm_wlifmap.c`) maps firmware interface and bsscfg indexes to slots | the firmware chooses the indexes; any index from 1 to 15 works |
| receive | unknown index dropped | as designed (`rx_drop.no_if`); a frame the BCDC parser refuses is counted on slot 0's interface as before | step 0 logs such an index |
| keys | `ifIdx`, `bssIdx` in the key entry (step 5) | the entry carries its slot for the gate and the port; a key set on the second vap is refused with a log line, a delete is taken without a command | `wsec_key` still goes to bsscfg 0 until step 5 |
| events | routed by `bssIdx` (step 5) | an event of the second interface's bsscfg, or of any bsscfg but 0 while slot 1 is reserved, is dropped with a log line; IF events go to `cywfm_ifacefw.c` | nothing on bsscfg 1 may reach the station's state machine before step 5 |
| removal | `mpc 1` before `interface_remove` (Linux) | not sent | no BSS ever starts on interface 1 in step 3, so `mpc` was never set to 0 there; step 5 adds it with the stop |
| IF event | none | an event with the NOIF flag is ignored, as Linux; the role is logged, not checked | none |
| `interface_create` v3 | layout only | `len`, `fixed_len`, `wlc_index`, BSSID, `if_index` sent as 0, as Linux's zeroed structure | unverified, probe B1 |
| `interface_create` version | Linux's order | Linux's order, or one version forced by `hw.cywfm.iface_create_ver` (*live*) | cheap alternative for the first board run |
| address read back | `fw_get=cur_etheraddr@1` | also read by the driver after the IF event, on the new interface with the prefix, and logged | probe B2 in the creation log |
| files | `cywfm_iface.c` | `cywfm_iface.c` (life cycle), `cywfm_ifacefw.c` (requests, IF wait), `cywfm_ifacerule.c` (combinations, refusal of `RUN`); entry state in `cywfm_ifstate.c` | file size |
| second vap down | `iv_newstate` refuses `RUN` | every state but `INIT` is refused (`EOPNOTSUPP`, one log line); the slot is kept in `struct cywfmVap` | net80211 still marks the interface running on `up`, and sends the radio `UP` through `ic_parent` if `wlan0` is down |
| `ic_opmode` | `HOSTAP` while an AP exists | set to `HOSTAP` when the second vap is created, `STA` when it goes | none |
| channel table | every vap in `INIT` | unchanged: `cywfmWlChannelsApply()` looks at the first vap only | the second vap is always in `INIT` in step 3; step 4 |
| `wlan0` destroyed first | none | not refused (net80211 cannot refuse a delete); a new vap is refused until `wlan1` goes | the first vap must be the station |

**What the first board run (create `wlan1` beside an associated `wlan0`, then destroy it) should look at** (probes B1-B4 of [multi-vap.md](multi-vap.md), section 6): the `interface_create version N` lines (which version the firmware takes, with its error for the others), `firmware reports version`, the `event interface add` line (ifidx, bsscfg, role, flags, address), `second interface created ... after N ms`, `cur_etheraddr of bsscfg N`, `sysctl hw.cywfm.iface_ver iface_ifidx iface_bsscfg`, `hw.cywfm.ctl_if_mismatch` and `rx_drop.no_if` (both 0 expected), any `event ... of the second interface dropped` line, the station's ping and the absence of a LINK event on bsscfg 0, then `ifconfig wlan1 destroy`: `interface_remove ... errno 0` and `second interface removed: IF event after N ms`. Also once (at step 3 only; from step 4 `up` starts the access point, section 5): `ifconfig wlan1 up` must give one `state ... refused` line and change nothing on `wlan0`. Before that run, the single-station checks (`tools/self-test.sh`) show that steps 0-2 changed nothing.

**Left for steps 4-6:** the park absorption and unpark in `cywfmWlNewState()`, the follow task, the station join rules with an AP (no `DOWN`/`UP`, PM 0, `roam_off` 1, AP stop on a channel change), the channel table with two vaps; the secondary start and stop plans in `cywfm_wlapcfg.c`, the AP code on interface 1 (`cywfmApRun()`, kicks, `mpc`), keys with `ifIdx`/`bssIdx` and the prefix, events routed by `bssIdx` to the AP entry, the AP start after the parent; WPA2 on both, refusing an address change of the second vap.

## 5. Steps 4-6 as written

Compiled on the Raspberry Pi Zero 2 W with FreeBSD 15.1-RELEASE-p7 GENERIC after each step, 0 errors and 0 warnings each time; never loaded, never run. Pure files at 100 % of lines: `cywfm_wlmvap.c` (new), `cywfm_wlapcfg.c`.

**net80211, verified again before step 4** (15.1 sources on the board, `ieee80211_proto.c`): `iv_newstate` is called at 2432 (`markwaiting()`, `INIT`), 2488 (`wakeupwaiting()`, `SCAN` for a station, `RUN` otherwise), 2583 (REINIT, after `iv_nstate = INIT` at 2577) and 2609 (normal path, after `iv_nstate = iv_nstates[...]` at 2561); `iv_nstate` is written nowhere else, `ieee80211_new_state_locked()` only queues (2880-2901). `markwaiting()` runs from 2603, `wakeupwaiting()` from 2671. `hostap_newstate()` `INIT` -> `RUN` calls `ieee80211_create_ibss()` on `ic_curchan` (`ieee80211_hostap.c` 266-273); a station join sets `ic_curchan` (`ieee80211_node.c` 905). FreeBSD 15.0: `releng/15.0` `ieee80211_proto.c` was read from the public mirror through a summarising fetch only (no verbatim text, no line numbers): the conditions of `markwaiting()`, `wakeupwaiting()`, the REINIT path before `markwaiting()`, `wakeupwaiting()` only on a real transition into `RUN`, and the `SCANWAIT`/`nrunning` rules of `ieee80211_new_state_locked()` are the same as in 15.1; no difference was found, and a byte-level comparison is still open.

**Single vap unchanged.** With one vap the wrapper calls the code of before (`cywfmWlNewStateOne()`). The start and stop plans of bsscfg 0 are compared in `tests/test_wlapcfg2.c` with `tests/fixtures/wlapcfg-primary.inc`, written by `tests/wlapcfg_golden.c` from `cywfm_wlapcfg.c` before step 5 (nine cases: open with beacon and DTIM, hidden and isolated with `SET_REGULATORY`, WEP shared and auto at 5 GHz, WPA2 with commands, with variables at 149, at 40 MHz, the stop with nothing saved and with everything); no step of them is marked per BSS. Every command of slot 0 goes to interface 0 with the plain name, which are the bytes of before (`*If` wrappers with index 0). A station join without a second interface sends the same `DOWN`/`UP`, `SET_PM` and `roam_off` values (`cywfmWlMvJoin()`, tested).

**Deviations and choices:**

| Where | Design | As written | Why |
| --- | --- | --- | --- |
| park logic | `cywfmWlParked()` etc. in `cywfm_wlstate.c` | the decision is the pure `cywfmWlMvNewState()`; `cywfm_wlstate.c` holds the wrapper (moved out of `cywfm_wlan.c`), `cywfm_apfollow.c` the follow task and the join rules, `cywfm_apif.c` where the access point runs | host tests; file size |
| `parked` | in `struct cywfmIf` | in `struct cywfmVap` (`cywfm_wlvap.h`), under the com lock | it is read and written in the wrapper only |
| absorption | the access point in `RUN` | also the station in `SCAN`, `AUTH`, `ASSOC` or `RUN` when the access point's restart (`ENETRESET`, for example from `hostapd`) parks it; the access point's own `SCAN` unparks it | otherwise every hostapd restart would disconnect the station |
| fail safe | none | a direct call that is neither `INIT` nor `RUN`, and a park in another state, get net80211's handling (the access point stops, and starts again with the station's `RUN`); `hw.cywfm.ap2_absorb=0` gives that for every park | the 15.0 check is a summary only |
| AP start | on the `RUN` -> `RUN` of `create_ibss` | so after `INIT` -> `RUN` (normal or woken); after a `SCAN` -> `RUN` (the access point came up while the station was down: `create_ibss` ran in `SCAN`) at once | no `RUN` -> `RUN` follows that path |
| AP channel | the station's | the control channel of `chanspec` read on interface 0 at each start, 20 MHz; net80211's channel at 20 MHz if not readable; both chanspecs logged. `ap_wide` widths are not used on the second interface | the design does not let the width follow |
| AP channel setting | none | a fixed `channel` is still required on `wlan1` (its value is not used while the station runs) | without one net80211's restarts would scan |
| follow | AP `INIT` then `SCAN` | as designed, queued from a task under the com lock after checking the station is still in `RUN`; also when the BSS was not started (a start that never came) | none |
| join rules | while an AP exists | while a second vap exists, `hw.cywfm.ap2_sta_override=0` sends `pm`/`roam_off` (B10), `ap2_stop_on_move=0` leaves the BSS to the firmware (B7) | variants the design leaves open |
| secondary start | no `DOWN`, `apsta 0` | also no `SET_REGULATORY` (it is the radio's); `SET_INFRA` 1, `SET_AP` 1, `chanspec`, `UP` on the access point's interface as Linux; `auth`, `wsec`, `wpa_auth`, `mfp` always as `bsscfg:` variables (`ap_sec_vars` is ignored there); `wme_bss_disable`, `chanspec`, `mpc`, offloads, `closednet`, `ap_isolate` plain on the interface (the design's list) | multi-vap.md 1.3, 1.4 |
| secondary stop | empty `SET_SSID`, `mpc` 1, saved values | as designed; `mpc` 1 behind `hw.cywfm.ap2_mpc_stop` (1); the offloads and `mfp` are read once on the access point's interface (again when the interface of the start changes); the station offloads (`hw.cywfm.arp_offload` and the others) are switched off before that read and queued on again after the stop ([fw-offloads.md](fw-offloads.md) section 2, compiled, never run) | `mpc` with two interfaces is unverified |
| removal | `mpc` 1 before `interface_remove` | not sent there: the vap goes to `INIT` before the removal, and that stop sends it | none |
| keys | `ifIdx`, `bssIdx` in the entry | `cywfmIfTarget()` gives slot, interface and bsscfg; the refusal of step 3 is gone. A vap without a slot whose record says second (being created, or detached after its slot was cleared: net80211 deletes its keys in `ieee80211_vap_detach()`) takes slot 1's indexes while they are mapped, and its keys are dropped (success for net80211) once they are not: never bsscfg 0 | none |
| events | routed by `bssIdx` | the second interface's bsscfg goes to the access point code; an access point event of another bsscfg is dropped there (only beside a station); an unmapped bsscfg other than 0 is dropped while the interface is being created and when it is the bsscfg of the last second interface removed | a single-interface run routes as before |
| creation given up | none | a timeout of the IF event or refused indexes are logged (`the firmware may still hold the interface; reload the module`); a late add event of that creation gets `interface_remove` with its indexes (never 0 or above 15) | refused indexes are 0 (the station's) or above 15: nothing to remove safely |
| failed station join | none | a join that stopped the BSS and ends in `SCAN` or `INIT` queues the follow task, which restarts the BSS on its own channel (RUN to RUN with the start due; INIT and SCAN would wait for the scanning station); the follow task acts only with no transition pending on either vap, no start due and the interface running; with `ap2_follow=0` a join does not stop the BSS | multi-vap.md 3.3 item 4 |
| address | not allowed to change | `ifconfig wlan1 ether` cannot be refused (no driver method is called); every state but `INIT` is refused until the address the firmware took is back | `if_setlladdr()`, `wlan_iflladdr()` |
| `wlan0` destroyed first | none | logged; the access point keeps running on its channel and follows nothing; no new vap until `wlan1` goes | net80211 cannot refuse a delete |
| radar | the firmware's | a station on a radar channel puts the access point there; the DFS code ([hostap-dfs.md](hostap-dfs.md)) runs unchanged with `dfs_status` and `chanspec` on the access point's interface. After a DFS stop the access point is not restarted by the follow check (it is in `INIT`) | no automatic restart, as for a single access point |

**Firmware behaviour assumed (all [U]):** a running second BSS survives the station's join on the same channel; `SET_INFRA`, `SET_AP`, `chanspec`, `UP` and `SET_SSID` with interface index 1 in the header act on bsscfg 1 only; the empty `SET_SSID` alone stops the beacon (B6); plain `chanspec` on interface 0 gives the station's channel; `wme_bss_disable` plain on interface 1 reaches bsscfg 1; `mpc` 1 at the stop does not disturb the associated station; the station's join on another channel while no access point runs leaves bsscfg 1 able to start on the new channel; PM 0 and `roam_off` 1 are accepted with a second BSS.

**What the first board session should look at first:** create `wlan1` beside an associated `wlan0` and bring it up with an open network and a fixed channel: the `ap: second interface: chanspec ...` line (both chanspecs, the channel taken), the start steps (no `step N failed`), `chanspec ... read back` on the access point's interface, a beacon from the second board, `ap: event` lines with `bssIdx` 1, and that the station's ping and link stay (no LINK down on bsscfg 0). Then `wlan1 down` (B6: the beacon must stop, the station must stay). Then the upstream channel change (B7: `join beside the access point ... access point stopped`, `follow check: ... restart`, `ap2_follows`, and a failed join: `ap2_restores`) and the outage (B8: `parked ... absorbed` and `unparked` lines, no `ap_bss_failed`).
