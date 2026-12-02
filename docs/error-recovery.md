# Error recovery

What the module does when the bus fails, a firmware command gets no answer or the firmware stops. Sections 1 and 2 describe the module before the recovery was built, sections 3 to 11 describe the recovery, and section 12 gives the order of the work and the board checks.

Status: built and compiled for `mmcbr` and `sdiob` on the Pi 4 and for the Zero 2 W, 0 warnings. The decision, the stall memory and the trap record parsing are host-tested at 100% of lines and branches. The thread, the mutex, the sysctls and the chip reads are not host-tested. Board checks of module `0.22.8-t85` ran on all three boards: the Zero 2 W (FreeBSD 15.1), the Pi 4 (FreeBSD 15.1, `mmcbr`) and the Pi 5 (FreeBSD 15.0), each with the module built on the board, 0 warnings, 0 panics, 0 hangs and 0 board restarts ([Zero 2 W](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85), [Pi 4](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85), [Pi 5](boards.md#pi-5-error-recovery-and-board-defaults-0228-t85)). The real trap and its record ran on the Pi 4. The real `bus`, `frames` and `stall` faults have not run on any board; section 12 lists what ran and what did not.

Every statement carries one of these marks:

- read: in the source, with file and line (`driver/` files of this tree; Linux `brcmfmac` by file and function);
- measured: on a board, with the document that holds the run;
- design: decided here and built; compiled, and where the status above names a board check, measured there (the parts named in the status are also host-tested);
- not checked: an assumption that a step of the plan has to confirm.

The flow control stall and its guard are described in [net80211-design.md](net80211-design.md#flow-control-stall-what-the-module-reads-and-the-guard); this document refers to that section and does not repeat it.

## 1. Where the module notices a failure today

| Failure | Where it is seen | What happens now | Mark |
| --- | --- | --- | --- |
| Bus access fails in a poll round (status read, interrupt acknowledge, mailbox, control or data transmit) | `cywfmPollOnce()`, `cywfm_poll.c:164-187` | the round counts as failed; 10 failed rounds in a row (`CYWFM_POLL_MAX_ERRORS`, `cywfm_poll.c:74`) end the poll thread with `polling stopped after 10 failed polls` (`cywfm_poll.c:218-233`); a good round resets the count | read |
| A frame cannot be read, or its header is refused | `cywfmRxDrain()`, `cywfm_frame.c:212-220`; `cywfmRxFrame()`, `cywfm_frame.c:177-187` | `rx_errors` grows and the drain ends for this round; the round itself does not count as failed. A refused header logs up to 8 lines per load (all of them with `hw.cywfm.debug`) and drops the rest of the frame (`RF_TERM`); the mailbox word, a refused event frame and a dropped control frame are limited the same way | read |
| A control frame or data frame cannot be sent | `cywfm_frame.c:249-253`, `cywfm_datapath.c:274-277` | one log line per error; the round fails; the control slot is already empty, so the caller waits for its timeout | read |
| A firmware command gets no answer | `cywfmCtlWait()`, `cywfm_ctl.c:125-134` | after `ctl_timeout_ms` (default 1000, `cywfm_ctl.c:51`) the caller gets `ETIMEDOUT`, `ctl_timeouts` grows and one line is logged per command. Nothing counts timeouts in a row | read |
| The firmware halts (trap) | mailbox word with `HMB_DATA_FWHALT`, `cywfm_poll.c:150-153` | `fw_halted` in the chip state, one log line `the firmware reports a halt (trap)`; polling goes on and every later command times out one by one. `fwHalted` is never set back to false (`cywfm_var.h:333`; no other write in `driver/`) | read |
| After a trap every command times out until the unload | Pi 4, a write to `mgmt_frame` | as above | measured: [net80211-design.md](net80211-design.md), section 9, "Second read, and writes" |
| A request never comes back from the controller (`mmcbr`) | `cywfmCommand()`, `cywfm_host.c:103-121`, bounded at 5 s (`CYWFM_REQ_TIMEOUT_S`, `cywfm_host.c:42`) | `CMD<n> ... never completed`, `EBUSY`; every later command gets `EBUSY` (`cywfm_host.c:88-89`); the poll thread ends at once (`cywfm_poll.c:226-227`); `cywfmStop()` detaches net80211 but refuses to unload the module (`cywfm.c:391-402`) | read |
| A command on `sdiob` that never returns | `sdio_if` calls sleep in CAM (`cywfm_sdiob.c:31-32`); the route has no `stuck` operation (`cywfm_sdiob.c:350`) | the poll thread hangs in the call, and `cywfmPollStop()` waits for it without a bound (`cywfm_poll.c:306-307`), so the unload hangs too | read |
| The chip does not wake from bus sleep | `cywfmSleepWake()`, `cywfm_sleepbus.c:118-134` | one line, bus sleep off for the rest of the load, the round counts as failed; `bus_wake_timeouts` grows | read |
| Data held by the firmware's flow control | the stall guard, `cywfm_fcguard.c:98-131`, decision `cywfm_fcstall.c:34-54` | after `fc_stall_ms` (default 10000, `cywfm_fcstall.h:47`) one line, `fc_stalls` grows, the station leaves RUN for SCAN and `wpa_supplicant` joins again. The guard keeps no memory of earlier re-joins: its state is cleared whenever the hold ends, and the station leaving RUN ends it (`cywfm_fcstall.c:39-44`) | read; the guard ended a real stall on the Pi 4, measured: [boards.md](boards.md#raspberry-pi-4-model-b) |
| The card is gone | on `mmcbr` only as bus errors (the rows above); on `sdiob` the kernel detaches the device, which runs the normal detach | as above | read |

When the poll thread ends for any reason it wakes every caller of `cywfmCtlCall()`, which then gets `ENXIO` without a log line (`cywfm_poll.c:242-249`, `cywfm_ctl.c:182-187`). net80211 is not told: the vap stays where it was, `wlan0` still reads `associated`, and only `hw.cywfm.polling` drops to 0 (`cywfm_poll.c:91`). So after a fatal error the interface looks alive while nothing reaches the chip (read). The design closes this gap.

Guards that already exist and stay as they are:

- `hw.cywfm.irq_fix` (default 1, `cywfm_irqfix.c:64`) and `card_guard` (default 0, `cywfm_guard.c:53`) on the Pi 4's shared interrupt line; polling refuses to start where the line is shared and the filter is missing (`cywfm_mmcbr.c:76-86`, `cywfm_sdiob.c:315-328`). Read.
- The staged start: `hw.cywfm.stage`, `stop_after`, and on `sdiob` the start thread with `hw.cywfm.start` and a cancel that ends the bring-up at its next stage (`cywfm.c:148-165`, `cywfm_sdiob.c:413-439`). Detach waits for that thread at most 60 s, or 5 s while it reads the firmware files, and then refuses with `EBUSY` (`cywfm_sdiob.c:84-85`, `492-523`; decision `cywfmDetachNext()`, `cywfm_start.c:41-51`). Read.
- The lifetime gate `cywfmLifeSx` for sysctl handlers (`cywfm.c:84-95`, `186-216`). Read.

Counters that matter here: `ctl_calls`, `ctl_timeouts`, `ctl_fw_errors`, `ctl_dropped` (`cywfm_ctl.c:58-71`), `rx_errors`, `polls`, `polling`, `mailbox` (`cywfm_poll.c:91-126`), `fc_stalls` (`cywfm_fcguard.c:59`), `bus_wake_timeouts`, `bus_sleep_fails` (`cywfm_sleepbus.c:58-61`). Read.

## 2. What blocks a stop followed by a start today

A chip reset with a firmware reload has to be `cywfmStop()` followed by `cywfmStart()`, so both have to work one after the other without a module reload in between. Three things stand in the way (read):

1. `cywfmStop()` ends with the locks destroyed and the lifetime state `NONE` (`cywfm.c:406-410`). A second `cywfmStop()` from that state would destroy them again. `cywfmInit()` brings the module back to "loaded, nothing started", a state `cywfmStop()` handles (`cywfm.c:367-369`; `cywfm_sdiob.c:477` uses it the same way).
2. The softc is not cleared between a stop and the next start. On `mmcbr` a module reload clears it, because the softc is static; on `sdiob` a detach and attach by `devctl` already reuses it today. `fwHalted` stays true, and the rest of the per-load state stays as the last load left it.
3. Some per-load state lives in file statics, for example `cywfmRxLogged` and `cywfmRxRefused` (`cywfm_frame.c:65-66`), `cywfmMboxLogged` (`cywfm_poll.c:79`), `cywfmEvBadLogged` (`cywfm_events.c:42`) and `cywfmCtlDropLogged` (`cywfm_ctl.c:53`), commented "zero again at each load", which holds only because of the module reload. The stall guard's state is a file static too (`cywfm_fcguard.c:53`), but `cywfmFcGuardStart()` clears it at every start (`cywfm_fcguard.c:80-87`).

## 3. Failure classes and their defined behaviour

The default is the same for every class: the interface goes down with one log line, and the module stays loaded and ready to be unloaded. An automatic restart (stop, then start) is offered only behind `hw.cywfm.recover`, which is 0 by default. Design.

| Class | Detected by | Threshold | Default | With `recover` > 0 |
| --- | --- | --- | --- | --- |
| `bus` | a poll round fails (now also a frame read that fails on the bus) | 10 rounds in a row, as today | down | restart only where the start power-cycles the chip (section 5); otherwise down |
| `frames` | frames refused, none taken | 10 rounds in a row with a refused frame and no valid one | down | as `bus` |
| `trap` | mailbox word with `HMB_DATA_FWHALT` | the first one | down | restart |
| `silent` | commands without an answer, and no frame of any kind from the chip since the first of them | 3 timeouts | down | restart |
| `stall` | the flow control stall guard fires again after its own re-join, and no data frame was received since the re-join opened the port | the second firing | down | restart, as `trap` |
| `stuck` | a request still in the controller (`mmcbr`) | at once, as today | down as far as possible; the module cannot be unloaded; the message says to restart the board | the same: never restarted |
| flow control stall | the existing guard | `fc_stall_ms` | re-join in place, as today; the next firing with no frame received in between is `stall` | the same |

Why these thresholds (design):

- `bus` keeps the existing 10 rounds. At 10 ms intervals they end the thread in about a tenth of a second plus the time of the failing commands, and a single bad round does not end the link.
- `silent` needs both conditions so that a late answer does not count: an answer that arrives after its command timed out is still a frame taken (`ctl_dropped` grows, `cywfm_ctl.c:94-108`). With `ctl_timeout_ms` at its default a silent firmware is found after about 3 s.
- `trap` needs no count: after a halt no command was answered again until the unload (measured, section 1).
- `frames` covers a bus that returns data without an error but nothing valid, for example all ones. A dead chip on the Pi 5 answered register reads with zeroes ([boards.md](boards.md#raspberry-pi-5), "Chip power across loads"); zeroes read as "no frame" (`cywfm_frame.c:173-174`), so that case ends as `silent`, not `frames`. Read.
- `stall` counts received data frames (`rx_packets`, frames passed to the stack) from the moment the port opens after the re-join: at `RUN` on an open network, after the pairwise key otherwise (`cywfmIfSetRunning()` and `cywfmIfPortOpen()`, `cywfm_ifstate.c:182-222`, read). The re-join's own EAPOL frames go up as received data and count in `rx_packets` (`cywfm_datapath.c:171-173`, `187-205`, read), so counting from the first firing would see them every time and never fire. In the real stall no frame went either way ([boards.md](boards.md#raspberry-pi-4-model-b), measured), so a re-join that released the flow lets frames in again, and one that did not leaves the count where the port opened. A port that never opens again before the second firing also counts as "no frame". `stall` is its own class and not `stuck`: `stuck` means a request the module cannot get back and blocks the unload, while after `stall` the bus works and the module unloads normally.

What "down" means (design):

1. The poll thread ends at the first fault of any class. From the moment it leaves its loop (`sc->pollEnding`, set under `sc->pollMtx`, cleared when the thread starts) the control channel is closed: a command waiting or coming in, also during the trap record read, fails at once with `ENXIO` instead of waiting `ctl_timeout_ms`.
2. One line is logged, for example `cywfm: trap: mailbox 0x40012, type 0x<t> epc 0x<e> pc 0x<p>; down: reload the module (kldunload cywfm; kldload cywfm)`. The `type`, `epc` and `pc` part is the firmware's trap record (section 7) and is left out when it cannot be read.
3. A recovery thread runs `cywfmStop()`: net80211 detaches, `wlan0` disappears, and the chip is stopped and powered down where the board allows it, as at an unload. Then it runs `cywfmInit()`, so that the module is in the state of a load that has not started.
4. `hw.cywfm.stage` reads `loaded` (set by `cywfmStop()`, `cywfm.c:411`), `hw.cywfm.polling` 0, and the new `hw.cywfm.fault` holds the text of the line. The counters of the failed load (`polls`, `rx_errors`, `ctl_timeouts`, `mailbox`, `fc_stalls`, the aggregate-frame counters) are not kept: `cywfmInit()` clears the softc and the file statics, and the recovery thread runs it after every `cywfmStop()`. After a down the only record of the fault is `hw.cywfm.fault` and the log line, which therefore carries the decisive values (the mailbox word, the trap record). Keeping the counters would need the clear to move to load and restart only, and a second `cywfmStop()` on a softc that is not cleared to be proven a no-op on both bus layers; that is not shown, so the clear stays.
5. The operator brings it back with `kldunload cywfm; kldload cywfm` and the network start the board uses (`wlans_cywfm0` in `rc.conf`, or the README commands).

The detach is also how userland learns of it: `wlan0` departs as it does at every unload, which `dhclient` and `wpa_supplicant` already go through in the reload loops (measured as a whole: reloads with the network up, [boards.md](boards.md)). When `wlan0` departs this way, `wpa_supplicant` logs that the device disappeared and terminates, and `dhclient` logs that the interface is no longer valid and exits; both exit on their own (measured on the Zero 2 W and the Pi 5, section 12).

A restart runs the same thread with `cywfmStart()` after `cywfmInit()`. The start creates `cywfm0` again. `wlan0` has to be created again by userland, because net80211 creates vaps only from an `ifconfig ... create`; a module that recreated `wlan0` itself would need a third path (design). A `devctl` notification (section 8) lets a `devd` rule do it.

## 4. Place in the module

New files (design):

- `driver/cywfm_fault.h`, `driver/cywfm_fault.c`: the decision, no kernel dependencies, tested by `tests/test_fault.c` (section 10). Pattern: `driver/cywfm_fcstall.[ch]` and `driver/cywfm_start.[ch]`.
- `driver/cywfm_recover.h`, `driver/cywfm_recover.c`: the kernel side. A mutex that lives as long as the module image (`MTX_SYSINIT`, the way `cywfmLifeSx` uses `SX_SYSINIT`, `cywfm.c:93-94`), the recovery thread, the sysctls of section 9, the `devctl` notification. Pattern for the thread and the bounded wait: the `sdiob` start thread (`cywfm_sdiob.c:413-534`).

The `stall` class and the trap record add no file: the re-join memory goes into the guard's existing decision (`cywfm_fcstall.[ch]`), the parsing of the trap area into the firmware layout code (`cywfm_fw.[ch]`, which already builds the NVRAM trailer the pointer replaces, `cywfm_fw.c:166-176`), and the chip read next to `cywfmFwRanCheck()`, which reads the same RAM word today (`cywfm_download.c:112-129`). Design.

The interface of `cywfm_recover.h` (design):

```c
void	cywfmRecoverReset(void);	/* bus load or attach: none, 0 restarts, no cancel */
void	cywfmRecoverStartBegin(void);	/* beginning of cywfmStart(): forget a noted fault */
bool	cywfmRecoverArm(bool on);	/* end of a complete cywfmStart(); start of cywfmStop();
					   on is refused (false) when a fault was noted since the start began */
int	cywfmRecoverCancel(void);	/* bus unload or detach, before cywfmStop(): 0 or EBUSY */
void	cywfmRecoverRequest(struct cywfmSoftc *sc, enum cywfmFaultClass c,
	    int detail, const struct cywfmTrapRec *tr);	/* poll thread, no lock held;
						   tr: trap record, NULL for other classes */
enum cywfmFaultClass cywfmRecoverInjected(void);	/* fault_inject, read once */
```

Other new or changed kernel functions (design):

- `driver/cywfm_warm.c` adds `bool cywfmUnloadResetSet(void)` (true when `unload_reset` is not 0).
- `driver/cywfm_fcguard.c`: `void cywfmFcGuardPoll(struct cywfmSoftc *)` becomes `unsigned int cywfmFcGuardPoll(struct cywfmSoftc *)`. It returns 0, or the milliseconds of a stall that outlived the guard's own re-join; in that case it queues no re-join, does not count `fc_stalls` and logs nothing, because the fault line follows.
- `driver/cywfm_download.c` adds `int cywfmTrapRead(struct cywfmSoftc *sc, struct cywfmTrapRec *tr)` (section 7), declared in `driver/cywfm_var.h`. It returns 0 or the first reason the record is missing (a `CYWFM_TRAP_*` code or the bus errno), and fills in `*tr` with what it has read.

Changed files (design):

- `driver/cywfm_poll.c`: the round's error count moves into the decision (`CYWFM_POLL_MAX_ERRORS` becomes a constant of `cywfm_fault.h`). After each round the thread feeds the decision, with the guard's return value as `fcStallMs`. On a fault it leaves the loop. After `cywfmBusSleepExit()` (`cywfm_poll.c:242`), which keeps the chip awake from there on, it reads the trap record for a real `trap` (not an injected one), checks `cywfmRequestStuck()` once more (a read that left a request in the controller turns the fault into `stuck`) and asks for recovery, all before it sets `pollTd` to `NULL` (section 6). The lock order comment gets the new mutex.
- `driver/cywfm_frame.c`: `cywfmRxDrain()` reports a bus error to the round, so it counts as a failed poll (a refused header stays a refusal). The log counters named in section 2 go back to 0 in `cywfmPollStart()`, since a restart is not a module reload.
- `driver/cywfm_fcstall.h`, `driver/cywfm_fcstall.c`: the re-join memory and a third answer of `cywfmFcStallStep()` (section 10).
- `driver/cywfm_fcguard.c`: reads `portOpen` and `rx_packets` for the decision and returns its verdict, as above.
- `driver/cywfm_fw.h`, `driver/cywfm_fw.c`: the trap area layout and its checks (section 10).
- `driver/cywfm_download.c`, `driver/cywfm_var.h`: `cywfmTrapRead()`.
- `driver/cywfm.c`: `cywfmInit()` clears the softc except the fields the bus layer sets before it (`bus`, `dev`, `numFuncs`: `cywfm_mmcbr.c:219`, `cywfm_sdiob.c:393`, `458-461`); `cywfmStart()` forgets a noted fault at its beginning and arms the recovery at its end; when the arm is refused (a fault was noted on the way and the poll thread has ended) the start returns `FAILED` instead of `DONE`, and the stop mirrors apply as after any failed start; `cywfmStop()` disarms it first.
- `driver/cywfm_mmcbr.c`: `MOD_UNLOAD` calls `cywfmRecoverCancel()` before `cywfmStop()` and returns its `EBUSY`; `MOD_LOAD` calls `cywfmRecoverReset()`.
- `driver/cywfm_sdiob.c`: the same in detach and attach.
- `driver/Makefile`, `tests/Makefile`: the new files.

Stage: none of this adds a bring-up stage. The recovery is armed from the end of a complete start (`net80211`) to the beginning of the next `cywfmStop()`. A fault before that, during the bring-up, ends the poll thread and records the fault text with "during the bring-up"; the start then fails at its current stage as it does today, and `stop_after` keeps working. Design.

`cywfmStop()` gets one new step, the disarm, at its start. It mirrors the arm at the end of `cywfmStart()` and is harmless after a start that never armed. The mirror of the recovery thread itself is `cywfmRecoverCancel()` in the bus layer's unload and detach, before `cywfmStop()`: the thread runs `cywfmStop()` itself and must not run it at the same time as the unload. The guard's re-join memory needs no step in `cywfmStop()`: `cywfmFcGuardStart()` clears it at every start (`cywfm_fcguard.c:85`). Design.

## 5. Bus layers and boards

Everything in sections 3 to 10 is common code, and both layers build the same files. What differs (design unless marked):

| | `mmcbr` | `sdiob` |
| --- | --- | --- |
| `stuck` | `cywfmHostRequestStuck()` | none (`cywfm_sdiob.c:350`, read): a CAM command that never returns hangs the poll thread and the unload, as today. Not fixed here, since no module code runs while that call has not returned |
| Power cycle at start | yes on the Pi 4 and the Zero 2 W with `manage_pins` 1 (`cywfm_mmcbr.c:113-128`, read); on the Pi 5 only with `pi5_wl_on` 2 (compiled, not run) | never: the route has no power line (`cywfm_sdiob.c:15-17`, read) |
| Trap record read | `cywfmBpMemRw()` through the controller; each command bounded at 5 s, and after a stuck request every later one fails at once (section 1) | the same function through `sdio_if`; a read that never returns hangs as in the `stuck` row |
| Who waits for the recovery thread | `MOD_UNLOAD` | detach, together with the start thread |
| `hw.cywfm.start` | `none` | keeps describing the start thread; after a down it still reads `done`. `hw.cywfm.fault` is the one to read |

Where the start power-cycles the chip, a restart begins from a cold chip. Where it does not (the Pi 5 by default, every `sdiob` board), a restart is the same as an in-place reload: CPU halt at stop, then a wait for the first interrupt of the new firmware at start. The Pi 5 reloaded that way 23 times without a failure ([pi5.md](pi5.md), "The host side", measured), but no reload has followed a trap or a bus failure (not checked). A warm restart cannot clear a bus that stopped answering, so `bus` and `frames` go down there. And `unload_reset` 1 or 2 left the Pi 5 without an answer to CMD5 until a board restart ([pi5.md](pi5.md#resets-and-the-power-line), measured), so a warm chip with `unload_reset` set is never restarted. Design.

The softc already knows whether the start power-cycles the chip: `sc->bus->warm` (`cywfm_sdiob.c:343`) and `sc->warmChip` (`cywfm_mmcbr.c:128`, true when the module did not cycle `WL_ON`). No new field goes into the board profiles of `driver/cywfm_board.c`, and there is no `#ifdef`. The decision takes `coldStart = !sc->bus->warm && !sc->warmChip`. Design.

The trap record needs no board field either. Where the pointer to the trap area lives follows from the chip's RAM base, which the chip table gives (`cywfm_chip.c:53`, `58`, `71-82`), and from the RAM size the module reads from the chip (`cywfmRamSize()`, `cywfm_cores.c:235-255`). Read; design (section 7).

Pi 4: the restart removes and installs the interrupt status filter through the same `bus->unload` and `bus->load` as a reload (`cywfm_mmcbr.c:52-64`). The removal is safe to repeat (`cywfm_irqfix.c:207-209`), and each install leaves a few hundred bytes behind on purpose (`cywfm_irqfix.c:25-29`), which `recover` bounds as well. Read; design.

## 6. Locks and threads

New lock (design): `cywfmRecMtx`, a leaf, created with the module image (`MTX_SYSINIT` also registers its destruction at the module's unload; there is no separate destroy). It is never held together with another lock, and never across `kthread_add()`, `cywfmStop()`, `cywfmStart()` or `devctl_notify()`. It protects `armed`, `noted` (a fault that was only noted since the start began), `running`, `cancel`, `again` (a fault that came while the thread ran), `restarts` and the fault text. The order at the top of `driver/cywfm_poll.c` stays as it is; the new mutex is written there and in [development.md](development.md#locks) as a leaf beside `sc->evMtx` and `sc->txMtx`, with the lifetime "module image, like `cywfmLifeSx`". Nothing sleeps under it except `msleep()` on the mutex itself in `cywfmRecoverCancel()`.

The `stall` and trap record parts add no lock. The guard's re-join memory sits in its state, which only the poll thread touches (`cywfm_fcguard.c:53`). `portOpen` is read under `sc->txMtx`, which the guard already takes for `ifRunning` and the queue length (`cywfm_fcguard.c:110-116`; `portOpen` is under that lock, `cywfm_var.h:211-220`). `rx_packets` is written only on the poll thread's receive path (`cywfmDataRxDone()` from `cywfmDataInput()`, `cywfm_datapath.c:129-210`, called from `cywfmRxDispatch()`, `cywfm_frame.c:120-153`), so the guard reads it without a lock. Read; design.

Who runs what (design):

| Context | What it does |
| --- | --- |
| Poll thread, once per round, no lock held | the guard (`cywfmFcGuardPoll()`), which now also reads `portOpen` and `rx_packets` whenever the mask holds the data or a re-join waits for its first frame; then the decision (`cywfmFaultStep()`), whose state belongs to the poll thread like the stall guard's (`cywfm_fcguard.c:53`). It reads `ctlTimeouts` and `fwHalted` with `sc->pollMtx` held, where it already holds it for `cywfmChipStateServe()` (`cywfm_poll.c:228-229`). No log line here |
| Poll thread, at a fault, no lock held, before `pollTd` is cleared | after `cywfmBusSleepExit()`: for a real `trap`, `cywfmTrapRead()`, which owns the bus as every command of this thread does (lock order step 1). Then `cywfmRecoverRequest()`: under `cywfmRecMtx` it decides the action and writes the text; after unlocking it logs the one line, sends the notification and starts the recovery thread. Because this happens before `pollTd` goes `NULL`, every `cywfmStop()` still waits for the poll thread, and no module code runs after `cywfmPollStop()` has returned (its one-tick pause, `cywfm_poll.c:317-318`, stays enough) |
| Recovery thread (`cywfm rec`) | `cywfmStop()`, and on `EBUSY` it ends. Otherwise `cywfmInit()`, and for a restart `cywfmStart()`. At its end, under `cywfmRecMtx`, it clears `running` and, if `again` is set, decides once more |
| Event task | the guard's re-join, as today (`cywfm_fcguard.c:62-77`); after a `stall` none is queued |
| Unload, detach | `cywfmRecoverCancel()`: sets `cancel` and `cywfmStageCancel(true)`, then waits for the thread with `cywfmDetachNext()` and the `sdiob` limits (60 s, 5 s in the file read); `EBUSY` on either limit, so the code the thread runs stays loaded. An unload that comes while the poll thread reads the trap record waits for it in `cywfmPollStop()`, as for any round |
| sysctl handlers | `fault`, `restarts` and `fault_inject` use only module-image state under `cywfmRecMtx` or atomics, so they need no lifetime gate (rule in [development.md](development.md#locks)) |

A request is ignored when `cancel` is set or the poll thread was asked to stop (`pollStop`, an unload in progress). Without `armed` (a start in progress) it only records the text. While the thread runs it sets `again`. Design.

## 7. Firmware

No new command or variable. The trap is the existing mailbox bit, `silent` uses the existing command timeout, and `stall` the existing guard. A command the firmware refuses (an error status, `ctl_fw_errors`) is an answer, not a fault, and is handled as today. Design.

The trap record. Facts from Linux `brcmfmac`, `drivers/net/wireless/broadcom/brcm80211/brcmfmac/sdio.c` (read; Linux compiles all of it only with `DEBUG`):

- `brcmf_sdio_readshared()`: the last 32-bit word of RAM, at `rambase + ramsize - 4`, holds the address of the firmware's shared area (`struct sdpcm_shared_le`). When the RAM base is 0 and the chip has save/restore memory (`brcmf_chip_sr_capable()`), the word sits `srsize` bytes lower. A word that is 0, or whose low half is the complement of its high half (the NVRAM trailer the host wrote there), is no address. Shared areas of a version above 3 (`flags & 0xff`, `SDPCM_SHARED_VERSION`) are refused.
- `struct sdpcm_shared_le`: `flags` at byte 0, `trap_addr` at 4, `assert_exp_addr` at 8, `assert_file_addr` at 12, `assert_line` at 16, little-endian. Flag `0x0400` (`SDPCM_SHARED_TRAP`) says a trap record is there, `0x0200` (`SDPCM_SHARED_ASSERT`) that an assert fired.
- `brcmf_sdio_trap_info()` and `struct brcmf_trap_info`: the record at `trap_addr` is 20 little-endian words, `type`, `epc`, `cpsr`, `spsr`, then `r0` to `r15`; `pc` (`r15`) is the last, at byte 76.
- `brcmf_sdio_checkdied()` runs after a control command timed out (`brcmf_sdio_bus_rxctl()`); the mailbox halt bit itself only reports the crash (`brcmf_sdio_hostmail()`).
- `brcmf_chip_socram_ramsize()` in `chip.c`: `srsize` is fixed at 64 KB on the 43430.

In this module the NVRAM ends at the last byte of RAM (`cywfmFwLayout()`, `cywfm_fw.c:204`, read), and `cywfmFwRanCheck()` reads that last word after the start and tells the trailer from a changed word (`cywfm_download.c:112-129`, read). The Pi 4 and the Pi 5 carry the CYW43455, whose RAM starts at `0x198000`; the BCM43430 family, the Zero 2 W's 43436s among them, has its RAM at 0 (chip table, `cywfm_chip.c:53`, `58`, `71-82`, read). Whether the Zero 2 W firmware puts the pointer at the end of RAM or 64 KB below it is not checked, so the module tries both (design, below).

What the module reads (design), in `cywfmTrapRead()`, once, in the poll thread at a real `trap`:

1. The pointer word at `ramBase + ramSize - 4` (`cywfmTrapPointerAddr()` candidate 0). If `cywfmTrapSharedAddr()` refuses it and the RAM base is 0, the word `CYWFM_TRAP_SR_RESERVE` (64 KB) lower (candidate 1). No other candidate.
2. `CYWFM_TRAP_SHARED_LEN` (20) bytes of the shared area: flags, trap address, the two assert string addresses (not followed) and the assert line.
3. If the trap flag is set, `CYWFM_TRAP_REC_LEN` (80) bytes at the trap address.

That is at most 5 bus commands and 108 bytes (2 words, 20 bytes, and 80 bytes in a 64-byte and a 16-byte command, `CYWFM_F1_BLOCK_SIZE`, `cywfm_var.h`). Every address and length that comes from the chip is checked before it is used, the way the module already refuses out-of-range values read from the chip (for example the EROM parser, `cywfm_erom.c:7-11`): the address must be 4-byte aligned and the whole area must lie inside `[ramBase, ramBase + ramSize)`, computed in 64 bits; the version must be 3 or lower. The assert strings are not read, so no length from the chip decides how much is read.

A failed or implausible read changes nothing in the flow. The fault stays `trap`, its action stays what `cywfmFaultDecide()` chose, and the line is printed without the record. With `hw.cywfm.debug` one more line gives the reason (`trap record: no pointer`, `outside RAM`, `version 4`, `none flagged`, or `error N`). The only exception comes from the bus: if the read left a request in the controller, the poll thread's last `cywfmRequestStuck()` check reports `stuck` (section 4). The record's values are printed as read; the module does not interpret `type`. Design.

Time limits (design): `ctl_timeout_ms` as today (1 to 10000 ms); `silent` after 3 timeouts; `stall` after two `fc_stall_ms` periods plus the re-join in between; the trap record read as long as 5 bus commands, at most 5 s on `mmcbr` because a stuck request ends the later commands at once (section 1), unbounded on `sdiob` (section 5); the stop as long as an unload; the restart's start as long as a load, and any `stop_after` set at that moment applies to it.

## 8. net80211 and userland

No new com or vap method. `cywfmWlDetach()` (`cywfm_wlan.c:554-582`) and `cywfmWlAttach()` (`cywfm_wlan.c:500-548`) are the existing paths, run by `cywfmStop()` and `cywfmStart()`. With the poll thread already gone, the `DOWN` that `ic_parent` sends at detach fails at once with `ENXIO` (`cywfm_wlan.c:435-442`, read), so the detach waits for no timeout.

The guard's re-join stays the existing state change from `RUN` to `SCAN` in the event task (`cywfm_fcguard.c:62-77`, read). After a `stall` the station is not moved: the detach takes `wlan0` away. Design.

Channels and regulation stay with the firmware. A restart reads the channel list again (`cywfm_wlan.c:507`) and starts with the country of `hw.cywfm.country` or of the new `create`; a country set on the old `wlan0` with `ifconfig` goes with it. Read; design.

Events to userland (design): `devctl_notify("cywfm", "chip", type, "class=<class>")` with `type` one of `DOWN`, `RESTARTED` and `HOLD` (the `stuck` case), and `<class>` one of `bus`, `frames`, `trap`, `silent`, `stall`, `stuck`. It needs no device, so it works on both layers. A `devd` rule can create `wlan0` again after `RESTARTED`, for example:

```
notify 100 {
	match "system"	"cywfm";
	match "type"	"RESTARTED";
	action "ifconfig wlan0 create wlandev cywfm0 && service netif start wlan0";
};
```

The rule is an example; it is not shipped and has not run.

## 9. sysctl and tunables

| Name | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `hw.cywfm.fault` | read-only string | `none` | the last fault of this load and what followed: `trap: mailbox 0x40012, type 0x<t> epc 0x<e> pc 0x<p>; down`, `trap: mailbox 0x40012, assert line <n>; down`, `trap: mailbox 0x40012; down` (no record), `trap: firmware halted; down` (an injected trap: no mailbox word, no record), `silent: 3 commands without an answer; restart 1 of 2`, `bus: 10 failed polls, error 60; restarted 1 of 2`, `stall: held <ms> ms after a re-join, no frame since; down`, `stuck: a request is still in the controller; restart the board`; `; during the bring-up` for a fault before `net80211`; `restart 1 of 2 failed after <stage>` when the restart's start did not complete; `; no recovery thread` appended when the thread could not be started. The log line is `cywfm: <text>`, followed by `: reload the module (kldunload cywfm; kldload cywfm)` for `; down` |
| `hw.cywfm.recover` | tunable, *live* | 0 | automatic restarts allowed per load, 0 to 10; 0 takes the interface down at the first fault; a write outside 0 to 10 answers `EINVAL`, and a tunable outside is read as 0 |
| `hw.cywfm.restarts` | read-only | 0 | automatic restarts done in this load |
| `hw.cywfm.fault_inject` | diagnostic, write | 0 | 1 `bus`, 2 `frames`, 3 `trap`, 4 `silent`, 5 `stall`: the next poll round reports that class (detail 0) without touching the chip, so an injected `trap` carries no mailbox word and no record; only while the recovery is armed |

`hw.cywfm.fc_stall_ms` keeps its name, default and range. Its description gains one sentence: when the guard fires again after its own re-join and no data frame came in since the port opened, it does not re-join a second time; the fault is `stall`. Design.

`hw.cywfm.recover` is how many times the driver may restart the chip by itself in one load after a fatal error (the bus stopped working, the firmware halted or stopped answering, or a re-join did not release the data the firmware held). A restart detaches `cywfm0`, stops the chip and runs the bring-up again; `wlan0` has to be created again. With 0, the default, the driver detaches the interface and stops the chip at the first fatal error, logs one line, and stays loaded until it is unloaded. `hw.cywfm.fault` describes the last error; after a firmware trap it includes the firmware's trap type, exception address and program counter when the driver could read them. [sysctl.md](sysctl.md) and `man/cywfm.4` list the four names and the added sentence of `fc_stall_ms`, and DIAGNOSTICS describes each form of the `fault` text.

## 10. Part testable on the host

`driver/cywfm_fault.h` (design):

```c
#include "cywfm_fw.h"			/* struct cywfmTrapRec */

#define	CYWFM_FAULT_BUS_ROUNDS		10	/* was CYWFM_POLL_MAX_ERRORS */
#define	CYWFM_FAULT_FRAME_ROUNDS	10
#define	CYWFM_FAULT_SILENT_TIMEOUTS	3
#define	CYWFM_FAULT_RECOVER_MAX		10
#define	CYWFM_FAULT_TEXT_LEN		128	/* trap record and restart text */

enum cywfmFaultClass { CYWFM_FAULT_NONE = 0, CYWFM_FAULT_BUS,
	CYWFM_FAULT_FRAMES, CYWFM_FAULT_STUCK, CYWFM_FAULT_TRAP,
	CYWFM_FAULT_SILENT, CYWFM_FAULT_STALL };
enum cywfmFaultAction { CYWFM_FAULT_GO_ON = 0, CYWFM_FAULT_NOTE,
	CYWFM_FAULT_DOWN, CYWFM_FAULT_RESTART, CYWFM_FAULT_HOLD };

struct cywfmFaultIn {			/* one poll round */
	int		pollError;	/* errno of the round, 0 */
	bool		stuck;		/* a request in the controller */
	bool		fwHalted;
	unsigned int	ctlTimeouts;	/* totals since the load */
	unsigned int	framesTaken;	/* sum of rx_control..rx_other */
	unsigned int	framesRefused;	/* rx_errors */
	unsigned int	fcStallMs;	/* cywfmFcGuardPoll(): 0, or held ms */
	enum cywfmFaultClass inject;	/* hw.cywfm.fault_inject, once */
};
struct cywfmFaultSm { unsigned int busRounds, frameRounds,
	silentTimeouts, lastTimeouts, lastTaken, lastRefused; int lastError; };
struct cywfmFaultCtx { bool armed, coldStart, warmReset;
	unsigned int recoverMax, restarts; };

void	cywfmFaultReset(struct cywfmFaultSm *sm);
enum cywfmFaultClass cywfmFaultStep(struct cywfmFaultSm *sm,
	    const struct cywfmFaultIn *in, int *detail);
enum cywfmFaultAction cywfmFaultDecide(enum cywfmFaultClass c,
	    const struct cywfmFaultCtx *ctx);
const char *cywfmFaultName(enum cywfmFaultClass c);
void	cywfmFaultText(char *buf, size_t len, enum cywfmFaultClass c,
	    int detail, const struct cywfmTrapRec *tr, enum cywfmFaultAction a,
	    const struct cywfmFaultCtx *ctx);	/* tr: NULL, or the record */
```

`driver/cywfm_fcstall.h`, extended (design; the existing fields, rules and `cywfmFcStallHeldMs()` stay):

```c
enum cywfmFcStallAct {
	CYWFM_FC_STALL_NONE = 0,	/* nothing to do */
	CYWFM_FC_STALL_REJOIN,		/* the existing answer "true" */
	CYWFM_FC_STALL_GIVE_UP		/* fired again, no frame since the re-join */
};

struct cywfmFcStall {			/* added to the existing fields */
	bool		rejoined;	/* re-joined; no frame received since */
	bool		marked;		/* rxMark taken: the port opened */
	uint64_t	rxMark;		/* rx_packets when the port opened */
};

struct cywfmFcStallIn {			/* added to the existing fields */
	bool		portOpen;	/* the primary's port is open */
	uint64_t	rxPackets;	/* rx_packets, total since the start */
};

void	cywfmFcStallReset(struct cywfmFcStall *s);	/* all, re-join memory too */
enum cywfmFcStallAct cywfmFcStallStep(struct cywfmFcStall *s,
	    const struct cywfmFcStallIn *in);		/* was bool */
```

Rules added to the header comment (design):

- Each round, before the hold test: while `rejoined` and not `marked`, the first round with `staRun` and `portOpen` takes `rxMark` and sets `marked`. While `marked`, a round with `rxPackets` other than `rxMark` clears `rejoined` and `marked`: a frame came in, so the re-join released the flow. The same round with the data bit clear in the mask also clears them: the firmware released the data, whether or not a frame came in (a flow that only sends), so a later hold is a first stall again.
- When the hold ends, only `armed`, `fired` and `sinceMs` are cleared. The re-join memory survives the station leaving `RUN`, which is what the re-join itself does. `cywfmFcStallReset()` clears everything and is called only at the start.
- At a firing: with `rejoined` set the answer is `GIVE_UP`; otherwise it is `REJOIN`, and `rejoined` is set with `marked` cleared.

The kernel side (`cywfm_fcguard.c`) reads `staRun`, `queued` and `portOpen` under `sc->txMtx` when the mask holds the data bit, as today, and also while `rejoined` is set, so that the mark is taken even while the data flows. Design.

`driver/cywfm_fw.h`, extended (design):

```c
#define	CYWFM_TRAP_SHARED_LEN	20	/* flags .. assert_line */
#define	CYWFM_TRAP_REC_LEN	80	/* type, epc, cpsr, spsr, r0..r15 */
#define	CYWFM_TRAP_SR_RESERVE	(64 * 1024)	/* 43430: pointer below it */
#define	CYWFM_SHARED_VERSION	3	/* highest version read */
#define	CYWFM_SHARED_ASSERT	0x0200u
#define	CYWFM_SHARED_TRAP	0x0400u

/* Trap area results below zero. */
#define	CYWFM_TRAP_NO_POINTER	(-1)	/* 0, the NVRAM trailer, no candidate */
#define	CYWFM_TRAP_OUTSIDE	(-2)	/* unaligned, or the area leaves RAM */
#define	CYWFM_TRAP_VERSION	(-3)	/* shared area version above 3 */
#define	CYWFM_TRAP_NONE		(-4)	/* neither trap nor assert flagged */
#define	CYWFM_TRAP_SHORT	(-5)	/* fewer bytes than the layout */

struct cywfmTrapRec {
	bool		trap;		/* type, epc and pc were read */
	bool		assert;		/* the firmware flagged an assert */
	uint32_t	assertLine;
	uint32_t	type;		/* the firmware's own reason */
	uint32_t	epc;		/* where the exception was taken */
	uint32_t	pc;
};

int	cywfmTrapPointerAddr(uint32_t ramBase, uint32_t ramSize,
	    unsigned int n, uint32_t *addr);	/* candidate n: 0, 1 */
int	cywfmTrapSharedAddr(uint32_t word, uint32_t ramBase,
	    uint32_t ramSize, uint32_t *addr);
int	cywfmTrapShared(const uint8_t *buf, size_t len, uint32_t ramBase,
	    uint32_t ramSize, struct cywfmTrapRec *tr, uint32_t *trapAddr,
	    bool *hasTrap);
int	cywfmTrapRecord(const uint8_t *buf, size_t len,
	    struct cywfmTrapRec *tr);
```

All four return 0 or a `CYWFM_TRAP_*` code and decode little-endian bytes the way `cywfmNvramPack()` encodes them, so they give the same answer on any host. `cywfmTrapShared()` returns 0 with `*hasTrap` true and `*trapAddr` set when the trap flag is set and its address good (an address of 0 is an address, so the flag and not the value says whether a record is to be read), and 0 with only the assert fields set when just the assert flag is. Design.

Cases `tests/test_fault.c` covers, at 100% of the lines and branches of `cywfm_fault.c`:

1. `cywfmFaultStep()`: a good round resets `busRounds`; 9 failed rounds give `NONE`, the 10th `BUS` with the last errno as detail; a good round in between starts the count again.
2. `stuck` gives `STUCK` at once, ahead of every other class in the same round; after it come `TRAP`, `BUS`, `FRAMES`, `SILENT` and `STALL`, in that order.
3. `fwHalted` gives `TRAP` at once.
4. Timeouts: 3 timeouts with `framesTaken` unchanged since the first give `SILENT`; a frame taken between them starts the count again; 2 timeouts in one round count as 2; a late answer (frames and timeouts up in the same round) does not fire.
5. Frames: 10 rounds with `framesRefused` rising and `framesTaken` not give `FRAMES`; one valid frame starts the count again; a failed round (bus error) does not count as a refused round.
6. `fcStallMs` other than 0 gives `STALL` with the milliseconds as detail, capped at `INT_MAX`; 0 gives nothing.
7. `inject` gives its class at once with detail 0, 5 giving `STALL`; an out-of-range value gives `NONE`.
8. Totals that wrap at `UINT_MAX` are compared by difference.
9. `cywfmFaultDecide()`: `NONE` gives `GO_ON`; not armed gives `NOTE` for every class; `STUCK` gives `HOLD`; `recoverMax` 0, or `restarts` at `recoverMax`, gives `DOWN`; `BUS` and `FRAMES` without `coldStart` give `DOWN`; `TRAP`, `SILENT` and `STALL` on a warm chip with `warmReset` give `DOWN`; anything else gives `RESTART`; a `recoverMax` above `CYWFM_FAULT_RECOVER_MAX` is capped.
10. `cywfmFaultText()`: each class and action, the restart count "n of m", the "during the bring-up" form; `trap` with a record, with an assert line only, with both, and with `tr` NULL or empty (no record part); the longest form (a record, a restart that failed at a stage, "during the bring-up") fits in `CYWFM_FAULT_TEXT_LEN`; truncation at `len` without overrun, `len` 0 and 1.
11. `cywfmFaultName()` for every class, `stall` included, and for an unknown value.

The stored text can be cut. `cywfmRecoverTextAfter()` (`cywfm_recover.c`) replaces the tail "restart N of M" by "restarted N of M" or "restart N of M <failed|stopped|cancelled> after <stage>" with `snprintf()` into the same `CYWFM_FAULT_TEXT_LEN` (128) buffer. With a trap record, an assert line and the longest stage name that tail can exceed 127 characters, and the text is then cut at 127 without overrun; the first part (class, mailbox word, record) comes first, so it is the stage that is lost. This is chosen over a longer buffer because the full detail is in the log line, which is built from the same text before the restart and not limited by the sysctl. The detail of a real `trap` is the last mailbox word (`sc->mailbox`); an injected `trap` has detail 0.

Cases added to `tests/test_fcstall.c`, which keeps `cywfm_fcstall.c` at 100% of lines and branches (the existing cases stay, with `REJOIN` where they expect `true`):

1. Stall, re-join, the station back in `RUN` with the port open, no frame received, a second firing: `GIVE_UP`.
2. The same with one frame received after the port opened: the second firing is `REJOIN`, and a third one without frames after it is `GIVE_UP`.
3. Frames received while the port is still closed (the re-join's EAPOL) do not count: `rxPackets` rises before `portOpen`, stays after it, and the firing is `GIVE_UP`.
4. The port never opens again (`staRun` without `portOpen`) until the second firing: `GIVE_UP`.
5. The mark is taken once: later rounds with the port open do not move it.
6. The re-join memory survives the hold ending and the station leaving `RUN`; `cywfmFcStallReset()` clears it.
7. `boundMs` 0: never `REJOIN`, never `GIVE_UP`.
8. After `GIVE_UP` the guard does not fire again in the same armed period.
9. A guard that never re-joined never answers `GIVE_UP`, however long the hold.

Cases added to `tests/test_fw.c`, which keeps `cywfm_fw.c` at 100% of lines and branches:

1. `cywfmTrapPointerAddr()`: candidate 0 is `ramBase + ramSize - 4`; candidate 1 exists only with `ramBase` 0 and `ramSize` above `CYWFM_TRAP_SR_RESERVE + 4`, and lies 64 KB lower; any other `n`, a `ramSize` below 4, and unaligned values give `NO_POINTER` or `OUTSIDE`; RAM that ends at 4 GB computes without overflow.
2. `cywfmTrapSharedAddr()`: 0 gives `NO_POINTER`; the trailer `cywfmNvramPack()` writes, and any word whose low half is the complement of its high half, give `NO_POINTER`; an unaligned address, one below `ramBase`, and one whose 20 bytes pass the end of RAM give `OUTSIDE`; the last address that fits gives 0.
3. `cywfmTrapShared()`: fewer than 20 bytes give `SHORT`; version 4 gives `VERSION`; versions 0 to 3 are taken; no flag gives `NONE`; the assert flag alone gives 0 with `assert` and `assertLine` set; the trap flag gives 0, `*hasTrap` and `*trapAddr` (also for address 0 on a chip whose RAM starts at 0), refused with `OUTSIDE` when unaligned or when its 80 bytes leave RAM; both flags together.
4. `cywfmTrapRecord()`: fewer than 80 bytes give `SHORT`; `type`, `epc` and `pc` come from bytes 0, 4 and 76 as little-endian words (a pattern that would read differently big-endian); the other 17 words are ignored.

The kernel side (thread, mutex, sysctls, the chip reads of `cywfmTrapRead()`) is not host-tested. That `cywfmStop()` works after a partial restart is checked on the boards (section 12).

## 11. Error paths

| Case | Behaviour | Mark |
| --- | --- | --- |
| Firmware file missing during a restart | the start fails at stage `firmware` with the paths tried in the log, as at a load (`cywfm.c:354`); the module stays as after such a load; `fault` ends in `restart 1 of 2 failed after ram` (text of `cywfmStartText()`, `cywfm_start.c:76-87`) | read; design |
| The chip does not answer during a restart | the start fails at its stage (for example `cmd5`), as above | design |
| A fault during a restart's start | the poll thread records `again`; when the start completes, the thread decides once more with the count already raised, so it stops at `recover`; when the start fails, `again` is dropped and the text of the failed restart stays | design |
| Unload while the thread runs | `cywfmRecoverCancel()` ends the start at its next stage and waits; `EBUSY` after 60 s in a command or 5 s in the file read; a later unload finds the thread gone | design; pattern read in `cywfm_sdiob.c:492-523` |
| A fault noted before the start completed (the poll thread ended) | `noted` is set; the arm at the end of the start is refused and the start returns `FAILED`, so a start never reports `DONE` without a poll thread | design |
| Unload while the poll thread records a fault | the request sees `cancel` or `pollStop` and does nothing; the unload goes on | design |
| Unload while the poll thread reads the trap record | `cywfmPollStop()` waits for the read, at most 5 bus commands; then the request sees `pollStop` and does nothing | design |
| Trap record: no pointer, address outside RAM, unknown version, nothing flagged | the line and `fault` without the record; with `hw.cywfm.debug` one line with the reason; the action is unchanged | design |
| Trap record: a bus read fails | the same; what was read before the failure (for example the assert line) is kept | design |
| Trap record: the read leaves a request in the controller (`mmcbr`) | the last `cywfmRequestStuck()` check turns the fault into `stuck`, with the `stuck` behaviour below | design |
| `stall` | no second re-join; the poll thread ends, `down` (or a restart with `recover` > 0); `fc_stalls` counts only the first re-join | design |
| The re-join never reaches `RUN` again | the guard does not fire again (it needs `RUN`, `cywfm_fcstall.h:22-24`), so there is no `stall`; the station stays with `wpa_supplicant`, as today | read; design |
| `stuck` | the thread's `cywfmStop()` detaches net80211 and returns `EBUSY`; the thread ends without `cywfmInit()`; `kldunload` keeps answering `EBUSY` until the controller gives the request back, as today | read (`cywfm.c:391-402`); design |
| `kthread_add()` fails | one line `no recovery thread (error N)`; the poll thread has ended and net80211 is not detached; `fault` says so; a reload brings it back | design |
| Fault in a start that fails at its own stage | not armed: only the text; the start fails through its own path, unchanged | design |

## 12. Order of the work and board checks

Steps 1 to 7 are done and compiled; the board checks below ran on the Zero 2 W, the Pi 4 and the Pi 5 (results after the table). Steps 3, 4 and 5 were written against the interfaces in sections 4 and 10 and touch different files, so they can go in parallel; they merge in the order 2, 5, 4, 3. Board checks run one person per board, and a load on the Pi 4 needs the board owner's agreement. Faults are tested on the boards by injection (`fault_inject`); the only real fault provoked is the trap on the Pi 4.

| Step | Files | Check | Board |
| --- | --- | --- | --- |
| 1 | `tests/test_fault.c`, `tests/test_fcstall.c`, `tests/test_fw.c`, `tests/Makefile` | the cases of section 10; red until step 2 | none |
| 2 | `driver/cywfm_fault.h`, `driver/cywfm_fault.c`, `driver/cywfm_fcstall.h`, `driver/cywfm_fcstall.c`, `driver/cywfm_fw.h`, `driver/cywfm_fw.c` | `make test` green, `make coverage` 100% on `cywfm_fault.c`, `cywfm_fcstall.c` and `cywfm_fw.c` | none |
| 3 | `driver/cywfm.c` (softc cleared in `cywfmInit()`, arm and disarm calls), and every other `driver/` file whose statics hold per-load state that no start function resets; the step lists them. `cywfm_frame.c` and `cywfm_poll.c` belong to step 4 | builds for `mmcbr` and `sdiob`; `tools/reload-test.sh`, 20 cycles to `net80211` with a scan, the same result as before | Pi 4, Zero 2 W, Pi 5 |
| 4 | `driver/cywfm_poll.c`, `driver/cywfm_frame.c`, `driver/cywfm_fcguard.c` (verdict returned, `portOpen` and `rx_packets` read), `driver/cywfm_download.c` and `driver/cywfm_var.h` (`cywfmTrapRead()`) | builds for both layers; with `recover` 0 and no fault, 20 reload cycles unchanged; `ctl_timeout_ms` 1 and 20 `fw_get=ver`: `fault` stays `none`, because the late answers are frames; `ctl_timeouts` rises only when the answer takes longer than the limit, which on a board with the card interrupt on it does not (section 12) | Pi 4, Zero 2 W |
| 5 | `driver/cywfm_recover.h`, `driver/cywfm_recover.c`, `driver/cywfm_mmcbr.c`, `driver/cywfm_sdiob.c`, `driver/cywfm_warm.c`, `driver/Makefile` | builds for both layers with 0 warnings; the board checks below once steps 3 and 4 are in | see below |
| 6 | `CYWFM_VERSION` in `driver/cywfm.c`, the lock text in `driver/cywfm_poll.c` and [development.md](development.md#locks) | one version bump for the whole change | none |
| 7 | [sysctl.md](sysctl.md), `man/cywfm.4` (text of section 9, the new sentence of `fc_stall_ms` included; `mandoc -Tlint` clean) | | none |

Board checks, each reported as a count over its denominator, with zero panics, hangs and restarts:

| Class | How it is provoked | Boards | Expect |
| --- | --- | --- | --- |
| `trap`, real | no `wlan0`; `sysctl hw.cywfm.fw_get=` with a 32-byte `mgmt_frame` write (variant B in [net80211-design.md](net80211-design.md), section 9) | Pi 4 only: 5 loads with `recover` 0 and 5 with 1, with a 32-byte write (the 4-byte write did not halt the firmware in the run, section 12). Pi 5: not run; it is tested by injection only, because a failed restart there needs a board restart and one restart has hung ([pi5.md](pi5.md)). Zero 2 W: not possible, its firmware refuses `mgmt_frame` as unsupported | `recover` 0: one line, `fault` `trap: mailbox ...; down`, stage `loaded`, then a clean `kldunload` and a load to `net80211`. `recover` 1: `restarted 1 of 1`, stage `net80211`, and a scan works once `wlan0` is created. In both, record whether the line carries `type`, `epc` and `pc`, and with `hw.cywfm.debug` 1 the reason when it does not |
| `silent`, real | comes after the trap above, which is found first; a silent firmware without a trap cannot be provoked | none separately | |
| every class, injected | `sysctl hw.cywfm.fault_inject=N` with `wlan0` up and `wpa_supplicant` running | Pi 4, Zero 2 W, Pi 5: values 1 to 5, 5 loads each with `recover` 0 and 5 with 1 | as above, with no trap record for an injected `trap`; with `recover` 1, `bus` and `frames` go down on the Pi 5 (warm chip) and restart on the Pi 4 and the Zero 2 W; record what `wpa_supplicant` and `dhclient` log when `wlan0` departs |
| restart limit | `recover` 2, `trap` injected three times | Pi 4, Zero 2 W | `restarted 1 of 2`, `2 of 2`, then `down` |
| partial restart | `sysctl hw.cywfm.stop_after=ram`, then `trap` injected with `recover` 1 | Zero 2 W, Pi 4: 10 each | stage `ram`, `fault` "restart 1 of 1 stopped after ram", `kldunload` clean |
| unload during the restart | `trap` injected with `recover` 1, `kldunload` within 1 s | Zero 2 W, Pi 4: 20 each | the unload succeeds, or answers `EBUSY` and the next one succeeds |
| `bus`, `frames`, `stall`, real | not run. `bus` on the Zero 2 W would need `WL_ON` pulled low under a running module, which is not done; on the Pi 4 (`WL_ON` on the firmware expander, shared interrupt) and the Pi 5 (no handle on the line) it cannot be provoked safely. `frames` and a stall the re-join does not end cannot be provoked. All three are checked by injection (row above) and by the host tests of section 10 | | |
| `stuck` | read in the source only | | |
| flow control stall | `fc_stall_ms` 5 under TCP, which fires on ordinary stops ([boards.md](boards.md#raspberry-pi-4-model-b)) | Pi 4, 3 runs | re-joins as before and `fault` `none`. At this test value a stop longer than 5 ms after a re-join, before any frame came in, would end in `stall`; if it does, the run records after how many re-joins, and that is a finding about the test value |
| `sdiob` | compiled only; the full bring-up has not completed on that route ([pi5.md](pi5.md)) | none | |

### Results of the board checks (measured, `0.22.8-t85`)

Zero 2 W, FreeBSD 15.1, module built on the board, 0 warnings; 0 panics, 0 hangs, 0 board restarts ([boards.md](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)):

| Check | Result |
| --- | --- |
| first load, no tunables | stage `net80211`, `card_intr` -1 resolves to off (`card_intr_active` 0), no `speed` stage, `f2_block_max` 0, `fault` `none`, WPA2 join, DHCP, ping 20 of 20; explicit `card_intr=-1` the same |
| `tools/reload-test.sh`, network up | 20 of 20 cycles to `net80211` with an address and a clean unload; one first join timed out at authentication and the retry about 1 s later succeeded; one cycle lost 1 ping of 50 |
| `ctl_timeout_ms` 1, 20 `fw_get=ver` | `ctl_timeouts` rose by 20, `fault` stayed `none` 20 of 20 |
| range checks | `recover=11`, `recover=-1` and `fault_inject=6` refused with `EINVAL`, 3 of 3 |
| injected 1 to 5, `recover` 0 | 25 of 25 (5 loads per class): one fault line, `fault` `<class>; down`, stage `loaded`, `wlan0` gone, clean `kldunload`, the next load to `net80211` |
| injected 1 to 5, `recover` 1 | 25 of 25: `restarted 1 of 1`, stage `net80211`, `restarts` 1, `wlan0` gone and, created again, a scan listed networks |
| restart limit, `recover` 2, `trap` three times | 3 of 3 loads: `restarted 1 of 2`, `restarted 2 of 2`, then `down` |
| partial restart, `stop_after=ram`, `trap`, `recover` 1 | 10 of 10: `trap: firmware halted; restart 1 of 1 stopped after ram`, stage `ram`, clean `kldunload` |
| unload during the restart, 0 to 1 s after the injection | 20 of 20 succeeded at the first attempt; `EBUSY` never appeared |

The injected texts read `bus: 10 failed polls, error 0; down`, `frames: 10 polls with refused frames and none valid; down`, `trap: firmware halted; down`, `silent: 3 commands without an answer; down` and `stall: held 0 ms after a re-join, no frame since; down`.

Pi 4, FreeBSD 15.1, `mmcbr`, module built on the board, 0 warnings (`sdiob` compiled only); 0 panics, 0 hangs, 0 board restarts, 0 SD card error lines ([boards.md](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85)):

| Check | Result |
| --- | --- |
| `ctl_timeout_ms` 1, 20 `fw_get=ver` | `fault` stayed `none` 20 of 20. `ctl_timeouts` stayed 0 with the card interrupt on (the answer arrives in under 1 ms) and rose from 0 to 20 with `card_intr=0` |
| range checks | `EINVAL` 3 of 3 |
| injected 1 to 5, `recover` 0 | 25 of 25 `down`, one fault line, stage `loaded`, `wlan0` gone, clean unload, the next load to `net80211` |
| injected 1 to 5, `recover` 1 | 25 of 25 restarted (`restarted 1 of 1`, stage `net80211`, `restarts` 1), a scan listed networks once `wlan0` was created again; `bus` and `frames` restart too, because the chip is power-cycled on this board |
| restart limit, `recover` 2, `trap` three times | 3 of 3 |
| partial restart, `stop_after=ram` | 10 of 10 |
| unload within 1 s of the injection, `recover` 1 | 20 of 20 at the first attempt, no `EBUSY` |
| real trap, 4-byte zero write to `mgmt_frame` | did not halt the firmware, 0 of 10 (`firmware error -27 (no memory)`, errno 12, `fault` `none`) |
| real trap, 32-byte `mgmt_frame` write, `wlan0` absent | halted the firmware: `recover` 0 5 of 5 `trap: mailbox 0x40012, type 0x4 epc 0x1c115a pc 0x1c115a; down`; `recover` 1 5 of 5 `...; restarted 1 of 1`, a scan worked after. The trap record arrived 10 of 10 |
| `fc_stall_ms` 5 under TCP from the board | 3 of 3 runs with `fault` `none`; `fc_stalls` 5, 4 and 1; `rx_errors` 0, `ctl_timeouts` 0; throughput 1.5 to 2.6 Mbit/s at this test value, the cause not separated |
| "authentication status 6" (`join_unsolicited`) | 0 in the whole session, 63 joins started |

When `wlan0` goes away the daemons log it and end on their own: `wpa_supplicant` writes `CTRL-EVENT-DISCONNECTED` with `reason=3 locally_generated=1`, then "Device not configured", "Error reading packet, has device disappeared?" and `CTRL-EVENT-TERMINATING`; `dhclient` writes "receive_packet failed on wlan0: Device not configured" and exits.

Pi 5, FreeBSD 15.0, full series, module built on the board, 0 panics, 0 hangs, 0 board restarts ([boards.md](boards.md#pi-5-error-recovery-and-board-defaults-0228-t85)):

| Check | Result |
| --- | --- |
| first load, no tunables | joined, DHCP, ping 20 of 20; `fault` `none`, `card_intr_active` 0 |
| reload with the network up | 10 of 10 cycles to `net80211` with an address; two cycles lost 1 and 2 pings of 50 |
| range checks | `EINVAL` 3 of 3 |
| injected 1 to 5, `recover` 0 | 25 of 25 `down` with one fault line, a clean unload and a fresh load |
| injected 1 to 5, `recover` 1 | 25 of 25: `bus` and `frames` 10 of 10 `down` with "chip not power-cycled"; `trap`, `silent` and `stall` 15 of 15 restarted, a scan listed networks after |
| restart limit | 3 of 3 |
| partial restart | 10 of 10 |
| unload 0.1 to 0.9 s after the injection | 20 of 20, no `EBUSY` |
| `ctl_timeout_ms` 1, 20 `fw_get=ver` | `ctl_timeouts` 0 to 20, `fault` `none` 20 of 20 |

What the checks show about the plan above: `ctl_timeouts` rises with a 1 ms limit only when the card interrupt is off (the Zero 2 W and the Pi 5, and the Pi 4 with `card_intr=0`); with the card interrupt on, the answer beats the limit and the counter stays 0. A 4-byte zero write to `mgmt_frame` does not halt the firmware on the Pi 4 in this run; the 32-byte write does, and the trap record is then read every time.

The `devctl` notifications were captured on the Pi 5 on `0.22.11-t88` for two injected faults: `RESTARTED` with `class=trap` and `DOWN` with `class=bus`, 2 of 2. Not run on any board: the real `bus`, `frames` and `stall` faults. Not run on the Pi 5: a real trap (nobody at the power switch). Not run on `sdiob`: everything (compiled only).

## Decisions

1. The automatic restart stays, behind `hw.cywfm.recover`, 0 by default; `recover`, `restarts` and the `devd` example stay (sections 3, 8, 9).
2. A re-join by the stall guard that does not release the flow ends in "down", as fault class `stall` (sections 3, 4, 6, 10).
3. After a firmware trap, the `trap` line includes the firmware's trap record when it reads and checks well, and the line goes out without it when the record does not (section 7).
4. Faults are tested on the boards by injection. The Pi 5 gets no real trap test.
5. The real `bus` test on the Zero 2 W, which pulls `WL_ON` low, is not run.
