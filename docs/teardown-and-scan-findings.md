# Interface teardown, scans during a join, transmit drops and btc_mode

Four problems seen on the boards with module 0.22.12, set against the driver source of that module and the FreeBSD tree `releng/15.1` at `3eb35a58c777` (tag `release/15.1.0-p8`; the boards run 15.1-RELEASE-p7). Each claim carries one mark: **read** (file and line), **measured** (a board run), **open** (neither). FreeBSD paths are relative to `sys/`. Requirements for the design are numbered FR-n and NFR-n; section 6 lists them together.

## 1. Fatal data abort at `ifconfig wlan0 destroy` (Pi 5)

### What was measured

- One load of `tools/first-join-delay.sh` with DHCP on and `net.inet6.ip6.auto_linklocal=0`: join, keys and a DHCP lease came normally. The script then killed `wpa_supplicant`, ran `pkill` on `dhclient` and at once `ifconfig wlan0 destroy`, without waiting for either process to exit (read: `tools/first-join-delay.sh:128-132, 238-239`). **measured**
- Kernel lines in that order: `dhclient` "Interface wlan0 is down", `leave: disassociation`, link down, `radio down`, `multicast filter: 0 groups`, then `Fatal data abort` printed by two CPUs at the same time. The register dumps of the two CPUs are interleaved, so which register belongs to which CPU is uncertain. The syslog copy ends inside the dump: no `pc`, `far`, `lr`, `esr` and no stack. No crash dump was found after the reboot. **measured**
- One CPU's `x7` is `0x65696c636864202c`, the bytes `, dhclie`, a fragment of `dhclient`'s exit message. That CPU was copying syslog text, or had just done so, when it faulted. **measured** (the reading of the register is inferred)
- In the load before it, in the same log, the order was different: the address was deleted first, then the multicast update, then `leave` and `radio down`, and `wpa_supplicant` logged its exit ioctls failing with "Device not configured". That teardown ended without a fault. **measured**

In `ieee80211_vap_detach()` the interface teardown (`ether_ifdetach()`, which removes addresses and groups and queues the multicast update) comes before `ieee80211_stop()` (read: `net80211/ieee80211.c:760, 762`). A destroy alone therefore logs the multicast update before `leave` and `radio down`, as in the clean load. In the aborting load `leave` and `radio down` came first, so some other thread took `wlan0` down through `SIOCSIFFLAGS` while the destroy was starting (inferred). The `dhclient` line fits: it saw the interface go down before any address was removed. Which process sent the down is open. `wpa_supplicant` on its way out is the candidate, since it was still sending ioctls during the destroy in the load before.

### The destroy path in FreeBSD 15.1 (read)

- `ifconfig wlan0 destroy` reaches `if_clone_destroyif()`, which holds `ifnet_detach_sxlock` exclusive for the whole destroy (`net/if_clone.c:476-484`; the lock is recursive, `net/if.c:347-349`), then `wlan_clone_destroy()`, which only calls `ic->ic_vap_delete(vap)` (`net80211/ieee80211_freebsd.c:172-180`).
- `ieee80211_vap_detach()` (`net80211/ieee80211.c:748-824`): `ether_ifdetach()` at 760, `ieee80211_stop()` at 762, drains the vap's state, beacon-miss and WME tasks and `ic_parent_task` (767-774), takes the vap off `ic_vaps` (778), `if_free()` at 821. `ic_mcast_task` is not drained.
- `if_detach_internal()` (`net/if.c:1117-1271`): epoch wait (1135), `if_down()` (1155), `if_purgeaddrs()` (1193), `in_ifdetach()` (1196), `in6_ifdetach()` (1206), `if_purgemaddrs()` (1208), `if_dead()` (1218), `if_afdata[]` cleared (1243-1255), epoch wait (1265), then the per-family detach that frees the data (1266-1270).
- An ioctl on `wlan0` holds only the ifnet: `ifioctl()` takes `ifunit_ref()` (3062), calls the handler, and drops the reference with `if_rele()` (3096) (`net/if.c`). The vap is driver memory that this reference does not cover.
- `ieee80211_ioctl()` guards itself with a counter in the vap: `ieee80211_com_vincref(vap)` at entry (`net80211/ieee80211_ioctl.c:3597`) and `ieee80211_com_vdecref(vap)` at exit (3728-3729). The `SIOCSIFFLAGS` down path sleeps in `ieee80211_waitfor_parent()` and then calls `ieee80211_vap_sync_mac_address(vap)` (3647-3650).
- Only `ieee80211_com_vdetach(vap)` waits for that counter to reach 0, in 250 ms pauses with no upper bound (`net80211/ieee80211_freebsd.c:399-408`). Its only caller is `ieee80211_ifdetach()` (`net80211/ieee80211.c:394-397`), the detach of the whole com at unload. No driver in `sys/` calls it. A clone destroy does not wait for ioctls in progress.

### What the driver holds (read)

`cywfmWlVapDelete()` (`driver/cywfm_wlan.c:388-422`) turns the monitor hook off (393), clears the slot under `cywfmWlSx` taken exclusive (394-396), cancels and drains the access point retry (397), waits for the network epoch (399), calls `ieee80211_vap_detach()` (400) and frees the vap (421).

| Holder | How it reaches the vap or ifnet | After the free |
| --- | --- | --- |
| event, scan, link, fcguard, offload tasks | `cywfmWlVapHold()` and the like, `cywfmWlSx` shared (`driver/cywfm_wlan.c:282-323`, `driver/cywfm_offload.c:178-203`) | slot is NULL: nothing |
| transmit from net80211 | `cywfmIfEnqueue()` looks the vap up in the slots under `sc->txMtx`; no slot gives `ENETDOWN` (`driver/cywfm_ifnet.c:208-240`) | nothing queued |
| receive | slot vap read inside the epoch (`driver/cywfm_datapath.c:154-219`); the delete waits for the epoch | nothing delivered |
| queued packets, held EAPOL frame | flushed and freed when the slot is cleared (`driver/cywfm_ifstate.c:134-149`) | none left |
| multicast update | walks `ic_vaps` under the com lock and keeps no pointer (`driver/cywfm_mcast.c:59-89`) | vap no longer on the list |
| ioctl wrapper `cywfmKeysIoctl()` | installed on every `wlanN` (`driver/cywfm_keys.c:432`); reads the vap before `ieee80211_ioctl()` takes its counter (345-355) | can run on after the free |

The wrapper's comment already says the ioctl reference holds the ifnet and not the vap (`driver/cywfm_keys.c:337-339`). No other driver path keeps a vap or ifnet pointer past the free.

### Candidates, most likely first

1. An ioctl in progress outlives the vap. A `SIOCSIFFLAGS` down from another process sleeps in `ieee80211_waitfor_parent()` while the destroy runs `ieee80211_vap_detach()` and the driver frees the vap. On waking, the ioctl reads the freed vap in `ieee80211_vap_sync_mac_address()` and writes to it in `ieee80211_com_vdecref()`. A write into freed memory that has been handed out again can break a thread that has nothing to do with Wi-Fi, which fits two CPUs faulting at once, one of them in a copy of syslog text. Mechanism read; the overlap of a down with the destroy measured; the fault's own address open.
2. A sender through a route to the detached interface. This is the mechanism of the IPv6 abort on the Zero 2 W: `ip6_output()` reading `if_afdata[AF_INET6]` after `net/if.c:1253` cleared it. With link-local addresses off, `wlan0` had no IPv6 address, so that path had no traffic (inferred). The IPv4 send path has no counterpart: `netinet/ip_output.c` does not read `if_afdata`, and `ether_output()` refuses a down interface (`net/if_ethersubr.c:337-339`) before the ARP lookup that reads it (`netinet/if_ether.c:625`, `netinet/in_var.h:105-106`); `if_down()` comes before the clear (`net/if.c:1155`, 1253). Read. IPv4 timers (IGMP) were not traced: open.
3. A driver pointer kept past the free. None found in the table above. Read.

What would decide it:

- The fault address and stack. The arm64 kernel prints a stack on panic (`KDB_TRACE`, `arm64/conf/std.arm64:76`), but on the Pi 5 that text goes to the board's UART console, and the USB serial adapter cannot be a console on GENERIC ([pi5-hang-diagnostics.md](pi5-hang-diagnostics.md), section 1). A capture of the UART console, or a crash dump with `dumpdev` set (same file, section 3), gives `far` and the stack.
- Two loops of N teardowns each. Loop W waits for `wpa_supplicant` and `dhclient` to exit (`pwait`) before the destroy. Loop R starts `ifconfig wlan0 down` and `ifconfig wlan0 destroy` together. Candidate 1 predicts aborts in R and none in W.

## 2. Scan requests refused during a join (Pi 5)

**Measured** (Pi 5, module 0.22.11, network start from `rc.conf`): as the join started, the firmware ended a running scan with status 4 (abort). In the 0.8 s until the join's authentication timeout, 29 scan numbers (3 to 31) were refused, each logged as `set escan: firmware error -16 (busy)` and `scan N not started: errno 16`. That is one attempt about every 28 ms, the time of two firmware commands (`UP` and `escan`) at `poll_ms=10`. `scan_busy` was reported as 29 after one run and 0 after another with the same lines (open: the counter output itself was not checked).

Who asks (read):

- net80211 does not stop a scan when a station moves from SCAN to AUTH; only a move to INIT cancels it (`net80211/ieee80211_proto.c:2858-2860`). The scan a station starts in SCAN is active, has no end time and lacks `IEEE80211_SCAN_ONCE` (`net80211/ieee80211_scan.c:410-416`).
- `cywfmScanCurchan()` answers a refused `escan` by giving up the flag and calling `ieee80211_scan_done()` at once (`driver/cywfm_scan.c:210-219`). That wakes the scan task with no delay (`net80211/ieee80211_scan_sw.c:596-610`). `scan_end()` asks the station module, which returns 0 when it picks nothing (`net80211/ieee80211_scan_sta.c:1286-1309`), and restarts the scan while it is not cancelled, not `ONCE` and not past its end time (`net80211/ieee80211_scan_sw.c:850-869`). The restart calls `ic_scan_curchan` again (771).
- The loop is net80211's own scan restart running against the busy firmware, slowed only by the two firmware commands. [boards.md](boards.md) attributes these requests to `wpa_supplicant`; the rate and the restart code point to net80211 (inferred). Whether the scan was started by the vap's SCAN state or by a `wpa_supplicant` request is open. `wlandebug +scan` on `wlan0` prints the flags of each scan start (`net80211/ieee80211_scan.c:376-385`; `IEEE80211_DEBUG` is set in `arm64/conf/std.dev:123`).

Why the counter can disagree with the lines (read): each logged `set escan` refusal with status -16 goes through `cywfmCtlCallIf()`, which counts it in `scanBusyAnswers` (`driver/cywfm_ctl.c:224-234`, `driver/cywfm_ctlvar.c:125-140`), so within one start the lines and the counter match one to one. The counter lives in the softc, which `cywfmInit()` clears at every load and at every restart by error recovery (`driver/cywfm.c:346-359`); syslog keeps the lines of the start before. A reading of 0 next to 29 lines means the reading and the lines came from different starts, or the reading came before the join. Which one it was is open. Separately, `hw.cywfm.scans` counts scan numbers taken, including scans that never started (`driver/cywfm_scan.c:201`), while its description says "Scans sent to the firmware" (101-102).

What the driver should do (the design is the architect's):

- FR-6. While a firmware join runs, no `escan` goes to the firmware and net80211's scan does not restart in a tight loop. If the driver ended the scan at once without a command, the loop would spin at task speed, because the firmware command is now its only delay. Two ways out: the scan stays open until the join ends (join result, failure or join timeout) and then ends; or the driver cancels net80211's scan when it starts the join, since a cancelled scan is not restarted (`net80211/ieee80211_scan_sw.c:850`).
- FR-7. Target, measured on Pi 4 and Pi 5 joins: no `scan N not started: errno 16` line per join, and join times no worse than before.
- FR-8. Docs and test kits read `scan_busy` in the same start as the log lines they compare it with (log mark after the load, `hw.cywfm.restarts` unchanged). [sysctl.md](sysctl.md) states that the counter starts at 0 with every start.
- NFR-3. The description of `hw.cywfm.scans` and what it counts agree.

## 3. `tx_drop.queue_full` while receiving TCP (Pi 4)

**Measured** (Pi 4, 5 GHz channel 36, three runs of 256 MiB towards the board): 40.28 to 40.70 Mbit/s, `rx_packets` +560 thousand, `tx_packets` +167 thousand, `tx_drop.queue_full` from 0 to 118415, `flow_stops` 38. The three runs from the board that followed (43.60 to 44.15 Mbit/s, 560 thousand packets sent) added 180 drops and 311 flow stops. The dropped packets are TCP acknowledgements, about 4 in 10 of them; throughput stayed close to the other direction because acknowledgements are cumulative.

What the queue does (read): one limit of `CYWFM_TXQ_MAX` 128 packets over all slots (`driver/cywfm_var.h:134`, `driver/cywfm_data.c:224-246`). A full queue refuses the frame with `ENOBUFS` (`driver/cywfm_ifnet.c:230-231`), and net80211 frees it and counts an output error on `wlan0` (`net80211/ieee80211_freebsd.c:753-765`). The poll thread reads up to 16 frames per round (`driver/cywfm_frame.c:55`), then the control slot, then sends up to 16 packets while the firmware's credit window and flow control mask allow (`driver/cywfm_datapath.c:78, 242-292`; `driver/cywfm_poll.c:176-212`). With packets waiting and the gate shut it sleeps `poll_tx_ms` (1 ms), or `poll_ms` while flow control holds (`driver/cywfm_data.c:134-145`).

FreeBSD 15.1 (read): `ic_transmit` runs with the com's transmit lock held (`net80211/ieee80211_freebsd.c:752`) and has no backpressure path. Stock drivers queue in an `mbufq` of `ifqmaxlen` and return the `ENOBUFS` of `mbufq_enqueue()` when it is full (`dev/iwm/if_iwm.c:4922-4926, 5982`; `sys/mbuf.h:1645-1649`). The driver's drop-tail with `ENOBUFS` follows that convention.

With 16 sends per round against about one acknowledgement per three received segments, the round itself does not limit sending; the credit window or the round rate does (inferred). Which one is open: `tx_waits` (rounds that ended waiting for a credit), `tx_queue_peak`, `poll_us` and `flow_stops`, sampled during the run, decide it.

- FR-9. Before any change, a receive run records those counters and classifies the drops as credit-bound, flow-control-bound or round-bound.
- NFR-4. `ic_transmit` stays non-blocking and keeps `ENOBUFS` for a full queue. A change of the queue depth needs a measured gain in throughput or loss, not only fewer drops.

## 4. `hw.cywfm.btc_mode` 0 after load, 1 after `wlan0` create (Zero 2 W)

**Measured** (Zero 2 W, one load): with no `wlan0`, the sysctl read 0 and `fw_get=btc_mode/x` gave word 0. After `ifconfig wlan0 create` the sysctl read 1 and `fw_get` gave `0x1`; a second read gave 1. The Pi 4 observation in [boards.md](boards.md) (firmware 1 with `wlan0` created, the old cached sysctl 0) and the Pi 5 load line (`btc_mode = 0` at load) fit the same pattern.

Read: the sysctl asks the firmware at every read (`driver/cywfm_btc.c:54-72`); the load line `btc_mode = N (... read from the firmware at load)` is one read in stage `settings` (82-95). Nothing is cached and the module writes no coexistence setting, so the sysctl is right and the firmware's own value changes between load and create. Which command changes it (the country set at create, `UP`, or something else) is open.

Two docs still describe the old behaviour. [bt-coex.md](bt-coex.md) says the module reads the value once at load and the sysctl shows it (lines 3, 12), and its hypothesis 1 (line 51) assumes the firmware runs with 0. [sysctl.md](sysctl.md) and the man page describe the per-call read correctly but call it not run on a board.

- FR-11. [bt-coex.md](bt-coex.md), [sysctl.md](sysctl.md) and `cywfm(4)` say that the firmware reports 0 before the first interface exists and 1 after create, and that the line at load shows the value before any interface.
- FR-12. A probe on each board reads `fw_get=btc_mode/x` after load, after create without `country`, after `ifconfig wlan0 country GB` and after `up`, to find the step.
- FR-13. `tools/btc-mode-test.sh` compares the sysctl with `fw_get` only right after load, where both are 0; the same comparison also runs after create.

## 5. Board differences for these topics

| | Pi 4 | Zero 2 W | Pi 5 |
| --- | --- | --- | --- |
| Chip, firmware | CYW43455, 7.45.286 | CYW43436s, 7.45.96.s1 | CYW43455 rev 6, 7.45.286 |
| Wi-Fi controller | Arasan, interrupt shared with the SD card | Arasan | `sdhci_acpi1` |
| Abort at destroy | none recorded with link-local off | one in `ip6_output()` with link-local on, none with it off | one with link-local off, stack not captured |
| Busy scans during a join | yes ([boards.md](boards.md)) | not measured | 29 in one join |
| `queue_full` receiving TCP | 118415 in three runs | not run | not run |
| `btc_mode` before and after create | firmware 1 after create | 0, then 1 | 0 at load, not read after create |
| Panic text reaches | serial console on the UART | serial console on the UART | UART only; the USB adapter is no console on GENERIC |

Sources: [boards.md](boards.md), [bt-coex.md](bt-coex.md), [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md) and the measurements above. Teardowns with link-local off ran more than 100 times on the Zero 2 W and the Pi 4 without an abort (measured).

## 6. Requirements

- FR-1. `cywfmWlVapDelete()` makes later ioctls on the vap fail and waits until none is in progress before `ieee80211_vap_detach()`. net80211 has the means: `ieee80211_com_vdetach(vap)` sets the detached flag, after which `ieee80211_com_vincref()` answers `ENETDOWN`, and waits for the counter (`net80211/ieee80211_freebsd.c:365-383, 399-408`). Calling it from the driver, or keeping a counter of the driver's own in the wrapper, is a design choice.
- FR-2. `cywfmKeysIoctl()` reads the vap only under that protection (`driver/cywfm_keys.c:345-355`).
- FR-3. The unload path stays correct. `ieee80211_ifdetach()` calls `ieee80211_com_vdetach()` for every vap still present and then destroys it, so with FR-1 the call runs twice for such a vap; it sets a flag and waits for 0, so the second call returns at once (read).
- FR-4. A teardown race test: `wpa_supplicant` killed without waiting, `down` and `destroy` started together, N loads per board, aborts, panics and hangs counted (test-author).
- FR-5. The next Pi 5 teardown runs keep a way to read the fault: UART console capture or crash dumps.
- FR-6 to FR-8: section 2. FR-9: section 3. FR-11 to FR-13: section 4.
- NFR-1. The wait in FR-1 has a bound or a log line. `ieee80211_com_vdetach()` pauses without a limit; an ioctl stuck on a firmware command would hang the destroy, which holds `ifnet_detach_sxlock` and so blocks every other interface detach and destroy in the system.
- NFR-2. No sleep under a mutex: the wait runs where `cywfmWlVapDelete()` holds no lock. The new wait goes into [development.md](development.md) and the lock order at the top of `driver/cywfm_poll.c`.
- NFR-3: section 2. NFR-4: section 3.

## 7. Open questions and risks

- Which process sent the `SIOCSIFFLAGS` down during the destroy (section 1). `ktrace` of `wpa_supplicant` at exit, or the loops W and R, answer it.
- How often the abort happens: one fault is on record, out of an unknown number of teardowns with this order.
- Whether the Pi 5 install keeps crash dumps (`dumpdev`), and why none was found after this reboot.
- Risk in FR-1: an ioctl in progress may itself wait on the net80211 task queue (`ieee80211_waitfor_parent()`), so the destroy must not hold anything that task needs while it waits. Read, not run.
- Section 2: which request started the scan that ran into the join, and whether cancelling net80211's scan at join start changes when `wpa_supplicant` sees scan results.
- Section 3: credit, flow control or round rate.
- Section 4: the command that moves `btc_mode` from 0 to 1, and whether the Pi 5 does the same after create.
