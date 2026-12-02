# SDIO card interrupts instead of 10 ms polling

Without the card interrupt a kernel thread reads the interrupt status of the chip's SDIO device core every `hw.cywfm.poll_ms` (10 ms): up to one interval of latency on every answer and 100 wake-ups a second while idle ([kernel-stacks.md](kernel-stacks.md), [driver-plan.md](driver-plan.md), design choices). This document says what stock FreeBSD 15.1 does with the SDIO card interrupt on each route, whether the boards wire an out-of-band wake line, and how the module uses the in-band interrupt behind the loader tunable `hw.cywfm.card_intr` (default -1: the board profile decides, which is on for the Pi 4 Model B and off elsewhere; 0 polls only; [board-defaults.md](board-defaults.md)). The interrupt ran on the Pi 4 and the Zero 2 W on older modules; the default on the Pi 4 is compiled and host-tested and was not loaded on any board yet. On the Pi 5 the module prints a message and polls (section 6).

## Sources and marks

| Mark | Meaning |
| --- | --- |
| **[F]** | FreeBSD 15.1-RELEASE sources (`newvers.sh`: `REVISION="15.1"`, `BRANCH="RELEASE"`); paths below are relative to `sys/` |
| **[L]** | Linux: `drivers/net/wireless/broadcom/brcm80211/brcmfmac/sdio.h` and `drivers/mmc/host/sdhci.c` (`master`) |
| **[O]** | OpenBSD: `sys/dev/sdmmc/if_bwfm_sdio.c` (rev. 1.45), `sys/dev/ic/bwfmreg.h` (`master`) |
| **[R]** | read or measured on a board |
| **[U]** | unverified: to be checked on the chip, with the probe given in section 6 |

Facts only, no code taken over.

## 1. What stock FreeBSD does with the card interrupt

### The SDHCI core, both MMC stacks

- The card interrupt is bit `SDHCI_INT_CARD_INT` = `0x100` (`dev/sdhci/sdhci.h:216`); the status enable and signal enable registers are `0x34` and `0x38` (`sdhci.h:206-207`) **[F]**.
- `sdhci_init()` builds `slot->intmask` from bus power, data and command bits, and adds card insert/remove only for removable slots; the card interrupt is never in it (`dev/sdhci/sdhci.c:391-396`). Both enable registers are written from `slot->intmask` (`sdhci.c:403-404`) **[F]**. So on a stock kernel the bit never latches.
- `sdhci_generic_intr()` reads the status through the bridge's `sdhci_read_4` method (`RD4`, `sdhci.c:83`; read at `sdhci.c:2365`), handles tuning, card presence, command, data, auto-CMD12 and bus power bits, and treats everything else as unknown: it writes it back, prints `Unexpected interrupt` and dumps the registers (`sdhci.c:2426-2431`) **[F]**. A card interrupt enabled behind its back would end there on every interrupt.
- The card interrupt status bit is not cleared by writing 1: it follows the card's DAT1 line, and a host stops it by clearing the card interrupt in the enable registers. Linux masks it in both `SDHCI_INT_ENABLE` and `SDHCI_SIGNAL_ENABLE` before it signals the SDIO layer (`sdhci_irq()` calling `sdhci_enable_sdio_irq_nolock(host, false)`) and unmasks it once the SDIO handler has run (`sdhci_ack_sdio_irq()`) **[L]**. The default interrupt set of Linux has no card interrupt either (`sdhci_set_default_irqs()`) **[L]**.
- Neither bus interface has a card interrupt method: `dev/mmc/mmcbr_if.m` offers `update_ios`, `switch_vccq`, `tune`, `retune`, `request`, `get_ro`, `acquire_host`, `release_host` (lines 97-161), and `dev/sdhci/sdhci_if.m` offers register access, platform transfer hooks, clock, timing and reset (lines 89-181) **[F]**.
- Every write of the signal enable that `sdhci(4)` does after `sdhci_init()` changes single bits of `slot->intmask` with `|=` and `&=` (`sdhci.c:731-732`, `1524-1525`, `1850-1851`, `1886-1887`, `1994`, `2031-2032`, `2320`), so a bit that a module puts into `slot->intmask` survives them **[F]**. A power-off in `update_ios` calls `sdhci_init()` again and drops it (`sdhci.c:1371-1374`, `2833-2835`) **[F]**.
- `sdhci_start_slot()` gives the `mmc` child the slot as its ivars (`sdhci.c:705-707`), so a module that holds the `mmc` device of the Wi-Fi slot holds `struct sdhci_slot`, its lock `mtx` and `intmask` (`sdhci.h:349-389`) **[F]**.

### `sdhci_bcm` (Raspberry Pi 4 and Zero 2 W, classic stack)

- `bcm2835_sdhci.c` allocates its interrupt `RF_ACTIVE | RF_SHAREABLE` and installs an interrupt thread handler, no filter (`arm/broadcom/bcm2835/bcm2835_sdhci.c:294-303`), which calls `sdhci_generic_intr()` (`:386-390`) **[F]**.
- Its DMA start and end change `slot->intmask` by the data transfer bits only (`:621-623`, `:642-644`), and the DMA callback reads the status with a direct call, not through the method (`:694`) **[F]**.
- `sdhci_read_4` of the class is `bcm_sdhci_read_4` (`:843`); the class is the one the module's status filter already wraps (`driver/cywfm_irqfix.c`, [hardware.md](hardware.md), Finding 4) **[F]** **[R]**.
- Result: a module can receive the card interrupt on GENERIC without a kernel patch, through the same wrapper. The wrapper sees every status read of `sdhci_generic_intr()`, under the slot lock, in the controller's interrupt thread. This is the route implemented.

### `sdiob` under MMCCAM (Raspberry Pi 5)

- `dev/sdio/sdio_if.m` (78 lines) has four methods: `read_direct`, `write_direct`, `read_extended`, `write_extended` (lines 37, 47, 57, 69); `dev/sdio/` has no interrupt code at all **[F]**.
- The MMCCAM build uses the same `sdhci_init()` and `sdhci_generic_intr()`, so the card interrupt is neither enabled nor understood there either **[F]**.
- On the Pi 5 the controller is `sdhci_acpi1` **[R]**, whose interrupt also ends in `sdhci_generic_intr()` (`dev/sdhci/sdhci_acpi.c:408`) and whose `sdhci_read_4` is `sdhci_acpi_read_4` (`:438`) **[F]**. A wrapper like the one on `sdhci_bcm` is conceivable, but the module's `sdiob` layer holds no slot: the slot is the first member of the private softc of `sdhci_acpi` (`sdhci_acpi.c:97-98`), and under MMCCAM it is reachable only as the softc of the controller's CAM SIM (`sdhci.c:2609`, `:2651`), which `sdio_if.m` does not hand out. The chip's commands go through CAM, and this route has not yet reached the firmware ([kernel-stacks.md](kernel-stacks.md)). Not implemented: on `sdiob` the bus operation `cardIntr` is absent and `card_intr=1` prints `bus sdiob has none, polling only`.
- What a kernel would need for this route, as an option and not as the module's solution: an interrupt method in `sdio_if.m` and `sdiob.c`, and the card interrupt in the `sdhci` CAM path. None exists in 15.1, nor in 15.0 or on `main`. The gap, written for FreeBSD developers with file and line for all three trees: [freebsd-gap-sdio-card-interrupt.md](freebsd-gap-sdio-card-interrupt.md). A kernel patch sketch for that route, against `releng/15.1` and never compiled or run, is [patches/sdio-card-interrupt-sketch.diff](../patches/sdio-card-interrupt-sketch.diff) (described in section 6 of that report).

## 2. Out-of-band wake line in the device trees and ACPI tables

The chip has a host-wake output that drivers can use instead of DAT1: OpenBSD tries `fdt_intr_establish()` on the chip's node first and then sets the separate interrupt register of the chip, CCCR `0xf2` with mask, output enable and active high (`bwfm_sdio_preinit()`) **[O]**; Linux names the same register `SDIO_CCCR_BRCM_SEPINT` = `0xf2`, bits `MASK` = bit 0, `OE` = bit 1, `ACT_HI` = bit 2 **[L]**. Without an interrupt on the node, OpenBSD falls back to `sdmmc_intr_establish()`, the in-band interrupt **[O]**.

| Board | Chip node | Interrupt on it | Source |
| --- | --- | --- | --- |
| Pi 4 Model B | upstream `brcmf: wifi@1`, `reg` and `compatible` only (`contrib/device-tree/src/arm/broadcom/bcm283x-rpi-wifi-bt.dtsi:20-23`, included at `bcm2711-rpi-4-b.dts:7`) | none | **[F]** |
| Pi 4 Model B, as booted | `mmcnr@7e300000` without any child node; its interrupt is GIC SPI 126, the same as `emmc2@7e340000`; no GPIO line named for a wake signal, the expander names `WL_ON` | none | **[R]** |
| Zero 2 W | upstream as the Pi 4 (`bcm2837-rpi-zero-2-w.dts:11`); `wifi_pwrseq` has only `reset-gpios` on GPIO 41 (`:135-137`) | none | **[F]** |
| Zero 2 W, as booted | `/soc/mmcnr@7e300000/wifi@1`: `reg`, `compatible` `brcm,bcm4329-fmac`, `phandle`, subnode `firmwares` (`ofwdump -p`); GPIO 41 and 43 named `WL_ON` and `WIFI_CLK` | none | **[R]** |
| Pi 5 | upstream `bcm2712-rpi-5-b.dts` has no Wi-Fi node (only `sdio1`, the SD card, `:57`) | none | **[F]** |
| Pi 5, Raspberry Pi Linux | `rpi-6.12.y` at `8f5f2e158403`, `bcm2712-rpi-5-b.dts:435-439`: `wifi@1` under `sdio2` with `reg`, `compatible` `brcm,bcm4329-fmac` and `local-mac-address`; the GPIO names of the bank (`:575-592`) list `WL_ON` (28), `BT_ON` (29) and the six SDIO pins, no wake line | none | **[L]** read in source |
| Pi 5, as booted (UEFI v0.3, ACPI) | `SDC1` (`sdhci_acpi1`): `_CRS` has one memory range and one `Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)` with GSI `0x132`, the controller's own line (the one interrupt resource `sdhci_acpi` allocates, rid 0, `sdhci_acpi.c:299`; `SDC0`, the SD card, has `0x131`). Its child `WLAN` has only `_ADR` 1 and `_RMV` 0: no `_CRS`, no `_DSD` | none | **[R]**, see below |

The Pi 5's tables were read whole (`acpidump -dt` on the board, 15.0-RELEASE GENERIC, read only; DSDT plus FACP, DBG2, GTDT, APIC, PPTT, SPCR, no SSDT; 1185 lines). The whole disassembly has five `Interrupt` resources (`URT0` `0x99`, `XHC0` and `XHC1` filled in at run time, `SDC0` `0x131`, `SDC1` `0x132`), no `GpioInt`, no `GpioIo`, no `_AEI`, `_EVT`, `_PRW` or `_S0W`, and no GPIO controller device, so no out-of-band interrupt could even be expressed against a GPIO block. U5 is answered: the firmware describes no out-of-band line for the chip. Whether the chip's host-wake pin is wired to a SoC pin on this board is not known; nothing read names one.

Result: on the Pi 4, the Zero 2 W and the Pi 5 no out-of-band line is described, so only the in-band interrupt is usable. Whether the chip's wake pin is wired to a GPIO on the board at all cannot be read from the device tree and is not needed here.

## 3. Design

### The interrupt only wakes the poll thread

The poll thread stays the only thread that talks to the chip (lock order and ownership in `driver/cywfm_poll.c`). The interrupt does no bus command; it masks itself at the host and wakes the thread. OpenBSD does the same on its out-of-band path (`bwfm_sdio_oob_intr()` disables the interrupt and queues `bwfm_sdio_task()`, which re-enables it at its end) **[O]**. `hw.cywfm.poll_ms` stays the longest sleep between two rounds: the fallback when an interrupt is lost. With the interrupt on it can be raised (up to 1000 ms) to cut the idle wake-ups; whether that is safe is U3.

### Steps

| When | Who | What |
| --- | --- | --- |
| start of polling, before the thread exists | load thread (owns the bus) | CCCR `0x04` read, the master bit and functions 1 and 2 added (`0x07`, the bits Linux names `SDIO_CCCR_IEN_FUNC0`-`FUNC2` **[L]**), written, read back; then the host side |
| host side, on | load thread or poll thread, slot lock held | `SDHCI_INT_CARD_INT` into `slot->intmask`, and read-modify-write into the status enable and signal enable registers |
| interrupt | controller's interrupt thread, in the `sdhci_read_4` wrapper, slot lock held by `sdhci_generic_intr()` | on the Wi-Fi slot only: the bit is hidden from the generic handler, masked in `slot->intmask` and both registers, the poll thread woken (`sc->pollMtx`, flag, `wakeup`) |
| after each round | poll thread, no lock held | host side on again if masked; a chip that still has status bits pulls DAT1 again and the next round follows at once |
| before sleeping | poll thread, `sc->pollMtx` held | no sleep when an interrupt came during the round; otherwise sleep up to `poll_ms` (or `poll_tx_ms` while packets wait for a credit) |
| stop of polling, after the thread is gone | unload | host side off, slot forgotten, CCCR `0x04` written 0 |

The chip side needs nothing new: the host interrupt mask of the SDIO core is already `0x200000f0` (mailbox software bits and chip-active) from the firmware start (`driver/cywfm_download.c`, [driver-plan.md](driver-plan.md), design choices), the value OpenBSD writes to `SDPCMD_HOSTINTMASK` (`SDPCMD_INTSTATUS_HMB_SW_MASK | SDPCMD_INTSTATUS_CHIPACTIVE`) **[O]**. The poll round already clears the status bits it found by writing them back.

Why read-modify-write: during a platform DMA transfer `bcm2835_sdhci` leaves the data bits in the status enable and takes them out of the signal enable only; writing `slot->intmask` into the status enable would lose the DMA completion.

### Locks

The interrupt path takes `sc->pollMtx` inside the slot lock of `sdhci(4)`. So the poll thread takes the slot lock only with no lock held (the re-arm after the round), and never holds `sc->pollMtx` while it does. The slot lock is never taken by the module elsewhere; `sdhci(4)` takes it in every request, which the module sends without `sc->pollMtx` held.

### Interaction with `irq_fix` and the shared line on the Pi 4

- The card interrupt needs the wrapper of `cywfm_irqfix.c` on every board of the `mmcbr` route: it is the only place where a module sees the status read of `sdhci_generic_intr()`. With `hw.cywfm.irq_fix=0` on `sdhci_bcm` the host side refuses (`card interrupt needs the status filter (hw.cywfm.irq_fix=1)`) and the module polls. On any other controller, such as `sdhci_acpi` on the Pi 5, the wrapper does not exist: the host side refuses with `card interrupt: controller sdhci_acpi1 has no status filter on this bus layer, polling only`, whatever `irq_fix` says, followed by `card interrupt not enabled (error 6), polling only`. The behaviour is the same (polling); only the text names the controller. On the Pi 5 both lines appear and no line with `needs the status filter` (section 6).
- On the Pi 4 the Wi-Fi controller and the SD card's controller share GIC SPI 126 **[R]**, so every card interrupt also runs the SD card's handler. That is what every command completion of the module already does; the filter hides the SD card's data bits while its DMA runs, and the card interrupt changes nothing about that. New is only that Arasan interrupts now also come when the module sends nothing. Under the card writer test: U4.
- In the wrapper the status passes first through the DMA filter, then through the card interrupt filter; `irq_hidden` counts only the first, `card_intrs` the second.
- If the poll thread stops by itself (failed polls), the next card interrupt masks itself and nobody unmasks it: no interrupt storm.

### Together with bus sleep

With `hw.cywfm.bus_sleep=1` as well ([bus-sleep.md](bus-sleep.md), section 5), a card interrupt is work for bus sleep: `cywfmBusSleepBefore()` asks `cywfmCardIntrDue()` (under `sc->pollMtx`, inside the existing check for host work) and wakes a sleeping chip at once instead of at the next look after `bus_sleep_check_ms`. `cywfmCardIntrDue()` is true when the wait before the round ended on a card interrupt (`cywfmCardIntrSleep()` keeps that for the next round) or one is pending since. The interrupt path itself does not change: it touches only the controller, never the chip, so it is safe while the chip sleeps; the re-arm after a round that skipped a sleeping chip is a controller access too. Code compiled for `mmcbr`; run on the Pi 4 (U8, section 6). With either tunable at 0 nothing differs from before: no interrupt sets the flags, or bus sleep never reads them.

## 4. Tunable and counters

| Name | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `hw.cywfm.card_intr` | loader tunable, read when polling starts | -1 | -1: the board profile (on for the Pi 4 Model B on `mmcbr`, off elsewhere); 1: the card interrupt wakes the poll thread, `poll_ms` is the fallback interval; 0: polling only |
| `hw.cywfm.card_intr_active` | read-only | 0 | 1 while card and host enables are set |
| `hw.cywfm.card_intrs` | read-only counter | 0 | card interrupts taken by the wrapper |
| `hw.cywfm.card_intr_wakes` | read-only counter | 0 | poll rounds started by a card interrupt rather than by the interval |

## 5. Code

| File | Contents |
| --- | --- |
| `driver/cywfm_intr.[ch]` | kernel-independent: decision, CCCR value and read-back check, host mask, status filter, sleep decision; host tests `tests/test_intr.c` |
| `driver/cywfm_cardintr.c` | both routes: tunable, counters, start and stop, signal, re-arm, sleep |
| `driver/cywfm_cardhost.c` | `mmcbr` only: bus operation `cardIntr`, the status hook called from the wrapper |
| hooks | `cywfm_poll.c` (start, stop, re-arm, sleep), `cywfm_irqfix.c` (one call in the wrapper), `cywfm_mmcbr.c` (bus operation), `cywfm_sleepbus.c` (`cywfmCardIntrDue()` as work for bus sleep), `cywfm_var.h` (member `cardIntr` of `struct cywfmBusOps`, prototypes) |

## 6. Probes for the board session, and what the boards show

| # | Statement | Probe | Status |
| --- | --- | --- | --- |
| U1 | The Arasan controller of the BCM2711 and BCM2837 raises `SDHCI_INT_CARD_INT` for the chip's DAT1 interrupt in 4-bit mode | `kenv hw.cywfm.card_intr=1`, load, `sysctl hw.cywfm.card_intrs` rises with traffic and idle events; `dmesg` shows no `Unexpected interrupt 0x00000100` | run: Pi 4, Zero 2 W (the Pi 5 has no host side) |
| U2 | The chip asserts DAT1 while `intstatus & hostintmask` is not 0 and releases it after the poll round writes the bits back | `card_intr_wakes` close to `card_intrs`; `vmstat -i` rate of the controller's line not far above the rate of `card_intrs` (no storm) | run: Pi 4, Zero 2 W |
| U3 | No interrupt is lost, so a long fallback interval is safe | `poll_ms=1000` with `card_intr=1`: scan, join, DHCP and `ping -i 0.2` run as at `poll_ms=10` | run on the Zero 2 W only |
| U4 | Pi 4: the shared line under the card writer stays safe with interrupts arriving while the module sends nothing | `tools/irqfix-test.sh` style writer on the card, 10 load/unload cycles with `card_intr=1`, no write lost, no `sdhci_bcm1`/`mmcsd0` message | run: Pi 4. Does not apply to the Zero 2 W (separate interrupts) |
| U5 | Pi 5: the ACPI tables describe no out-of-band interrupt for the chip | tables read on the board: none, section 2 | answered |
| U6 | The chip keeps the CCCR enables as written | the load prints `card interrupt on` and no `CCCR enable reads`; `card_intr_active` is 1 | run: Pi 4, Zero 2 W |
| U7 | Latency and CPU | the control answer time `ctl_rtt_us` and the CPU of the `cywfm poll` thread (`top -SH`) with and without `card_intr`, at `poll_ms=10` and `100` | answer time run on the Pi 4 and the Zero 2 W; CPU not resolved |
| U8 | A sleeping chip raises the card interrupt and is woken by it at once | with `bus_sleep=1` and `bus_sleep_check_ms=10000`: probe P5 of [bus-sleep.md](bus-sleep.md), section 9 (pings towards the idle board answer within a few ms, not after up to 10 s; `card_intrs` and `bus_wakes` grow together) | run: Pi 4 |

Board session: latency of a control answer and CPU of the poll thread with and without, 10 reload cycles, the Pi 4 under the card writer. The default is 1 on the Pi 4 Model B only ([board-defaults.md](board-defaults.md)).

### What the boards show

All **[R]**.

- **The interrupt arrives.** The controller raises it on the Pi 4 and the Zero 2 W, with no `Unexpected interrupt 0x00000100`. Every load with `card_intr=1` logged `card interrupt on` and never `CCCR enable reads` (U6). The chip raises about 8 interrupts a second at idle, so `card_intr_wakes` equals `card_intrs`, no storm builds, and the controller's line takes about 10% more interrupts at `poll_ms` 10 (Pi 4: 315 against 285 a second).
- **Latency.** The answer time of a control command (`ctl_rtt_us`) falls from the poll interval to the interrupt latency: Pi 4 303 to 385 us with the interrupt at `poll_ms` 10 and 100, against 9.6 to 10.5 ms and 47 to 106 ms without; Zero 2 W 197 us against 9927 us and 105 843 us. That is why the interrupt exists. The CPU of the `cywfm poll` thread in `top -SH` reads below what `top` resolves, so the CPU half of U7 is open.
- **Long fallback interval** (Zero 2 W): with `poll_ms=1000` scan, join and lease work and 49 of 50 pings at 0.2 s are answered (2.6 ms average). Idle `polls` is not 1 a second, because the chip's idle interrupts start rounds; the fallback share is about 1 a second.
- **Shared line under the card writer** (Pi 4): pings and TCP runs while the writer ran lost nothing, and 10 reload cycles with `card_intr=1` under the writer passed, all interrupts wakes, `rx_errors` and `ctl_timeouts` 0, no `sdhci_bcm1` or `mmcsd0` line.
- **Throughput.** On the Zero 2 W, from the board 35.8 to 37.8 Mbit/s with the interrupt against 26.7 to 28.5 without (alternated runs, every run above every run without); towards the board nothing separated.
- **Bus sleep** (U8, Pi 4, `bus_sleep` 1, `bus_sleep_check_ms` 10000): with `card_intr` 1 and the chip asleep, 100 of 100 pings at 0.5 s were answered, 3.4 ms average, `card_intrs` and `card_intr_wakes` equal, `bus_sleeps` and `bus_wakes` equal, `bus_wake_timeouts` 0: a sleeping chip raises the card interrupt and is woken by it at once. On the Zero 2 W the chip never sleeps (no engine), and `card_intr` 1 with the 10 s interval answered 100 of 100 at 3.1 ms average against 8.0 ms without, which is the interrupt alone.
- **Pi 4 as the default** (measured, 20 loads per setting, [boards.md](boards.md#pi-4-error-recovery-and-the-card-interrupt-default-0228-t85)). With no tunable: `card_intr_active` 1, `card_intrs` equal to `card_intr_wakes` (389 after 20 pings), "card interrupt on, poll_ms is the fallback"; at unload "card interrupt off, 404 taken, 404 rounds woken". 20 reload cycles with the network: 20 of 20 with an address, `rx_errors` 0, `ctl_timeouts` 0, ping 995 of 1000; with `card_intr=0` 20 of 20 to `net80211`, no card interrupt lines, `card_intr_active` 0. 20 cycles under the SD card writer: 20 of 20, `rx_errors` 0, no `mmcsd0` or `sdhci_bcm1` line. With `irq_fix=0` the module stops at stage `func2` before the card interrupt is considered.
- **Zero 2 W as a measured switch** (20 reload cycles per setting, TCP with `nc` and `dd`, 3 runs per cell): from the board a median of 33.37 Mbit/s with `card_intr=1` against 24.23 on the default (every run above every default run), towards the board 23.61 against 21.52 (ranges touching). `kldload` to `net80211` 1653 ms against 1728 ms. Together with `f2_block` and `bus_hs` the median from the board was 35.1 Mbit/s against 23.5 for the defaults, 20 of 20 loads clean ([board-defaults.md](board-defaults.md#the-three-together-on-the-zero-2-w)).
- **Pi 5** (`mmcbr`): `card_intr=1` logs `card interrupt: controller sdhci_acpi1 has no status filter on this bus layer, polling only` and `card interrupt not enabled (error 6), polling only`, and no line with `needs the status filter`; `card_intr_active`, `card_intrs` and `card_intr_wakes` stay 0; the join works.

Still open: U3 on the Pi 4; a throughput or ping-time comparison of the Pi 4 default against `card_intr=0`; the CPU half of U7 (needs a measure finer than `top`); the card interrupt on the Pi 5, which has no route in the module (section 1); throughput of the interrupt on the Pi 4 in alternation.
