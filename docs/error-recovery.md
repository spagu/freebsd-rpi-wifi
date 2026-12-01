# Error recovery

What the module does when the bus fails, a firmware command gets no answer or the firmware stops, and what it should do instead. Sections 1 and 2 describe the module as it is, sections 3 to 11 are the design, and section 12 gives the order of the work and the board checks. Nothing in sections 3 to 12 is built.

Every statement carries one of these marks:

- read: in the source, with file and line (`driver/` files of this tree);
- measured: on a board, with the document that holds the run;
- design: decided here, not built;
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
| Data held by the firmware's flow control | the stall guard, `cywfm_fcguard.c:98-131`, decision `cywfm_fcstall.c:34-54` | after `fc_stall_ms` (default 10000, `cywfm_fcstall.h:47`) one line, `fc_stalls` grows, the station leaves RUN for SCAN and `wpa_supplicant` joins again | read; the guard ended a real stall on the Pi 4, measured: [boards.md](boards.md#raspberry-pi-4-model-b) |
| The card is gone | on `mmcbr` only as bus errors (the rows above); on `sdiob` the kernel detaches the device, which runs the normal detach | as above | read |

When the poll thread ends for any reason it wakes every caller of `cywfmCtlCall()`, which then gets `ENXIO` without a log line (`cywfm_poll.c:242-249`, `cywfm_ctl.c:182-187`). net80211 is not told: the vap stays where it was, `wlan0` still reads `associated`, and only `hw.cywfm.polling` drops to 0 (`cywfm_poll.c:91`). So after a fatal error the interface looks alive while nothing reaches the chip (read). This is the gap the design closes.

Guards that already exist and stay as they are:

- `hw.cywfm.irq_fix` (default 1, `cywfm_irqfix.c:64`) and `card_guard` (default 0, `cywfm_guard.c:53`) on the Pi 4's shared interrupt line; polling refuses to start where the line is shared and the filter is missing (`cywfm_mmcbr.c:76-86`, `cywfm_sdiob.c:315-328`). Read.
- The staged start: `hw.cywfm.stage`, `stop_after`, and on `sdiob` the start thread with `hw.cywfm.start` and a cancel that ends the bring-up at its next stage (`cywfm.c:148-165`, `cywfm_sdiob.c:413-439`). Detach waits for that thread at most 60 s, or 5 s while it reads the firmware files, and then refuses with `EBUSY` (`cywfm_sdiob.c:84-85`, `492-523`; decision `cywfmDetachNext()`, `cywfm_start.c:41-51`). Read.
- The lifetime gate `cywfmLifeSx` for sysctl handlers (`cywfm.c:84-95`, `186-216`). Read.

Counters that matter here: `ctl_calls`, `ctl_timeouts`, `ctl_fw_errors`, `ctl_dropped` (`cywfm_ctl.c:58-71`), `rx_errors`, `polls`, `polling`, `mailbox` (`cywfm_poll.c:91-126`), `fc_stalls` (`cywfm_fcguard.c:59`), `bus_wake_timeouts`, `bus_sleep_fails` (`cywfm_sleepbus.c:58-61`). Read.

## 2. What blocks a stop followed by a start today

A chip reset with a firmware reload has to be `cywfmStop()` followed by `cywfmStart()`, so both have to work one after the other without a module reload in between. Three things stand in the way (read):

1. `cywfmStop()` ends with the locks destroyed and the lifetime state `NONE` (`cywfm.c:406-410`). A second `cywfmStop()` from that state would destroy them again. `cywfmInit()` brings the module back to "loaded, nothing started", a state `cywfmStop()` handles (`cywfm.c:367-369`; `cywfm_sdiob.c:477` uses it the same way).
2. The softc is not cleared between a stop and the next start. On `mmcbr` a module reload clears it, because the softc is static; on `sdiob` a detach and attach by `devctl` already reuses it today. `fwHalted` stays true, and the rest of the per-load state stays as the last load left it.
3. Some per-load state lives in file statics, for example `cywfmRxLogged` and `cywfmRxRefused` (`cywfm_frame.c:65-66`), `cywfmMboxLogged` (`cywfm_poll.c:79`), `cywfmEvBadLogged` (`cywfm_events.c:42`) and `cywfmCtlDropLogged` (`cywfm_ctl.c:53`), commented "zero again at each load", which holds only because of the module reload.

## 3. Failure classes and their defined behaviour

The default is the same for every class: the interface goes down with one log line, and the module stays loaded and ready to be unloaded. An automatic restart (stop, then start) is offered only behind `hw.cywfm.recover`, which is 0 by default. Design.

| Class | Detected by | Threshold | Default | With `recover` > 0 |
| --- | --- | --- | --- | --- |
| `bus` | a poll round fails (now also a frame read that fails on the bus) | 10 rounds in a row, as today | down | restart only where the start power-cycles the chip (section 5); otherwise down |
| `frames` | frames refused, none taken | 10 rounds in a row with a refused frame and no valid one | down | as `bus` |
| `trap` | mailbox word with `HMB_DATA_FWHALT` | the first one | down | restart |
| `silent` | commands without an answer, and no frame of any kind from the chip since the first of them | 3 timeouts | down | restart |
| `stuck` | a request still in the controller (`mmcbr`) | at once, as today | down as far as possible; the module cannot be unloaded; the message says to restart the board | the same: never restarted |
| flow control stall | the existing guard | `fc_stall_ms` | re-join in place, as today | the same |

Why these thresholds (design):

- `bus` keeps the existing 10 rounds. At 10 ms intervals they end the thread in about a tenth of a second plus the time of the failing commands, and a single bad round does not end the link.
- `silent` needs both conditions so that a late answer does not count: an answer that arrives after its command timed out is still a frame taken (`ctl_dropped` grows, `cywfm_ctl.c:94-108`). With `ctl_timeout_ms` at its default a silent firmware is found after about 3 s.
- `trap` needs no count: after a halt no command was answered again until the unload (measured, section 1).
- `frames` covers a bus that returns data without an error but nothing valid, for example all ones. A dead chip on the Pi 5 answered register reads with zeroes ([boards.md](boards.md#raspberry-pi-5), "Chip power across loads"); zeroes read as "no frame" (`cywfm_frame.c:173-174`), so that case ends as `silent`, not `frames`. Read.

What "down" means (design):

1. The poll thread ends at the first fault of any class, so every later command fails at once with `ENXIO` instead of waiting `ctl_timeout_ms`.
2. One line is logged, for example `cywfm: trap: mailbox 0x40012; interface down, reload the module (kldunload cywfm; kldload cywfm)`.
3. A recovery thread runs `cywfmStop()`: net80211 detaches, `wlan0` disappears, and the chip is stopped and powered down where the board allows it, as at an unload. Then it runs `cywfmInit()`, so that the module is in the state of a load that has not started.
4. `hw.cywfm.stage` reads `loaded` (set by `cywfmStop()`, `cywfm.c:411`), `hw.cywfm.polling` 0, and the new `hw.cywfm.fault` holds the text of the line. The counters of the failed load keep their values until the next start.
5. The operator brings it back with `kldunload cywfm; kldload cywfm` and the network start the board uses (`wlans_cywfm0` in `rc.conf`, or the README commands).

The detach is also how userland learns of it: `wlan0` departs as it does at every unload, which `dhclient` and `wpa_supplicant` already go through in the reload loops (measured as a whole: reloads with the network up, [boards.md](boards.md)). What `wpa_supplicant` logs, and whether it stays running when its interface departs this way, is not checked; the board checks of section 12 record it.

A restart runs the same thread with `cywfmStart()` after `cywfmInit()`. The start creates `cywfm0` again. `wlan0` has to be created again by userland, because net80211 creates vaps only from an `ifconfig ... create`; a module that recreated `wlan0` itself would need a third path (design). A `devctl` notification (section 8) lets a `devd` rule do it.

## 4. Place in the module

New files (design):

- `driver/cywfm_fault.h`, `driver/cywfm_fault.c`: the decision, no kernel dependencies, tested by `tests/test_fault.c` (section 10). Pattern: `driver/cywfm_fcstall.[ch]` and `driver/cywfm_start.[ch]`.
- `driver/cywfm_recover.h`, `driver/cywfm_recover.c`: the kernel side. A mutex that lives as long as the module image (`MTX_SYSINIT`, the way `cywfmLifeSx` uses `SX_SYSINIT`, `cywfm.c:93-94`), the recovery thread, the sysctls of section 9, the `devctl` notification. Pattern for the thread and the bounded wait: the `sdiob` start thread (`cywfm_sdiob.c:413-534`).

The interface of `cywfm_recover.h` (design):

```c
void	cywfmRecoverReset(void);	/* bus load or attach: none, 0 restarts, no cancel */
void	cywfmRecoverArm(bool on);	/* end of a complete cywfmStart(); start of cywfmStop() */
int	cywfmRecoverCancel(void);	/* bus unload or detach, before cywfmStop(): 0 or EBUSY */
void	cywfmRecoverRequest(struct cywfmSoftc *sc, enum cywfmFaultClass c,
	    int detail);		/* poll thread, no lock held */
enum cywfmFaultClass cywfmRecoverInjected(void);	/* fault_inject, read once */
```

`driver/cywfm_warm.c` adds `bool cywfmUnloadResetSet(void)` (true when `unload_reset` is not 0).

Changed files (design):

- `driver/cywfm_poll.c`: the round's error count moves into the decision (`CYWFM_POLL_MAX_ERRORS` becomes a constant of `cywfm_fault.h`). After each round the thread feeds the decision; on a fault it asks for recovery and leaves the loop, before it sets `pollTd` to `NULL` (section 6). The lock order comment gets the new mutex.
- `driver/cywfm_frame.c`: `cywfmRxDrain()` reports a bus error to the round, so it counts as a failed poll (a refused header stays a refusal). The log counters named in section 2 go back to 0 in `cywfmPollStart()`, since a restart is not a module reload.
- `driver/cywfm.c`: `cywfmInit()` clears the softc except the fields the bus layer sets before it (`bus`, `dev`, `numFuncs`: `cywfm_mmcbr.c:219`, `cywfm_sdiob.c:393`, `458-461`); `cywfmStart()` arms the recovery when it returns `DONE`; `cywfmStop()` disarms it first.
- `driver/cywfm_mmcbr.c`: `MOD_UNLOAD` calls `cywfmRecoverCancel()` before `cywfmStop()` and returns its `EBUSY`; `MOD_LOAD` calls `cywfmRecoverReset()`.
- `driver/cywfm_sdiob.c`: the same in detach and attach.
- `driver/Makefile`, `tests/Makefile`: the new files.

Stage: none of this adds a bring-up stage. The recovery is armed from the end of a complete start (`net80211`) to the beginning of the next `cywfmStop()`. A fault before that, during the bring-up, ends the poll thread and records the fault text with "during the bring-up"; the start then fails at its current stage as it does today, and `stop_after` keeps working. Design.

`cywfmStop()` gets one new step, the disarm, at its start. It mirrors the arm at the end of `cywfmStart()` and is harmless after a start that never armed. The mirror of the recovery thread itself is `cywfmRecoverCancel()` in the bus layer's unload and detach, before `cywfmStop()`: the thread runs `cywfmStop()` itself and must not run it at the same time as the unload. Design.

## 5. Bus layers and boards

Everything in sections 3 to 10 is common code, and both layers build the same files. What differs (design unless marked):

| | `mmcbr` | `sdiob` |
| --- | --- | --- |
| `stuck` | `cywfmHostRequestStuck()` | none (`cywfm_sdiob.c:350`, read): a CAM command that never returns hangs the poll thread and the unload, as today. Not fixed here, since no module code runs while that call has not returned |
| Power cycle at start | yes on the Pi 4 and the Zero 2 W with `manage_pins` 1 (`cywfm_mmcbr.c:113-128`, read); on the Pi 5 only with `pi5_wl_on` 2 (compiled, not run) | never: the route has no power line (`cywfm_sdiob.c:15-17`, read) |
| Who waits for the recovery thread | `MOD_UNLOAD` | detach, together with the start thread |
| `hw.cywfm.start` | `none` | keeps describing the start thread; after a down it still reads `done`. `hw.cywfm.fault` is the one to read |

Where the start power-cycles the chip, a restart begins from a cold chip. Where it does not (the Pi 5 by default, every `sdiob` board), a restart is the same as an in-place reload: CPU halt at stop, then a wait for the first interrupt of the new firmware at start. The Pi 5 reloaded that way 23 times without a failure ([pi5.md](pi5.md), "The host side", measured), but no reload has followed a trap or a bus failure (not checked). A warm restart cannot clear a bus that stopped answering, so `bus` and `frames` go down there. And `unload_reset` 1 or 2 left the Pi 5 without an answer to CMD5 until a board restart ([pi5.md](pi5.md#resets-and-the-power-line), measured), so a warm chip with `unload_reset` set is never restarted. Design.

The softc already knows whether the start power-cycles the chip: `sc->bus->warm` (`cywfm_sdiob.c:343`) and `sc->warmChip` (`cywfm_mmcbr.c:128`, true when the module did not cycle `WL_ON`). No new field goes into the board profiles of `driver/cywfm_board.c`, and there is no `#ifdef`. The decision takes `coldStart = !sc->bus->warm && !sc->warmChip`. Design.

Pi 4: the restart removes and installs the interrupt status filter through the same `bus->unload` and `bus->load` as a reload (`cywfm_mmcbr.c:52-64`). The removal is safe to repeat (`cywfm_irqfix.c:207-209`), and each install leaves a few hundred bytes behind on purpose (`cywfm_irqfix.c:25-29`), which `recover` bounds as well. Read; design.

## 6. Locks and threads

New lock (design): `cywfmRecMtx`, a leaf, created with the module image and destroyed with it. It is never held together with another lock, and never across `kthread_add()`, `cywfmStop()`, `cywfmStart()` or `devctl_notify()`. It protects `armed`, `running`, `cancel`, `again` (a fault that came while the thread ran), `restarts` and the fault text. The order at the top of `driver/cywfm_poll.c` stays as it is; the new mutex is written there and in [development.md](development.md#locks) as a leaf beside `sc->evMtx` and `sc->txMtx`, with the lifetime "module image, like `cywfmLifeSx`". Nothing sleeps under it except `msleep()` on the mutex itself in `cywfmRecoverCancel()`.

Who runs what (design):

| Context | What it does |
| --- | --- |
| Poll thread, once per round, no lock held | feeds the decision (`cywfmFaultStep()`), whose state belongs to the poll thread like the stall guard's (`cywfm_fcguard.c:53`). It reads `ctlTimeouts` and `fwHalted` with `sc->pollMtx` held, where it already holds it for `cywfmChipStateServe()` (`cywfm_poll.c:228-229`). No log line here |
| Poll thread, at a fault, no lock held, before `pollTd` is cleared | `cywfmRecoverRequest()`: under `cywfmRecMtx` it decides the action and writes the text; after unlocking it logs the one line, sends the notification and starts the recovery thread. Because this happens before `pollTd` goes `NULL`, every `cywfmStop()` still waits for the poll thread, and no module code runs after `cywfmPollStop()` has returned (its one-tick pause, `cywfm_poll.c:317-318`, stays enough) |
| Recovery thread (`cywfm rec`) | `cywfmStop()`, and on `EBUSY` it ends. Otherwise `cywfmInit()`, and for a restart `cywfmStart()`. At its end, under `cywfmRecMtx`, it clears `running` and, if `again` is set, decides once more |
| Unload, detach | `cywfmRecoverCancel()`: sets `cancel` and `cywfmStageCancel(true)`, then waits for the thread with `cywfmDetachNext()` and the `sdiob` limits (60 s, 5 s in the file read); `EBUSY` on either limit, so the code the thread runs stays loaded |
| sysctl handlers | `fault`, `restarts` and `fault_inject` use only module-image state under `cywfmRecMtx` or atomics, so they need no lifetime gate (rule in [development.md](development.md#locks)) |

A request is ignored when `cancel` is set or the poll thread was asked to stop (`pollStop`, an unload in progress). Without `armed` (a start in progress) it only records the text. While the thread runs it sets `again`. Design.

## 7. Firmware

No new command or variable. The trap is the existing mailbox bit, and `silent` uses the existing command timeout. The trap record the firmware leaves in its RAM (Linux reads it from the shared area at the end of RAM) is not read: the line says that the firmware halted, and a fault class does not need the address. Design; open question 3.

Time limits (design): `ctl_timeout_ms` as today (1 to 10000 ms); `silent` after 3 timeouts; the stop as long as an unload; the restart's start as long as a load, and any `stop_after` set at that moment applies to it. A command the firmware refuses (an error status, `ctl_fw_errors`) is an answer, not a fault, and is handled as today.

## 8. net80211 and userland

No new com or vap method. `cywfmWlDetach()` (`cywfm_wlan.c:554-582`) and `cywfmWlAttach()` (`cywfm_wlan.c:500-548`) are the existing paths, run by `cywfmStop()` and `cywfmStart()`. With the poll thread already gone, the `DOWN` that `ic_parent` sends at detach fails at once with `ENXIO` (`cywfm_wlan.c:435-442`, read), so the detach waits for no timeout.

Channels and regulation stay with the firmware. A restart reads the channel list again (`cywfm_wlan.c:507`) and starts with the country of `hw.cywfm.country` or of the new `create`; a country set on the old `wlan0` with `ifconfig` goes with it. Read; design.

Events to userland (design): `devctl_notify("cywfm", "chip", type, "class=<class>")` with `type` one of `DOWN`, `RESTARTED` and `HOLD` (the `stuck` case). It needs no device, so it works on both layers. A `devd` rule can create `wlan0` again after `RESTARTED`, for example:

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
| `hw.cywfm.fault` | read-only string | `none` | the last fault of this load and what followed: `trap: mailbox 0x40012; down`, `silent: 3 commands without an answer; restart 1 of 2`, `bus: 10 failed polls, error 60; restarted 1 of 2`, `stuck: a request is still in the controller; restart the board`; `; during the bring-up` for a fault before `net80211` |
| `hw.cywfm.recover` | tunable, *live* | 0 | automatic restarts allowed per load, 0 to 10; 0 takes the interface down at the first fault |
| `hw.cywfm.restarts` | read-only | 0 | automatic restarts done in this load |
| `hw.cywfm.fault_inject` | diagnostic, write | 0 | 1 `bus`, 2 `frames`, 3 `trap`, 4 `silent`: the next poll round reports that class (detail 0) without touching the chip; only while the recovery is armed |

`hw.cywfm.recover` is how many times the driver may restart the chip by itself in one load after a fatal error (the bus stopped working, or the firmware halted or stopped answering). A restart detaches `cywfm0`, stops the chip and runs the bring-up again; `wlan0` has to be created again. With 0, the default, the driver detaches the interface and stops the chip at the first fatal error, logs one line, and stays loaded until it is unloaded. `hw.cywfm.fault` describes the last error. When this is built, [sysctl.md](sysctl.md) and `man/cywfm.4` list the four names, and DIAGNOSTICS describes each form of the `fault` text.

## 10. Part testable on the host

`driver/cywfm_fault.h` (design):

```c
#define	CYWFM_FAULT_BUS_ROUNDS		10	/* was CYWFM_POLL_MAX_ERRORS */
#define	CYWFM_FAULT_FRAME_ROUNDS	10
#define	CYWFM_FAULT_SILENT_TIMEOUTS	3
#define	CYWFM_FAULT_RECOVER_MAX		10
#define	CYWFM_FAULT_TEXT_LEN		96

enum cywfmFaultClass { CYWFM_FAULT_NONE = 0, CYWFM_FAULT_BUS,
	CYWFM_FAULT_FRAMES, CYWFM_FAULT_STUCK, CYWFM_FAULT_TRAP,
	CYWFM_FAULT_SILENT };
enum cywfmFaultAction { CYWFM_FAULT_GO_ON = 0, CYWFM_FAULT_NOTE,
	CYWFM_FAULT_DOWN, CYWFM_FAULT_RESTART, CYWFM_FAULT_HOLD };

struct cywfmFaultIn {			/* one poll round */
	int		pollError;	/* errno of the round, 0 */
	bool		stuck;		/* a request in the controller */
	bool		fwHalted;
	unsigned int	ctlTimeouts;	/* totals since the load */
	unsigned int	framesTaken;	/* sum of rx_control..rx_other */
	unsigned int	framesRefused;	/* rx_errors */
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
	    int detail, enum cywfmFaultAction a, const struct cywfmFaultCtx *ctx);
```

Cases `tests/test_fault.c` covers, at 100% of the lines and branches of `cywfm_fault.c`:

1. `cywfmFaultStep()`: a good round resets `busRounds`; 9 failed rounds give `NONE`, the 10th `BUS` with the last errno as detail; a good round in between starts the count again.
2. `stuck` gives `STUCK` at once, ahead of every other class in the same round; after it come `TRAP`, `BUS`, `FRAMES` and `SILENT`, in that order.
3. `fwHalted` gives `TRAP` at once.
4. Timeouts: 3 timeouts with `framesTaken` unchanged since the first give `SILENT`; a frame taken between them starts the count again; 2 timeouts in one round count as 2; a late answer (frames and timeouts up in the same round) does not fire.
5. Frames: 10 rounds with `framesRefused` rising and `framesTaken` not give `FRAMES`; one valid frame starts the count again; a failed round (bus error) does not count as a refused round.
6. `inject` gives its class at once with detail 0; an out-of-range value gives `NONE`.
7. Totals that wrap at `UINT_MAX` are compared by difference.
8. `cywfmFaultDecide()`: `NONE` gives `GO_ON`; not armed gives `NOTE` for every class; `STUCK` gives `HOLD`; `recoverMax` 0, or `restarts` at `recoverMax`, gives `DOWN`; `BUS` and `FRAMES` without `coldStart` give `DOWN`; `TRAP` and `SILENT` on a warm chip with `warmReset` give `DOWN`; anything else gives `RESTART`; a `recoverMax` above `CYWFM_FAULT_RECOVER_MAX` is capped.
9. `cywfmFaultText()`: each class and action, the restart count "n of m", the "during the bring-up" form, truncation at `len` without overrun, `len` 0 and 1.
10. `cywfmFaultName()` for every class and for an unknown value.

The kernel side (thread, mutex, sysctls) is not host-tested. That `cywfmStop()` works after a partial restart is checked on the boards (section 12).

## 11. Error paths

| Case | Behaviour | Mark |
| --- | --- | --- |
| Firmware file missing during a restart | the start fails at stage `firmware` with the paths tried in the log, as at a load (`cywfm.c:354`); the module stays as after such a load; `fault` ends in `restart 1 of 2 failed after ram` (text of `cywfmStartText()`, `cywfm_start.c:76-87`) | read; design |
| The chip does not answer during a restart | the start fails at its stage (for example `cmd5`), as above | design |
| A fault during a restart's start | the poll thread records `again`; the start fails or completes; the thread decides once more with the count already raised, so it stops at `recover` | design |
| Unload while the thread runs | `cywfmRecoverCancel()` ends the start at its next stage and waits; `EBUSY` after 60 s in a command or 5 s in the file read; a later unload finds the thread gone | design; pattern read in `cywfm_sdiob.c:492-523` |
| Unload while the poll thread records a fault | the request sees `cancel` or `pollStop` and does nothing; the unload goes on | design |
| `stuck` | the thread's `cywfmStop()` detaches net80211 and returns `EBUSY`; the thread ends without `cywfmInit()`; `kldunload` keeps answering `EBUSY` until the controller gives the request back, as today | read (`cywfm.c:391-402`); design |
| `kthread_add()` fails | one line `no recovery thread (error N)`; the poll thread has ended and net80211 is not detached; `fault` says so; a reload brings it back | design |
| Fault before the start completed | not armed: only the text; the start fails through its own path, unchanged | design |

## 12. Order of the work and board checks

Steps 3, 4 and 5 are written against the interfaces in sections 4 and 10 and touch different files, so they can go in parallel; they merge in the order 2, 5, 4, 3. Board checks run one person per board, and a load on the Pi 4 needs the board owner's agreement.

| Step | Files | Check | Board |
| --- | --- | --- | --- |
| 1 | `tests/test_fault.c`, `tests/Makefile` | the cases of section 10; red until step 2 | none |
| 2 | `driver/cywfm_fault.h`, `driver/cywfm_fault.c` | `make test` green, `make coverage` 100% on `cywfm_fault.c` | none |
| 3 | `driver/cywfm.c` (softc cleared in `cywfmInit()`, arm and disarm calls), and every other `driver/` file whose statics hold per-load state that no start function resets; the step lists them. `cywfm_frame.c` and `cywfm_poll.c` belong to step 4 | builds for `mmcbr` and `sdiob`; `tools/reload-test.sh`, 20 cycles to `net80211` with a scan, the same result as before | Pi 4, Zero 2 W, Pi 5 |
| 4 | `driver/cywfm_poll.c`, `driver/cywfm_frame.c` | builds for both layers; with `recover` 0 and no fault, 20 reload cycles unchanged; `ctl_timeout_ms` 1 and 20 `fw_get=ver`: `ctl_timeouts` rises and `fault` stays `none`, because the late answers are frames | Pi 4, Zero 2 W |
| 5 | `driver/cywfm_recover.h`, `driver/cywfm_recover.c`, `driver/cywfm_mmcbr.c`, `driver/cywfm_sdiob.c`, `driver/cywfm_warm.c`, `driver/Makefile` | builds for both layers with 0 warnings; the board checks below once steps 3 and 4 are in | see below |
| 6 | `CYWFM_VERSION` in `driver/cywfm.c`, the lock text in `driver/cywfm_poll.c` and [development.md](development.md#locks) | one version bump for the whole change | none |
| 7 | [sysctl.md](sysctl.md), `man/cywfm.4` (text of section 9; `mandoc -Tlint` clean) | | none |

Board checks, each reported as a count over its denominator, with zero panics, hangs and restarts:

| Class | How it is provoked | Boards | Expect |
| --- | --- | --- | --- |
| `trap`, real | no `wlan0`; `sysctl hw.cywfm.fw_get=mgmt_frame:00000000`, the write that halted the firmware ([net80211-design.md](net80211-design.md), section 9) | Pi 4: 5 loads with `recover` 0 and 5 with 1. Pi 5: only with someone at the power switch, since a failed restart needs a board restart there and one restart has hung ([pi5.md](pi5.md)). Zero 2 W: not possible, its firmware refuses `mgmt_frame` as unsupported | `recover` 0: one line, `fault` `trap: ...; down`, stage `loaded`, then a clean `kldunload` and a load to `net80211`. `recover` 1: `restarted 1 of 1`, stage `net80211`, and a scan works once `wlan0` is created |
| `silent`, real | comes after the trap above, which is found first; a silent firmware without a trap cannot be provoked | none separately | |
| every class, injected | `sysctl hw.cywfm.fault_inject=N` with `wlan0` up and `wpa_supplicant` running | Pi 4, Zero 2 W, Pi 5: values 1 to 4, 5 loads each with `recover` 0 and 5 with 1 | as above; with `recover` 1, `bus` and `frames` go down on the Pi 5 (warm chip) and restart on the Pi 4 and the Zero 2 W; record what `wpa_supplicant` and `dhclient` log when `wlan0` departs |
| restart limit | `recover` 2, `trap` injected three times | Pi 4, Zero 2 W | `restarted 1 of 2`, `2 of 2`, then `down` |
| partial restart | `sysctl hw.cywfm.stop_after=ram`, then `trap` injected with `recover` 1 | Zero 2 W, Pi 4: 10 each | stage `ram`, `fault` "restart 1 of 1 stopped after ram", `kldunload` clean |
| unload during the restart | `trap` injected with `recover` 1, `kldunload` within 1 s | Zero 2 W, Pi 4: 20 each | the unload succeeds, or answers `EBUSY` and the next one succeeds |
| `bus`, real | Zero 2 W only: `WL_ON` (SoC GPIO 41) low with `gpioctl` while loaded. Not run; whether `gpioctl` reaches the pin while the module holds it is not checked. Pi 4 (`WL_ON` on the firmware expander, shared interrupt) and Pi 5 (no handle on the line): cannot be provoked safely | Zero 2 W, 3 | `bus: 10 failed polls, ...; down`, or with `recover` 1 a restart that power-cycles the chip |
| `frames`, `stuck` | cannot be provoked; `frames` by injection only, `stuck` read in the source only | | |
| flow control stall | `fc_stall_ms` 5 under TCP, which fires on ordinary stops ([boards.md](boards.md#raspberry-pi-4-model-b)) | Pi 4, 3 runs | a re-join as before, `fault` stays `none` |
| `sdiob` | compiled only; the full bring-up has not completed on that route ([pi5.md](pi5.md)) | none | |

## Open questions

1. Is the automatic restart wanted at all, given that userland has to create `wlan0` again after it? Without it the recovery thread is still needed for "down", but `recover`, `restarts` and the `devd` example can go.
2. Should a re-join by the stall guard that does not release the flow (the guard fires again with no frame received in between) end in `down`? Not designed: the guard has released every real stall it met.
3. Should the `trap` line include the trap record from the firmware's RAM (program counter, the firmware's own reason)? That is one more read of the chip during a fault.
4. The Pi 5 trap test needs someone at the power switch. Run it, or keep the Pi 5 at injection only?
5. The real `bus` test on the Zero 2 W cuts the chip's power line under a running module. Run it?
