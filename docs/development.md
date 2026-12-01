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
driver/   kernel module sources (cywfm); the Makefile picks the bus layer (CYWFM_BUS)
tests/    host tests of the kernel-independent code, and tests of the scripts
tools/    scripts for the boards: firmware fetch, reload and self tests, the access point kit,
          card preparation (prepare-card.sh, prepare-card.ps1), serial-run.py for a board reached over its console
release/  the built module for cards prepared without a build on the board
man/      the manual page cywfm(4), mdoc; `make install-man`
docs/     background, boards, sysctl reference, designs
patches/  proposed FreeBSD kernel patches
firmware/ firmware files under their upstream names, with licences
```

Firmware files come from `RPi-Distro/firmware-nonfree` at a fixed commit. `tools/fetch-firmware.sh` copies them under the names the module asks for and refuses a file whose SHA-256 differs from `tools/firmware.list`; `tests/test_firmware.sh` checks the kept files against the list ([firmware/README.md](../firmware/README.md)).

## Rules a change keeps

- Code style is `style(9)`; identifiers are camelCase with the prefix `cywfm`.
- Board differences go through the profiles in `driver/cywfm_board.c`, not through `#ifdef`.
- A default of a switch for one board is a field of that board's entry in `cywfmBoards[]`: `cardIntrOn`, `f2BlockOn` and `busHsOn` say what `-1` means for `hw.cywfm.card_intr`, `f2_block` and `bus_hs`. To switch one off for a board, set its field false (delete the line) and change the matching check in `tests/test_board.c`. `cywfmBoardTune()` resolves a value: 0 off, any other value on, `-1` the profile's field, and only on a bus layer with `boardTune` true in its `cywfmBusOps` (`mmcbr`); on `sdiob` a `-1` is off. Today the only field set is `cardIntrOn` of the Pi 4 Model B entry; `f2_block` and `bus_hs` on any board and `card_intr` on the Zero 2 W stay off until measured on the current module. A board not listed gets the last entry, which has the Pi 4's hardware and no default on. No lock is involved: the profile table is `const` and is read during bring-up before the poll thread exists. `tests/test_board.c` covers the resolution.
- Every step of `cywfmInit()` and the bring-up has a mirror step in `cywfmStop()`, and the stop works after a start that failed halfway.
- Nothing sleeps under a mutex. Nothing is logged in the hot path; messages are for errors and for `hw.cywfm.debug`.
- A new `hw.cywfm.*` switch is off by default until 20 loads on a board show that it helps. Document it in [sysctl.md](sysctl.md) and in `man/cywfm.4`.
- Every change to the driver raises `CYWFM_VERSION` in `driver/cywfm.c` above the version on `main` (`<x.y.z>-t<task>`).
- Radio regulation belongs to the firmware: the driver allows what the firmware allows and follows its events.

### Locks

The order is written at the top of `driver/cywfm_poll.c`: bus access owned by the poll thread, then `sc->pollMtx`, then `sc->reqMtx`; `sc->evMtx` and `sc->txMtx` are leaves. The sx locks sit above them: `cywfmLifeSx`, then `cywfmMonSx`, then `sc->pollMtx`. A new lock gets its scope and its place in that order written there before it is used.

The softc is static, but `cywfmInit()` creates its mutexes and the end of `cywfmStop()` destroys them. On `sdiob` the module can stay loaded without them (no card, a detach by `devctl`, a failed attach). A sysctl or task handler that takes one of those locks passes `cywfmLifeEnter()` first and `cywfmLifeExit()` when it no longer uses them: it gets `ENXIO` outside the state `UP`, and `cywfmStop()` waits for the handlers inside the gate. Handlers that only read static values need no gate. The state transitions are `cywfmLifeNext()` and `cywfmLifeErrno()` in `driver/cywfm_start.c`, tested in `tests/test_start.c`.

## On-board test scripts

Run them as root on the board, with the serial console attached; one agent or person per board.

- `tools/reload-test.sh`: loads and unloads the module N times and logs every step to a file flushed before the next step, so the log names the last step if the board stops. The environment variables at the top of the script (`CYWFM_STAGE`, `CYWFM_SCAN`, `CYWFM_NET`, `CYWFM_HOLD`) pick how far each cycle goes.
  `CYWFM_CARD_INTR`, `CYWFM_F2_BLOCK` and `CYWFM_BUS_HS` set the loader tunable of that name before each load and remove it with `kenv -u` when not given, so a run with none of them tests the board profile's defaults and all three at 0 is the control. `CYWFM_TCP=<host>` runs `iperf3` both ways in each cycle (with `CYWFM_NET=1`). `CYWFM_GATE=1` is the board gate: it refuses to start without `CYWFM_TCP` and `iperf3`, wants stage `net80211`, and ends with loads passed of loads run and the median, lowest and highest TCP rate per direction. Each cycle then logs one `state:` line with the tunables read back and the card interrupt, block mode, bus speed, flow control and bus error counters. `tests/test_reload_test.sh` covers it with stub commands.
- `tools/irqfix-test.sh`: the same loop for the shared interrupt fix; it takes the same three variables.
- `tools/self-test.sh`: one run of the module as a Markdown report for an issue (`sh tools/self-test.sh -m driver/cywfm.ko > test.md`).
- `tools/board-report.sh`: what a board profile needs, read from the device tree.

The gate for a task is load, bring-up to the stage the task adds, the new function, unload, in a loop, with zero panics, hangs and restarts. Report the result as a count over a denominator, and name what was only compiled.

Both loop scripts write one `join-summary:` line per cycle to their log, after the unload. The facts come from the syslog (`/var/log/messages`, or the file in `CYWFM_SYSLOG`), read from the line count taken before the `kldload`; `tools/join-count.awk` classifies the lines and `tools/join-summary.sh` is the shell part both scripts source. `sh tools/join-count.sh -l LOG...` counts these lines from a log.

```
join-summary: start=Nov_29_00:20:00 version=0.22.2-t78 first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3
```

`first` is the result of the first join of the load (`ok`, `auth-timeout`, `auth-noack`, `assoc-timeout`, `assoc-noack`, `other`, `cut`, `none`); `attempts` counts all join attempts of the load, `ok_attempt` is the first success (`-` when none) and `ok_secs` the seconds from `wlan0 created` to it. The line holds no SSID, MAC or LAN address.

## Access point runs with the test kit

`tools/hostap-test.sh ap|sta|home [options]` drives the boards of an access point run: `ap` is the access point board, `sta` the client, `home` brings a board back to the home network. The plan, with the pass criteria of each row, is [hostap-test-plan.md](hostap-test-plan.md). The kit is `hostap-test.sh` and the `tools/hostap-*.sh` files it reads; its host tests run on the stub commands of `tests/hostap_stubs.sh` (`tests/test_hostap_*.sh`). Run the access point first, then the client within its watch time.

| option | role | meaning |
|---|---|---|
| `-m file [-k]` | all | module to load; `-k` leaves it loaded |
| `-c country`, `-s ssid`, `-C channel` | ap, sta | country (GB in tests), network name, channel |
| `-S open\|wep\|wpa`, `-f file`, `-W variant` | ap, sta | security, its configuration file, or a named variant written with mode 600 |
| `-t s`, `-j n` | ap, sta | how long the access point waits for a station; how many joins the client makes |
| `-X scenario [-n n]` | ap, sta | `kick`, `starts`, `vapcycle`, `ping300`, `scan` (details in the test plan) |
| `-H` | ap | hide the SSID with `ifconfig wlan0 hidessid` |
| `-N` | ap, with `-X vapcycle` | no client station |
| `-w s` | ap | keep the BSS up that long after the scenario |
| `-P pct` | ap, sta | the least share of pings that must be answered (default 100) |
| `-g tag [-G s]` | ap, sta | a tag usable once, and the dead-man time; a reused tag is refused and the kit removes nothing |
| `-D [-D]` | ap, sta | keep the `hostapd` and `wpa_supplicant` debug output of this run (truncated at the start); a second `-D` runs `hostapd` at `-dd` |

Rules the kit encodes, each with a `lesson ...` case in `tests/test_hostap_scen.sh`:

- Count scans by `hw.cywfm.scans`, not by "scan N ended" lines; the counter counts escan requests, so one `ifconfig wlan0 up scan` reads +4 or +5.
- Read new kernel lines through `dnew` (a byte offset into the syslog file, the `dmesg` ring only as a fallback), never `dmesg | tail`.
- `hostapd` needs `wlan_xauth` loaded and the channel set before every start, also after a vap re-create.
- The base `wpa_supplicant` has no `-f`; the kit runs it with `-dd -t`.
- devd is stopped only for runs with a static test address; a DHCP run and the way home never stop it.
- Hide the SSID with `hidessid`, not with `ignore_broadcast_ssid`, which the `bsd` driver of hostapd does not pass on.
- A tag is refused when its `.dead` or `.done` file exists. `timeout(1)` is not used: it waits for every descendant, devd and hostapd included.
- The passphrase comes from `CYWFM_PSK`, goes only into the mode 600 file and is masked in every line; MAC addresses are masked.
- A start with no `BSS started` line prints the interface flags, status, channel, `ap_up_retries` and the gate counters; `-X vapcycle` prints `chan_table_writes` and `chan_table_moves` per cycle and in total.
- Known defect: after a run with `-g` the guard leaves its `daemon` wrapper and its `sleep` running; stop them by hand.
- `ap_kicks` counts every removal sent, hostapd's own after a failed handshake too; compare it with the `station removed` lines.

## Reporting a run

Run `sh tools/board-report.sh -d dump.txt > report.md`, then, when it names a profile, `sh tools/self-test.sh -m driver/cywfm.ko > test.md`, and open an issue with the "Board report" template. Neither file holds a network name, passphrase, MAC or IP address; mask them in any other log before you share it. In a run record give the module version, the board, the FreeBSD version, the count over its denominator, and for every claim whether it was measured, read in the source, or only compiled.
