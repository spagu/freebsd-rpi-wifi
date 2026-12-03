# Vap teardown, scans during a join, transmit drop classes and btc_mode

Design for the requirements FR-1 to FR-13 and NFR-1 to NFR-4 of [teardown-and-scan-findings.md](teardown-and-scan-findings.md) (section 6). Each claim about FreeBSD carries a path relative to `sys/` of `releng/15.1`. Each claim about the driver names its file. Nothing here has been compiled or run yet; every board step is in section 10.

All code is written and reviewed before the first board build. Where a requirement depends on a measurement (FR-9, FR-12), the code part is only the instrument; the change of behaviour waits for the measurement and is listed in section 11.

## 1. Place in the module

| Topic | Files | Stage (`hw.cywfm.stop_after`) | Mirror in `cywfmStop()` |
| --- | --- | --- | --- |
| Ioctl gate (FR-1 to FR-3) | new `driver/cywfm_wlgate.c`, `.h` (no kernel); `driver/cywfm_wlan.c`, `driver/cywfm_keys.c`, `driver/cywfm_var.h`, `driver/Makefile` | `net80211` | `cywfmWlDetach()` destroys the gate's mutex after `ieee80211_ifdetach()`; nothing new in `cywfmStop()` itself |
| Scans during a join (FR-6 to FR-8, NFR-3) | `driver/cywfm_scan.c`, `driver/cywfm_assoc.c`, `driver/cywfm_wlscan.c`, `.h`, `driver/cywfm_var.h` | `net80211` | none: no new task, timer or lock |
| Drop classes (FR-9) | `driver/cywfm_data.c`, `.h`, `driver/cywfm_ifnet.c` | `net80211` | none: counters in `dataStats`, cleared by `cywfmInit()` |
| Version | `driver/cywfm.c` | | |

The bus layer is not touched. Everything sits in the net80211 glue that `mmcbr` and `sdiob` share, so both builds take it unchanged; `sdiob` lacks nothing here. No board profile field is added: none of the three problems differs by board in a way the code has to know (findings, section 5).

## 2. Ioctl gate for the vap (FR-1 to FR-4, NFR-1, NFR-2)

### Choice

net80211 offers `ieee80211_com_vdetach()`: it sets `IEEE80211_COM_DETACHED` and waits, in 250 ms pauses without a limit, for the counter that `ieee80211_ioctl()` takes (`net80211/ieee80211_freebsd.c:364-408`, `net80211/ieee80211_ioctl.c:3596-3598, 3728-3729`). It is not enough on its own, for three reasons (read):

1. `cywfmKeysIoctl()` reads the vap (`if_getsoftc()`, `iv_opmode`) before `ieee80211_ioctl()` takes the counter (`driver/cywfm_keys.c:345-355`), and after it returns it still sleeps in `cywfmCountryDrain()` (362). Neither part is covered.
2. `SIOCSIFMTU` and `SIOCG80211STATS` take no counter (`ic_used`, `ieee80211_ioctl.c:3596`); `SIOCG80211STATS` copies out of the vap (3671-3675).
3. The wait has no bound and logs nothing, which NFR-1 rules out.

The driver therefore keeps its own gate in the wrapper, around the whole of `cywfmKeysIoctl()`. The wrapper is the `if_ioctl` of every `wlanN` this driver creates (`cywfmKeysVap()`, `driver/cywfm_keys.c:426-433`), so every ioctl on the interface passes it. The gate is keyed by the `ifnet` pointer, not by the vap, so a refused call never touches vap memory. The ifnet itself stays valid while the ioctl runs, because `ifioctl()` holds a reference (`net/if.c:3062, 3096`).

The unload path keeps `ieee80211_com_vdetach()` as net80211 calls it (`net80211/ieee80211.c:394-397`). After it, `ieee80211_vap_destroy()` reaches `cywfmWlVapDelete()`, whose gate wait then only covers the wrapper's own tail. FR-3 holds without a second call (read).

### Pure part: `driver/cywfm_wlgate.c`

A table with one entry per slot (`CYWFM_IF_MAX`): key (`const void *`, the ifnet; NULL when closed), calls in progress, closing flag. The caller holds the gate's mutex; the file has no locks, atomics or kernel headers.

- `cywfmWlGateOpen(g, slot, key)`: the entry takes the key; calls must be 0 (returns false otherwise, and the caller logs it as a driver bug).
- `cywfmWlGateEnter(g, key)`: the slot whose open entry has this key, with calls raised by one; -1 when no open entry has it.
- `cywfmWlGateExit(g, slot)`: calls lowered by one; true when it reached 0 on a closing entry (the caller wakes the waiter). Lowering 0 changes nothing and returns false.
- `cywfmWlGateClose(g, slot)`: key NULL, closing set; returns the calls still in progress.
- `cywfmWlGateWaitStep(calls, waitedMs, logged)`: `DONE` when calls is 0, `LOG` once when `waitedMs` reaches `CYWFM_WL_GATE_LOG_MS` (5000), `WAIT` otherwise.
- `cywfmWlGateDone(g, slot)`: clears closing after the wait.

Host test `tests/test_wlgate.c` covers: enter on an unknown key; open, enter, exit; two calls on one slot and one on the other; close with 0 calls; close with 2 calls, then an enter refused and the second exit returning true; an exit on 0; open refused while calls are not 0; reopen after done; the wait step at 0, 4999 and 5000 ms, logged once and not again.

### Kernel glue

In `driver/cywfm_wlan.c`, next to `cywfmWlSx` and with the same lifetime: a static gate and a leaf mutex `cywfmWlIoMtx`, created in `cywfmWlAttach()` before `cywfmWlUp` is set and destroyed in `cywfmWlDetach()` after `ieee80211_ifdetach()` (every vap is gone then). Two functions for the wrapper, `cywfmWlIoEnter(if_t ifp)` (slot or -1) and `cywfmWlIoExit(int slot)`, each take the mutex only to call the pure function.

- `cywfmWlVapCreate()` opens the slot's entry with `vap->iv_ifp` right after `cywfmKeysVap()`, before `ieee80211_vap_attach()` makes the interface visible. No step after that can fail.
- `cywfmWlVapDelete()` starts with the gate, before every step it has now: close, then `msleep(..., &cywfmWlIoMtx, 0, "cywfmio", hz / 10)` until `DONE`, waking on the last exit. At `LOG` it prints one line, `cywfm: <ifname> destroy waits for N ioctl(s) in progress`, and when that line was printed it also prints the time waited at the end. With `hw.cywfm.debug` every wait longer than 0 ms is logged. The order of the existing steps does not change.
- `cywfmKeysIoctl()` calls `cywfmWlIoEnter(ifp)` first and returns `ENXIO` when it gets -1 (the same "Device not configured" that `wpa_supplicant` already logged in the clean teardown). Only then does it read the vap. Every return goes through one exit at the end, which calls `cywfmWlIoExit()`.

Counters, in the softc and read-only (they start at 0 with every start, like the others): `hw.cywfm.ioctl_refused` (ioctls refused while their vap was going), `hw.cywfm.vap_delete_waits` (deletes that found at least one ioctl in progress) and `hw.cywfm.vap_delete_wait_ms` (the longest such wait). The race test reads them to tell whether a teardown hit the race at all.

### Bound and locks

The wait has no upper bound. Freeing the vap after a timeout is the bug this gate removes, so the bound is the log line at 5 s (NFR-1). Every wait an ioctl can be in ends without the destroy: firmware commands give up after `ctl_timeout_ms` (at most 10000 ms, `driver/cywfm_ctl.c:47, 146`), `ieee80211_waitfor_parent()` waits for the parent task, which sends commands, and `cywfmCountryDrain()` waits for the country task. None of them needs a lock the destroy holds. The destroy holds only `ifnet_detach_sxlock` (`net/if_clone.c:480-482`), and the kernel takes that lock elsewhere only for interface detaches and moves between vnets (`net/if.c:1095, 1356, 1412`), which an ioctl inside the driver does not reach (read).

`cywfmWlIoMtx` is a leaf: never held with another driver lock and never across a call out of the gate functions. The wrapper takes it with no lock held (`driver/cywfm_keys.c:334`), the delete with no driver lock held (`cywfmWlSx` is released at `driver/cywfm_wlan.c:396`). The only sleep is `msleep()` on the mutex itself, as `cywfmRecMtx` does (`driver/cywfm_recover.c:485`). The paragraph goes into the lock comment at the top of `driver/cywfm_poll.c` and into [development.md](development.md), section Locks (NFR-2).

### Error paths

- Unload with an ioctl in progress: net80211's `ieee80211_com_vdetach()` waits first, then the delete's gate wait covers the wrapper's tail.
- A partial start: if `cywfmWlAttach()` never ran, `cywfmWlDetach()` returns at `cywfmWlUp` and the mutex was never created. A create that fails in `ieee80211_vap_setup()` returns before the entry is opened.
- Error recovery: the restart runs `cywfmStop()`, so `ieee80211_ifdetach()` and the same delete. Nothing new.
- Unload while a clone destroy is running: `ieee80211_ifdetach()` may read a vap from `ic_vaps` that the destroy is about to free. That race lies in net80211 and is older than this change (read); it is not part of this design (section 11, B4).

## 3. Scans during a join (FR-6 to FR-8, NFR-3)

### Choice: cancel net80211's scan when the join starts

In `sta_newstate()` net80211 cancels a scan when the state leaves anything but SCAN (`net80211/ieee80211_sta.c:241-242`), so SCAN to AUTH keeps it on purpose. For a software scan the AUTH comes from the scan's own pick, which ends it (`net80211/ieee80211_scan_sta.c:1313-1317`). A join that `wpa_supplicant` asks for (`MLME_ASSOC`) comes from outside, and the scan goes on. A cancelled scan is never restarted (`net80211/ieee80211_scan_sw.c:850`), and stock firmware drivers already cancel net80211's scan when their firmware cannot scan: `rsu_scan_start()` does it when the survey command fails (`dev/usb/wlan/if_rsu.c:752-755, 2198-2200`).

Holding the scan open until the join ends would need a hook at every end of a join (event, failure, timeout, down) and would restart the station scan in RUN, during the four-way handshake. Cancelling needs one call at the start and one rule for new scans. It also changes little for `wpa_supplicant`: each restart of the loop already sent it a scan-done message (`ieee80211_notify_scan_done()`, `ieee80211_scan_sw.c:865`), and a cancel sends one (`scan_done()`, 937-940). Read, not run.

### Change

1. `driver/cywfm_assoc.c`: a flag `cywfmAssocJoining`, written at the top of `cywfmAssocNewState()` for every station change, before the early return: 1 when `nstate` is AUTH, else 0. It stays 1 through AUTH to AUTH (the rejoin) and goes to 0 at RUN, SCAN or INIT. `bool cywfmAssocJoinRuns(void)` reads it. All writers and the reader run in net80211's task thread; the flag is still an atomic, as `cywfmJoinRefused` is.
2. In the join branch, before `cywfmAssocSend()` and with the com lock dropped, `cywfmScanJoinStart(vap)` in `driver/cywfm_scan.c` runs. It calls `cywfmScanEnd(ic)` (the existing function: skips a probe burst, takes the flag from its owner, cancels the scan timeout, sends the abort) and then `ieee80211_cancel_scan(vap)`. When `IEEE80211_F_SCAN` was set it also counts. The burst comes later inside `cywfmAssocSend()` and is not affected. A late end event for the aborted scan finds the flag at 0 and is ignored (`driver/cywfm_scan.c:351-353`).
3. `cywfmScanCurchan()` asks a new pure rule in `driver/cywfm_wlscan.c` first: `cywfmWlScanGo(bool joining, u_int busyOwner)` returns `SEND` (no join, flag free), `SENT` (no join, flag taken: the existing early return) or `CANCEL` (a join runs). On `CANCEL` it sends no command, takes no scan number, logs nothing, counts, and calls `ieee80211_cancel_scan(ss->ss_vap)`. The call is safe there: `ic_scan_curchan` runs with the com lock dropped (`ieee80211_scan_sw.c:752, 771`), and on return the scan task sees the cancel and ends the scan without a restart (780-784, 850). This covers scans asked for during the join, `wpa_supplicant`'s included.
4. The refusal path of an `escan` (`driver/cywfm_scan.c:210-219`) stays as it is for refusals outside a join.

New counter `hw.cywfm.scan_join_cancels`: cancel requests for a net80211 scan of the joining vap, made because a firmware join ran (net80211 keeps its cancel flag private, so a repeated request counts again). It has one writer, the task thread. `hw.cywfm.scans` keeps its value and gets a true description (NFR-3): "Scan numbers taken: escan requests made, refused ones and probe bursts included". A cancelled scan takes no number.

Host test, `tests/test_wlscan.c`: the three outcomes of `cywfmWlScanGo()`, and `CANCEL` with the flag taken (no such state should exist; the rule still cancels).

### What does not change, and FR-7

Join commands, their order and timeouts stay as they are. One command is added only when the driver still owns a firmware scan at the join start: the abort, before the join's commands. The firmware ended such a scan by itself at the join (status 4, measured); now the driver's abort ends it a few milliseconds earlier. The target of FR-7 is no `scan N not started: errno 16` line per join on the Pi 4 and the Pi 5, with join times no worse; the kits in section 9 measure both.

No switch: the change only acts while a join runs, and it removes the loop that sent about 29 refused commands per join on the Pi 5. Whether to put it behind a switch that is off by default is an open decision (section 12).

### Optional check at the timeout arm (`driver/cywfm_scan.c:221-223`)

Not done. A timeout armed after the end event of its own scan fires once, 10 s later, and `cywfmWlScanTimeoutOwns()` discards it because the flag no longer holds that scan number (`driver/cywfm_scan.c:157-162`). The next scan re-arms the same timeout task. A check at the arm would save one harmless task run.

### FR-8: counter and log in the same start

`scan_busy` lives in the softc, which every start clears (`driver/cywfm.c:346-359`). The kits compare it with the log lines of the same start: they take the syslog line count after the load, read `hw.cywfm.restarts` before and after, and report a mismatch only when `restarts` did not move (section 9). [sysctl.md](sysctl.md) gets one sentence saying that the counters of the softc start at 0 with every start, a load or a restart by the recovery.

Text for [boards.md](boards.md), item "Busy answers to scans" (tech-writer), once the joins of section 10 have run: "While a join runs the firmware refuses scan requests with error -16 (busy). net80211's own station scan, not `wpa_supplicant`, asked again after each refusal, about every 28 ms on the Pi 5. The module now cancels that scan when the join starts and sends no scan while a join runs; `scan_join_cancels` counts the cancels." Until then only the first sentence changes: the requests come from net80211's scan restart (read), not from `wpa_supplicant`.

## 4. Transmit drop classes (FR-9, NFR-4)

Instrument only; the queue, its depth and `ENOBUFS` stay (NFR-4).

- Pure, `driver/cywfm_data.c`: `enum cywfmTxFullWhy cywfmDataFullWhy(uint8_t txSeq, uint8_t txWindow, uint8_t fcMask, uint8_t prio)`: `FLOW` when the flow control bit of the priority is set, `CREDIT` when `cywfmDataGate()` is shut by the window, `ROUND` when the gate is open (the poll thread has not come round yet). `struct cywfmDataStats` gets `txFullWhy[3]`.
- `cywfmIfEnqueue()` (`driver/cywfm_ifnet.c:208-240`) counts the class when the drop is `CYWFM_TXD_QFULL`, under `sc->txMtx` as the drop itself, so the three classes add up to `tx_drop.queue_full`. It reads `txSeq`, `txWindow` and `fcMask` without the poll thread's ownership; a stale byte moves one drop into a neighbouring class and nothing else. No log line.
- Sysctls: `hw.cywfm.tx_drop.queue_full_credit`, `queue_full_flow`, `queue_full_round`.
- Host test, `tests/test_data.c`: each class, the priority's own bit against another bit, a window at the wrap of the 8-bit sequence.

The sampling during a run is in `tools/tcp-throughput.sh` (section 9). The rule for reading a run: the class with most drops names the bound; `tx_waits` per poll and the highest `poll_us` sampled confirm credit or round. The change that follows is in section 11.

## 5. btc_mode (FR-11 to FR-13)

No driver change: the sysctl already asks the firmware at each read (`driver/cywfm_btc.c:54-72`).

Text for the docs pass (docs-writer), to be checked against the probe of section 9 before it goes in:

- [bt-coex.md](bt-coex.md), line 3: "The module reads it at load and logs it; `hw.cywfm.btc_mode` asks the firmware again at every read." Line 12: "shows the value" becomes "asks the firmware at every read". Add after the list: "The firmware reports 0 before the first interface exists and 1 after `ifconfig wlan0 create` (measured on the Zero 2 W in one load; the Pi 4 reading fits it, the Pi 5 was not read after create). The line at load shows the value before any interface."
- Hypothesis 1 (line 51) gets: "The 0 is the value before any interface exists; with `wlan0` created the firmware reports 1 on the Zero 2 W and the Pi 4, so a running link does not have 0 there."
- [sysctl.md](sysctl.md) and `man/cywfm.4`: "not run on a board" becomes "measured on the Zero 2 W: 0 after load and 1 after `wlan0` create, each equal to `fw_get=btc_mode/x`".

## 6. Panic capture on the Pi 5 (FR-5)

Only the repository changes. A dump device is the one means that leaves a stack after a reboot on this board: arm64 clears the message buffer at boot, and the USB adapter is no console on GENERIC ([pi5-hang-diagnostics.md](pi5-hang-diagnostics.md), sections 1 and 3).

- `tools/board-lib.sh` gets `blPanicCheck`: prints `dumpon -l`, the result of `savecore -C`, the newest `/var/crash/info.N` and `kern.panic_reboot_wait_time`. It changes nothing.
- `tools/board-lib.sh` gets `blSync`: `fsync(1)` on the log after each step. `sync(2)` does not wait (pi5-hang-diagnostics.md, section 3); `fsync` waits for the file.
- `tools/teardown-race-test.sh` runs `blPanicCheck` before the first load and refuses to start with `CYWFM_REQUIRE_DUMP=1` and no dump device. With `-p` it loads nothing: it prints the last line of the previous log, the panic string of a new `/var/crash/info.N` and the step the run stopped at.

The owner decides on the board, the agent does not: either `dumpon` on the swap partition for the session (a runtime change, nothing written), or `dumpdev="AUTO"` kept in `/etc/rc.conf`, or a cable on the Pi 5's own UART header with a capture on the host. Each needs consent in the session (section 12).

## 7. Interface summary

| Name | Kind | Default | Where |
| --- | --- | --- | --- |
| `hw.cywfm.ioctl_refused` | counter, read only | 0 at each start | `driver/cywfm_wlan.c` |
| `hw.cywfm.vap_delete_waits` | counter | 0 | same |
| `hw.cywfm.vap_delete_wait_ms` | longest wait, ms | 0 | same |
| `hw.cywfm.scan_join_cancels` | counter | 0 | `driver/cywfm_scan.c` |
| `hw.cywfm.scans` | description only | | same |
| `hw.cywfm.tx_drop.queue_full_credit`, `_flow`, `_round` | counters | 0 | `driver/cywfm_ifnet.c` |

No new tunable or switch. Each line goes into [sysctl.md](sysctl.md) and `man/cywfm.4` in the docs pass, marked compiled until a board has run it.

## 8. Plan for driver-dev (worktree 1)

Files, this stream only: `driver/cywfm_wlgate.c`, `driver/cywfm_wlgate.h`, `driver/cywfm_wlan.c`, `driver/cywfm_keys.c`, `driver/cywfm_scan.c`, `driver/cywfm_assoc.c`, `driver/cywfm_wlscan.c`, `driver/cywfm_wlscan.h`, `driver/cywfm_data.c`, `driver/cywfm_data.h`, `driver/cywfm_ifnet.c`, `driver/cywfm_var.h`, `driver/cywfm_poll.c` (lock comment only), `driver/cywfm.c`, `driver/Makefile`, `tests/test_wlgate.c`, `tests/test_wlscan.c`, `tests/test_data.c`, `tests/Makefile`, `docs/development.md`.

| Step | Work | Done when |
| --- | --- | --- |
| D1 | `cywfm_wlgate.c`, `.h` and `tests/test_wlgate.c` with the cases of section 2; `tests/Makefile`: header comment, target, `test`, `coverage`, `clean` | `make test` green; `make coverage` shows 100 % of lines and branches of `cywfm_wlgate.c` |
| D2 | gate glue: mutex and gate in `cywfm_wlan.c`, open in create, close and wait first in delete, three counters, `cywfmWlIoEnter`/`Exit`; wrapper in `cywfm_keys.c` with one exit; prototypes and softc fields in `cywfm_var.h`; `cywfm_wlgate.c` in `driver/Makefile` | review: no vap read before the enter; every return of the wrapper passes the exit; the wait comes before `cywfmMonVapSet()`; the mutex is created before `cywfmWlUp` and destroyed after `ieee80211_ifdetach()` |
| D3 | lock comment in `cywfm_poll.c` and the Locks section of `docs/development.md`, text of section 2; `test_wlgate` named there | both name `cywfmWlIoMtx`, leaf, `msleep` on itself only |
| D4 | `cywfmWlScanGo()` in `cywfm_wlscan.c`, `.h`; cases in `tests/test_wlscan.c` | `cywfm_wlscan.c` at least 98 % of lines and branches |
| D5 | `cywfmAssocJoining` and `cywfmAssocJoinRuns()`; `cywfmScanJoinStart()` before `cywfmAssocSend()`; the rule in `cywfmScanCurchan()`; `scan_join_cancels`; description of `scans`; header comments of `cywfm_scan.c` and `cywfm_assoc.c` | review: the flag is written before the early return of `cywfmAssocNewState()`; the cancel runs with the com lock dropped; a cancelled scan takes no scan number |
| D6 | `cywfmDataFullWhy()` and `txFullWhy[]`; count and three sysctls in `cywfm_ifnet.c`; cases in `tests/test_data.c` | `cywfm_data.c` at least 98 %; the classes are counted in the same locked section as `queue_full` |
| D7 | `CYWFM_VERSION` to the version the owner picks (section 12) | `hw.cywfm.version` string changed |
| D8 | whole stream | `make test` and `make coverage` green; `style(9)`; no `#ifdef` per board; one commit on the stream's branch |

The compile for `mmcbr` and `sdiob` is the build-engineer's step after both streams are merged.

## 9. Plan for test-author (worktree 2)

Files, this stream only: `tools/teardown-race-test.sh` (new), `tools/board-lib.sh`, `tools/first-join-delay.sh`, `tools/join-count.awk`, `tools/join-summary.sh`, `tools/btc-mode-test.sh`, `tools/tcp-throughput.sh`, `tests/test_teardown_race.sh` (new), `tests/test_first_join_delay.sh`, `tests/test_join_summary.sh`, `tests/test_join_count.sh`, `tests/test_btc_mode.sh`, `tests/test_tcp_throughput.sh`, `tests/board_stubs.sh`, `Makefile`, `docs/teardown-scan-test-plan.md` (new).

| Step | Work | Done when |
| --- | --- | --- |
| A1 | `board-lib.sh`: `blSync` and `blPanicCheck` (section 6); stubs for `fsync`, `dumpon`, `savecore` in `board_stubs.sh` | the existing tests that source `board-lib.sh` still pass; a new case per helper |
| A2 | `teardown-race-test.sh` (below) and its host test; one line in `Makefile` | `make test` runs it green; cases: bad arguments (exit 2), missing helper, `CYWFM_REQUIRE_DUMP=1` without a device, each mode's command order, a destroy that does not return in `CYWFM_DESTROY_LIMIT`, `-p` after a log without its summary, masking, restore on a signal |
| A3 | `first-join-delay.sh`: before the destroy, wait for `wpa_supplicant` and `dhclient` with `pwait -t`; add `scan_busy scan_join_cancels restarts` to the default counters; per load the count of `not started: errno 16` lines since the load mark next to `scan_busy`, called `same` or `differs` only when `restarts` did not move (FR-8) | host test covers the wait, the three counters and both outcomes |
| A4 | `join-count.awk` (mode `cycle`) and `join-summary.sh`: `busy=N` on the `join-summary:` line, the refused scan lines of the load | both host tests cover 0 and N; the line still holds no SSID, MAC or address |
| A5 | `btc-mode-test.sh`: after the load checks, `ifconfig wlan0 create wlandev cywfm0` without country, then `ifconfig wlan0 country $CYWFM_COUNTRY` (default GB), then `up`; at each step the sysctl and `fw_get=btc_mode/x`; a check `equalcreate` (both equal after create, FR-13) and a line `btc-step: load=A create=B country=C up=D` (FR-12); the summary counts the first step at which 1 appears | host test: values from stubs for each step, `equalcreate` pass and fail, summary counts |
| A6 | `tcp-throughput.sh -s SECONDS` (default off): a sampler that writes `tx_waits polls poll_us tx_queued tx_queue_peak flow_stops fc_mask tx_drop.queue_full tx_drop.queue_full_credit/_flow/_round` every SECONDS to a file beside the log; after each run a line `tx-class: credit=a flow=b round=c waits_per_poll=w poll_us_max=u` from the deltas; a module without the class sysctls gives `tx-class: not available` | host test: sampler off by default, deltas from stub values, the old-module line; the script still prints no address |
| A7 | `docs/teardown-scan-test-plan.md`: runs per board, pass criteria, consent per board (section 10); the lines for the scripts list of `docs/development.md`, handed to the docs pass | humanizer pass; no task marks, dates or `data/` names |

`tools/teardown-race-test.sh`, the outline for A2. Per load: load, `wlan0` create with country GB, up, `wpa_supplicant` with `CYWFM_WPA` (outside the repository), wait for COMPLETED, `dhclient` with `CYWFM_DHCP=1`, counters before, then the teardown of the load's mode, then counters, new kernel lines and unload. The modes go round in `CYWFM_RACE_MODES` (default `R W`):

- `R`: `wpa_supplicant` and `dhclient` killed without waiting, `ifconfig wlan0 down &` and `ifconfig wlan0 destroy` started together (the order of the abort).
- `W`: both processes waited for with `pwait`, then the destroy alone (control).
- `S`: `CYWFM_RACE_READERS` loops (default 4) of `ifconfig wlan0` and `wpa_cli status` running while `down` and `destroy` start together.

Each step goes through `blStep` and `blSync`. A destroy that has not returned after `CYWFM_DESTROY_LIMIT` (default 60 s) is logged as a hang, and the run stops without a restore. The log defaults to `/var/tmp`, so it survives a reboot. The summary per mode counts loads run, destroys that returned 0, hangs, `Fatal`/`panic` lines, loads with `vap_delete_waits` raised, and `ioctl_refused` in total. `net.inet6.ip6.auto_linklocal` is logged, not changed.

## 10. Board runs (after both streams are merged and built)

| Run | Boards | Pass |
| --- | --- | --- |
| Race, modes R, W, S, 20 loads each | Pi 5 first (the abort was there), then Zero 2 W, Pi 4 | 0 panics, hangs and `Fatal` lines; at least one R or S load with `vap_delete_waits` raised, or the run says the race was not hit |
| Same on the old module, mode R | Pi 5, only if the owner wants the before/after count | counts only |
| Joins: `first-join-delay.sh` and `reload-test.sh` with `CYWFM_NET=1` | Pi 4, Pi 5 | `busy=0` on every `join-summary:` line; median join seconds no worse than the last run on record |
| TCP towards the board, 5 GHz, `-s 1` | Pi 4 and the host | a `tx-class:` line per run; the class decides the backlog row B1 |
| `btc-mode-test.sh`, 3 loads | Zero 2 W, Pi 4, Pi 5 | `equalcreate` passes; `btc-step` lines name the step |
| Gate on every board | all | load, bring-up to `net80211`, the function, unload, in a loop; 0 panics, hangs and restarts |

Each load on the Pi 4 needs the owner's consent in that session. On the Pi 5 the race run starts only with a dump device or the UART capture in place (section 6).

## 11. Backlog after the measurements

| Row | Size, model |
| --- | --- |
| B1. Transmit queue by the class FR-9 found: credit-bound, look at the credit handling; round-bound, look at the poll thread's rounds under receive load; flow-bound, nothing in the driver. Accept a change only with a throughput or loss gain (NFR-4). | M, Opus |
| B2. btc_mode: the step that sets 1 into [bt-coex.md](bt-coex.md), and whether the load line should say "before any interface". | S, Sonnet |
| B3. If mode R or S still aborts with the gate: the stack from the dump against candidates 2 and 3 of the findings (IPv4 timers not traced). | M, Opus |
| B4. Unload racing a clone destroy (section 2, error paths): only after it shows on a board; one option is to hold `ifnet_detach_sxlock` around `ieee80211_ifdetach()` in `cywfmWlDetach()`. | M, Opus |
| B5. If join times get worse with the cancel: hold the scan until the join ends instead (section 3). | M, Opus |
| B6. A FreeBSD report draft: a clone destroy does not wait for ioctls in progress, and `ieee80211_com_vdetach()` waits without a bound (`net80211/ieee80211_freebsd.c:172-180, 399-408`). | S, Opus |

## 12. Open decisions for the owner

1. Version: `0.22.13-t90` is proposed. The board logs of the findings came from `0.22.12-t90`, and a new number keeps runs of the fixed module apart from them. Keeping `0.22.12-t90` also satisfies the rule (above `0.22.11-t88` on `main`).
2. The scan cancel during a join without a switch (proposed), or behind `hw.cywfm.join_scan_cancel`, off by default, which leaves FR-7 unmet until it is turned on.
3. Panic capture on the Pi 5: `dumpon` for the session, `dumpdev="AUTO"` in `rc.conf`, or a UART cable. Each one is the owner's change.
4. The gate wait has no upper bound and logs at 5 s (proposed), or a hard bound after which the vap is leaked instead of freed.
5. Ioctls refused during a destroy return `ENXIO` (proposed) or `ENETDOWN` (net80211's value for a detached vap).
