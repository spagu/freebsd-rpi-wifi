# Development

What you need to change the driver and test the change.

## Host tests

```
make test       # host tests; any machine with a C compiler
make coverage   # the same with line and branch coverage
make firmware   # fetch and verify the firmware files into firmware/
make package    # FreeBSD: the release archive in release/ (see release/README.md)
```

`make test` runs the C tests of the kernel-independent code, then the script tests. Both live in `tests/`: the C tests are `tests/test_<unit>.c`, listed with their sources at the top of `tests/Makefile`; the script tests are `tests/test_*.sh`. `tests/test_card_ps.ps1` is the Windows counterpart of `tests/test_card.sh` for `tools/prepare-card.ps1` and is not part of `make test`.

Code that does not need the kernel goes into its own file under `driver/` with a host test. The coverage rule: every file a change touches reaches 98 % of lines and branches in `make coverage` before the commit; when a few lines or branches are missing, take it to 100 %.

## Building the module on a board

Build on the board, from the sources of the commit under test:

```
git archive <commit> driver | ssh <board> 'mkdir -p <dir> && tar -xf - -C <dir>'
```

- `mmcbr` (the classic MMC stack, stock GENERIC kernel): `cd <dir>/driver && make CYWFM_BUS=mmcbr`. The Pi 4 needs `SYSDIR=<path to the 15.1 sources>/sys` as well; on the Zero 2 W plain `make` is enough.
- `sdiob` (a kernel built with `options MMCCAM`): `make CYWFM_BUS=sdiob`.
- On the Pi 5 set the date (`date -u`) before `make`.
- The root shell is `csh`: send scripts with `ssh <board> '/bin/sh -s' <<'EOF'`. Write `make` output to a file and read it with `grep` or `tail`; `make | head` kills the build.

A change to shared code has to compile for both bus layers.

## Directory layout

```
driver/   module sources; the Makefile picks the bus layer (CYWFM_BUS)
tests/    host tests of the kernel-independent code, and tests of the scripts
tools/    scripts for the boards: firmware, reload and self tests, the access point kit, card preparation
release/  the built module for cards prepared without a build on the board
man/      the manual page cywfm(4), mdoc
docs/     background, boards, sysctl reference, designs
patches/  proposed FreeBSD kernel patches
firmware/ firmware files under their upstream names, with licences
```

Design documents: [net80211-design.md](net80211-design.md), [multi-vap.md](multi-vap.md), [board-defaults.md](board-defaults.md), [kernel-stacks.md](kernel-stacks.md). `tools/fetch-firmware.sh` refuses a firmware file whose SHA-256 differs from `tools/firmware.list` ([firmware/README.md](../firmware/README.md)).

## Rules a change keeps

- Code style is `style(9)`; identifiers are camelCase with the prefix `cywfm`.
- Board differences go through the profiles in `driver/cywfm_board.c`, not through `#ifdef`.
- A default of a switch for one board is a field of that board's entry in `cywfmBoards[]`, resolved by `cywfmBoardTune()`; [board-defaults.md](board-defaults.md) has the rule and the check a default needs. `tests/test_board.c` covers it.
- Every step of `cywfmInit()` and the bring-up has a mirror step in `cywfmStop()`, and the stop works after a start that failed halfway.
- Nothing sleeps under a mutex. Nothing is logged in the hot path; messages are for errors and for `hw.cywfm.debug`.
- A new `hw.cywfm.*` switch is off by default until 20 loads on a board show that it helps. Document it in [sysctl.md](sysctl.md) and in `man/cywfm.4`.
- Every change to the driver raises `CYWFM_VERSION` in `driver/cywfm.c` above the version on `main` (`<x.y.z>-t<task>`).
- Radio regulation belongs to the firmware: the driver allows what the firmware allows and follows its events.

### Locks

The order is written at the top of `driver/cywfm_poll.c`: bus access owned by the poll thread, then `sc->pollMtx`, then `sc->reqMtx`; `sc->evMtx` and `sc->txMtx` are leaves, and so is `cywfmRecMtx` of the recovery (`driver/cywfm_recover.c`): it guards the recovery state (armed, noted, running, cancel, restarts, the fault text), lives as long as the module image like `cywfmLifeSx`, is never held with another lock or across a thread start, `cywfmStop()`, `cywfmStart()` or a notification, and the poll thread takes it only with no other lock held, after its last round. The sx locks sit above them: `cywfmLifeSx`, then `cywfmMonSx`, then `sc->pollMtx`. A new lock gets its scope and its place in that order written there before it is used.

The probe burst of `hw.cywfm.join_seq_burst` adds no lock and no task. It runs inside the join, in net80211's task, and waits for the end of its scan by polling every 10 ms with no lock held across the pause. Each poll takes `sc->evMtx` (is the event queue still open) and then the vap lock `cywfmWlSx` (does the station vap still exist, is it up), one after the other and never together. The scan state `sc->scanBusy` keeps its rule: whoever moves it to 0 does the cleanup.

The softc is static, but `cywfmInit()` creates its mutexes and the end of `cywfmStop()` destroys them. On `sdiob` the module can stay loaded without them (no card, a detach by `devctl`, a failed attach). A sysctl or task handler that takes one of those locks passes `cywfmLifeEnter()` first and `cywfmLifeExit()` when it no longer uses them: it gets `ENXIO` outside the state `UP`, and `cywfmStop()` waits for the handlers inside the gate. Handlers that only read static values need no gate. The state transitions are `cywfmLifeNext()` and `cywfmLifeErrno()` in `driver/cywfm_start.c`, tested in `tests/test_start.c`.

## On-board test scripts

Run them as root on the board, with the serial console attached; one person per board. A script that takes `wlan0` down runs detached (`nohup sh tools/<script> ... &`) when the board is reachable only over Wi-Fi.

- `tools/reload-test.sh`: loads and unloads the module N times and logs every step to a file flushed before the next step, so the log names the last step if the board stops. `CYWFM_STAGE`, `CYWFM_SCAN`, `CYWFM_NET` and `CYWFM_HOLD` pick how far each cycle goes. `CYWFM_CARD_INTR`, `CYWFM_F2_BLOCK` and `CYWFM_BUS_HS` set the tunable of that name, and `kenv -u` clears it when not given. `CYWFM_GATE=1` with `CYWFM_TCP=<host>` is the board gate of [board-defaults.md](board-defaults.md). `CYWFM_DEBUG` stays 1 (the module logs every command, so long runs give big logs and a load takes about 4 s for the firmware download); `CYWFM_DEBUG=0` turns it off. `CYWFM_RESTORE_BOOT=1` ends the run, also on INT, TERM or HUP, with the test module unloaded, the kenv values back, `/boot/modules/cywfm.ko` loaded and the network started. With `CYWFM_NET=1` or `CYWFM_RESTORE_BOOT=1` the script then waits up to `CYWFM_NET_WAIT` seconds (default 120) for an address on `wlan0`; if none comes it logs what it waited for and exits 1. `CYWFM_NET_REBOOT=1` runs `shutdown -r now` instead, for a board whose console you watch.
- `tools/irqfix-test.sh`: the same loop for the shared interrupt fix, with the same three variables. On the Pi 4 a run without `CYWFM_CARD_INTR` exercises the card interrupt, and `CYWFM_CARD_INTR=0` is the control.

Both save the kenv value of every `hw.cywfm.*` variable (set or unset) before the first load and restore it on every exit. The code is `tools/kenv-keep.sh`, sourced from the script's own directory: copy it with them, or they exit with status 2 before touching anything. `tests/test_reload_test.sh` covers this with stub commands.

- `tools/self-test.sh`: one run of the module as a Markdown report for an issue (`sh tools/self-test.sh -m driver/cywfm.ko > test.md`).
- `tools/board-report.sh`: what a board profile needs, read from the device tree.
- `tools/tcp-throughput.sh`: the TCP rate over `wlan0`, with `nc` and `dd` only. The board listens and the other machine connects with `tools/tcp-throughput-host.py`: `sh tools/tcp-throughput.sh -d to -n 5` on the board, then `python3 tools/tcp-throughput-host.py -d to -n 5 <board>` on the host; `-d from` for the other direction. It prints one line per run and the median, minimum and maximum in Mbit/s; a short or empty run is shown and left out, and `CYWFM_TCP_MIN` sets the least median for PASS. Port, bytes per run and waits are `CYWFM_TCP_*` (head of the script). It changes nothing on the board and leaves no listener. `tests/test_tcp_throughput.sh` runs both scripts against each other on the loopback.

Three checks share `tools/board-lib.sh` (copy it with `tools/kenv-keep.sh`). Each takes `wlan0` down and, at the end or after a failure or INT, TERM, HUP, puts the board back: test module unloaded, kenv values restored, `/boot/modules/cywfm.ko` loaded, network started; exit 1 if no address comes within `CYWFM_NET_WAIT`. They write no boot configuration, leave `hw.bcm2835.sdhci.pio_mode` alone, refuse a load with `card_guard` and `irq_fix` both 0, and mask MAC addresses, network names and keys in the log. `CYWFM_TUNE="name=value ..."` sets `hw.cywfm.<name>` before each load and removes it at the end. Host tests: `tests/test_unload_gate.sh`, `test_btc_mode.sh`, `test_first_join_delay.sh`, `test_sysctl_read.sh`; the C helper is built against a stub `sysctlbyname()`, so real errno values are for the board.

- `tools/sysctl-read.c`: calls `sysctlbyname()` on one OID in a loop and prints one line per outcome with its count (`ok` with the length, `ENXIO`, `ENOENT`, `ENOMEM`, `EPERM`, other errno), since `sysctl(8)` prints nothing when a read fails. Build on the board with `cc -O2 -o sysctl-read tools/sysctl-read.c`; the scripts build it themselves when only the source sits next to them. Buffer size, size probe, write and the unload-window marker are options (head of the file).
- `tools/unload-gate-test.sh [cycles]`: unload and load N times with `CYWFM_READERS` (default 4) readers on `CYWFM_READ` (`chip_state`, `btc_mode`, or `fw_get` written with `CYWFM_FW_VAR`, default `counters/x`). Per cycle it logs the `kldunload` return code and duration, the outcomes inside and outside the unload window, and new `panic` lines. A cycle passes when the unload returns 0, every result is in `CYWFM_ALLOW` and no panic line is new.
- `tools/btc-mode-test.sh [loads]`: per load, `hw.cywfm.btc_mode` against `fw_get=btc_mode/x`, `ctl_calls` per read and per size probe, the OID absent from the listings, a non-root read refused; then a load with `stop_after=firmware` must read -1 and log nothing. The summary counts each check over the loads.
- `tools/first-join-delay.sh [loads per delay]`: with `CYWFM_WPA=<wpa_supplicant.conf>` (outside the repository). Per load it creates `wlan0` (country `CYWFM_COUNTRY`, default GB), waits one of `CYWFM_DELAYS` (default `2 8 30`), starts `wpa_supplicant`, and records whether the first join attempt succeeded (`tools/join-summary.sh` and `join-count.awk` must sit next to it), the seconds to `COMPLETED` and to an address, and the counters in `CYWFM_JOIN_VARS`. The summary gives counts over denominators and a median per delay.

The gate for a change is load, bring-up to the stage the change adds, the new function, unload, in a loop, with zero panics, hangs and restarts. Report the result as a count over a denominator, and name what was only compiled.

Both loop scripts write one `join-summary:` line per cycle to their log, after the unload, from the syslog (`/var/log/messages`, or `CYWFM_SYSLOG`) read from the line count taken before the `kldload`. `sh tools/join-count.sh -l LOG...` counts these lines.

```
join-summary: start=<time> version=0.22.2-t78 first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3
```

`first` is the result of the first join of the load (`ok`, `auth-timeout`, `auth-noack`, `assoc-timeout`, `assoc-noack`, `other`, `cut`, `none`); `ok_attempt` is the first success (`-` when none) and `ok_secs` the seconds from `wlan0 created` to it. The line holds no SSID, MAC or LAN address.

## Access point runs with the test kit

`tools/hostap-test.sh ap|sta|home [options]` drives the boards of an access point run: `ap` is the access point board, `sta` the client, `home` brings a board back to the home network. The plan, with the pass criteria of each row, is [hostap-test-plan.md](hostap-test-plan.md). The kit is `hostap-test.sh` and the `tools/hostap-*.sh` files it reads; its host tests run on the stub commands of `tests/hostap_stubs.sh` (`tests/test_hostap_*.sh`). Run the access point first, then the client within its watch time.

Options are listed by `tools/hostap-test.sh` without arguments: module (`-m`, `-k`), country, SSID and channel, security and its configuration (`-S`, `-f`, `-W`), scenarios (`-X kick|starts|vapcycle|ping300|scan`, `-n`), hidden SSID (`-H`), the least share of pings answered (`-P`), debug output (`-D`), and a once-only tag with a dead-man time (`-g`, `-G`; a reused tag is refused and the kit removes nothing). The scenarios are described in the test plan.

Rules the kit encodes, each with a `lesson ...` case in `tests/test_hostap_scen.sh`:

- Count scans by `hw.cywfm.scans`, not by "scan N ended" lines; the counter counts escan requests, so one `ifconfig wlan0 up scan` reads +4 or +5.
- Read new kernel lines from the syslog file by byte offset, never with `dmesg | tail`.
- `hostapd` needs `wlan_xauth` loaded and the channel set before every start, also after a vap re-create.
- The passphrase comes from `CYWFM_PSK`, goes only into the mode 600 file and is masked in every line; MAC addresses are masked.
- After a run with `-g` the guard leaves its `daemon` wrapper and its `sleep` running (known defect); stop them by hand.

## Reporting a run

Run `sh tools/board-report.sh -d dump.txt > report.md`, then, when it names a profile, `sh tools/self-test.sh -m driver/cywfm.ko > test.md`, and open an issue with the "Board report" template. Neither file holds a network name, passphrase, MAC or IP address; mask them in any other log before you share it. In a run record give the module version, the board, the FreeBSD version, the count over its denominator, and for every claim whether it was measured, read in the source, or only compiled.
