# Draft: FreeBSD kernel gap, no SDIO card interrupt for function drivers on `sdiob` (MMCCAM)

Status: **draft, not submitted.** Material for a report to the FreeBSD project; the owner decides whether, when and where it goes (a Bugzilla PR under Base System, component `kern`, as a feature request, or a mail to freebsd-arm@ or freebsd-hackers@). Written on 2026-11-29 from sources only; nothing in it ran on a board. A patch sketch for discussion goes with it, not compiled and not run (section 6).

Disclosure: the analysis and this text were prepared with an AI assistant. FreeBSD's policy on LLM-generated text and code is still changing. Read the current contribution guidelines before sending, say in the report that the text was drafted with an AI assistant and checked by you, and delete anything you cannot confirm yourself.

## Sources

| Tree | Commit | `newvers.sh` |
| --- | --- | --- |
| `releng/15.1` | `bb03631fe3b7` (2026-11-16) | `15.1`, `RELEASE-p7` |
| `releng/15.0` | `2b7df8c16dc7` (2026-09-28) | `15.0`, `RELEASE-p14` |
| `main` | `97dfe367f218` (2026-11-29) | `16.0`, `CURRENT` |

All three read from the FreeBSD git mirror on 2026-11-29 (the boards that hold the 15.1 and 15.0 trees were not used for this). Line numbers below are for `releng/15.1`; the last column of each table says whether the statement holds on 15.0 and on `main`, with the `main` line where it moved. Paths are relative to `sys/`.

Files compared: `dev/sdio/sdio_if.m`, `sdiob.c`, `sdiob.h`, `sdio_subr.c`, `sdio_subr.h`; `dev/sdhci/sdhci.c`, `sdhci.h`, `sdhci_if.m`, `sdhci_acpi.c`; `dev/mmc/mmcbr_if.m`, `bridge.h`; `cam/mmc/mmc_sim_if.m`, `mmc_sim.c`, `mmc_xpt.c`. 15.0 and 15.1 are byte-identical in all of them except `sdiob.h` (15.1 adds a forward declaration of `struct sdio_func`, lines 76-77) and `mmc_xpt.c` (one spelling fix in a debug string, line 635). `main` differs in `sdhci.c`, `sdhci.h`, `sdiob.c`, `sdiob.h`, `sdio_subr.[ch]`, `mmc_sim.c` and `mmc_xpt.c`; none of those changes concerns the card interrupt (they add `sdio_read_2`/`sdio_write_2`, a settings task queue, clock and slot-type quirks, power-up delays, and the copying of vendor and device IDs from the common CIS).

---

```
Title: sdio(4)/sdiob: no way for an SDIO function driver to receive
       the card interrupt (MMCCAM)

Summary:
  A driver attached to a function of sdiob(4) can send CMD52 and CMD53
  through sdio_if, but it cannot register for the SDIO card interrupt,
  and sdhci(4) does not enable or deliver that interrupt in either MMC
  stack (a one-day enablement with an empty handler in 2017 was backed
  out, see "Duplicate search").  A function driver therefore has to
  poll its device.  Seen
  while writing a driver for the Wi-Fi chip (CYW43455) on the SDIO
  slot of the Raspberry Pi 5 (sdhci_acpi1, GENERIC-MMCCAM); the code
  is the same in 15.0, 15.1 and main of 2026-11-29.
```

## 1. What a function driver on `sdiob` can do

| Fact | 15.1 | 15.0 / `main` |
| --- | --- | --- |
| The interface `sdio` has four methods, `read_direct`, `write_direct`, `read_extended`, `write_extended`; the file has 78 lines and nothing else | `dev/sdio/sdio_if.m:37`, `:47`, `:57`, `:69` | same / same (file identical) |
| `sdiob` implements exactly those four (`DEVMETHOD(sdio_read_direct, ...)` to `sdio_write_extended`), next to device and bus methods | `dev/sdio/sdiob.c:617-634`, the four at `:628-631` | same / same lines |
| Each call builds a CCB on the periph's path and waits for it in `cam_periph_runccb()`, so every call sleeps | `sdiob.c:141-172` (CMD52), `:331` (CMD53) | same / same lines |
| Helpers on top: `sdio_enable_func`, `sdio_disable_func`, `sdio_set_block_size`, `sdio_read_1`/`_4`, `sdio_write_1`/`_4`, `sdio_f0_read_1`, `sdio_f0_write_1` | `dev/sdio/sdio_subr.h:92-102` | same / `:92-104`, plus `sdio_read_2`, `sdio_write_2` (commit `2727bdebb366`) |
| Each function child gets `struct sdio_func` as ivars (function number, class, vendor, device, driver data) | `sdiob.c:569`, `sdio_subr.h:65-73`, ivars `sdiob.h:66-74` | same / same, `SDIOB_IVAR_SUPPORT_MULTIBLK = BUS_IVARS_PRIVATE` (`sdiob.h:67`) |

So a function driver can set the interrupt enable bits of the card itself (CCCR `0x04`, IENM and IENx) with `sdio_f0_write_1()`. What happens to the interrupt after that is outside its reach.

## 2. What it cannot do

| Fact | 15.1 | 15.0 / `main` |
| --- | --- | --- |
| No file under `dev/sdio/` contains an interrupt method, handler type or call (searched for `intr`, `interrupt`, `irq`: only the licence text matches) | `dev/sdio/*` | same / same |
| `struct sdiob_softc` holds the card info, the CAM periph and a CCB, and no handler or interrupt state | `sdiob.c:100-119` | same / same |
| The SIM interface of `cam/mmc` has `get_tran_settings`, `set_tran_settings`, `cam_request`, `cam_poll`; no card interrupt | `cam/mmc/mmc_sim_if.m:40-58` | same / same (file identical) |
| `sdhci_init()` builds `slot->intmask` from bus power, command, data, DMA and auto-CMD12 bits, plus card insert/remove for removable slots, and writes it to both `SDHCI_INT_ENABLE` and `SDHCI_SIGNAL_ENABLE`. `SDHCI_INT_CARD_INT` (`0x100`) is not part of it (the bit was part of the mask for part of one day, 2017-07-09, with an empty handler, then removed; see "Duplicate search") | `dev/sdhci/sdhci.c:385-405`, bit at `dev/sdhci/sdhci.h:216` | same / `sdhci.c:387-407`, `sdhci.h:218` |
| `sdhci_generic_intr()` handles tuning, card presence, command, data, auto-CMD12 and bus power bits; any other bit, `SDHCI_INT_CARD_INT` included, is written back, reported as `Unexpected interrupt 0x%08x.` and followed by a register dump | `sdhci.c:2358-2435`, the rest at `:2426-2431` | same / `:2427-2504`, `:2495-2500` |
| Under MMCCAM the slot registers a CAM SIM whose softc is the `struct sdhci_slot`; the SIM's poll routine calls `sdhci_generic_intr()`. Neither path knows the card interrupt | `sdhci.c:2602-2644` (`cam_sim_alloc` at `:2609`), `sdhci_cam_poll()` `:2734-2737` | same / `:2671-2731` (`cam_sim_alloc` at `:2690`), `:2849-2852` |
| On ACPI systems the controller's slot is the first member of the private `struct sdhci_acpi_softc`; the interrupt handler is `sdhci_acpi_intr()`, which only calls `sdhci_generic_intr()` | `dev/sdhci/sdhci_acpi.c:97-98`, `:404-408`; handler installed at `:336-337` | same / same (file identical) |

A function driver that wants the interrupt today has two ways, neither of them an interface: find the controller's SIM (for example by creating paths `bus:0:0` until `xpt_path_sim_device()` returns the bridge's parent), take its softc as `struct sdhci_slot`, and then change `slot->intmask` and wrap the bridge driver's `sdhci_read_4` method in its compiled kobj class so that the status read of `sdhci_generic_intr()` passes through the driver first. That depends on the layout of `sdhci(4)`'s CAM glue and on patching another driver's method table; it is not something a driver can rely on across releases. Or it polls.

## 3. What the classic stack offers in comparison

The classic stack (`device mmc`, GENERIC) has no SDIO bus at all: `mmc(4)` drives memory cards only, and a kernel has either that stack or MMCCAM. A driver for an SDIO chip on the classic stack therefore attaches to the slot's `mmc` device and sends commands through the bridge methods itself.

| Fact | 15.1 | 15.0 / `main` |
| --- | --- | --- |
| `mmcbr_if.m` has `update_ios`, `switch_vccq`, `tune`, `retune`, `request`, `get_ro`, `acquire_host`, `release_host`; no card interrupt | `dev/mmc/mmcbr_if.m:97-161` | same / same (file identical) |
| `sdhci_if.m` has register access, platform transfer hooks, `min_freq`, `get_card_present`, `set_uhs_timing`, `set_clock`, `reset`; no card interrupt | `dev/sdhci/sdhci_if.m:89-181` | same / same (file identical) |
| `sdhci_start_slot()` (classic) gives the `mmc` child the `struct sdhci_slot` as its ivars, so whoever holds that device holds the slot, its mutex and `intmask` | `sdhci.c:705-707`; slot `sdhci.h:349-419` (`mtx` `:350`, `intmask` `:389`) | same / `sdhci.c:708-710`; `sdhci.h:351-427` |

So the classic stack has no card interrupt interface either. What it has is reachability: the slot structure is handed out as ivars, and a driver can wrap the bridge class's `sdhci_read_4` there as described above. The driver this report comes from does that on the Raspberry Pi 4 and Zero 2 W (`sdhci_bcm`): the wrapper itself, as a filter of DMA status bits, has run on the Pi 4 since 2026-11-26; taking the card interrupt through it ran on the Pi 4 and the Zero 2 W on 2026-11-29 ([card-interrupt.md](card-interrupt.md), section 6). Under MMCCAM the same is possible only through the SIM softc, which the `sdio` interface does not hand out.

For reference, as facts about other systems' interfaces only: OpenBSD's `sdmmc(4)` has `sdmmc_intr_establish()`, which `bwfm(4)` uses when no out-of-band line is described (`sys/dev/sdmmc/if_bwfm_sdio.c`), and Linux has `sdio_claim_irq()`, with the host masking `SDHCI_INT_CARD_INT` in both enable registers before it signals the SDIO layer and unmasking it after the handler ran (`drivers/mmc/host/sdhci.c`, `sdhci_enable_sdio_irq_nolock()`, `sdhci_ack_sdio_irq()`).

## 4. What polling costs, measured

The driver polls the chip's interrupt status from a kernel thread every `hw.cywfm.poll_ms` (default 10 ms). Figures measured on the classic stack (GENERIC); on the MMCCAM route the driver has not reached the firmware yet, so there are no figures for it.

| Figure | Board | Source in this repository |
| --- | --- | --- |
| One idle poll costs 42-72 µs, about 0.5% of the bus at 10 ms | Raspberry Pi 4 | [driver-plan.md](driver-plan.md), Decisions, T14 |
| A control answer arrives 14.2 ms (P1) and 14.3, 14.8, 14.7 ms (P2) after the request at `poll_ms=10`; 3017-3018 polls of 42-70 µs in 30 s | Raspberry Pi 4 | [hardware.md](hardware.md), Finding 3, runs P1 and P2 |
| Idle: 100 polls/s, 0.00% in `top`; under a flood or TCP load 400 to 470 polls/s, about 5% of one CPU (with the 1 ms interval while packets wait for transmit credit) | Raspberry Pi Zero 2 W | [boards.md](boards.md#raspberry-pi-zero-2-w), "Flood rate, throughput and boot (T35)" |

The latency is the interval itself: an answer waits for the next poll. Shortening the interval buys latency with wake-ups; with a card interrupt the interval would only be the fallback.

## 5. What would close the gap

Not a proposal for a specific design, only the pieces that are missing in the sources above:

- an interrupt registration in `sdio_if.m` (setup and teardown of a handler per function) and its implementation in `sdiob`;
- a way for `sdiob` to ask the host to enable and mask `SDHCI_INT_CARD_INT` (in the `mmc_sim` interface or the CAM transport) and a callback from `sdhci_generic_intr()` in place of the `Unexpected interrupt` path for that bit;
- the masking rule of the SDHCI specification: the card interrupt status follows DAT1 and is not cleared by writing 1, so the host masks it until the function driver has served the card.

A handler cannot itself use `sdio_if`, because those calls sleep (section 1); it would have to run in a thread or defer to one.

## 6. Patch sketch

[`patches/sdio-card-interrupt-sketch.diff`](../patches/sdio-card-interrupt-sketch.diff) is one possible shape of section 5, for discussion. It has never been compiled and never run, and no kernel was built with it. It is a unified diff against `releng/15.1` at `bb03631fe3b7` (15.1-RELEASE-p7, files read from the FreeBSD git mirror on 2026-11-30) and applies there with `patch -p1` from the top of the tree; only that was checked (`--dry-run`). Its header is written as a FreeBSD commit message and lists the open questions.

| Part | Files | What it does |
| --- | --- | --- |
| Interface | `dev/sdio/sdio_if.m`, `sdio_subr.[ch]` | New methods `setup_intr`, `ack_intr`, `teardown_intr` (per function, with wrappers `sdio_setup_intr()` and the rest). The handler runs in the host's interrupt path and may only wake a thread; the interrupt stays masked until every function whose handler ran has acked |
| `sdiob` | `dev/sdio/sdiob.c` | Sets IENx and IENM in CCCR `0x04` by CMD52, keeps one handler per function, calls them all when the host signals (it cannot read Int Pending `0x05` without sleeping), and sends the host request once the last pending function acks |
| CAM | `cam/cam_ccb.h`, `cam/cam_xpt.c` | A non-queued CCB `XPT_MMC_SDIO_INTR` (setup, ack, teardown) routed straight to the SIM, because the SIM softc is the only place `sdiob` reaches the slot from (`sdhci.c:2609`, `:2620`; `sdiob.c:920`) |
| `sdhci` | `dev/sdhci/sdhci.[ch]`, MMCCAM only | Answers the CCB, sets or clears `SDHCI_INT_CARD_INT` in `slot->intmask` and both enable registers (status enable by read-modify-write), and in `sdhci_generic_intr()` masks the bit and calls the handler under the slot lock instead of reporting `Unexpected interrupt`. The `mmc(4)` path is unchanged |

What a reviewer should doubt first:

- The new CAM function code, against a bit in `ccb_trans_settings_mmc` or an async event.
- Calling foreign handlers with the slot mutex held.
- Calling every handler without reading Int Pending.
- The interplay with `sdhci_init()` on power-off and with the save and restore of `slot->intmask` around tuning (`sdhci.c:1591-1592`, `:1632-1635`).

`main` at `5495a0a2f4e1` (2026-11-30) has no SDIO interrupt method either (`dev/sdio/*`, `cam/mmc/mmc_sim_if.m`, `dev/mmc/mmcbr_if.m` have none, `SDHCI_INT_CARD_INT` appears only in `sdhci.h:218`); the newest commits under `sys/dev/sdio` (`c91dfb47e0bc`), `sys/dev/sdhci` (`b9103a90c4ef`) and `sys/cam/mmc` (`1af3197bbe35`) are the ones named under Sources or later ones about speed modes. The sketch does not apply to `main` as is: the opcode hunk in `cam_ccb.h` fails, and `sdhci(4)` on `main` runs transfer settings from a task queue (`sdhci_cam_settran_task()`), which changes the locking argument of the sketch. A version for review would be cut against `main`.

The design of the handler path follows what the driver does today without a kernel change on `sdhci_bcm`, measured on two boards ([card-interrupt.md](card-interrupt.md), section 6). The CAM and `sdiob` parts have no such measurement behind them.

## Duplicate search, 2026-11-29

Bugzilla REST `quicksearch` with the `ALL` prefix for `sdiob`, `sdio interrupt`, `sdio_if`, `mmccam sdio`, `SDHCI_INT_CARD_INT`, `sdio card interrupt`, `mmccam interrupt`, `sdio wifi`, `brcmfmac`, `bwfm`: no hit. A summary search for `sdio`: no PR. `mmccam`: twelve PRs, among them the open metabug [257385](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=257385), which depends on 257386-257391 (`aw_mmc` unload panic, a LOR, `uma_zalloc` with a lock held, eMMC aliases, HS200/HS400, an FDT property); none is about the card interrupt. The last commits under `sys/dev/sdio` on `main` (`c91dfb47e0bc` 2026-11-04 back to `5b56413d04e6` 2024-07-25) add no interrupt code.

Extended on 2026-11-29 (task T55c), by fetching the pages named below through a text-extracting web fetch tool and a web search engine, no shell access to a FreeBSD checkout. Result: **no review, mail, commit, branch or report was found that proposes or implements an SDIO card interrupt path for function drivers on `sdiob` or in `sdhci(4)`.** One historical commit pair touches the bit (first row of the git table); it does not change any statement in sections 1 to 5 for the trees listed under Sources.

### Bugzilla, again

| Item | Result |
| --- | --- |
| Attempt | `bugs.freebsd.org` REST (`quicksearch=ALL sdio`, `ALL sdiob`) and `buglist.cgi` (csv) from this session: answered by an Anubis bot-check page, no data. **The statement above was not re-confirmed by a second run**; it rests on the earlier REST run |
| Web search restricted to `bugs.freebsd.org` for `sdio sdiob mmccam sdhci card interrupt` | Four unrelated bugs: [204521](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=204521) (rtsx, spurious interrupts after card removal), [209037](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=209037) (sdhci_ti, unexpected data interrupt panic), [251018](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=251018) (sdhci_bcm, unexpected data interrupt at boot), [211946](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=211946) (interrupt name length). None concerns the SDIO card interrupt. Not searched by function or file name (`sdio_f0_write_1`, `sdhci_generic_intr`, `sdiob.c`), since the search endpoint was blocked |

### reviews.freebsd.org (Phabricator)

Searched through `/search/?query=` for: `SDIO` (two result pages read), `card interrupt`, `CARD_INT`, `SDIO interrupt`, `SDIO IRQ`, `sdio_if`, `sdiob`, `sdio_func`, `mmc_sim`, `mmccam` (first page), `sdhci` (first page of revisions; the second page lists only commits), `brcmfmac`, `bwfm`. The search matches words in titles and text, not file paths; revisions touching `sys/dev/sdio`, `sys/dev/sdhci`, `sys/cam/mmc` were therefore found by those words only. Query pages beyond the ones named were not read (`mmccam` offset 100, `sdhci` page 2 revisions). Revisions opened and read:

| Revision | Date, state | Relation |
| --- | --- | --- |
| [D4761](https://reviews.freebsd.org/D4761) MMC stack on top of CAM framework (kibab) | created 2016-01-03, abandoned 2017-08-05 (the work was committed as r320844) | Its summary says the stack "will allow us to handle SDIO cards that generate interrupts when the stack doesn't expect it". No comment discusses interrupts, SDIO IRQ or CARD_INT |
| [D12467](https://reviews.freebsd.org/D12467) Add sdio(4) peripheral device (kibab) | 2017-09-22, Needs Review | Design review of `sdiob`; no interrupt discussion |
| [D19749](https://reviews.freebsd.org/D19749) Add a CAM-Newbus SDIO support module (bz) | 2019-03-29, Closed, committed 2019-06-08 | The change that added `sdio_if.m`; no interrupt discussion |
| [D19674](https://reviews.freebsd.org/D19674) CMD53 byte and block mode (kibab) | 2019-03-21, Needs Revision | Data interrupts only (CRC error in `sdhci_data_irq()`) |
| [D17191](https://reviews.freebsd.org/D17191) sdio_subr.h (bcm43438), [D17198](https://reviews.freebsd.org/D17198) brcmwl.c (bcm43438) | 2018-09-17, Needs Review | Third-party submissions of a bcm43438 driver; the review pages carry no interrupt text; the diffs (an `sdiobus_if.m` is attached to D17198) were not read |
| [D22430](https://reviews.freebsd.org/D22430) (RFC) sdhci_generic_intr: only handle bits that are enabled in slot->intmask (kevans) | 2019-11-17, Needs Review, last comment 2019-11-21 | Concerns DMA status bits (`DATA_AVAIL`, `SPACE_AVAIL`, `DATA_END`) read by a platform driver; no mention of CARD_INT or SDIO. As described, it would make `sdhci_generic_intr()` ignore status bits not set in `slot->intmask`; by that description the same would hold for `SDHCI_INT_CARD_INT` (inference, the diff was not read) |
| [D61960](https://reviews.freebsd.org/D61960) MediaTek MSDC SD/MMC driver (hayzam) | 2026-11-23, Needs Review (Diff 5 on 2026-11-29) | States "Not supported yet: ... SDIO" |

Search results for the other terms: `CARD_INT`: nothing. `card interrupt`: four unrelated interrupt revisions (alc, nvme, system interrupt code). `sdiob`: [D60988](https://reviews.freebsd.org/D60988), [D55351](https://reviews.freebsd.org/D55351), [D30855](https://reviews.freebsd.org/D30855) and unrelated ones, all closed, none about interrupts. `sdio_if`: D19749 only. `SDIO IRQ`: D26872, D15955, D19674, none about SDIO interrupts. `sdhci`, `mmccam`, `mmc_sim`: 100+ closed revisions about quirks, clocks, HS200, DMA, controller drivers; none about the card interrupt by title. Titles only were checked for those lists.

### FreeBSD git history (cgit.freebsd.org, `main`)

| Item | Result |
| --- | --- |
| Log of `sys/dev/sdio`, `sys/cam/mmc` (both pages), `sys/dev/sdhci/sdhci.c` (pages 1 to 3), `sdhci.h` | Read by subject line. Authors named in the `sdiob.c` and `sdio_subr.c` copyright headers: Ilya Bakulin (2017), The FreeBSD Foundation (2018-2019), "Portions ... developed by Björn Zeeb"; `sdio_if.m`: The FreeBSD Foundation 2019, Björn Zeeb. Committers in the `sdio` log: Bakulin, Zeeb, Emmanuel Vadot, Warner Losh, John Baldwin, Andriy Gapon, Ahmad Khalifa, Minsoo Choo |
| Commits about the bit | [`a94a63f0a6bc`](https://cgit.freebsd.org/src/commit/?id=a94a63f0a6bc1ec25bf0d162e1dd9a53e020d176) "An MMC/SD/SDIO stack using CAM" (Warner Losh, submitted by Ilya Bakulin, 2017-07-09, r320844, D4761): its `sdhci.c` added `SDHCI_INT_CARD_INT` to the interrupt mask and an `if (intmask & SDHCI_INT_CARD_INT) {` block in `sdhci_generic_intr()` (the block body is empty in the diff). [`3685b3988dbe`](https://cgit.freebsd.org/src/commit/?id=3685b3988dbeabf29d535a374b0ec59f09c0d123) "Back out enabling the card interrupt detection bit. It is not ready to commit. Noticed by: marius@" (Warner Losh, 2017-07-09, r320850): removes both. The trees under Sources therefore have neither |
| Commit-message search (`qt=grep`) for `SDHCI_INT_CARD_INT`, `SDIO interrupt` | No commits. `card interrupt` finds the back-out above and unrelated 1997-2002 commits (PC-Card, a SCSI controller driver). `sdio` (first page, 50 commits): subjects only, none about interrupts |
| Branches | `freebsd/freebsd-src` has no branch with `mmc` or `sdio` in its name. `cgit` refs page lists none (page not read to the end). Fork [`kibab/freebsd`](https://github.com/kibab/freebsd) (Ilya Bakulin) has `mmccam-prepare-to-merge` (2017-04-01), `mmcam-new` (2018-05-28), `mmccam-current` (2020-09-27), `mmccam_hs200` (2020-10-30), `mmccam_hs200_gen2` (2020-11-04). Raw `sdhci.c` of `mmccam_hs200_gen2` and `mmccam-prepare-to-merge` contain no `SDHCI_INT_CARD_INT`; `sdio_if.m` of `mmccam_hs200_gen2` has the same four methods. The other three branches were not opened. Its `fbsd-lab-infra` repository holds scripts for a MMCCAM lab, not kernel code. Whether `projects/` branches existed in the old Subversion repository was not checked |

### Mailing lists

No archive search endpoint was reachable: `lists.freebsd.org` offers none to this tool, `docs.freebsd.org/mail` redirects to `mail-archive.freebsd.org`, which has a year index and no search. The search was a web search engine (terms: `SDIO interrupt MMCCAM sdiob freebsd-arm/hackers/wireless`, `SDIO card interrupt`, `SDIO IRQ`, `SDHCI_INT_CARD_INT`, names of Bakulin and Zeeb) plus reading the threads it returned. It cannot prove absence. Read:

| Thread | Date | Relation |
| --- | --- | --- |
| [MMC/SDIO stack under CAM](https://lists.freebsd.org/pipermail/freebsd-arm/2014-February/007549.html) (freebsd-arm; Adrian Chadd quoting Bakulin) | 2014-02-24 | CAM overhead for high-rate SDIO; no interrupt text |
| [MMC/SDIO stack under CAM](https://lists.freebsd.org/pipermail/freebsd-hackers/2016-February/049121.html) (freebsd-hackers) | 2016-02-13 | Porting a Linux SDIO Wi-Fi driver; no interrupt text |
| [Status of FreeBSD CAM/MMC/SDIO?](https://lists.freebsd.org/pipermail/freebsd-arm/2018-June/018129.html) (freebsd-arm; Bakulin) | 2018-06-25 | Raspberry Pi 3 needs D14168; no Wi-Fi driver yet |
| [MMCCAM - Re: onboard wireless on rpi4](https://lists.freebsd.org/pipermail/freebsd-arm/2020-September/022284.html) (freebsd-arm; Zeeb, Klop) | 2020-09 | "SDIO attach worked last year"; no interrupt text |
| [Status of SDIO](https://lists.freebsd.org/pipermail/freebsd-arm/2020-October/022624.html) (freebsd-arm; Zeeb) | 2020-10-17 | "SDIO went in and works with MMCCAM"; no interrupt text (follow-ups 022623, 022625 not read) |
| [porting bwfm from N/OBSD](https://lists.freebsd.org/archives/freebsd-wireless/2026-March/004146.html) (freebsd-wireless; Zeeb) | 2026-03-29 | States a development tree with an SDIO implementation "85% finished", mostly tested on rtw88; it is not in the repository and its code was not seen. Nothing on card interrupts |
| [Rebuilding brcmfmac Wi-Fi driver with the help of AI](https://lists.freebsd.org/archives/freebsd-wireless/2026-March/004148.html) (freebsd-wireless; Varankin and replies, 004143, 004145) | 2026-03-28/29 | A Raspberry Pi 4 BCM43455 driver, see the repositories below; no interrupt text |

freebsd-current: only the search engine was used; nothing relevant was returned. The 2021-06 freebsd-arm thread "Can't enable SDIO wifi module on PBP" was opened (no interrupt text visible; not read to the end).

### Out-of-tree work (facts only)

| Repository | State | SDIO interrupt |
| --- | --- | --- |
| [`narqo/freebsd-brcmfmac`](https://github.com/narqo/freebsd-brcmfmac) (BCM4350 PCIe, BCM43455 SDIO on Raspberry Pi 4; README: written mainly by AI agents, experimental, February 2026) | 148 commits at reading time | README, `docs/00-progress.md` and `RPI4-HOWTO.md`: no mention of card interrupt, polling or `sdiob`; patches `sdhci` interrupt masking for Arasan PIO and adds a `platform_update_ios` method to the SDHCI interface. How the driver gets its SDIO interrupt was not determined (source not read) |
| [`bzdOS/freebsd-brcmfmac-sdio`](https://github.com/bzdOS/freebsd-brcmfmac-sdio) (Banana Pi M64, `bwfm` ported from OpenBSD on `sdiob`, FreeBSD 15.1, patch series, 9 commits) | October 2026 | The README names a "polled card interrupt" in the native port; `docs/root-causes.md` describes a "CCCR interrupt poller" with its own thread. No change to `sdiob` or `sdhci` interrupt code is listed; patches `aw_mmc` auto-CMD12 for CMD53 |
| [RenkuOS/Source #276](https://github.com/RenkuOS/Source/pull/276) and [#277](https://github.com/RenkuOS/Source/pull/277) | merged 2026-11-10 and 2026-11-12 | A different operating system; its own MMC stack gets a card interrupt for SDIO function drivers (masked on fire, unmasked by the function driver) and a "FreeBSD style" SDIO bus layer for its compatibility library. Not FreeBSD kernel code |

### Status reports and Foundation

Read the SDIO or MMC entries of: 2014Q2 (SDIO Driver, Bakulin: card detection and initialization work, a Marvell driver prototype), 2015Q4 (MMC Stack Under CAM Framework: says the CAM stack "would allow ... interrupts from inserted cards, a prerequisite for SDIO"), [2017Q1](https://www.freebsd.org/status/report-2017-01-2017-03.html) (MMC Stack Using the CAM Framework: "It will also be possible to process interrupts generated by the inserted card"), [2019Q2](https://www.freebsd.org/status/report-2019-04-2019-06/) (FreeBSD SDIO and Broadcom FullMAC WiFi Support, Zeeb; Foundation entry: "Bjoern Zeeb integrated the SDIO stack"), [2026Q1](https://www.freebsd.org/status/report-2026-01-2026-03/lkpi-wireless/) (LinuxKPI 802.11 and Native Wireless Update: LinuxKPI SDIO support in the author's development tree, "Interrupts need to be finalized" in that entry's list of open items, context not shown by the tool), and 2025Q3 lkpi-wireless (brcmfmac mentioned, no SDIO). 2026Q2 first 100000 characters: no SDIO. These are statements of intent or of status; none describes a card interrupt interface in `sdio_if` or `sdhci`. Quarters not read: 2015Q1-Q3, 2016, 2017Q2-Q4, 2018, 2019Q3 onward except the ones named, and the tails of the 2026 reports (past character 100000 of the first, after the Cloud section of the second). The tool summarises pages, so a mention in an unread entry is not ruled out.

### Limits of this search

Tool: a summarising page fetcher and a search engine, not the archives' own search; summaries can omit text. Not reachable: Bugzilla (bot-check), the FreeBSD wiki page `SDIO` (bot-check), `lists.freebsd.org` and `docs.freebsd.org/mail` search. Not done: opening diffs of D17198 and of the 2019 reviews, reading the Subversion `projects/` tree, any full-text search of the freebsd-current, freebsd-arm, freebsd-hackers, freebsd-wireless archives by date range, and Foundation newsletters other than the status reports above.

## Before sending

1. Check the line numbers against the branch you quote, and say which commit.
2. Keep to the kernel's interfaces; the driver itself is context, not the subject.
3. If a developer asks how the driver works around it, the answer is section 2: polling, and on the classic stack a card interrupt taken in a wrapper of `sdhci_read_4` ([card-interrupt.md](card-interrupt.md) has the runs on the Pi 4 and the Zero 2 W).
4. The patch sketch (section 6): attach it as a file, say in the report that it is not compiled and not run, and keep its header. Read the diff yourself first and delete anything you cannot explain. Before a review request, rebase it on `main` and build a GENERIC-MMCCAM kernel with it at least once. Before attaching, check the current FreeBSD contribution guidelines on AI-assisted code.
5. Send the design question with it, not the diff alone: whether `sdio_if` plus a CAM CCB is the shape the maintainers want (section 6, the doubts).

Context in this repository: [card-interrupt.md](card-interrupt.md) (the card interrupt on both routes, and the probes still open), [kernel-stacks.md](kernel-stacks.md) (the two MMC stacks).
