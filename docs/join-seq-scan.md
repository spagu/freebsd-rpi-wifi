# Probe burst before the first join: design input

On the CYW43455 (Pi 4, Pi 5) the first join after a load fails about every second load on 2.4 GHz, and the failure follows the 802.11 sequence number of the first authentication request ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)). This file collects what the chip, the firmware and FreeBSD offer for one remedy: a single-channel active scan with a random number of probe requests just before that join, so that the firmware's sequence counter has moved by a random amount when the authentication goes out.

Sources: the driver at module `0.22.13-t90`; FreeBSD `releng/15.1` at `3eb35a58c777` (tag `release/15.1.0-p8`, paths relative to `sys/`); OpenBSD `bwfm(4)` from the `master` branch, cited by function because no line numbers were recorded; IEEE 802.11 for the frame rules. Linux sources were not consulted. Each claim carries one mark: **measured** (a board run, described in [boards.md](boards.md)), **read** (file and line), **compiled** (built and host-tested, never run on a board), **standard** (IEEE 802.11) or **open**.

## 1. What the tree already has

The remedy exists as the loader tunable `hw.cywfm.join_seq_burst`, default 0 ([sysctl.md](sysctl.md)). **read**: `driver/cywfm_assoc.c:170`, `driver/cywfm_scan.c:525-549`.

- The rule (`cywfmWlBurstWant()`) sends a burst only when the switch is on, the join is the first since attach, no scan holds the firmware and the join names a channel. The probe count is `1 + rnd % 16`, the active time 20 ms per probe, the wait bound the active time plus 500 ms. **read**: `driver/cywfm_wlburst.c:25-43`, `driver/cywfm_wlburst.h:57-63`.
- The random value comes from `arc4random()` at the join. **read**: `driver/cywfm_scan.c:539`.
- It has never run on a board. **compiled**: `tests/test_wlburst.c`; [boards.md](boards.md) lists it as not run for the Pi 4 and the Zero 2 W, and [test-matrix.md](test-matrix.md) has `·` for all three boards.

## 2. Do probe requests and the authentication share one counter?

- A station assigns sequence numbers to management frames and non-QoS data frames from one modulo-4096 counter. Probe requests and authentication frames are both management frames. **standard**; the clause number in the current edition is **open**.
- In the capture of 28 Pi 4 loads the first wildcard probe request is number 27 in every load, and the first authentication request is number 38 in 25 of 27 loads. The authentication of `wpa_supplicant`'s next attempt, about 3.3 s later and after more scans, carries 72, 74 or 111. **measured** ([boards.md](boards.md#pi-4-first-join-after-a-load-02210-t87)).
- In the second capture, 40 loads, the first authentication was 38 in 29 loads, 37 in 9, 72 in 1 and 36 in 1. **measured**.
- An earlier experiment, not in the tree, put a random probe count (1 to 16) into the scan parameters of the `join` request itself. Over 11 draws the number of frames the board sent before the authentication did not follow the drawn count, and the first attempt joined in 7 of 20 loads with it against 10 of 20 without it. **measured**. The likely reading is that the firmware ends the join's own scan at the first probe response, but nothing showed that directly. **open**.

The jump from 27 to 38, and the larger jumps after further scans, fit one counter shared by probe requests and authentication. Neither capture listed the subtype of every frame numbered 28 to 37, though, so the docs do not show probe requests and the authentication taking consecutive numbers from the same counter. **open**; the first board run of the burst settles it (FR-1).

The burst cannot fill the access point's duplicate cache. Its probe requests go to the broadcast address (BSSID `ff:ff:ff:ff:ff:ff`, **read**: `driver/cywfm_event.c:180`), the cache keys on individually addressed frames, and only frames with the Retry bit set are discarded as duplicates (**standard**). The burst therefore moves only the board's counter.

## 3. Scan parameters that set the probe count

The escan request is version 1, action start, a 16-bit sync ID, 64 bytes of scan parameters and, for one channel, a chanspec. **read**: `driver/cywfm_event.c:197-220`, `driver/cywfm_event.h:156-171`. OpenBSD has the same layout as `struct bwfm_scan_params_v0` and `struct bwfm_escan_params_v0` in `bwfmreg.h` **[O]**.

| Offset in the parameters | Field | net80211 scan | Burst |
| --- | --- | --- | --- |
| 0-35 | SSID length, SSID | the request's SSID or none | the join's SSID (`driver/cywfm_scan.c:479-480`) |
| 36-41 | BSSID | broadcast | broadcast (`driver/cywfm_event.c:180`) |
| 42 | BSS type | 2, any | 2, any (`:181`) |
| 43 | scan type | active unless net80211 asks for passive | active (`:182`; `req.passive` stays 0) |
| 44 | `nprobes` | -1, firmware default | the drawn count (`:185-186`, `driver/cywfm_scan.c:482`) |
| 48 | `active_time` | -1 | count × 20 ms (`driver/cywfm_event.c:187-188`, `driver/cywfm_scan.c:483`) |
| 52 | `passive_time` | -1 | -1 (`driver/cywfm_event.c:183-184`) |
| 56 | `home_time` | -1 | -1; the station is not associated, so there is no home channel |
| 60 | channel count, SSID count | 0, every channel | 1 channel, 0 SSIDs (`:214-216`) |

Every entry in the table is **read**.

- The defaults behind -1 come from the commands `SET_SCAN_CHANNEL_TIME` (185), `SET_SCAN_UNASSOC_TIME` (187) and `SET_SCAN_PASSIVE_TIME` (258), which the module sends only with `hw.cywfm.init_set` bit 1 ([sysctl.md](sysctl.md)). **read**. OpenBSD sends -1 for all four fields in both `bwfm_scan_v0()` and `bwfm_connect()` **[O]**, so no BSD source shows the firmware honouring a given `nprobes`.
- The `join` request has the same four fields: 16 probes, 320 ms active, 400 ms passive. **read**: `driver/cywfm_wlkey.c:18-20, 92-95`.
- The version 1 request has no repeat field. A repeated scan is several escans in a row, each with its own sync ID and end event. **read** (layout above).
- Whether firmware 7.45.286 sends exactly `nprobes` probe requests on one channel for a scan that names an SSID, or stops once the network has answered, is **open**. So is the spacing: with 20 ms of active time per probe the firmware may fit fewer probes into the dwell than asked. **open**.

## 4. Scan state machine and join path

- net80211 runs its scan tasks and its state changes on one taskqueue with one thread. `ic_tq` is created with one thread (`net80211/ieee80211.c:321-324`), `ieee80211_runtask()` enqueues on it (`net80211/ieee80211_var.h:889-891`), and both the scan start (`net80211/ieee80211_scan_sw.c:223, 411, 867`) and the state change (`net80211/ieee80211_proto.c:2900`) go through it. **read**.
- A join starts in `cywfmAssocNewState()` on the change to `AUTH`. It sets `cywfmAssocJoining`, drops the com lock, ends the driver's own firmware scan and cancels net80211's (`cywfmScanJoinStart()`), then sends the join. **read**: `driver/cywfm_assoc.c:554-582`, `driver/cywfm_scan.c:291-307`.
- While `cywfmAssocJoining` is 1, `cywfmScanCurchan()` cancels every net80211 scan without sending an escan, so the firmware's busy refusal (errno 16) does not happen. **read**: `driver/cywfm_scan.c:209-219`, `driver/cywfm_wlscan.c:383-387`. On the Pi 5, 20 reload cycles logged 0 refused scans ([boards.md](boards.md#pi-5-teardown-and-join-scans-02213-t90)). **measured**.
- `cywfmAssocSend()` sends the settings, `UP` and the `join_wait_ms` pause, then the burst, then `join` (or `SET_SSID` when the firmware refuses `join`). The first join is spent whatever the switch says. **read**: `driver/cywfm_assoc.c:369-397`.
- The marker for the burst's scan is `cywfmScanBurstId`, the scan number of the last burst, and `cywfmScanBurstEnded` records its end event. **read**: `driver/cywfm_scan.c:101-107`.
  - The burst's results (status PARTIAL) are dropped before `ieee80211_add_scan()`. **read**: `driver/cywfm_scan.c:401-405`.
  - Its end event clears `scanBusy`, sets the ended flag and returns before `ieee80211_scan_done()`, so net80211 hears of no scan. **read**: `:415-421`.
  - `ic_scan_end` and the 10 s scan timeout leave a burst alone: `cywfmScanEnd()` skips the marker, and the burst arms no timeout, so `cywfmScanTimeoutId` names another scan. **read**: `:174-179, 275-279`.
- The join does not resume from the end event. It waits in net80211's task, polling every 10 ms with no lock held across the pause, and goes on after the end, after the interface goes down or away, or at the wait bound. A wait that did not see the end aborts the firmware scan. **read**: `driver/cywfm_scan.c:498-515`; locks in [development.md](development.md#locks).

Starting the join from the end event would need a deferred task, a join state that outlives `cywfmAssocNewState()`, and a new rule for the join timeout armed at `driver/cywfm_assoc.c:580-581`. The polling wait needs none of that and blocks `ic_tq` for at most 820 ms plus the commands. Because net80211's scan tasks queue behind it, no net80211 scan can start during the burst (**read**, as above). Whether the blocking hurts anything is **open**; nothing measured points to it.

## 5. Boards

| | Pi 4 | Pi 5 | Zero 2 W |
| --- | --- | --- | --- |
| Chip | CYW43455 | CYW43455 | CYW43436 |
| Firmware | 7.45.286 ([boards.md](boards.md)) | 7.45.286, the Pi 4's files under the Pi 5 board name ([boards.md](boards.md)) | 7.45.96.s1 ([bt-coex.md](bt-coex.md)) |
| First attempt after a load, measured | 12 of 20 on channel 11, 3 of 20 on channel 36 | 27 of 30 (band not recorded in the docs) | 19 of 20 straight after the load, 10 of 10 after two scans |
| Capture of sequence numbers | 28 and 40 loads, channel 11 | none | none (it was the monitor) |
| Burst | compiled, not run | compiled, not run | compiled, not run; not needed |
| Bus | `mmcbr` | `mmcbr`; `sdiob` compiled only | `mmcbr` |

The burst is two firmware requests (`UP`, `escan`). It does not touch the SDHCI controller, `WL_ON` or the card interrupt, and both buses carry it unchanged. **read**: `driver/cywfm_scan.c:488-491`. The chip revision of each 43455 is not in the docs; it is **open** and not needed here.

## 6. Requirements

- FR-1: A board run with the burst on records, per load, the drawn count (`hw.cywfm.join_seq_burst_probes`), the probe requests seen on the air between the burst's start and the authentication, and their sequence numbers. The first authentication should carry the last burst probe's number plus 1, or plus the number of frames the join's own scan sent in between.
- FR-2: If the probe requests on the air do not follow the drawn count, the run records the count that was seen. The next variant to measure is one escan without an SSID (wildcard), then N escans with `nprobes` 1 each, one variant at a time.
- FR-3: Burst results never reach the net80211 scan cache, and a burst's end never calls `ieee80211_scan_done()`. The source does this (section 4); the board run checks that `hw.cywfm.scan_results` and `wpa_cli scan_results` do not change because of a burst.
- FR-4: The join goes out after every burst outcome (ended, timed out, not started, interface gone), and with the switch at 0 nothing changes. **read**: `driver/cywfm_wlburst.h:37-38`.
- NFR-1: The switch stays default 0 until 20 loads with it and 20 without, in alternating blocks of 5 on 2.4 GHz channel 11 with a monitor capture, show a gain (project rule).
- NFR-2: The burst adds at most 820 ms plus the commands to the first join (**read**: `driver/cywfm_wlburst.h:61-63`), well inside the 10 s that `wpa_supplicant` waits for an association.
- NFR-3: Load, burst, join and unload in a loop end with 0 panics and 0 hangs, and so do `ifconfig wlan0 down`, `destroy` and `kldunload` issued during the burst's wait.

## 7. Risks

- If the firmware ignores `nprobes` or stops after the first answer, every load sends the same number of burst probes. The counter then moves by a fixed amount, the first authentication carries a fixed number again, and the strict alternation stays. The earlier `join` experiment failed this way. FR-1 detects it. **open**.
- Collisions remain. If the counts are honoured and uniform over 1 to 16, two loads in a row draw the same count with probability 1/16. The failures where the access point answered and the board did not acknowledge (3 of 17 in the second capture, **measured**) have another cause, which the burst does not touch.
- The counter does not wrap in practice: it counts modulo 4096 (**standard**) and starts again at each load (**measured**), and 38 plus at most 16 is far from 4096.
- Results could reach net80211 only through a bug: the source drops them (section 4). A late event of an aborted burst carries an older sync ID, or arrives with `scanBusy` at 0, and is counted as stale or ignored. **read**: `driver/cywfm_scan.c:398-416`. Not run.
- `wpa_supplicant` sees no extra scan: its scans are cancelled while the join runs (section 4), the burst reports nothing, and its association wait is longer than the burst (NFR-2). Not run.
- A scan that `cywfmScanJoinStart()` has just aborted may still be ending in the firmware when the burst's escan arrives, and the firmware may refuse the escan as busy. The outcome is `not started` and the join goes on. Normally `wpa_supplicant` has finished its scan before it asks for the join. **open**.
- The burst also runs before a 5 GHz join. On a channel where the firmware does not allow active scanning it may scan passively and send no probe, which costs time and gains nothing. The firmware decides, since regulatory rules belong to it. **open**.
- The access point discards the first authentication only because the Retry bit is set (**standard**), and it was set in 38 of 40 first attempts (**measured**). Why the firmware's first copy carries Retry, or whether the monitor missed an earlier copy, is **open**. The burst does not change it.

## 8. Open questions

For the board run:

- Do the burst's probe requests and the authentication take consecutive numbers from one counter (FR-1)?
- Does firmware 7.45.286 honour `nprobes` and `active_time` for a single-channel escan with an SSID?
- What is the Pi 5's first-attempt rate per band, recorded the same way as the Pi 4's?

Owner decisions, none of which blocks the run:

- Should the burst run only before 2.4 GHz joins, since the failure was measured only there?
- Is a residual collision rate of 1/16 enough, or should the range grow (20 ms more join time for each extra probe)?
