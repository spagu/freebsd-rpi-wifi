# Development

How to change the driver and test the change. The driver is built and tested on FreeBSD 15.1.

## Host tests

```
make test       # host tests; any machine with a C compiler
make coverage   # the same with line and branch coverage
make firmware   # fetch and verify the firmware files into firmware/
make package    # FreeBSD: the release archive (see release/README.md)
```

`make test` runs the C tests of the kernel-independent code (`tests/test_<unit>.c`, listed with their sources at the top of `tests/Makefile`), then the script tests (`tests/test_*.sh`). `tests/test_card_ps.ps1` tests `tools/prepare-card.ps1` on Windows and is not part of `make test`. Script tests keep their files in their own `mktemp` directory and must pass with several `make test` running at once: a stub that stands for a wait has to wait for the event the script checks, not return at once.

Code that does not need the kernel goes into its own file under `driver/` with a host test. Every file a change touches reaches 98 % of lines and branches in `make coverage` before the commit.

## Building the module on a board

Build on the board, from the sources of the commit under test, against the kernel sources of the release the board runs:

```
git archive <commit> driver | ssh <board> 'mkdir -p <dir> && tar -xf - -C <dir>'
```

- `mmcbr` (classic MMC stack, stock GENERIC kernel): `cd <dir>/driver && make CYWFM_BUS=mmcbr`. The Pi 4 also needs `SYSDIR=<kernel sources>/sys`; the Zero 2 W needs plain `make`.
- `sdiob` (a kernel built with `options MMCCAM`): `make CYWFM_BUS=sdiob`.
- On the Pi 5 set the date (`date -u`) before `make`.
- The root shell is `csh`: send scripts with `ssh <board> '/bin/sh -s' <<'EOF'`. Write `make` output to a file; `make | head` kills the build.

A change to shared code has to compile for both bus layers.

## Layout

`driver/` holds the module sources (the Makefile picks the bus layer), `tests/` the host tests, `tools/` the board scripts, `release/` the built module, `man/` the manual page, `firmware/` the firmware files with licences (`tools/fetch-firmware.sh` refuses one whose SHA-256 differs from `tools/firmware.list`). Designs: [net80211-design.md](net80211-design.md), [multi-vap.md](multi-vap.md), [wpa3-sae.md](wpa3-sae.md) (step plan and board procedure: [wpa3-sae-plan.md](wpa3-sae-plan.md)), [board-defaults.md](board-defaults.md), [kernel-stacks.md](kernel-stacks.md).

## Rules a change keeps

- Code style is `style(9)`; identifiers are camelCase with the prefix `cywfm`.
- Board differences go through the profiles in `driver/cywfm_board.c`, not through `#ifdef`. A default of a switch for one board is a field of that board's entry in `cywfmBoards[]`, resolved by `cywfmBoardTune()`; [board-defaults.md](board-defaults.md) has the rule and the check a default needs. `tests/test_board.c` covers it. On a board without a profile, GPIO 48-53 are freed only when `cywfmCardPinsFreeable()` (`driver/cywfm_cardpins.c`, `tests/test_cardpins.c`) agrees.
- Every step of `cywfmInit()` and the bring-up has a mirror step in `cywfmStop()`, and the stop works after a start that failed halfway.
- Nothing sleeps under a mutex. Nothing is logged in the hot path; messages are for errors and for `hw.cywfm.debug`.
- A new `hw.cywfm.*` switch is off by default until 20 loads on a board show that it helps. Document it in [sysctl.md](sysctl.md) and in `man/cywfm.4`.
- Every change to the driver raises `CYWFM_VERSION` in `driver/cywfm.c` above the version on `main` (`<x.y.z>-t<task>`).
- Radio regulation belongs to the firmware: the driver allows what the firmware allows.

### Locks

The order is written at the top of `driver/cywfm_poll.c`: bus access owned by the poll thread, then `sc->pollMtx`, then `sc->reqMtx`; `sc->evMtx` and `sc->txMtx` are leaves, and so is `cywfmRecMtx` of the recovery (`driver/cywfm_recover.c`): it guards the recovery state (armed, noted, running, cancel, restarts, the fault text), lives as long as the module image like `cywfmLifeSx`, is never held with another lock or across a thread start, `cywfmStop()`, `cywfmStart()` or a notification, and the poll thread takes it only with no other lock held, after its last round. `cywfmWlIoMtx` (`driver/cywfm_wlan.c`) is a leaf too: it guards the ioctl gate of the vaps (`driver/cywfm_wlgate.c`, `tests/test_wlgate.c`) and lives as long as the module image (`MTX_SYSINIT`), because an ioctl thread that read `if_ioctl` before `if_dead()` can still take it after the detach. The ioctl wrapper in `driver/cywfm_keys.c` enters and leaves the gate with no driver lock held (it can be called under a kernel sx, for example in `if_addmulti`), and `cywfmWlVapDelete()` closes it as its first step and waits for the calls inside with `msleep()` on `cywfmWlIoMtx` itself, again with no driver lock held; the wait has no bound and logs one line after 5 s. The wait runs under `ifnet_detach_sxlock` held exclusive (`net/if_clone.c`), so nothing inside the gate may take `ifnet_detach_sxlock`, and an unbounded wait blocks every `if_detach` and vmove in the system meanwhile. The poll thread never takes it. `cywfmSaeMtx` (`driver/cywfm_sae.c`) is a leaf too: it guards the state machine, the copy of the join, the record ring, the sequence number and the in-flight flag of external SAE (`driver/cywfm_wlsae.h`, `tests/test_wlsae.c`), lives as long as the module image (`MTX_SYSINIT`) and is never held with another driver lock, nor across a firmware command, `copyin()`, `copyout()`, `malloc()` or `rt_ieee80211msg()`. Its only sleep is `msleep()` on itself in `cywfmSaeLeave()`, which waits (at most `ctl_timeout_ms` plus 100 ms) for a command of the feature in flight. The event task, the ioctl wrapper (inside the vap gate), net80211's task (arming at a join, the leave) and `cywfmSaeReset()` / `cywfmSaeStop()` take it; the poll thread never does. The sx locks sit above them: `cywfmLifeSx`, then `cywfmMonSx`, then `sc->pollMtx`. A new lock gets its scope and its place in that order written there before it is used.

The probe burst of `hw.cywfm.join_seq_burst` adds no lock and no task. It runs inside the join, in net80211's task, and polls every 10 ms for the end of its scan with no lock held across the pause. Each poll takes `sc->evMtx` (is the event queue still open) and then the vap lock `cywfmWlSx` (does the station vap still exist, is it up), one after the other and never together. The busy flag `sc->scanBusy` holds the scan number of the scan that owns it (0 is free), and whoever moves it to 0 from that number does the cleanup.

`driver/cywfm_giogpio.c` calls a foreign controller's gpio methods under the bus topology lock (Giant on 15.1) and holds none of the module's own locks there; it keeps no device pointer and runs its waits outside the lock.

The softc is static, but `cywfmInit()` creates its mutexes and the end of `cywfmStop()` destroys them. On `sdiob` the module can stay loaded without them (no card, a detach by `devctl`, a failed attach). A sysctl or task handler that takes one of those locks passes `cywfmLifeEnter()` first and `cywfmLifeExit()` when it no longer uses them: it gets `ENXIO` outside the state `UP`, and `cywfmStop()` waits for the handlers inside the gate. Handlers that only read static values need no gate. `cywfmLifeNext()` and `cywfmLifeErrno()` in `driver/cywfm_start.c` hold the state transitions (`tests/test_start.c`).

## On-board test scripts

Run them as root on the board, with the serial console attached, one person per board. Run a script that takes `wlan0` down detached (`nohup sh tools/<script> ... &`) when the board is reachable only over Wi-Fi.

- `tools/reload-test.sh`: loads and unloads the module N times and logs every step to a file flushed before the next step, so the log names the last step if the board stops. `CYWFM_STAGE`, `CYWFM_SCAN`, `CYWFM_NET` and `CYWFM_HOLD` pick how far each cycle goes; `CYWFM_CARD_INTR`, `CYWFM_F2_BLOCK` and `CYWFM_BUS_HS` set the tunable of that name. With `CYWFM_NET=1` each cycle logs a `counters:` line, `scan_busy` and `scan_join_cancels` among them. `CYWFM_GATE=1` with `CYWFM_TCP=<host>` is the gate of [board-defaults.md](board-defaults.md). `CYWFM_DEBUG` stays 1, so logs are big. `CYWFM_RESTORE_BOOT=1` ends the run, also on INT, TERM or HUP, with the test module unloaded, the kenv values back, `/boot/modules/cywfm.ko` loaded and the network started; the script then waits up to `CYWFM_NET_WAIT` seconds (default 120) for an address on `wlan0` and exits 1 if none comes.
- `tools/irqfix-test.sh`: the same loop for the shared interrupt fix; `CYWFM_CARD_INTR=0` is the control on the Pi 4.

Both save every `hw.cywfm.*` kenv value before the first load and restore it on every exit, through `tools/kenv-keep.sh` in the script's own directory: copy it with them, or they exit with status 2 before touching anything. `tests/test_reload_test.sh` covers this with stub commands.

- `tools/self-test.sh`: one run of the module as a Markdown report for an issue.
- `tools/board-report.sh`: what a board profile needs, read from the device tree.
- `tools/tcp-throughput.sh`: the TCP rate over `wlan0`, with `nc` and `dd` only. The board listens, the other machine connects with `tools/tcp-throughput-host.py`: `sh tools/tcp-throughput.sh -d to -n 5` on the board, then `python3 tools/tcp-throughput-host.py -d to -n 5 <board>` on the host; `-d from` for the other direction. It prints each run and the median, minimum and maximum in Mbit/s; `-s SEC` runs for a time and adds a `tx-class:` line. `tests/test_tcp_throughput.sh` runs both scripts against each other on the loopback.
- `tools/rf-survey.sh scan|monitor`: a signal survey of the Wi-Fi channels. `scan` runs `CYWFM_SCANS` scans (default 3) and prints, per channel and per network, the number of BSS and the strongest and median signal; it leaves `wlan0` as it found it and starts no scan while `wlan0` is associated, unless `CYWFM_SCAN_FORCE=1`. `monitor` loads the module with `hw.cywfm.monitor=1`, stays `CYWFM_DWELL` seconds (default 10) on each channel of `CYWFM_CHANNELS` (`2g`, `5g` or numbers; 5 GHz on the Pi 4 and Pi 5 only) with `tcpdump -e`, and prints a histogram of the radiotap signal per channel, in bins of `CYWFM_BIN` dBm. The monitor run takes the Wi-Fi link away and refuses to start without `CYWFM_LINK_LOSS_OK=1`; it restores the boot module and the network like the other loop scripts and needs `board-lib.sh`, `kenv-keep.sh` and `rf-survey.awk` next to it. `CYWFM_CSV=<file>` writes a CSV. Names are masked unless `CYWFM_SHOW_NAMES=1`, no address is printed, and the output says the values are not calibrated. `parse-scan` and `parse-mon` read saved text, so the parsers run on a host. `tests/test_rf_survey.sh` covers them on samples in `tests/fixtures/rf-survey-*` and the live commands on stub commands; the real `ifconfig` and `tcpdump` output is not checked.

Five checks share `tools/board-lib.sh` (`blSync`, `blPanicCheck`, `blJoinStop`; copy it with `tools/kenv-keep.sh`). Each takes `wlan0` down and puts the board back at the end, after a failure or on INT, TERM, HUP. They write no boot configuration, leave `hw.bcm2835.sdhci.pio_mode` alone, refuse a load with `card_guard` and `irq_fix` both 0, and mask MAC addresses, network names and keys in the log. `CYWFM_TUNE="name=value ..."` sets `hw.cywfm.<name>` for the run. Host tests: `tests/test_unload_gate.sh`, `test_btc_mode.sh`, `test_first_join_delay.sh`, `test_sysctl_read.sh`, `test_teardown_race.sh`, `test_sae_test.sh`; real errno values are for the board.

- `tools/sae-probe.c`: the userland end of the private requests of external SAE (`driver/cywfm_extauth.h`), built on the board with `cc -I driver -o sae-probe tools/sae-probe.c`; subcommands `caps`, `listen`, `join ... fail|badcommit|hold`, `tx` (see [wpa3-sae-plan.md](wpa3-sae-plan.md)). It masks the BSSID to its last two bytes and never prints the SSID. There is no host test: it needs the net80211 headers.
- `tools/sysctl-read.c`: calls `sysctlbyname()` on one OID in a loop and prints one line per outcome with its count (`ok`, `ENXIO`, `ENOENT`, `ENOMEM`, `EPERM`, other errno), since `sysctl(8)` prints nothing when a read fails. The scripts build it with `cc -O2` when only the source sits next to them.
- `tools/unload-gate-test.sh [cycles]`: unload and load N times with `CYWFM_READERS` (default 4) readers on `CYWFM_READ` (`chip_state`, `btc_mode` or `fw_get`). A cycle passes when the unload returns 0, every result is in `CYWFM_ALLOW` and no panic line is new.
- `tools/btc-mode-test.sh [loads]`: per load, `hw.cywfm.btc_mode` against `fw_get=btc_mode/x`, a non-root read refused, and `-1` after a load with `stop_after=firmware`; it also creates, sets the country and brings `wlan0` up, and has `equalcreate`.
- `tools/first-join-delay.sh [loads per delay]`: with `CYWFM_WPA=<wpa_supplicant.conf>` (outside the repository; without a `ctrl_interface=` line it refuses to start, exit 2). Per load it creates `wlan0`, waits one of `CYWFM_DELAYS` (default `2 8 30`), starts `wpa_supplicant` and records whether the first join succeeded and the seconds to an address; it waits for `wpa_supplicant` and `dhclient` before the destroy and compares `scan_busy` with the busy lines; the summary gives counts over denominators and a median per delay. `tools/join-summary.sh` and `join-count.awk` must sit next to it.
- `tools/sae-test.sh [cycles]`: the WPA3-SAE board steps of [wpa3-sae-plan.md](wpa3-sae-plan.md) on one board, with `CYWFM_SAE_BOARD=pi4|pi5|zero2w`. Default steps are `P1 P2 P3 B1 B2` on the Pi 4 and `B1 B2` on the others: `CYWFM_SAE_BOARD=pi4 nohup sh tools/sae-test.sh 20 &`. B1 and B2 run `tools/reload-test.sh` for the cycles, so that script, `join-summary.sh`, `join-count.awk` and `sae-probe` (`cc -I driver -o sae-probe tools/sae-probe.c`) sit next to it. A B1 or B2 cycle counts as joined when its `join-summary:` line has a success or it had an address on `wlan0`. The summary gives each check as passed over run and each step as PASS, PARTIAL or FAIL; the exit codes are at the top of the script. The `event_msgs_ext` write of P2 runs only with `CYWFM_SAE_P2_WRITE=1`, because it may halt the firmware. B3 to B5 need a WPA3 access point and refuse to start without `CYWFM_SAE_AP=1`, `CYWFM_SAE_SSID` and `CYWFM_SAE_BSSID`.

The gate for a change is load, bring-up to the stage the change adds, the new function, unload, in a loop, with zero panics, hangs and restarts. Report the result as a count over a denominator, and name what was only compiled.

- `tools/teardown-race-test.sh`: with `CYWFM_WPA`; modes R, W, S from `CYWFM_RACE_MODES`; counts joins, destroys with code 0, hangs (`CYWFM_DESTROY_LIMIT`), Fatal/panic lines, restarts and `vap_delete_waits`/`ioctl_refused`; the log in `/var/tmp` is synced after each step; `-p` after a restart; `CYWFM_REQUIRE_DUMP=1` refuses to start without a dump device. Host tests: `tests/test_wlgate.c`, `tests/test_teardown_race.sh`.

The loop scripts write one `join-summary:` line per cycle to their log, ending in `busy=N`, after the unload, from the syslog lines written since the mark (inode and line count) taken before the `kldload`. When `newsyslog` turned the syslog over in the cycle, the rest of the rotated file (`messages.0`, also compressed) is read first and the cycle logs a `syslog rotated` line. `sh tools/join-count.sh -l LOG...` counts them. The line holds no SSID, MAC or LAN address.

```
join-summary: start=<time> version=0.22.2-t78 first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3
```

## Access point runs

`tools/hostap-test.sh ap|sta|home [options]` drives the boards of an access point run: `ap` is the access point board, `sta` the client, `home` brings a board back to the home network. Pass criteria and scenarios are in [hostap-test-plan.md](hostap-test-plan.md). Host tests: `tests/test_hostap_*.sh`, on the stub commands of `tests/hostap_stubs.sh`. Run the access point first, then the client within its watch time.

Rules the kit encodes, each a `lesson ...` case in `tests/test_hostap_scen.sh`: count scans by `hw.cywfm.scans`, not by "scan N ended" lines (one `ifconfig wlan0 up scan` reads +4 or +5); read new kernel lines from the syslog file by byte offset, never with `dmesg | tail`; load `wlan_xauth` and set the channel before every `hostapd` start, also after a vap re-create; take the passphrase from `CYWFM_PSK`, into a mode 600 file, masked in every line. After a run with `-g` the guard leaves its `daemon` wrapper and `sleep` running (known defect); stop them by hand.

## Reporting a run

Run `sh tools/board-report.sh -d dump.txt > report.md`, then, when it names a profile, `sh tools/self-test.sh -m driver/cywfm.ko > test.md`, and open an issue with the "Board report" template. In a run record give the module version, the board, the FreeBSD version, the count over its denominator, and for every claim whether it was measured, read in the source, or only compiled.
