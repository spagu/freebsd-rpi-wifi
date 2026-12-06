# Draft: FreeBSD bug report, shared SDHCI interrupt on the BCM2711

Status: **draft, not submitted.** The evidence that needs no patched kernel is complete; the work left before submission is a patched kernel, 30 cycles without the workarounds, an SD card regression test). The owner decides whether and when it goes to bugs.freebsd.org (Base System, component `arm`). The patch was written with an AI assistant; say so in the report if the owner submits it, and check the project's policy on generated code before attaching it.

What has been checked: the patch applies to `releng/15.1` (`3eb35a58c77`) and to `main`. It was compiled with `-Werror` against the 15.0 headers only; `sdhci.c`, `sdhci.h` and `bcm2835_sdhci.c` are identical in `releng/15.0` and `releng/15.1`, so a 15.1 build is expected to pass, but it has not been run. The same filter inside the module (`hw.cywfm.irq_fix`) ran on the machine (runs I1 and I2 in [hardware.md](hardware.md), Finding 4). **Not checked yet:** a kernel built with the patch has not been run.

## Evidence for the report

### Duplicate search

Bugzilla REST `quicksearch` with the `ALL` prefix (open and closed): `bcm2835_sdhci`, `sdhci_bcm`, `sdhci rpi4`, `sdhci raspberry`, `mmcsd raspberry`, `mmcsd rpi4`, `mmcsd0 timeout`, `emmc2`, `bcm2711 sdhci`, `rpi4 hang sd`, `rpi4 freeze`, `sdhci dma shared interrupt`, `bufobj_wwait sdhci`, `sdhci` (16 hits in all), plus web searches of the `freebsd-arm@` archive. No report describes this bug. Related reports, none the same:

| PR / thread | What it is | Why it is not this bug |
| --- | --- | --- |
| [251033](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=251033) (New, 2020) | `sdhci_bcm1-slot0: Got command interrupt 0x00030000, but there is no active command` on RPi4, still seen on 15.0 | command error bits on the SD slot with no command active; no data loss reported. Could be worth a line in our report as another symptom of the generic handler running for the other controller's interrupt: **not checked** |
| [280131](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=280131) (New, 2024), [freebsd-arm 2024-05](https://lists.freebsd.org/archives/freebsd-arm/2024-May/003924.html) | `sdhci_bcm1-slot0: Controller timeout` at boot, root not mounted, older RPi4 | depends on `total_mem` and the memory layout (comments 9 to 17); the register dump shows a single-block read with the data interrupts masked (`Sig enab 0x01ff0008`, `Int stat 0x21`), so it is also a lost DMA event, but no second controller is shown to be active. Same family, cause not shown to be ours |
| [254238](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=254238) (Not A Bug), [242101](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=242101) (Fixed) | controller timeouts on `sdhci_bcm0` after specific `main` revisions | old boot firmware, and a regression fixed in 2019 |

### Code on `main`

`main` at `b9103a90c4ef` against `releng/15.1` at `3eb35a58c77` (the files below are the same in `releng/15.0`, where the runs were made): `sdhci_generic_intr()` and `sdhci_data_irq()` are identical; `bcm2835_sdhci.c` differs by one line (`bcm_dma_free()` on the attach failure path, `d1488cd762be`). The patch applies to `main` with an offset of one line.

### Reproducer

[tools/sdhci-irq-repro/](../tools/sdhci-irq-repro/): `sdhcirepro.c` (one file, no firmware, no `cywfm`) powers the Arasan slot at 400 kHz and sends CMD52 reads in bursts; `run.sh` runs the `fsync` writer next to it and reports the seconds until the writer stops. A wrapper around `sdhci_read_4` of `sdhci_bcm` counts, per controller, the status reads in which `sdhci_generic_intr()` would see data transfer bits while the slot has them masked (`debug.sdhcirepro.seen_1` for the SD card); `hide=1` (default) also hides them, which is the patch done from a module, `hide=0` leaves the stock behaviour, `watch=0` installs nothing. Built on the machine with `-Werror` and run there, `cywfm` not loaded, writer on the root file system on the SD card.

| Run | Kernel | Settings | Result |
| --- | --- | --- | --- |
| R1 to R5 | stock 15.0-RELEASE-p13 GENERIC | `hide=1`, 60 s each | 5 of 5 without a lost write; longest writer pause 0 to 2 s; `seen_1` 154 to 406 per run (1326 in all), `seen_0` 0. A first series with a 3 s stall rule stopped R3 and R4 on pauses of 3 to 4 s, but the machine stayed up, so nothing was lost |
| S1 to S5 | stock 15.0-RELEASE-p13 GENERIC | `hide=0`, 120 s planned | 5 of 5 lost a write **within the first second** of commands, each at `seen_1 = 1`, the first such status read; the machine stopped answering 10 to 12 s later and booted again by itself about 50 s after the last write, `/ was not properly dismounted` each time (soft updates, files intact) |
| P1 | stock 15.0-RELEASE-p13 GENERIC, `hw.bcm2835.sdhci.pio_mode=1` in `loader.conf` | reproducer not reached | **the machine does not boot with that setting, so it is no workaround.** Clean reboot at 22:04; the kernel mounted the root file system from the SD card and then read wrong data from it (console, from the owner's photo: `UFS /dev/ufs/rootfs (/) cylinder checkhash failed: cg 0, cgp: 0x0 != bp: 0xf5a6ca9d`, `pid 87 (sh), uid 0 inumber 2 on /: out of inodes`, three `sh` processes `exited on signal 4`), and the boot stopped before the network came up. The root was mounted read-write: at the next power-on the loader could not open `/boot/lua/loader.lua`, and the card had to be repaired on another machine |
| V1 | GENERIC + `INVARIANTS`, built from the 15.0-RELEASE-p14 sources on the machine (`config(8)` and `make`), started once with `nextboot -k kernel.test` | `watch=0`, `hide=0` | booted at 17:20; `run.sh -W 0 -H 0` at 17:21:39: the machine stopped answering **within 8 s, before `kldload` returned** (stock kernel: 10 to 12 s after the lost write). **Which assertion fired, or whether one did, is not recorded:** nothing reached the `dmesg` stream over ssh and no serial console was attached. The next boot (stock kernel) stopped after the root mount with `/ was not properly dismounted`; the card had to be repaired on another machine |

What V1 does and does not show: the machine went down earlier than the 10 s request timeout of the SD controller allows, which fits a panic, but the message is unknown. The reproducer had never run on an `INVARIANTS` kernel before, so an assertion tripped by the reproducer itself is not ruled out. The report text below therefore names the two `KASSERT`s as a reading of the sources only. The p14 sources differ from the running p13 kernel nowhere in the code in question: the last commits of `releng/15.0` under `sys/dev/sdhci` (`89e650eacc9b`, 2025-08-01), `sys/dev/mmc` (`0f8a8416a4e0`, 2025-07-31) and `sys/arm/broadcom/bcm2835` (`7432a95653de`, 2025-10-01) are older than the branch's patch levels (checked against the branch at `2b7df8c16dc7`).

What P1 shows is a second problem, separate from this report: with `pio_mode=1` reads from the SD card (EMMC2) return wrong data on this board. Its cause is **not checked**; it is a backlog row of its own.

Both test boots ended with a damaged file system on the card. A repeat of V1 belongs to the patched-kernel run and needs a serial console that is logged and a fresh copy of the card.

Seen on the way: with commands to the Arasan slot, `sdhci_bcm0-slot0` printed 103 times (in about 17 000 commands, R1 to R5) `Got command interrupt 0x00030000, but there is no active command.` with a register dump. That is the message of [251033](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=251033) (there on `sdhci_bcm1`); why the command error arrives after the command finished is **not checked**. While R1 to R5 ran, the writer made about 0.7 lines a second instead of about 80, and caught up when the commands stopped; the cause (the register dumps on the serial console, or both handlers in one interrupt thread) is **not checked**.

---

```
Title: bcm2835_sdhci: SD card write hangs when the other SDHCI controller
       interrupts during DMA (RPi 4)

System:
  uname -a: FreeBSD generic 15.0-RELEASE-p13 FreeBSD 15.0-RELEASE-p13
            releng/15.0-n281114-af58d0db156a GENERIC arm64
  Hardware: Raspberry Pi 4 Model B, root file system on the SD card (EMMC2)
  Branch:   15.0-RELEASE, binary install; the code is the same in
            releng/15.1 and main

Steps to reproduce (reproducer attached: sdhcirepro.c, Makefile, run.sh):
  1. Keep a synchronous writer on the root file system on the SD card:
     a loop that appends a line to a file and calls fsync(1) (run.sh).
  2. Make the Arasan controller (sdhci_bcm0, Wi-Fi slot) raise
     interrupts.  sdhcirepro.ko powers that slot, clocks it at 400 kHz
     and sends CMD52 reads in bursts; nothing has to answer, a command
     timeout is an interrupt too.  It needs no firmware and no Wi-Fi
     driver and never touches the SD card slot.
  3. ./run.sh -H 0 (stock behaviour).  In 5 of 5 runs a write was lost
     within the first second of commands.

Expected: SD card writes complete.
Actual:   the writer blocks in bufobj_wwait, the mmcsd0 thread sleeps in
          mmcreq; after the 10 s request timeout of the SD controller the
          machine goes down and reboots with an unclean root file system.

Controller state 1 s after the writer stopped (EMMC2, sdhci_bcm1):
  transfer mode 0x26 (write, multi-block, block count, auto CMD12),
  43 blocks left, present state 0x1fff0506 (write transfer active,
  buffer ready for data), interrupt status 0, signal enable 0x01ff003b
  (data interrupts enabled again, so the platform DMA had finished).
  No further interrupt on gic0,s126 or on bcm_dma0.

Analysis:
  vmstat -i lists gic0,s126 as shared: the handlers of sdhci_bcm0 and
  sdhci_bcm1 run on every interrupt of either controller.

  While bcm2835_sdhci moves a block with the platform DMA engine,
  bcm_sdhci_start_dma_seg() removes the data transfer bits
  (DATA_AVAIL, SPACE_AVAIL, DATA_END) from SDHCI_SIGNAL_ENABLE only; the
  status bits keep latching, and bcm_sdhci_dma_intr() reads them when the
  DMA segment completes.

  sdhci_generic_intr() reads SDHCI_INT_STATUS without masking it with the
  signal enable.  When the other controller interrupts during such a DMA
  transfer, the handler of the SD card slot finds SPACE_AVAIL set, clears
  it and passes it to sdhci_data_irq(), which starts another platform
  transfer while the first one is still mapped.  bcm_sdhci_dma_intr()
  then finds no pending bit, re-enables the data interrupts and returns;
  the event it was waiting for is gone and the request waits for its
  timeout.  By the sources, the KASSERTs on this path ("data pending
  interrupt pushed through SDHCI framework", "leaked DMA segment") are
  compiled only with INVARIANTS, which GENERIC does not have.  Which of
  them fires was not recorded: a GENERIC + INVARIANTS kernel went down
  within 8 s of the reproducer's start, and the console was not captured.

  On GENERIC there is no message at all; with root on the card the first
  sign is the reboot.

Fix (attached, against main):
  bcm_sdhci_read_4() hides the data transfer bits of SDHCI_INT_STATUS
  from the generic code while slot->intmask has all of them masked, i.e.
  while the DMA engine owns the data phase.  bcm_sdhci_dma_intr() reads
  the register with RD4() directly, so it still sees them.  Error bits
  and command bits are passed through unchanged, and so is 0xffffffff
  (controller gone).  Only the BCM2835 driver changes; other SDHCI
  drivers are not affected.

  An alternative is to mask the status with the signal enable in
  sdhci_generic_intr() for all drivers.  That changes behaviour on every
  SDHCI platform, so the local change is proposed first.

Workaround: none found.  hw.bcm2835.sdhci.pio_mode=1 in loader.conf, which
  turns the platform DMA off, is not one on this board: the machine did
  not boot with it (wrong data read from the SD card right after the root
  mount, "cylinder checkhash failed: cg 0"), which looks like a separate
  problem and is not part of this report.

Tested on a stock 15.0-RELEASE-p13 GENERIC kernel with the reproducer,
  whose wrapper around the sdhci_read_4 method of sdhci_bcm counts the
  INT_STATUS reads that show data transfer bits while the slot has them
  masked, and with hide=1 hides them (the patch, done from a module):
    hide=0, 5 runs: a write lost within 1 s each time, at the first
      counted read; machine down 10-12 s later.
    hide=1, 5 runs of 60 s: no write lost; 154-406 such reads per run,
      all on sdhci_bcm1 (the SD card), none on sdhci_bcm0.
  The same filter inside our Wi-Fi driver ran 30 load cycles under the
  writer without a lost write.  A kernel built with this patch has not
  been run yet.
```

The patch: [patches/bcm2835_sdhci-shared-irq.diff](../patches/bcm2835_sdhci-shared-irq.diff). Background and the measured runs: [hardware.md](hardware.md), Finding 4.
