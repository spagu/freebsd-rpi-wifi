# Bus sleep and the chip's save/restore engine

Specification of the chip side of bus power saving: the save/restore engine of the two chips, the registers that set it up and move the chip between sleep and wake, and the state machine with which the poll thread drives it. It has run on the Pi 4, the Pi 5 and the Zero 2 W (section 9); the Pi 5 runs were made on FreeBSD 15.0 and have not been repeated on 15.1. Behind the tunable `hw.cywfm.bus_sleep` (default 0) it replaces the default choice that the HT clock stays forced and the engine is not set up ([driver-plan.md](driver-plan.md)).

## Sources and marks

| Mark | Meaning |
| --- | --- |
| **[L]** | from the Linux driver `drivers/net/wireless/broadcom/brcm80211/brcmfmac` (`master`): `sdio.c`, `sdio.h`, `chip.c`, `include/chipcommon.h`, `include/brcm_hw_ids.h` |
| **[O]** | from the OpenBSD driver `sys/dev/ic/bwfm.c`, `bwfmreg.h`, `sys/dev/sdmmc/if_bwfm_sdio.c` (`master` of the source mirror) |
| **[R]** | measured on a board |
| **[U]** | unverified: to be checked on the chip, with the probe given in section 9 |

Facts only, no code taken over. Register offsets are bytes; backplane registers are 32 bits, function 0 and function 1 registers 8 bits.

## 1. What the engine is

- The chips have an always-on part beside the SDIO core. When the host clears the keep-SDIO-on bit (KSO) of the sleep control register and nothing else in the chip asks for a clock, the save/restore engine stores the state of the cores and powers them down; a later write that sets KSO goes to that always-on part and wakes the chip ("1st KSO write goes to AOS wake up core if device is asleep", `brcmf_sdio_kso_control()`) **[L]**.
- Linux puts the bus to sleep this way only on chips where the engine is set up (`sr_enabled`); elsewhere its "sleep" only drops the HT clock request (`brcmf_sdio_bus_sleep()`, `brcmf_sdio_htclk()`) **[L]**.
- OpenBSD sets the engine up the same way (`bwfm_sdio_preinit()`, flag `sc_sr_enabled`) but never clears KSO: it sets the bit once at attach for SDIO cores of revision 12 and later and leaves it on; there is no bus sleep in `bwfm(4)` **[O]**.
- `cywfm` does the set-up of both drivers and the sleep of Linux, with its own state machine driven by the poll thread (section 4). Without `hw.cywfm.bus_sleep` nothing of this runs and the module behaves as before.

## 2. Which chips have it, and how that is read

Both drivers decide per chip number, after reading the PMU revision (`bwfm_chip_sr_capable()` **[O]**, `brcmf_chip_sr_capable()` **[L]**):

1. Chip common capabilities (offset `0x04`), bit 28 (`0x10000000`): a PMU is present. Then the PMU capabilities (offset `0x604`) hold the PMU revision in bits 0-7. Both read at chip attach **[O] [L]**.
2. A PMU revision below 17 has no engine **[O] [L]**.
3. Where the PMU registers are: in a PMU core of its own (core ID `0x827`) when the chip common revision is 35 or later and the extended capabilities (offset `0xac`) have bit 6 (`0x40`, always-on bus present); otherwise in the chip common core (`bwfm_chip_get_pmu()`, `brcmf_chip_get_pmu()`) **[O] [L]**. Neither chip of these boards lists a PMU core in its EROM: the core lists end with chip common, 802.11, CPU, SDIO (and PCIe2 or SOCRAM) and two wrappers ([R], every load log), so the PMU registers are in chip common at `0x18000000` on both.
4. Per chip:

| Chip | Board | Register read | Engine there when | Source |
| --- | --- | --- | --- | --- |
| CYW43455, chip `0x4345` (17221) rev 6 | Pi 4, Pi 5 | PMU chip control 3: write 3 to the index register `0x650`, read the value at `0x654` | bit 2 (`0x4`) set | **[O] [L]** |
| 43430, chip 43430 (`0xa9a6`) rev 1 | Zero 2 W | chip common save/restore control 1 at `0x508` | any value other than 0 | **[O] [L]** |

- Linux reads this after function 2 is ready, at the point where it would otherwise restore the saved clock request (`brcmf_sdio_download_firmware()` end) **[L]**; OpenBSD the same in `bwfm_sdio_preinit()` **[O]**. `cywfm` reads it at the same point, just before the poll thread starts.
- Chip revision 6 of the CYW43455 and revision 1 of the 43430 are the ones these boards carry ([R], `chip 17221 rev 6`, `chip 43430 rev 1` in the load logs). The bit and the register are set on the CYW43455 (Pi 4 and Pi 5) and 0 on the 43430 (Zero 2 W), where the module keeps the HT clock forced (section 9) **[R]**.
- The SDIO core is revision 21 on both chips ([R], load logs); KSO exists from revision 12 (`brcmf_sdio_kso_init()` **[L]**, `bwfm_sdio_attach()` **[O]**).
- Linux reserves the last 64 KB of RAM on the 43430 for the engine when it reads the firmware's shared area (`srsize`, `brcmf_chip_socram_ramsize()`) **[L]**. `cywfm` reads the shared area only for the firmware's trap record after a halt (`hw.cywfm.fault`, [error-recovery.md](error-recovery.md)), not for this; the NVRAM still goes to the end of RAM as Linux places it **[L]**.

## 3. Registers and bits

| Register | Where | Bits used | Use | Source |
| --- | --- | --- | --- | --- |
| chip clock control/status | function 1, `0x1000e` | `0x01` force ALP, `0x02` force HT, `0x08` ALP request, `0x10` HT request, `0x20` ignore the chip's requests, `0x40` ALP running, `0x80` HT running | without the engine: HT requested and forced (`cywfmHtClock()`). With the engine: `0x02` alone, the chip's own requests no longer ignored | **[O] [L]** |
| wake-up control | function 1, `0x1001e` | `0x02` HT wait (`0x01` ALP wait is for low-power chips, not these) | read, bit 1 set, written back: a wake waits for the HT clock | **[O] [L]** |
| sleep control/status | function 1, `0x1001f` | `0x01` KSO, `0x02` device on | wake: write `0x01`, read back until both bits are set. Sleep: write `0x00`, read back until bit 0 is clear; bit 1 may stay set a while | **[O] [L]** |
| vendor card capability | function 0, `0xf0` | `0x02` CMD14 supported, `0x04` CMD14 extension (`0x08` "no decode" only on 43751, 43752, 43012) | written `0x06` at set-up | **[O] [L]** |
| chip common capabilities | backplane, chip common + `0x04` | bit 28 PMU | probe | **[O] [L]** |
| extended capabilities | chip common + `0xac` | bit 6 always-on bus | where the PMU is | **[O] [L]** |
| PMU capabilities | PMU + `0x604` | bits 0-7 revision | probe | **[O] [L]** |
| PMU chip control index / value | PMU + `0x650` / `0x654` | index 3, bit 2 of the value | probe, CYW43455 | **[O] [L]** |
| save/restore control 1 | chip common + `0x508` | whole word | probe, 43430 | **[O] [L]** |

Order of the set-up (both drivers): wake-up control, vendor card capability, clock control `0x02` **[O] [L]**. Linux additionally writes the ALP request before a sleep when the clock control register holds no request or force bit (bits 0-4 all 0); with the set-up value `0x02` this never applies, and `cywfm` keeps the check **[L]**.

Timing in Linux: after the wake write it waits 2-3 ms before the first read; between later tries 50 us, for up to 1 s in total (`KSO_WAIT_US`, `PMU_MAX_TRANSITION_DLY`); it gives up after more than 5 failed register accesses in a row **[L]**. What CMD14 does on the bus is not said by either driver; neither sends a CMD14, both only announce the support **[O] [L]**.

## 4. The state machine

Pure code in `driver/cywfm_sleep.c` (host tests in `tests/test_sleep.c`); the register access in `driver/cywfm_sleepbus.c` and `driver/cywfm_srsetup.c`. The poll thread drives it; nothing in Linux runtime power management is a model for it.

States: **awake** (KSO set) and **asleep** (KSO cleared, or a sleep that may have taken). A flag **on** says whether sleeping is allowed; it starts as the result of the set-up and goes off for good after the first failure.

Per round of the poll thread:

1. **Before the round.** Awake: poll as without bus sleep. Asleep: wake the chip first when there is work (a control command in the slot, an answer awaited, packets queued, receive left over from the last drain, or, with `hw.cywfm.card_intr` on, a card interrupt: section 5) or when the check interval `hw.cywfm.bus_sleep_check_ms` (default 100) has passed since the sleep; otherwise skip the round without any bus access. A wake that is owed because sleeping went off happens at once.
2. **After the round.** A round that moved a frame, failed, or left host work behind counts as active and restarts the idle time. Without work the chip sleeps once `hw.cywfm.bus_sleep_idle_ms` (default 50) passed since the last active round. A wake that was only a look (step 1, check interval) and found nothing puts the chip back to sleep at once, without waiting for the idle time.
3. **Waiting.** Awake, the thread waits `poll_ms` as without bus sleep. Asleep, it waits for the rest of the check interval; a command or a packet from another thread wakes it earlier, as it does without bus sleep (`wakeup(&sc->pollStop)` in `cywfm_ctl.c`, `cywfm_ifnet.c`), and so does a card interrupt (`cywfmCardIntrSignal()` in `cywfm_cardintr.c`).

Wake: the existing keep-SDIO-on loop of the load (`cywfmKsoWake()` in `driver/cywfm_backplane.c`, also used by `cywfmKeepSdioOn()`): write `0x01`, read back, up to 50 tries 2 ms apart, so about 100 ms at most. After every wake and sleep the module forgets the backplane window it believes the chip holds and sets it again on the next access, because whether the engine restores the window registers is not known **[U]** (P4).

Sleep: if needed the ALP request, then write `0x00` to the sleep register and read back, up to 20 tries 50 us apart, giving up after more than 5 failed accesses.

### When the chip does not wake

- A wake that fails is counted (`bus_wake_timeouts`), logged once (`cywfm: chip did not wake from bus sleep ...; bus sleep off for this load`) and turns sleeping off. The round counts as a failed poll; the next round tries the wake again.
- After `CYWFM_POLL_MAX_ERRORS` (10) failed rounds in a row the poll thread stops, as it does for any bus failure (`cywfm: polling stopped after 10 failed polls`), and the waiting callers get `ENXIO`. Each wake is bounded at about 100 ms, so the thread ends within about a second; it never hangs.
- A sleep that the chip does not confirm is counted (`bus_sleep_fails`), logged once and turns sleeping off; the chip is treated as asleep, so the next round wakes it (a wake of an awake chip only sets a bit that is already set).
- What a CMD52 to a sleeping chip returns on each controller (a timeout, a CRC error, a hang of the request) is not known **[U]** (P3). The bus layers already bound a request (`hw.cywfm.ctl_timeout_ms` and the stuck-request check on `mmcbr`, CAM timeouts on `sdiob`); a request that never completes stops the poll thread through `cywfmRequestStuck()` unchanged.

## 5. What the 10 ms poll does to it, and what card interrupts change

- Linux sleeps the bus only together with card interrupts: in save/restore mode its watchdog does no polling at all (`brcmf_sdio_bus_watchdog()`: the poll branch runs only without `sr_enabled`) and the chip's interrupt brings the host back **[L]**. Its idle time is 1 watchdog tick of 10 ms (`BRCMF_IDLE_INTERVAL`, `BRCMF_WD_POLL`) **[L]**.
- Without the card interrupt (`hw.cywfm.card_intr` 0, or a board whose profile does not turn it on: every board but the Pi 4 Model B) `cywfm` polls ([kernel-stacks.md](kernel-stacks.md)). Reading the SDIO core's interrupt status needs the backplane, which a sleeping chip does not serve, so every look wakes the chip. Polling a sleeping chip every 10 ms would wake it 100 times a second and save nothing. Hence the separate check interval: asleep, the thread looks only every `bus_sleep_check_ms`, and goes back to sleep at once when nothing is waiting.
- The price is latency of what the chip starts: a received frame or an event waits in the chip up to one check interval (100 ms by default) when the chip was asleep. What the host starts (a command, a packet) wakes the chip at once. Whether the firmware's receive buffering holds a burst for 100 ms without loss is **[U]** (P6).
- With card interrupts (`hw.cywfm.card_intr=1`; joined with bus sleep, compiled for `mmcbr`, never run): the interrupt wakes the poll thread, and `cywfmBusSleepBefore()` passes "the chip signalled" as work to `cywfmSleepSmBefore()`, so a sleeping chip is woken at once, as for a command, instead of at the next look; the state machine is unchanged. The signal is `cywfmCardIntrDue()` in `cywfm_cardintr.c`: true when the wait before this round ended on a card interrupt or one came since. A round started this way counts as active (the idle time starts again), so the chip sleeps again only after `bus_sleep_idle_ms`. The check interval can then be long (up to 10000 ms), and the latency of what the chip starts becomes the wake time (tries 2 ms apart, section 4; how many a wake takes is **[U]**) rather than up to one check interval. On `sdiob` (Pi 5) there is no card interrupt and nothing changes. Whether a chip with KSO cleared raises the card interrupt at all is implied by Linux, which depends on it; **[R]** on the Pi 4 (P5, section 9).
- Defaults: with the card interrupt off (`card_intr` 0, or -1 on a board whose profile has it off) nothing sets the signal, so bus sleep behaves as without the card interrupt; with `bus_sleep` 0 the hooks return before they read it, so the card interrupt behaves as with the card interrupt alone.

## 6. Relation to 802.11 power save (`hw.cywfm.pm`)

- `hw.cywfm.pm` (default 0) is the firmware's 802.11 power save, sent with `SET_PM` at each join ([net80211-design.md](net80211-design.md)): the radio sleeps between beacons and the access point buffers frames. It says nothing about the host bus.
- Bus sleep is the other half: while the host keeps KSO set and the HT clock forced, the chip's backplane and SDIO side stay powered whatever the radio does. With both on, the chip can power down between beacons. With bus sleep alone the radio keeps listening; with `pm` alone the bus side stays up. The two tunables are independent; neither changes the other. Which combination draws what is **[U]** (P7).
- The capability words of both chips include `radio_pwrsave` ([net80211-design.md](net80211-design.md), section 9) **[R]**; it is not used here.
- Firmware offloads (ARP and ND offload, packet filter, keep-alive; [fw-offloads.md](fw-offloads.md)) let the chip answer or drop traffic without waking the host bus; they gain from bus sleep and are specified there.

## 7. Unload and reload

- When the poll thread ends (unload, or after failed polls) it wakes a sleeping chip before it exits (`cywfmBusSleepExit()`), so net80211's detach commands have already run through it and the shut-down commands of the bus layer (function 2 off, clock release, CPU halt on `sdiob`) find the chip awake. A wake that fails then is logged (`... for the shut-down`) and unload goes on.
- `mmcbr` (Pi 4, Zero 2 W) powers the chip off through `WL_ON` at unload; the next load starts from a cold chip and the engine is set up again.
- `sdiob` (Pi 5) keeps the chip powered over a reload; the load already sets KSO before the first backplane access when the bus layer says the chip stays warm (`cywfmKeepSdioOn()`, [pi5.md](pi5.md)), which also covers a chip left asleep by a crash or a failed wake.
- The tunables are read at each start of the poll thread: a change takes effect at the next load.

## 8. Settings and counters

| Name | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `hw.cywfm.bus_sleep` | loader tunable | 0 | 1: set the engine up and let the chip sleep when the bus is idle; 0: HT clock forced, nothing read or written |
| `hw.cywfm.bus_sleep_idle_ms` | loader tunable | 50 | idle time before a sleep, 0-10000 ms |
| `hw.cywfm.bus_sleep_check_ms` | loader tunable | 100 | asleep: wake the chip to look this often, 1-10000 ms |
| `hw.cywfm.bus_sleep_sr` | read-only | -1 | -1 not probed, 0 engine not there or set-up failed, 1 set up |
| `hw.cywfm.bus_asleep` | read-only | 0 | the chip is (or may be) asleep |
| `hw.cywfm.bus_sleeps` | read-only | 0 | sleeps the chip confirmed |
| `hw.cywfm.bus_wakes` | read-only | 0 | wakes that took |
| `hw.cywfm.bus_wake_timeouts` | read-only | 0 | wakes the chip did not answer |
| `hw.cywfm.bus_sleep_fails` | read-only | 0 | sleeps the chip did not confirm |

The defaults of idle and check time are a first guess; a default changes only after a board run. The latency per check interval is in section 9. The counters start from zero at each load.

## 9. Open points and probes for the board session

All with the owner's consent for the load, on each board, `hw.cywfm.bus_sleep=1` set in the loader (`kenv` before `kldload`).

- **P1** (section 2): does each chip have the engine? After the load: `sysctl hw.cywfm.bus_sleep_sr`; `dmesg | grep -E 'bus sleep|save/restore'` shows the PMU revision, where the PMU is, and the register read. Result: 1 on the Pi 4 and the Pi 5, 0 on the Zero 2 W.
- **P2**: does the chip still work with the set-up but without sleeping? Load with `bus_sleep_idle_ms=10000`, join, `ping -c 100`; then a scan and an `iperf3` run in both directions. With no traffic for longer than the idle time the chip sleeps, so `bus_sleeps` stays 0 only while traffic goes (the Pi 5 slept twice in the quiet seconds after the join).
- **P3** (section 4): what does a register access to a sleeping chip do on each controller? Indirectly: after a sleep (`bus_sleeps` > 0) the next look must succeed (`bus_wakes` grows with `bus_sleeps`, `bus_wake_timeouts` 0, no `polling stopped`). A failure shows its errno in the log line.
- **P4**: is the backplane window kept over a sleep? The module sets it again either way; to see whether that costs anything, compare `poll_us` of the first round after a wake with a normal round (debug log with `hw.cywfm.debug=1`). Not run.
- **P5** (section 5, Pi 4 and Zero 2 W only): does a sleeping chip raise the card interrupt when a frame arrives, and does it wake the chip at once? Load with `bus_sleep=1`, `card_intr=1`, `bus_sleep_check_ms=10000`; join, let it idle until `bus_asleep` reads 1, then `ping -c 100 -i 0.5` from another host towards the board. Expected: `card_intrs` and `bus_wakes` grow with the pings, ping times stay near the wake time, far below the 10 s check interval; no `bus_wake_timeouts`, no `Unexpected interrupt` in `dmesg`. Then the same with `card_intr=0` for comparison (answers bunched at the check interval).
- **P6** (section 5): traffic after a sleep: idle 30 min with the station joined, then `ping -c 100` from another host towards the board and `iperf3` towards the board; no `rx_seq_lost`, the link stays up, `bus_wake_timeouts` 0. Repeat with `bus_sleep_check_ms` at 10, 100 and 500 and note the ping times.
- **P7** (section 6): current drawn, if it can be measured, for the four combinations of `bus_sleep` and `pm`; otherwise the counters and `poll_us` only. Not measured.
- **P8** (section 7): 10 reload cycles with `bus_sleep=1`, each after at least one sleep; every load reaches `net80211`, every unload is clean. On the Pi 5 also a reload with the chip asleep at unload (`bus_asleep` 1 just before `kldunload`).

### What the boards show

All **[R]**.

- **Engine.** Pi 4 and Pi 5: found, `bus_sleep_sr` 1, chip common rev 51, PMU rev 27 in chip common, `save/restore engine set up: probe 1, register 0xf012c37`. Zero 2 W: not there. Chip common rev 49, caps `0x10400000/0x1e`, PMU rev 24 in chip common (above the limit of 17, so the revision test passes), register `0x508` reads 0: `save/restore engine not used: probe 2, register 0 (error 0)`, `bus sleep off`, `bus_sleep_sr` 0, and `bus_sleeps`, `bus_wakes`, `bus_wake_timeouts` and `bus_sleep_fails` stay 0 because the HT clock stays forced. P3 to P7 do not apply there.
- **Wake and sleep.** On the Pi 4 and the Pi 5 `bus_wakes` equals `bus_sleeps` (or is one fewer with the chip asleep at the reading), with `bus_wake_timeouts` 0 and `bus_sleep_fails` 0 and no `polling stopped`, also over a 30 min hold with about 15 000 sleeps (about 8 a second). 10 of 10 reload cycles reached `net80211` and unloaded clean on both boards, with the chip asleep at the unload on the Pi 4 in every cycle.
- **Card interrupt.** A sleeping CYW43455 raises the card interrupt when a frame arrives (Pi 4, `card_intr` 1, check interval 10 s: 100 of 100 pings, 3.4 ms average; [card-interrupt.md](card-interrupt.md)). On the Pi 5 there is no card interrupt on this bus layer.
- **Latency follows the check interval.** The average ping to an idle board is about 8 to 15 ms at 10 ms, 55 ms at 100 ms and 213 to 218 ms at 500 ms (maxima 23, 169 and 510 ms on the Pi 5), against 8.5 to 15.4 ms awake. No ping was lost at any interval and no wake timed out. Hence the defaults (idle 50 ms, check 100 ms) put the average ping to an idle board at 46 to 56 ms, and bus sleep stays off by default. TCP towards the board fell with the interval on the Pi 5 (24.0, 16.5 and 11.5 Mbit/s at 10, 100 and 500 ms).
- **Long interval without the card interrupt.** At a check interval of 10 s with `card_intr` 0 the Pi 4 answers pings only after waits of about a second (average 238 to 258 ms, maximum about 940 ms in the two loads read) at 11 to 22 polls a second. An earlier module answered none of 100 pings in that state, with about 1100 polls a second; that did not repeat and its cause is not known.

Open:

- P4: whether keeping the backplane window over a sleep costs anything.
- P7: the current drawn, for the four combinations of `bus_sleep` and `pm`.
- Whether bus sleep holds a burst for the time of a long check interval without loss (P6 ran with 0.5 s pings; a burst test was not run).
- On the Pi 5 the card interrupt and with it the long check interval do not exist.
