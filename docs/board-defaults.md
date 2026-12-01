# Board defaults for the performance tunables

Facts for turning `hw.cywfm.card_intr`, `hw.cywfm.f2_block` and `hw.cywfm.bus_hs` on by default per board, through the board profile (sections 1 to 5), then the design (section 6) and the step plan (section 7). What is on by default today: `card_intr` on the Pi 4 Model B, nothing else. `f2_block` and `bus_hs` on any board, and `card_intr` on the Zero 2 W, stay off until 20 loads on the current module show that they help. The mechanism is complete, so each of them is one line in `cywfmBoards[]` once it has.

Marks: [measured] is a board run recorded in the linked document and line; [read] is source, file and line; [compiled] is built and never run; [design] is what this document decides and nothing has built yet. Every board run of these three switches listed in the run key of [test-matrix.md](test-matrix.md) (lines 181-217, rows 99-102) is on a module older than 0.22. The numbers below are facts about the hardware and the firmware. The 20 loads per board that a default needs have still to be made on the current module, for `card_intr` on the Pi 4 too: the entry is on by the owner's decision and that gate is its check.

## 1. Declaration and use today

| Tunable | Declared | Flag | Test of the value | Read in bring-up | Undone in stop |
| --- | --- | --- | --- | --- | --- |
| `card_intr` | `driver/cywfm_cardintr.c:49,57`, default 0 | `CTLFLAG_RDTUN` | `driver/cywfm_intr.c:15`: 0 is off, any other value on | at poll start, `driver/cywfm_poll.c:271`, `cywfmCardIntrStart()` `driver/cywfm_cardintr.c:92-120` | `cywfmCardIntrStop()` `driver/cywfm_cardintr.c:124-134`, called at `driver/cywfm_poll.c:277` (no thread) and `:305` (thread gone) |
| `f2_block` | `driver/cywfm_ioblock.c:50,53`, default 0 | `CTLFLAG_RDTUN` | `driver/cywfm_ioblock.c:72`: 0 is off, any other value on | end of stage `bus`, `driver/cywfm_io.c:164`, `cywfmMmcbrBlockSetUp()` `driver/cywfm_ioblock.c:66-88` | `sc->f2BlockMax = 0` in `cywfmBusRestore()`, `driver/cywfm_io.c:187` |
| `bus_hs` | `driver/cywfm_hsbus.c:42,52`, default 0 | `CTLFLAG_RWTUN` | `driver/cywfm_hsbus.c:184`: 0 is off, any other value on | after stage `chipid`, `driver/cywfm.c:248`, `cywfmHsUp()` `driver/cywfm_hsbus.c:175-214` | `cywfmHsDown()` `driver/cywfm_hsbus.c:218-223`, from `driver/cywfm_io.c:180` (`mmcbr`) and `driver/cywfm_sdiob.c:296` (`sdiob`) |

All [read]:

- Each switch tests only zero against non-zero, so today -1 and 2 in `loader.conf` both mean on. Under the tri-state, -1 changes meaning: on every board whose profile keeps the switch off, a -1 that means on today now means off, and on the Pi 4 it means off for `f2_block` and `bus_hs` too.
- `bus_hs` is the only one writable at run time (`CTLFLAG_RWTUN`). The value counts only at the next bring-up (`driver/cywfm_hsbus.c:184`).
- The profile is known before any of the three reads: `cywfmBoardDetect()` runs first in `cywfmBringUp()` (`driver/cywfm.c:233`) and sets `sc->boardInfo` (`driver/cywfm_firmware.c:119`). On an ACPI board the loader tunable `hw.cywfm.board` or the SMBIOS name picks the profile (`driver/cywfm_firmware.c:96-101`).
- `struct cywfmBoard` (`driver/cywfm_board.h:71-95`) holds pins, the power line, power-up order, `sharedIrq`, `sdiobOnly`, firmware overrides, the ACPI host and the GIO pin. It gains three tuning fields (6.2).
- The Pi 4 profile is the last entry and has no `compatible`. Every board not listed gets it (`driver/cywfm_board.c:32,66-71,82-86`), and [boards.md](boards.md) line 30 names the Pi 3 Model B as one. A default in that entry would reach all of them, so it has none.
- With `bus_hs` non-zero, stage `speed` is added after `chipid` even when the decision is not to switch (`driver/cywfm_hsbus.c:199-205`). A default of 1 on a board would add that stage to its `hw.cywfm.stage` sequence; no board has one today.

## 2. Each switch per bus layer

| Switch | `mmcbr` | `sdiob` |
| --- | --- | --- |
| `card_intr` | host side only on `sdhci_bcm` with the `irq_fix` filter active; otherwise a message and polling (`driver/cywfm_cardhost.c:88-100`) [read] | bus operation `cardIntr` is NULL (`driver/cywfm_sdiob.c:347`); 1 logs `bus sdiob has none, polling only` (`driver/cywfm_cardintr.c:102-105`) [read] |
| `f2_block` | `driver/cywfm_ioblock.c` is built for `mmcbr` only (`driver/Makefile:54-56`) [read] | the sysctl does not exist; `rwBlocks` is NULL (`driver/cywfm_sdiob.c:351`) and block mode is the kernel's choice, behind `hw.cywfm.sdiob_block` [read] |
| `bus_hs` | switch and check as in section 1 [measured on three boards] | needs `hw.cywfm.sdiob_bus=1`, otherwise `bus left to the kernel` (`driver/cywfm_hs.c:57-58`, `driver/cywfm_hsbus.c:185`) [read]; host side in `driver/cywfm_sdiob_cam.c` [compiled] ([bus-high-speed.md](bus-high-speed.md) line 87) |

On `sdiob` the Pi 4 refuses to poll at all (shared line, `driver/cywfm_sdiob.c:314-327`) [read], so no switch matters there.

## 3. Measured with the switch on against off, and what is open

### `card_intr`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | Control answer 303 to 385 us against 9.6 to 10.5 ms at `poll_ms` 10 and 47 to 106 ms at 100; the shared line takes about 10% more interrupts (315 against 285 a second); 10 reload cycles under the SD card writer, `rx_errors` and `ctl_timeouts` 0, no `sdhci_bcm1` or `mmcsd0` line; a sleeping chip is woken at once (100 of 100 pings, 3.4 ms) [measured, [card-interrupt.md](card-interrupt.md) lines 134-139] | Throughput with and without in alternation not run; the long fallback interval (U3) not run here; CPU of the poll thread not resolved by `top` ([card-interrupt.md](card-interrupt.md) line 142) |
| Zero 2 W | Control answer 197 us against 9927 us; TCP from the board 35.8 to 37.8 Mbit/s against 26.7 to 28.5, every run above every run without; towards the board no difference; at `poll_ms` 1000 scan, join, lease and 49 of 50 pings work; pings 3.06 against 8.02 ms [measured, [card-interrupt.md](card-interrupt.md) lines 135-139, [boards.md](boards.md) line 121] | Separate interrupt lines ([boards.md](boards.md) line 104), so the card writer case does not apply; CPU not resolved |
| Pi 5 | Not available: on `sdhci_acpi1` the module logs that the controller has no status filter and polls; counters stay 0 [measured, [card-interrupt.md](card-interrupt.md) line 140; read, `driver/cywfm_cardhost.c:88-95`] | Stays off; a default of 1 would only add two log lines per load |

### `f2_block`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | Transmit +32% from the board at 25 MHz; receive unchanged [measured, [glom.md](glom.md) line 248] | Not run under `tools/irqfix-test.sh` with the SD card writer: a request above 512 bytes takes the segment continuation path of `bcm_sdhci_dma_intr()` on the shared line ([glom.md](glom.md) lines 187, 243, 256). Not run together with `bus_hs` or `glom_rx` (line 256). The largest block-mode command against the 1 s data timeout was not read (line 222) |
| Zero 2 W | Transmit about +25%, receive unchanged; with `bus_hs` 1 on top it adds nothing [measured, [glom.md](glom.md) line 248] | No shared line; data timeout as for the Pi 4 |
| Pi 5 | Ran; at 2.4 GHz the settings were not separated, no run at 5 GHz [measured, [glom.md](glom.md) line 248] | Stays off |

### `bus_hs`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | 41.67 MHz (250/6). At 5 GHz TCP towards the board went from 34 to 39 Mbit/s up to 47 to 49, and from the board from 40 to 44 up to 53 to 57; at 2.4 GHz no change [measured, [boards.md](boards.md) line 44]. No bus error in loads, reload cycles and TCP, also under the SD card writer; firmware download 15 to 30% shorter [measured, [bus-high-speed.md](bus-high-speed.md) lines 135-141] | Flow control stops at 41.67 MHz are not recorded in any document. Not run with `f2_block`. Host control 2 not read (U4), I/O reset and EHS (U6), and a fallback has never happened (U5) ([bus-high-speed.md](bus-high-speed.md) lines 109-111, 145) |
| Zero 2 W | 50 MHz; TCP from the board 31.05 against 26.85 Mbit/s (+15.6%, 6 runs per setting); flow control stops went from 26 to 79 per run up to 187 to 387 [measured, [boards.md](boards.md) line 121] | Not in the proposed set. Why the firmware stops the flow that much more often is not known |
| Pi 5 | 50 MHz (200/4), download 31% shorter; no gain separated at 2.4 GHz, no 5 GHz join [measured, [bus-high-speed.md](bus-high-speed.md) line 142, [boards.md](boards.md) line 210] | Stays off |

Load counts: the documents record 10 reload cycles with `card_intr` 1 under the writer on the Pi 4 ([card-interrupt.md](card-interrupt.md) line 137) and reload cycles with `bus_hs` 1 on all three boards without a count ([bus-high-speed.md](bus-high-speed.md) line 139). No document records 20 loads for any of the three switches on any board.

## 4. Interactions

- `irq_fix` (default 1, [sysctl.md](sysctl.md) line 56). `card_intr` works only with the filter active (`driver/cywfm_cardhost.c:96-100`) [read]. With `irq_fix` 0 the Pi 4 stops at stage `func2` ([boards.md](boards.md) line 43), and the Zero 2 W polls and logs `needs the status filter`. A default of 1 (the Pi 4's `card_intr`) must accept that refusal, as the code already does (`driver/cywfm_cardintr.c:112-117`) [read]. `bus_hs` ran with the filter active in every Pi 4 load [measured, [bus-high-speed.md](bus-high-speed.md) line 135]. `f2_block` through the filter under the writer has not run, which is one reason it is not in the Pi 4 profile.
- `card_guard` (default 0) runs whenever the filter is not installed ([sysctl.md](sysctl.md) line 143); in that state `card_intr` is refused, so the two never act together.
- `bus_sleep` (stays off). A card interrupt counts as work and wakes a sleeping chip at once (`cywfmCardIntrDue()`, `driver/cywfm_cardintr.c:186-192`) [read; measured on the Pi 4]. The Zero 2 W chip has no save/restore engine ([boards.md](boards.md) line 118). `bus_sleep` with `bus_hs` or `f2_block` has not run (step 6 of [glom.md](glom.md) line 204).
- `glom_rx` (stays off). With it on, `f2_block` reads a whole aggregate in one block-mode command of up to 64 blocks ([glom.md](glom.md) line 217); the pair has not run on the Pi 4 or the Pi 5 (line 256). Towards the board `glom_rx` gave no gain on any board (line 247).
- Combinations. `f2_block` with `bus_hs` ran on the Zero 2 W only (no gain). No document records `card_intr` together with `f2_block` or `bus_hs` on any board, so no combination of the switches has run on the current module.

Two texts disagreed with the facts above: the header comment of `driver/cywfm_ioblock.c` said block mode never ran on a board, and [kernel-stacks.md](kernel-stacks.md) said `bus_hs` did not run on the Pi 5. Both are corrected [read].

## 5. Open questions for the owner or a board run

1. Pi 4: `card_intr` is on in the profile; 20 loads on the current module against 20 with all three at 0 are the check (6.8).
2. Pi 4: `f2_block` under `tools/irqfix-test.sh` with the writer, alone and with `bus_hs`, on the current module. Without that run `f2_block` cannot go into the Pi 4 default.
3. Pi 4: flow control stops per TCP run with `bus_hs` 1 against 0 on the current module. The Zero 2 W showed a rise of 3 to 5 times on an older module.
4. Zero 2 W: `card_intr` and `f2_block` on the current module, 20 loads each against the control, before a field goes true.
5. Settled in section 6.2: the Pi 4 gets its own entry, the fallback keeps everything off.
6. Settled in section 6.1.

## 6. Design

All [design] unless marked otherwise. Decision: `card_intr` on for the Pi 4 Model B only. `f2_block` and `bus_hs` on every board, and `card_intr` on the Zero 2 W, stay off until measured on the current module. `glom_rx`, `bus_sleep` and every Pi 5 setting stay as they are. The Pi 4 entry and the Zero 2 W entry show what the mechanism holds for a later default.

### 6.1 Meaning of a value

| Value of `card_intr`, `f2_block`, `bus_hs` | Effect at the next read |
| --- | --- |
| -1 (new compiled default, `CYWFM_TUNE_BOARD`) | the board profile's field, and only on a bus layer that takes profile defaults (6.3); otherwise off |
| 0 | off, as today |
| any other value | on, as today, so no existing `loader.conf` line changes meaning except an explicit -1 |

An explicit -1 in `loader.conf` meant on before. It now means "as the profile says": on for `card_intr` on the Pi 4 Model B, off everywhere else. The CHANGELOG entry and `docs/sysctl.md` say so in one sentence.

`bus_hs` stays `CTLFLAG_RWTUN` with a plain `SYSCTL_INT` and no handler. A run-time write of -1 is taken like any other value and counts at the next bring-up, as every write does today (`driver/cywfm_hsbus.c:184`) [read]. Writing -1 is how a user goes back to the profile.

### 6.2 Profile fields and the fallback entry

`struct cywfmBoard` (`driver/cywfm_board.h:71-95`) gains three fields, one per switch, so that turning one off for one board after a bad run is a one-line change:

```c
	bool		cardIntrOn;	/* hw.cywfm.card_intr -1 means on */
	bool		f2BlockOn;	/* hw.cywfm.f2_block -1 means on */
	bool		busHsOn;	/* hw.cywfm.bus_hs -1 means on */
```

`cywfmBoards[]` in `driver/cywfm_board.c:33-72`:

- Zero 2 W: no tuning field.
- New entry before the last: `.compatible = "raspberrypi,4-model-b"`, `.name = "Raspberry Pi 4 Model B"`, the three hardware fields of today's last entry, and `.cardIntrOn = true`; `f2BlockOn` and `busHsOn` are false.
- Last entry (no `compatible`; every unlisted board, the Pi 3 among them): the same three hardware fields, no tuning field set, `.name = "unlisted board, Raspberry Pi 4 pins"`. The name appears only in the `board ..., handled as ...` line (`driver/cywfm_firmware.c:120`) [read], so a Pi 3 user sees that no Pi 4 default applies.
- Pi 5 Model B, Compute Module 5, 500: no change, fields false.

There is no flag and no `#ifdef`. The two entries differ only in `compatible`, name and tuning fields, and the host test checks that their hardware fields are equal. A Pi 4 started through UEFI with ACPI has no device tree name and lands on the fallback unless `hw.cywfm.board=raspberrypi,4-model-b` is set (`driver/cywfm_firmware.c:85-91`) [read].

### 6.3 Resolution, bus layers and bring-up stages

One function in `driver/cywfm_board.c`, which is kernel-independent and already host-tested, so there is no new unit and no `tests/Makefile` change. It is declared in `driver/cywfm_board.h` next to `#define CYWFM_TUNE_BOARD (-1)`:

```c
bool	cywfmBoardTune(int tunable, bool boardOn);
```

It returns `boardOn` for -1, false for 0 and true for anything else. The caller passes `sc->bus->boardTune && sc->boardInfo-><field>` as `boardOn`. `struct cywfmBusOps` (`driver/cywfm_var.h:168-199`) gains `bool boardTune;  /* profile defaults of the tunables apply */`, true in `cywfmMmcbrOps` (`driver/cywfm_mmcbr.c:194`) and false in `cywfmSdiobOps` (`driver/cywfm_sdiob.c:337`). On `sdiob` a -1 is therefore off for every board: `card_intr` does not log `bus sdiob has none`, and `bus_hs` neither logs `bus left to the kernel` nor adds stage `speed`, whatever `sdiob_bus` says. An explicit 1 on `sdiob` behaves as today.

| Switch | Call site | Bring-up stage | Change |
| --- | --- | --- | --- |
| `card_intr` | `cywfmCardIntrStart()`, `driver/cywfm_cardintr.c:98` | poll start, after `func2`/settings, before the thread exists | `cywfmIntrDecide(cywfmBoardTune(...), route)`; `cywfmIntrDecide()` keeps its `int` argument |
| `f2_block` | `cywfmMmcbrBlockSetUp()`, `driver/cywfm_ioblock.c:72` | end of stage `bus` | `if (!cywfmBoardTune(...)) return;` |
| `bus_hs` | `cywfmHsUp()`, `driver/cywfm_hsbus.c:184` | between `chipid` and `cores` | `in.enabled = cywfmBoardTune(...);` |

Every board resolves a -1 of `f2_block` and `bus_hs` to off, so the stage list (no stage `speed`) and the log lines of those two stay as they are. The Zero 2 W and the Pi 5 resolve `card_intr` to off too. On the Pi 4 with `irq_fix=0`, the `card_intr` default meets the refusal of `driver/cywfm_cardhost.c:96-99` and the two existing lines appear. They tell a user who changed `irq_fix` why the card interrupt is not active on a board where it normally is; see question 1 of section 8.

### 6.4 Locks and threads

No new lock and no new place in the order at `driver/cywfm_poll.c:26-50`. The profile table is `const`, and `sc->boardInfo` is written once in `cywfmBoardDetect()` before any reader (`driver/cywfm.c:233`) [read]. Each tunable is read once in the bring-up path (on `mmcbr` inside `kldload`, on `sdiob` in the start thread), before the poll thread exists (`card_intr`) or before any command uses the result (`f2_block`, `bus_hs`). A sysctl write to `bus_hs` during bring-up is an aligned `int` store that the bring-up reads once, without a lock, as today. The result lives in `cywfmHs.on`, which no handler writes. No sleep is added, and `cywfmLifeSx` is not involved because no handler is added.

### 6.5 Stop and a half-failed start

No change to `cywfmStop()`. Every mirror keys on what happened, not on the tunable: `cywfmCardIntrStop()` on `cywfmCardIntrActive` (`driver/cywfm_cardintr.c:127`), `cywfmBusRestore()` clears `f2BlockMax` whatever it was (`driver/cywfm_io.c:187`), `cywfmHsDown()` on `cywfmHs.on` (`driver/cywfm_hsbus.c:221`) [read]. A start that fails before a switch was reached leaves its outcome at zero, so the mirror does nothing, as with the tunable at 0.

### 6.6 Interface

| Name | Flags | Default | Description string |
| --- | --- | --- | --- |
| `hw.cywfm.card_intr` | `CTLFLAG_RDTUN` | -1 | `-1: board profile, 0: off, 1: the SDIO card interrupt wakes the poll thread, poll_ms is the fallback (read when polling starts)` |
| `hw.cywfm.f2_block` | `CTLFLAG_RDTUN` | -1 | `-1: board profile, 0: off, 1: CMD53 in block mode on function 2 (loader tunable, mmcbr)` |
| `hw.cywfm.bus_hs` | `CTLFLAG_RWTUN` | -1 | `-1: board profile, 0: default speed, at most 25 MHz; 1: high speed, up to 50 MHz, after stage chipid (next load)` |

No new sysctl and no new log line. A user sees where a setting came from in what exists: the tunable reads -1 when nothing was set, the load line `board ..., handled as ...` names the profile, and the outcome is in `card_intr_active`, `f2_block_max`, `bus_hs_set` and `bus_hs_why`. Each switch also prints one line when it takes effect (`driver/cywfm_cardintr.c:119`, `driver/cywfm_ioblock.c:86`, `driver/cywfm_hsbus.c:156`) [read]. `docs/sysctl.md` (rows 89-92, notes 219-225) and `man/cywfm.4` get the value -1, a table of defaults per board and the sentence on an explicit -1. The project's rule for new switches applies per board: a field goes true only after the gate of 6.8 passes on that board.

### 6.7 Host test

`tests/test_board.c`, written before the code. `cywfmBoardTune()`: 0 with `boardOn` true and false gives off; -1 gives `boardOn`; 1, 2, -2, `INT_MAX` and `INT_MIN` give on with `boardOn` false. Profiles: the Pi 4 entry, found by name, has `cardIntrOn` and neither `f2BlockOn` nor `busHsOn`; the Zero 2 W, the Pi 5 family and the fallback have none. `cywfmBoardFind()` with NULL, `""`, `"raspberrypi,3-model-b"`, `"raspberrypi,400"` and the near names of lines 94-95 returns the fallback, which is not the Pi 4 entry, has no tuning field set and has the same `freeCardPins`, `pullUpStart`, `sharedIrq`, `wlOnSocPin`, `sdiobOnly`, `numFw`, `hostDriver`, `fwPins` and `gioBase` as the Pi 4 entry. Lines 90-95 change from `== pi4` to `== other`. Coverage of `driver/cywfm_board.c`: 100% of lines and branches.

### 6.8 Error paths and the board gate

Missing firmware, a silent chip and an unload during bring-up take the paths they take today. A profile default only changes whether a switch is tried, and every switch already handles its own refusal: `card_intr` falls back to polling (`driver/cywfm_cardintr.c:112-117`), `f2_block` stays in byte mode (`driver/cywfm_ioblock.c:75-83`), `bus_hs` returns to default speed and counts it (`driver/cywfm_hsbus.c:160-166`) [read].

Gate per board, on the module of this design: 20 loads with no tunable set (`kenv -u` on all three) against 20 loads with all three at 0, country GB, TCP both ways and pings in every load. Recorded per load: `bus_hs_fallbacks`, `flow_stops`, `card_intrs`, `card_intr_wakes`, `f2_block_cmds`, `rx_errors`, `ctl_timeouts`, `tx_drop.bus`, and any `sdhci_bcm1` or `mmcsd0` kernel line. The 20 loads count what the profile ships for that board; for the Pi 4 that is `card_intr` alone. A default stays on only if every load reaches `net80211` and unloads, the error counters stay 0, and TCP in at least one direction (for `card_intr`, the ping time) beats the control's median while the other direction stays at or above the control's lowest run. If it fails, the field goes false. A later default of `f2_block` or `bus_hs` (or of `card_intr` on the Zero 2 W) goes in only after the same gate on that board; for the Pi 4 that includes `tools/irqfix-test.sh` with the SD card writer, `f2_block=1` alone and with `bus_hs=1`, and `flow_stops` per TCP run with `bus_hs` 1 against 0. The Pi 5 runs 20 loads with nothing set; its log lines and stage list must equal those of the control.

## 7. Step plan

driver-dev (own worktree; builds on the Pi 4 for both `CYWFM_BUS` values):

1. `tests/test_board.c`: the cases of 6.7; `make test` fails to build. Host only.
2. `driver/cywfm_board.h`, `driver/cywfm_board.c`: `CYWFM_TUNE_BOARD`, the three fields, the Pi 4 entry, the fallback entry, `cywfmBoardTune()`, the header comment (lines 14-16 and the board list). `make test` green, `make coverage` 100% on `cywfm_board.c`. Host only.
3. `driver/cywfm_var.h`, `driver/cywfm_mmcbr.c`, `driver/cywfm_sdiob.c`: `boardTune` in the bus operations, true and false; the comment above `cywfmSdiobOps` (`driver/cywfm_sdiob.c:329-336`) names it.
4. The three call sites of 6.3, compiled defaults -1, the description strings of 6.6, and the header comments `driver/cywfm_cardintr.c:11-16`, `driver/cywfm_ioblock.c:11` and `:29` (block mode ran on the Pi 4, the Zero 2 W and the Pi 5, [glom.md](glom.md) section 4), `driver/cywfm_hsbus.c:24`.
5. `CYWFM_VERSION` raised. Build on the Pi 4 with `CYWFM_BUS=mmcbr` and with `CYWFM_BUS=sdiob`, no warnings. Needs the Pi 4 for building only, no load.
6. `docs/development.md` (no new lock; `test_board` covers the resolution), `docs/kernel-stacks.md:19` (`bus_hs` ran on the Pi 5 at 50 MHz, [bus-high-speed.md](bus-high-speed.md) line 142) and `:22` (`card_intr` default from the board profile). docs-writer: `docs/sysctl.md` and `man/cywfm.4` as in 6.6.

test-author (in parallel):

7. `tools/reload-test.sh`: `CYWFM_CARD_INTR`, `CYWFM_F2_BLOCK` and `CYWFM_BUS_HS` set the tunable when given and run `kenv -u` when not, so a leftover kenv or `loader.conf` value cannot hide the default. `CYWFM_TCP=<host>` runs `iperf3` both ways in `netCycle()`, and the script refuses to start when `iperf3` is missing. One line per cycle with the three tunables, `card_intr_active`, `f2_block_max`, `bus_hs_set`, `bus_hs_why`, `bus_clock_set` and the counters of 6.8.
8. `tests/test_reload_test.sh` with stubbed `kenv`, `sysctl`, `kldload` and `iperf3` (pattern: `tests/hostap_stubs.sh`, `tests/test_hostap_test.sh`): an unset variable gives `kenv -u`, 0 gives `kenv ...=0`, a missing `iperf3` stops the run before the first load, and the counter line holds every name of 6.8. Host only.
9. `tools/irqfix-test.sh:486`: `CARD_INTR F2_BLOCK BUS_HS` join the loop that sets or unsets a tunable. Checked with `sh -n` and by the kenv values in the log of the first board run.
10. `docs/test-matrix.md`: a row "Board defaults (`card_intr`, `f2_block`, `bus_hs` from the profile)" with `·` in every cell until a run fills it.

Board runs (testers, after build-engineer; loading on the Pi 4 needs the owner's consent in the session):

11. Pi 4: the gate of 6.8 with `tools/reload-test.sh` for `card_intr`, the shipped default.
12. Zero 2 W and Pi 4: `f2_block`, `bus_hs` (Pi 4) and `card_intr` (Zero 2 W) each by the gate, on the current module, before a field goes true; for the Pi 4 `tools/irqfix-test.sh` with the writer as in 6.8.
13. Pi 5: 20 loads with nothing set, compared with the control.
14. driver-dev: the field of a board that failed goes false (one line in `driver/cywfm_board.c`, one in `tests/test_board.c`), `make test`, rebuild. tech-writer records the runs.

## 8. Open questions

1. With `irq_fix=0` on the Pi 4, the `card_intr` default prints the two refusal lines of `driver/cywfm_cardhost.c:96-99`. This design keeps them because they explain the state; silencing them for a profile default would need a quiet flag through the `cardIntr` bus operation. Owner's choice.
2. The gain rule of 6.8 (median against median, the other direction not below the control's lowest run) is a proposal; the owner may prefer a fixed margin.
