# Board defaults for the performance tunables

Facts for turning `hw.cywfm.card_intr`, `hw.cywfm.f2_block` and `hw.cywfm.bus_hs` on by default per board, through the board profile. The design comes after section 5.

Marks: [measured] is a board run recorded in the linked document and line; [read] is source, file and line; [compiled] is built and never run. Every board run of these three switches listed in the run key of [test-matrix.md](test-matrix.md) (lines 181-217, rows 99-102) is on a module older than 0.22. The numbers below are facts about the hardware and the firmware. The 20 loads per board that a default needs have still to be made on the current module.

## 1. Declaration and use today

| Tunable | Declared | Flag | Test of the value | Read in bring-up | Undone in stop |
| --- | --- | --- | --- | --- | --- |
| `card_intr` | `driver/cywfm_cardintr.c:49,57`, default 0 | `CTLFLAG_RDTUN` | `driver/cywfm_intr.c:15`: 0 is off, any other value on | at poll start, `driver/cywfm_poll.c:271`, `cywfmCardIntrStart()` `driver/cywfm_cardintr.c:92-120` | `cywfmCardIntrStop()` `driver/cywfm_cardintr.c:124-134`, called at `driver/cywfm_poll.c:277` (no thread) and `:305` (thread gone) |
| `f2_block` | `driver/cywfm_ioblock.c:50,53`, default 0 | `CTLFLAG_RDTUN` | `driver/cywfm_ioblock.c:72`: 0 is off, any other value on | end of stage `bus`, `driver/cywfm_io.c:164`, `cywfmMmcbrBlockSetUp()` `driver/cywfm_ioblock.c:66-88` | `sc->f2BlockMax = 0` in `cywfmBusRestore()`, `driver/cywfm_io.c:187` |
| `bus_hs` | `driver/cywfm_hsbus.c:42,52`, default 0 | `CTLFLAG_RWTUN` | `driver/cywfm_hsbus.c:184`: 0 is off, any other value on | after stage `chipid`, `driver/cywfm.c:248`, `cywfmHsUp()` `driver/cywfm_hsbus.c:175-214` | `cywfmHsDown()` `driver/cywfm_hsbus.c:218-223`, from `driver/cywfm_io.c:180` (`mmcbr`) and `driver/cywfm_sdiob.c:296` (`sdiob`) |

All [read]:

- Each switch tests only zero against non-zero, so today -1 and 2 in `loader.conf` both mean on. Under the tri-state, -1 changes meaning: on the Pi 5, where the profile would keep the switch off, a -1 that means on today would then mean off.
- `bus_hs` is the only one writable at run time (`CTLFLAG_RWTUN`). The value counts only at the next bring-up (`driver/cywfm_hsbus.c:184`).
- The profile is known before any of the three reads: `cywfmBoardDetect()` runs first in `cywfmBringUp()` (`driver/cywfm.c:233`) and sets `sc->boardInfo` (`driver/cywfm_firmware.c:119`). On an ACPI board the loader tunable `hw.cywfm.board` or the SMBIOS name picks the profile (`driver/cywfm_firmware.c:96-101`).
- `struct cywfmBoard` (`driver/cywfm_board.h:71-95`) holds pins, the power line, power-up order, `sharedIrq`, `sdiobOnly`, firmware overrides, the ACPI host and the GIO pin. It has no tuning field yet.
- The Pi 4 profile is the last entry and has no `compatible`. Every board not listed gets it (`driver/cywfm_board.c:32,66-71,82-86`), and [boards.md](boards.md) line 30 names the Pi 3 Model B as one. A default in that entry reaches all of them.
- With `bus_hs` non-zero, stage `speed` is added after `chipid` even when the decision is not to switch (`driver/cywfm_hsbus.c:199-205`). A default of 1 on a board adds that stage to its `hw.cywfm.stage` sequence.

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

- `irq_fix` (default 1, [sysctl.md](sysctl.md) line 56). `card_intr` works only with the filter active (`driver/cywfm_cardhost.c:96-100`) [read]. With `irq_fix` 0 the Pi 4 stops at stage `func2` ([boards.md](boards.md) line 43), and the Zero 2 W polls and logs `needs the status filter`. A default of 1 must accept that refusal, as the code already does (`driver/cywfm_cardintr.c:112-117`) [read]. `bus_hs` ran with the filter active in every Pi 4 load [measured, [bus-high-speed.md](bus-high-speed.md) line 135]. `f2_block` through the filter under the writer has not run.
- `card_guard` (default 0) runs whenever the filter is not installed ([sysctl.md](sysctl.md) line 143); in that state `card_intr` is refused, so the two never act together.
- `bus_sleep` (stays off). A card interrupt counts as work and wakes a sleeping chip at once (`cywfmCardIntrDue()`, `driver/cywfm_cardintr.c:186-192`) [read; measured on the Pi 4]. The Zero 2 W chip has no save/restore engine ([boards.md](boards.md) line 118). `bus_sleep` with `bus_hs` or `f2_block` has not run (step 6 of [glom.md](glom.md) line 204).
- `glom_rx` (stays off). With it on, `f2_block` reads a whole aggregate in one block-mode command of up to 64 blocks ([glom.md](glom.md) line 217); the pair has not run on the Pi 4 or the Pi 5 (line 256). Towards the board `glom_rx` gave no gain on any board (line 247).
- The proposed sets as a whole. `f2_block` with `bus_hs` ran on the Zero 2 W only (no gain). No document records `card_intr` together with `f2_block` or `bus_hs` on any board, so neither the Pi 4 set (all three) nor the Zero 2 W set (`card_intr` and `f2_block`) has run as a combination.

Two texts disagree with the facts above: the header comment of `driver/cywfm_ioblock.c:29` says block mode never ran on a board, and [kernel-stacks.md](kernel-stacks.md) line 19 says `bus_hs` did not run on the Pi 5. Both are for the authors of those files to fix.

## 5. Open questions for the owner or a board run

1. Does the rule of 20 loads count the combination per board (Pi 4 with all three on, Zero 2 W with two) on the current module, or each switch alone? No combined run exists.
2. Pi 4: `f2_block` under `tools/irqfix-test.sh` with the writer, alone and with `bus_hs`. Without that run `f2_block` cannot go into the Pi 4 default.
3. Pi 4: flow control stops per TCP run with `bus_hs` 1 against 0. The Zero 2 W showed a rise of 3 to 5 times.
4. Should boards that fall back on the Pi 4 profile (every board not listed, the Pi 3 among them) inherit its defaults, or does the Pi 4 need its own entry by `compatible`? Owner's decision.
5. Should values other than -1, 0 and 1 keep meaning on, and should a -1 written at run time to `bus_hs` be accepted?
