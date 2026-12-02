# Board defaults for the performance tunables

How `hw.cywfm.card_intr`, `hw.cywfm.f2_block` and `hw.cywfm.bus_hs` get their default per board, through the board profile in `driver/cywfm_board.c`. Only `card_intr` on the Raspberry Pi 4 Model B is on by default. `f2_block` and `bus_hs` on every board, and `card_intr` on the Zero 2 W and the Pi 5, stay off until 20 loads of the module show that they help; each is one line in `cywfmBoards[]` once they do.

Marks: [measured] is a board run recorded in the linked document; [read] is source, file and line in this tree; [compiled] is built and never run. The Pi 4 and Zero 2 W runs are on FreeBSD 15.1. The Pi 5 rows of module 0.22 were measured on 15.0 and have not been repeated on 15.1; they stay as facts about the hardware and the firmware. Rows marked 0.22 in section 3 are measurements of module 0.22 (the Pi 4 check of the `card_intr` default, the Zero 2 W tables, the Pi 5 load counts); the other numbers come from earlier modules and are facts about the hardware and the firmware. No default changes with these measurements.

## 1. How a value is read

| Tunable | Declared | Flag | Test of the value | Read in bring-up | Undone in stop |
| --- | --- | --- | --- | --- | --- |
| `card_intr` | `driver/cywfm_cardintr.c:51,59`, default -1 | `CTLFLAG_RDTUN` | `cywfmBoardTune()` at `driver/cywfm_cardintr.c:100`, then `driver/cywfm_intr.c:15` | at poll start, `driver/cywfm_poll.c:277`, `cywfmCardIntrStart()` `driver/cywfm_cardintr.c:94-122` | `cywfmCardIntrStop()` `driver/cywfm_cardintr.c:127-137`, called at `driver/cywfm_poll.c:283` (no thread) and `:311` (thread gone) |
| `f2_block` | `driver/cywfm_ioblock.c:53,56`, default -1 | `CTLFLAG_RDTUN` | `cywfmBoardTune()` at `driver/cywfm_ioblock.c:76` | end of stage `bus`, `driver/cywfm_io.c:164`, `cywfmMmcbrBlockSetUp()` `driver/cywfm_ioblock.c:70-93` | `sc->f2BlockMax = 0` in `cywfmBusRestore()`, `driver/cywfm_io.c:187` |
| `bus_hs` | `driver/cywfm_hsbus.c:44,54`, default -1 | `CTLFLAG_RWTUN` | `cywfmBoardTune()` at `driver/cywfm_hsbus.c:186` | after stage `chipid`, `driver/cywfm.c:248`, `cywfmHsUp()` `driver/cywfm_hsbus.c:177-217` | `cywfmHsDown()` `driver/cywfm_hsbus.c:221-226`, from `driver/cywfm_io.c:180` (`mmcbr`) and `driver/cywfm_sdiob.c:297` (`sdiob`) |

All [read]:

- A value of 0 is off, -1 is what the board profile says, any other value is on (`cywfmBoardTune()`, `driver/cywfm_board.c:104-112`). An explicit -1 in `loader.conf` meant on before; it means "by the profile".
- `bus_hs` is the only one writable at run time (`CTLFLAG_RWTUN`). A value counts only at the next bring-up. Writing -1 goes back to the profile.
- The profile is known before any of the three reads: `cywfmBoardDetect()` runs first in `cywfmBringUp()` (`driver/cywfm.c:233`) and sets `sc->boardInfo` (`driver/cywfm_firmware.c:119`). On an ACPI board the loader tunable `hw.cywfm.board` or the SMBIOS name picks the profile (`driver/cywfm_firmware.c:80-93`).
- `struct cywfmBoard` (`driver/cywfm_board.h:81-109`) holds pins, the power line, power-up order, `sharedIrq`, `sdiobOnly`, firmware overrides, the ACPI host, the GIO pin and the three tuning fields `cardIntrOn`, `f2BlockOn`, `busHsOn`. Only `cardIntrOn` of the Pi 4 Model B entry is true.
- The Pi 4 Model B has its own entry with `compatible` `raspberrypi,4-model-b` (`driver/cywfm_board.c:66-73`). The last entry has no `compatible`; every board not listed gets it (`driver/cywfm_board.c:32,75-84,92-97`). It has the Pi 4's pins, sets no tuning field and is named `unlisted board, Raspberry Pi 4 pins` in the load line `board ..., handled as ...` (`driver/cywfm_firmware.c:120`). A Pi 4 started through UEFI with ACPI has no device tree name and lands on that entry, so it gets no default unless `hw.cywfm.board=raspberrypi,4-model-b` is set.
- With `bus_hs` on, stage `speed` is added after `chipid` even when the decision is not to switch (`driver/cywfm_hsbus.c:177-217`). No default turns `bus_hs` on, so no stage list changes.

## 2. Each switch per bus layer

| Switch | `mmcbr` | `sdiob` |
| --- | --- | --- |
| `card_intr` | host side only on `sdhci_bcm` with the `irq_fix` filter active; otherwise a message and polling (`driver/cywfm_cardhost.c:88-100`) [read] | bus operation `cardIntr` is NULL (`driver/cywfm_sdiob.c:352`); an explicit 1 logs `bus sdiob has none, polling only` (`driver/cywfm_cardintr.c:105-109`) [read] |
| `f2_block` | `driver/cywfm_ioblock.c` is built for `mmcbr` only (`driver/Makefile:54-56`) [read] | the sysctl does not exist; `rwBlocks` is NULL (`driver/cywfm_sdiob.c:356`) and block mode is the kernel's choice, behind `hw.cywfm.sdiob_block` [read] |
| `bus_hs` | switch and check as in section 1 [measured on three boards] | needs `hw.cywfm.sdiob_bus=1`, otherwise `bus left to the kernel` (`driver/cywfm_hs.c:57-58`) [read]; host side in `driver/cywfm_sdiob_cam.c` [compiled] ([bus-high-speed.md](bus-high-speed.md), section 5) |

On `sdiob` a -1 is off for every board: `boardTune` is false in `cywfmSdiobOps` (`driver/cywfm_sdiob.c:344`) and true in `cywfmMmcbrOps` (`driver/cywfm_mmcbr.c:197`) [read]. On `sdiob` the Pi 4 refuses to poll at all (shared line, `driver/cywfm_sdiob.c:316-328`) [read], so no switch matters there.

## 3. Measured with the switch on against off, and what is open

All [measured]. Rows on module 0.22 are marked; the others come from earlier modules.

### `card_intr`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | Control answer 303 to 385 us against 9.6 to 10.5 ms at `poll_ms` 10 and 47 to 106 ms at 100; the shared line takes about 10% more interrupts (315 against 285 a second); 10 reload cycles under the SD card writer, `rx_errors` and `ctl_timeouts` 0, no `sdhci_bcm1` or `mmcsd0` line; a sleeping chip is woken at once (100 of 100 pings, 3.4 ms) ([card-interrupt.md](card-interrupt.md), "What the boards show") | Throughput with and without in alternation not run; the long fallback interval not run here; CPU of the poll thread not resolved by `top` |
| Pi 4, 0.22 | 20 reload cycles with the network on the default: 20 of 20 with an address, `rx_errors` 0, `ctl_timeouts` 0, ping 995 of 1000; with `card_intr=0` 20 of 20 to `net80211`, an address in 19 of 20, ping 950 of 950. `tools/irqfix-test.sh` with the SD card writer, 20 cycles: 20 of 20, the writer never stalled, `rx_errors` 0, no `mmcsd0` or `sdhci_bcm1` line in the session. The default holds the check: every load reached `net80211` and unloaded and the error counters stayed 0 ([boards.md](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85)) | A throughput or ping-time comparison between the two settings was not recorded. First join at the first attempt: 11 of 20 on the default, 10 of 20 with `card_intr=0`, so the card interrupt does not change that fault |
| Zero 2 W | Control answer 197 us against 9927 us; TCP from the board 35.8 to 37.8 Mbit/s against 26.7 to 28.5, every run above every run without; towards the board no difference; at `poll_ms` 1000 scan, join, lease and 49 of 50 pings work; pings 3.06 against 8.02 ms ([card-interrupt.md](card-interrupt.md), [boards.md](boards.md#raspberry-pi-zero-2-w)) | Separate interrupt lines ([boards.md](boards.md#raspberry-pi-zero-2-w)), so the card writer case does not apply; CPU not resolved |
| Zero 2 W, 0.22 | 20 reload cycles with the network, 20 of 20, `rx_errors` 0, `ctl_timeouts` 0; `kldload` to `net80211` 1653 ms against 1728 ms on the default; TCP from the board, median of 3 runs, 33.37 against 24.23 Mbit/s, every run above every default run; towards the board 23.61 against 21.52, ranges touching; `flow_stops` per run from the board 654 to 780 against 127 to 183 ([table in boards.md](boards.md#zero-2-w-error-recovery-and-board-defaults-0228-t85)) | The three together are measured below. The default stays off |
| Pi 5 | Not available: on `sdhci_acpi1` the module logs that the controller has no status filter and polls; counters stay 0 ([card-interrupt.md](card-interrupt.md); `driver/cywfm_cardhost.c:88-95` [read]) | Stays off; a default of 1 would only add two log lines per load |

### `f2_block`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | Transmit +32% from the board at 25 MHz; receive unchanged ([glom.md](glom.md), section 6) | Not run under `tools/irqfix-test.sh` with the SD card writer: a request above 512 bytes takes the segment continuation path of `bcm_sdhci_dma_intr()` on the shared line ([glom.md](glom.md), sections 4.7 and 5). Not run together with `bus_hs` or `glom_rx`. The largest block-mode command against the 1 s data timeout was not read |
| Zero 2 W | Transmit about +25%, receive unchanged; with `bus_hs` 1 on top it adds nothing ([glom.md](glom.md), section 6) | No shared line; data timeout as for the Pi 4 |
| Pi 5 | Ran; at 2.4 GHz the settings were not separated; 5 GHz is in the row of module 0.22 ([glom.md](glom.md), section 6) | Stays off |
| Zero 2 W, 0.22 | 20 reload cycles with the network, 20 of 20, `rx_errors` 0, `ctl_timeouts` 0; download 236.4 ms against 237.6 ms, `kldload` to `net80211` 1738 ms against 1728 ms; TCP from the board, medians 29.02 against 24.23 Mbit/s (every run above every default run), towards the board 23.13 against 21.52, ranges touching; `flow_stops` per run from the board 319 to 336 against 127 to 183 | The three together are measured below. The default stays off |
| Pi 5, 0.22 | 20 reload cycles with the network, 20 of 20: block mode used, `f2_block_max` 64, 25 MHz; `rx_errors`, `ctl_timeouts` and `flow_stops` 0. On channel 36, 3 runs per setting: towards the board a median of 50.44 against 46.88 Mbit/s for the control (+8%, one run at 39.15), from the board 46.14 against 47.95; download 216 ms, unchanged (table under `bus_hs`) | The default stays off |

### `bus_hs`

| Board | On against off | Open or risky for a default |
| --- | --- | --- |
| Pi 4 | 41.67 MHz (250/6). At 5 GHz TCP towards the board went from 34 to 39 Mbit/s up to 47 to 49, and from the board from 40 to 44 up to 53 to 57; at 2.4 GHz no change ([boards.md](boards.md#raspberry-pi-4-model-b)). No bus error in loads, reload cycles and TCP, also under the SD card writer; firmware download 15 to 30% shorter ([bus-high-speed.md](bus-high-speed.md), section 9) | Flow control stops at 41.67 MHz are not recorded in any document. Not run with `f2_block`. Host control 2 not read (U4), I/O reset and EHS (U6), and a fallback has never happened (U5) ([bus-high-speed.md](bus-high-speed.md), section 7) |
| Zero 2 W | 50 MHz; TCP from the board 31.05 against 26.85 Mbit/s (+15.6%, 6 runs per setting); flow control stops went from 26 to 79 per run up to 187 to 387 ([boards.md](boards.md#raspberry-pi-zero-2-w)) | Why the firmware stops the flow that much more often is not known |
| Pi 5 | 50 MHz (200/4), download 31% shorter; no gain separated at 2.4 GHz; 5 GHz is in the row of module 0.22 ([bus-high-speed.md](bus-high-speed.md), section 9) | Stays off |
| Zero 2 W, 0.22 | 20 reload cycles with the network, 20 of 20, `rx_errors` 0, `ctl_timeouts` 0; download 197.4 ms against 237.6 ms (about 17% shorter), `kldload` to `net80211` 1665 ms against 1728 ms; TCP from the board, medians 27.57 against 24.23 Mbit/s (every run above every default run), towards the board 23.10 against 21.52, ranges touching; `flow_stops` per run from the board 308 to 370 against 127 to 183, towards the board 34 to 39 against 0 to 53 | The three together are measured below. The default stays off |
| Pi 5, 0.22 | 20 reload cycles with the network, 20 of 20: 50 MHz, `bus_hs_fallbacks` 0; `rx_errors`, `ctl_timeouts` and `flow_stops` 0. Control with nothing set: 20 of 20, 0 errors. On channel 36 towards the board a median of 72.21 against 46.88 Mbit/s (3 runs each) and 71.55 against 47.44 (6 runs each); from the board 46.46 against 47.95 and 37.16 against 37.95; download 147 to 150 ms against 216 to 217 (table below) | From the board `flow_stops` and `tx_waits` about double with no gain. 11 loads with `bus_hs=1` on this module, not 20. The default stays off |

The TCP numbers of the Zero 2 W were measured with `nc` and `dd` on the board and a byte-counting client on the host, not `iperf3`: 15 s per direction, 3 runs per cell, taken in turns between the settings, signal -65 to -70 dBm. Medians, in Mbit/s:

| Setting | From the board | To the board |
| --- | --- | --- |
| defaults | 24.23 | 21.52 |
| `card_intr=1` | 33.37 | 23.61 |
| `f2_block=1` | 29.02 | 23.13 |
| `bus_hs=1` | 27.57 | 23.10 |

The Pi 5 on module 0.22, same method, `wpa_supplicant` held to channel 36, each run in its own load, 3 runs per cell. Medians, in Mbit/s:

| Setting | From the board | To the board | Firmware download, ms | `flow_stops` per run, from / to |
| --- | --- | --- | --- | --- |
| nothing set | 47.95 | 46.88 | 216 | 130 to 187 / 0 |
| `f2_block=1` | 46.14 | 50.44 | 216 | 186 to 276 / 0 to 1 |
| `bus_hs=1` | 46.46 | 72.21 | 147 to 150 | 636 to 798 / 0 to 585 |
| `f2_block=1` and `bus_hs=1` | 45.26 | 81.98 | 147 to 149 | 824 to 924 / 0 to 6 |

`rx_errors`, `ctl_timeouts` and `tx_drop.bus` were 0 in every run. One slow load (about 18 to 19 Mbit/s from the board, 585 flow control stops while receiving) appeared once with `bus_hs=1` and once with nothing set. With the join unrestricted the board went to channel 11 in 9 of 12 loads, where every setting gave 30 to 36 Mbit/s from the board and 15 to 26 to it ([boards.md](boards.md#pi-5-control-run-tcp-at-5-ghz-monitor-and-devctl-02211-t88)).

### The three together on the Zero 2 W

`card_intr=1`, `f2_block=1` and `bus_hs=1` set together on the Zero 2 W (measured, `0.22.9-t86`): 20 of 20 loads, `rx_errors`, `ctl_timeouts` and `bus_hs_fallbacks` 0, firmware download 195 to 202 ms, first join at the first attempt in 18 of 20 loads. TCP, 15 s, 4 runs per setting in turns, with `nc` and `dd` (not `iperf3`): from the board a median of 35.1 Mbit/s (34.3 to 35.5) against 23.5 for the defaults (16.7 to 24.0); to the board 20.8 against 19.8, ranges overlapping. `flow_stops` per run from the board about 4150 against 180, `tx_waits` about 16500 against 6700. 10 of 10 unloads under TCP clean. The defaults of this board do not change. Run record: [boards.md](boards.md#zero-2-w-board-defaults-together-0229-t86).

The settings were measured one at a time, and on the Zero 2 W also all three together ([below](#the-three-together-on-the-zero-2-w)); other combinations were not measured.

Load counts on module 0.22: 20 reload cycles per setting on the Pi 4 (default and `card_intr=0`, plus 20 with the SD card writer), the Zero 2 W (defaults, `card_intr=1`, `f2_block=1`, `bus_hs=1`) and the Pi 5 (`f2_block=1`, `bus_hs=1`). On the Pi 4 under the writer, earlier modules recorded 10 cycles with `card_intr` 1.

## 4. Interactions

- `irq_fix` (default 1, [sysctl.md](sysctl.md)). `card_intr` works only with the filter active (`driver/cywfm_cardhost.c:96-100`) [read]. With `irq_fix` 0 the Pi 4 does not get as far: `cywfmPollStart()` asks the bus layer first, and the `mmcbr` layer refuses polling on a shared interrupt line without the filter (`driver/cywfm_poll.c:260`, `driver/cywfm_mmcbr.c:77-85`) [read]. The module stops at stage `func2` before the card interrupt is considered, so the profile default adds no log line there. `bus_hs` ran with the filter active in every Pi 4 load ([bus-high-speed.md](bus-high-speed.md), section 9). `f2_block` through the filter under the writer has not run, which is one reason it is not in the Pi 4 profile.
- `card_guard` (default 0) runs whenever the filter is not installed ([sysctl.md](sysctl.md)); in that state `card_intr` is refused, so the two never act together.
- `bus_sleep` (stays off). A card interrupt counts as work and wakes a sleeping chip at once (`cywfmCardIntrDue()`, `driver/cywfm_cardintr.c:190-195`) [read; measured on the Pi 4]. The Zero 2 W chip has no save/restore engine ([boards.md](boards.md#raspberry-pi-zero-2-w)). `bus_sleep` with `bus_hs` or `f2_block` has not run.
- `glom_rx` (stays off). With it on, `f2_block` reads a whole aggregate in one block-mode command of up to 64 blocks ([glom.md](glom.md), section 4.7); the pair has not run on the Pi 4 or the Pi 5. Towards the board `glom_rx` gave no gain on the Pi 4 and the Zero 2 W and about 4% on the Pi 5 at 5 GHz ([glom.md](glom.md), section 6).
- Combinations. `card_intr`, `f2_block` and `bus_hs` together ran on the Zero 2 W only ([below](#the-three-together-on-the-zero-2-w)); `f2_block` with `bus_hs` alone ran there too (no gain). No document records them together on the Pi 4 or the Pi 5.

## 5. How the mechanism works

### 5.1 Meaning of a value

| Value of `card_intr`, `f2_block`, `bus_hs` | Effect at the next read |
| --- | --- |
| -1 (compiled default, `CYWFM_TUNE_BOARD`) | the board profile's field, and only on a bus layer that takes profile defaults (`boardTune`); otherwise off |
| 0 | off |
| any other value | on |

Backward compatibility: an explicit -1 in `loader.conf` meant on before; it means "as the profile says", which is on for `card_intr` on the Pi 4 Model B and off everywhere else.

### 5.2 Profiles

Three fields of `struct cywfmBoard`, one per switch, so that turning one off for one board after a bad run is a one-line change (`driver/cywfm_board.h:105-108`):

```c
	bool		cardIntrOn;	/* hw.cywfm.card_intr -1 means on */
	bool		f2BlockOn;	/* hw.cywfm.f2_block -1 means on */
	bool		busHsOn;	/* hw.cywfm.bus_hs -1 means on */
```

- Pi 4 Model B: `cardIntrOn` true; `f2BlockOn` and `busHsOn` false.
- Zero 2 W, Pi 5 Model B, Compute Module 5, Pi 500: no tuning field set.
- Unlisted boards (the last entry): the Pi 4's hardware fields, no tuning field.

There is no flag and no `#ifdef`. The Pi 4 entry and the last entry differ only in `compatible`, name and tuning fields; `tests/test_board.c` checks that their hardware fields are equal.

### 5.3 Resolution

`cywfmBoardTune(int tunable, bool boardOn)` in `driver/cywfm_board.c` returns `boardOn` for -1, false for 0 and true for anything else. Each caller passes `sc->bus->boardTune && sc->boardInfo-><field>` as `boardOn` [read]:

| Switch | Call site | Bring-up stage |
| --- | --- | --- |
| `card_intr` | `cywfmCardIntrStart()`, `driver/cywfm_cardintr.c:100` | poll start, before the thread exists |
| `f2_block` | `cywfmMmcbrBlockSetUp()`, `driver/cywfm_ioblock.c:76` | end of stage `bus` |
| `bus_hs` | `cywfmHsUp()`, `driver/cywfm_hsbus.c:186` | between `chipid` and `cores` |

Every board resolves a -1 of `f2_block` and `bus_hs` to off, so the stage list (no stage `speed`) and the log lines of those two are those of an explicit 0. The Zero 2 W and the Pi 5 resolve `card_intr` to off too. A board without a profile (and a Pi 4 started through ACPI without `hw.cywfm.board`) logs `handled as unlisted board, Raspberry Pi 4 pins` and gets no tuning default: the card interrupt, block mode and high speed stay off, as with an explicit 0.

### 5.4 Locks, stop and errors

No new lock and no new place in the order at the top of `driver/cywfm_poll.c`. The profile table is `const`, and `sc->boardInfo` is written once in `cywfmBoardDetect()` before any reader (`driver/cywfm.c:233`) [read]. Each tunable is read once in the bring-up path (on `mmcbr` inside `kldload`, on `sdiob` in the start thread), before the poll thread exists (`card_intr`) or before any command uses the result (`f2_block`, `bus_hs`). No sleep is added.

No change to `cywfmStop()`. Every mirror keys on what happened, not on the tunable: `cywfmCardIntrStop()` on `cywfmCardIntrActive` (`driver/cywfm_cardintr.c:130`), `cywfmBusRestore()` clears `f2BlockMax` whatever it was (`driver/cywfm_io.c:187`), `cywfmHsDown()` on `cywfmHs.on` (`driver/cywfm_hsbus.c:224`) [read]. A start that fails before a switch was reached leaves its outcome at zero, so the mirror does nothing.

A profile default only changes whether a switch is tried; every switch handles its own refusal: `card_intr` falls back to polling (`driver/cywfm_cardintr.c:115-120`), `f2_block` stays in byte mode (`driver/cywfm_ioblock.c:78-91`), `bus_hs` returns to default speed and counts it [read].

### 5.5 Interface and test

| Name | Flags | Default | Description string |
| --- | --- | --- | --- |
| `hw.cywfm.card_intr` | `CTLFLAG_RDTUN` | -1 | `-1: board profile, 0: off, 1: the SDIO card interrupt wakes the poll thread, poll_ms is the fallback (read when polling starts)` |
| `hw.cywfm.f2_block` | `CTLFLAG_RDTUN` | -1 | `-1: board profile, 0: off, 1: CMD53 in block mode on function 2 (loader tunable, mmcbr)` |
| `hw.cywfm.bus_hs` | `CTLFLAG_RWTUN` | -1 | `-1: board profile, 0: default speed, at most 25 MHz; 1: high speed, up to 50 MHz, after stage chipid (next load)` |

There is no new sysctl and no new log line. A user sees where a setting came from in what exists: the tunable reads -1 when nothing was set, the load line `board ..., handled as ...` names the profile, and the outcome is in `card_intr_active`, `f2_block_max`, `bus_hs_set` and `bus_hs_why`. [sysctl.md](sysctl.md) lists the values.

`tests/test_board.c` is host-tested; `driver/cywfm_board.c` is at 100% of lines and branches. It checks `cywfmBoardTune()` for 0, -1 and other values, that the Pi 4 entry has `cardIntrOn` alone, that the other profiles and the fallback have none, and that every name that is not the Pi 4's returns the fallback. The code is compiled on the Pi 4 for `mmcbr` and `sdiob` on FreeBSD 15.1-RELEASE-p7, 0 warnings and 0 errors, and loaded on all three boards (`mmcbr` only; `sdiob` compiled only). With no tunables each board resolved as the profile says: the Pi 4 `card_intr_active` 1, `bus_hs_set` 0, `f2_block_max` 0 and no `speed` stage (measured); the Zero 2 W and the Pi 5 `card_intr_active` 0, and on the Zero 2 W also `bus_hs_set` 0, `f2_block_max` 0 and no `speed` stage (measured).

## 6. What remains to be measured

Gate per board: 20 loads with no tunable set (`kenv -u` on all three) against 20 loads with all three at 0, country GB, TCP both ways and pings in every load. `tools/reload-test.sh` runs it (`CYWFM_GATE=1`, [development.md](development.md)). Recorded per load: `bus_hs_fallbacks`, `flow_stops`, `card_intrs`, `card_intr_wakes`, `f2_block_cmds`, `rx_errors`, `ctl_timeouts`, `tx_drop.bus`, and any `sdhci_bcm1` or `mmcsd0` kernel line. A default stays on only if every load reaches `net80211` and unloads, the error counters stay 0, and TCP in at least one direction (for `card_intr`, the ping time) beats the control's median while the other direction stays at or above the control's lowest run. If it fails, the field goes false. A load with every value left at -1 is the default; the gate also covers a load with an explicit 0 to check that it still switches the card interrupt off.

Open:

1. Pi 4: the 20 loads with `card_intr` as the shipped default against 20 with `card_intr=0` ran, with the other two off (section 3); not recorded: TCP and ping time per load.
2. Pi 4: `f2_block` under `tools/irqfix-test.sh` with the SD card writer, alone and with `bus_hs`. Without that run `f2_block` cannot go into the Pi 4 default.
3. Pi 4: flow control stops per TCP run with `bus_hs` 1 against 0. The Zero 2 W showed a rise of 3 to 5 times on an older module.
4. Zero 2 W: the four settings ran with 20 loads each and TCP in turns, and the three together with 20 loads (section 3); no field was set true.
5. Pi 5: the 20 loads with nothing set ran, and TCP on channel 36 for the four settings (section 3). Missing for a decision: 20 loads with `bus_hs=1` on module 0.22 (11 ran) and with both switches (6 ran), and any gain at 2.4 GHz, where nothing separates. Against the gate above `bus_hs` passes or fails by the control it is held to: from the board its median of 46.46 Mbit/s is above the control's lowest run when the series are pooled (17.7) and below it in the last series alone (46.99).
6. The gain rule above (median against median, the other direction not below the control's lowest run) is a proposal; a fixed margin is the alternative.
