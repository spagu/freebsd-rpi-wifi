# Development

## Tests

```
make test       # host tests; any machine with a C compiler
make coverage   # the same with line and branch coverage
make firmware   # fetch and verify the firmware files into firmware/
make package    # FreeBSD: the release archive in release/ (see release/README.md)
```

`make test` runs the C tests of the kernel-independent code in `tests/`, then the script tests. The top of `tests/Makefile` lists every C test with its sources.
C tests:

- `test_wlaplive`: table-tests `cywfmWlApLive()` in `driver/cywfm_wlaplive.c`, which decides which request on a running BSS the firmware takes live; `hidessid` counts as `closednet`.
- `test_wlapcfg` also runs `tests/test_wlapcfg4.c`: the start gate of `driver/cywfm_wlapgate.c`. It allows no start with the vap's interface down and no open restart of a BSS that ran with security until the interface has been down ([hostap-net80211.md](hostap-net80211.md) section 1.5). 100 % of lines and branches. Written after the run of 2026-11-30; compiled for `mmcbr` and `sdiob` on the Pi 4 and measured there in run ap5; not run on the Zero 2 W.
- `test_wlapcfg` also runs `tests/test_wlapcfg5.c`: `cywfmWlApGateRetry()` of `driver/cywfm_wlapgate.c` input by input, and a small model of the 15.1 rules: an up starts a vap only from INIT, a down's INIT is discarded while a start's SCAN is queued, and net80211's task queue runs in order. The model drives the gate and the retry through the normal first start, the up lost as in run ap6, the up before a queued INIT, bursts of downs and ups, the `hostapd` stop of section 1.5, and a vap destroy, unload or suspend while the check is queued ([hostap-net80211.md](hostap-net80211.md) section 1.6). 100 % of lines and branches; kernel side not compiled.
- `test_wlreqie`: tests `driver/cywfm_wlreqie.c`.
  - It finds the RSN or WPA element of a station's association request (`assoc_req_ies`) after the fixed fields of an association, of a reassociation or none.
  - It passes over WMM and too short elements, and handles a request cut by the driver's buffer.
  - It compares the element with the one the join gave: same, only the RSN capabilities differ, other bytes or the length differ, a PMKID list, no capabilities field, malformed. The WPA vendor element is compared as bytes.
  - It names every kind.
  - 100 % of lines and branches. Kernel side compiled for `mmcbr` and `sdiob` on the Pi 4 in `0.22.2-t78` (0 errors, 0 warnings), not run ([net80211-design.md](net80211-design.md#the-element-in-the-request-and-in-message-2-of-4-run-ap6)).
- `test_wlkey`: covers `cywfmWlRsnFields()` (the AKM and the capabilities with their offset), which `cywfmWlRsnSecurity()` now uses. `tests/test_wlkey.c` also checks that `cywfmWlIe()` gives length 0 for a join without a handshake, so an open or WEP join clears the firmware's `wpaie`.
- `test_wlchan`: tests `cywfmWlChanTableCmp()` (a country's channel table against net80211's) and its names. A table counts as unchanged; as the same channels with new values; as channels added or removed after the kept ones; or as channels added, removed or moved. The identity is masked as net80211's lookups mask it, and `testTableCountry()` replays the US and GB tables of a create on the Pi 4: firmware and `regdomain.xml` tables, `DFS` and `PASSIVE` marks as values, a repeated request with nothing to write.
  - `test_wlkey` and `test_wlchan` are both at 100 % of lines and branches. Kernel side compiled in `0.22.2-t78`; the identity-mask change is not compiled ([net80211-design.md](net80211-design.md) section 8, [hostap-net80211.md](hostap-net80211.md) section 1.2).
- `test_data` covers `cywfmDataEapolKeyName()`; `test_fwprobe` covers the start length of a variable read.
- `test_monframe`: tests `driver/cywfm_monframe.c`, `driver/cywfm_monhdr.c` and `driver/cywfm_monrtap.c` of the monitor interface. 100 % of lines and branches of the three files.
  - The 802.11 frame parser: truncated, empty, oversized, non-BCDC and each frame type.
  - The signal in bytes 2-3 (its range ends, values outside it, frames too short to hold it) and the 0 written over those bytes on every frame.
  - The FCS left out of the frame passed on (and kept on a frame too short to carry one), its counters and the hand-off rule.
  - The radiotap header bytes (flags 0 for the bare format, `FCS` for the header format) with the rate, channel and signal fields and the rate and signal present bits set and cleared.
  - Two formats since run mon3, chosen by `monFmt` of the chip table (checked in `tests/test_chip.c`). The CYW43455's 64-byte receive status header is tested with hand-built fixtures, no captured bytes: too short, length below the frame or more than 2 above it, error word, signal and rate ends, chanspec at 2.4 and 5 GHz, 20, 40 and 80 MHz (the control channel of `0xd826`, `0xd926` and `0xe02a`, the chanspecs the monitor interface now sends for wide channels) and one that does not decode, CCK or OFDM channel flags, the frame checks behind it, the FCS and duration kept, the counters `hdr_*`. Measured on the Pi 4 in run mon4 ([monitor-mode.md](monitor-mode.md) 8.11).
  - Since 8.12 of [monitor-mode.md](monitor-mode.md): the channel word the channel task hands the poll thread (`cywfmMonRtapChanWord()`): the channel set written per frame, a change between two frames, the RXSTS frame's own channel winning, and the set one when its chanspec does not decode. Host-tested only, kernel side not compiled.
  - Kernel side `driver/cywfm_monvap.c`: compiled on the Pi 4 for `mmcbr` and `sdiob` against the FreeBSD 15.1 tree and ran on the Zero 2 W ([monitor-mode.md](monitor-mode.md) 8.10).

Script tests:

- `tests/test_card.sh`, `tests/test_firmware.sh`, `tests/test_board_report.sh`, `tests/test_self_test.sh`, `tests/test_hostap_test.sh`, `tests/test_hostap_scen.sh`, `tests/test_mmccam_boot.sh`, `tests/test_join_count.sh` and `tests/test_join_summary.sh`.
- `tests/test_fw_counters.sh`: the decoder of `counters/x` dumps, `tools/fw-counters.sh`. 30 names; `rxf0ovfl` among them is decoded on the host only and not yet read from a board.
- `tests/test_man.sh`: the manual page, `mandoc -Tlint` when mandoc is installed, and the install and uninstall targets into a temporary `DESTDIR`.
- `tests/test_package.sh`: `tools/package.sh` with a stand-in module: layout, owner, modes, same bytes on a second run.

`make install` and `make install-man` with a `DESTDIR` were also run once on FreeBSD 15.1 (Pi 4): `kldxref` on the staged `boot/modules`, `mandoc -Tlint` and `man -l` on the page, `gzip -n` giving the same checksum twice. The scripts and `make test` pass there too.

`tests/test_card_ps.ps1` is the Windows counterpart of `tests/test_card.sh` for `tools/prepare-card.ps1` and is not part of `make test`. Run it on Windows with `powershell -ExecutionPolicy Bypass -File tests\test_card_ps.ps1`; it works in a folder under `$env:TEMP`, never on a drive, and downloads one public firmware file unless given `-SkipDownload`.

## Access point runs with the test kit

`tools/hostap-test.sh` (role `ap`, `sta` or `home`) drives the boards of an access point run. The plan is [hostap-test-plan.md](hostap-test-plan.md), which also says how each of its rows is run with the kit.

The kit is `hostap-test.sh` (options, setup, restore) and ten files it reads:

- `hostap-setup.sh`: wlan0, devd and the module before a role.
- `hostap-read.sh`: the kernel log from a saved position, the polled wait for a line, firmware reads, counters.
- `hostap-vap.sh`: vap create, the retried channel set, the BSS start.
- `hostap-roles.sh`: the two roles.
- `hostap-scen.sh`: removals, vap re-creates, the hold.
- `hostap-starts.sh`: hostapd starts.
- `hostap-probe.sh`: scans and pings with counters.
- `hostap-guard.sh`: run tag, dead-man, the way home.
- `hostap-conf.sh`: the files of the named variants.
- `hostap-check.sh`: the wait for a stopped supplicant and the verdict on a ping.

`sh -n` passes on all of them. The host tests run on the stub commands of `tests/hostap_stubs.sh`:

- `tests/test_hostap_test.sh`: plain roles, module and wlan0 handling, refusals.
- `tests/test_hostap_scen.sh`: scenarios, tag, variants, the lessons below.
- `tests/test_hostap_klog.sh`: the log source, the wait limit, the counts of `starts`, the hold, the kick baseline.
- `tests/test_hostap_ap5.sh` and `tests/test_hostap_ap6.sh`: the changes after runs ap5 and ap6, below.

Status: the plain roles and the requirements listed first ran on two boards on 2026-11-30 (Zero 2 W as access point, Pi 5 as client; CHANGELOG). The scenario options further down are the tester's board scripts of the two campaigns of that day, moved into the kit. They are written and host-tested with stub commands, not run on a board in this form.

What a run needs, from those runs:

- `hostapd(8)` needs `wlan_xauth`: without it net80211 answers `EINVAL` to `authmode WPA`. The kit loads it for `-S wpa` on the access point and unloads it at the end (`tools/hostap-test.sh`, read in the source).
- The channel is set before every `hostapd` start (`-C`, default 6), also after a vap re-create: hostapd does not call `set_freq` here, and the module refuses a BSS without a fixed channel.
- devd is stopped for a run with a static test address and started again at the end. Its LINK_UP rule starts `dhclient` on the new interface; with no DHCP server it gives up after about 75 s and takes the static test address away (measured: traffic stopped by itself). A run that takes a DHCP lease (`-d`) leaves devd running, and the way home starts it if it is not.
- `wpa_supplicant` of the base system has no `-f`; the kit runs it with `-dd -t` in the background and uses its output as the log.
- The client looks for the test network in the scan for up to 20 s and joins even when the scan shows nothing (a scan that is aborted or answered busy by the firmware shows nothing).
- Hide the SSID with `ifconfig wlan0 hidessid`, not with `ignore_broadcast_ssid` in the hostapd configuration: hostapd's `bsd` driver does not pass that setting on (measured, run d14). Setting `hidessid` on a running BSS restarts it and the client is gone for about 10 s.
- Count scans by the `scans` counter of `sysctl hw.cywfm`, read before and after each scan, not by `scan N ended` lines: the module prints those only on an error or with `hw.cywfm.debug`. The first access point run counted lines and reported scans that did not end; 24 of 24 scans had ended (measured, `pi5-sc1-runs.txt`).
- The kernel log is read from a saved position, not with `dmesg | tail` or a line count. The position is the last two lines and the line count of the previous read; while the ring is not full the count settles which of two equal lines is the old one. In a full ring a pair of lines that repeats at the very end still hides new lines.

Options for the scenarios. In `kick`, `vapcycle` and `ping300` the access point's `-t` is how long it waits for the first station. Defaults come from `CYWFM_COUNTRY` (GB), `CYWFM_SSID`, `CYWFM_TMP`, `CYWFM_PSK`, `CYWFM_PING_INT` (0.2), `CYWFM_LOSS_PCT` (100 minus `-P`), `CYWFM_START_WAIT` (30 s, 60 s while `hw.cywfm.debug` is on), `CYWFM_STOPHOLD` (0), `CYWFM_SUP_WAIT` (20), `CYWFM_CTRL_DIR`, `CYWFM_SYSLOG` (`/var/log/messages`, the file the kernel lines are read from), `CYWFM_SCAN_WAIT` (6) and `CYWFM_XAUTH_OFF` (role `home`).

| option | role | what it does |
|---|---|---|
| `-X kick -n N` | ap | N station removals (10), odd ones by `ifconfig wlan0 mac:kick`, even ones by `hostapd_cli deauthenticate` with `-S wpa`; details below |
| `-X starts -n N` | ap, wpa | N hostapd starts (5), each on a fresh vap and once more after a stop; details below |
| `-w seconds` | ap, not with `starts` | the BSS stays up that long after the scenario or the watch (`hold: BSS kept up for N s`, then `hold: ended, stations N`), before the firmware reads and the stop; the dead-man limit includes it (`-t` plus `-w` plus 900 s) |
| `-X vapcycle -n N` | ap | N destroys and creates of the vap (3) with a client associated, seconds until the station is back and a ping each; with `-N` (below) no client is needed |
| `-N` | ap, with `-X vapcycle` | no client station: a cycle counts when a `BSS started` line came within the wait limit of `starts` (`vap cycle N: BSS started after S s`, summary `vapcycle: BSS started N of M`); no `station` or `ping` line is printed. Any other scenario or the client role refuses `-N` (usage, exit 64) |
| `-H` | ap | `ifconfig wlan0 hidessid` before the BSS start; timing per scenario below |
| `-X ping300 -n N` | ap, sta | N pings (300) at `CYWFM_PING_INT`, access point first, then the client after a `go` over `nc` (ports 5099 and 5098); details below |
| `-X scan -n N` | sta | N scans (3); a scan counts when `hw.cywfm.scans` rose; networks listed, rows of the test network, `scan_busy` and `scan_refused` change; `-j 0` stops after the scans |
| `-W variant` | ap, sta | writes the hostapd file (`wpa2`, `tkip`, `mixedcc`, `mixedtt`, `mixedrefused`) or the wpa_supplicant file (`wpa2`, `wpa2hid`, `wpa2bad`, `tkip`, `tkipbad`, `rsntt`, `wpacc`) with mode 600 from `CYWFM_PSK`, removes it at the end; `mixedrefused` passes when the module refuses the start |
| `-g tag`, `-G s` | ap, sta | a dead-man for the run (default `-t` plus `-w` plus 900 s) and a tag that can be used once; a reused tag is refused with the exact `rm` line for its `.dead` and `.done` files (nothing is removed by the kit) |
| `-P percent` | ap, sta | the least share of the pings that must be answered, 100 by default (any lost ping fails, as before); every join and the group ping print `pings N of M`, and `ping300` takes it as its loss limit unless `CYWFM_LOSS_PCT` is set |
| `-D` | ap, sta | the hostapd log `/tmp/cywfm-hostap-hostapd.log` (`/tmp/cywfm-hostap-<tag>-hostapd.log` with `-g`) is truncated at the start of the run, so its line counts belong to one run |
| role `home` | | stops what a killed run left, loads the module of `-m` (the boot module) when given, and joins the home network (up to 4 tries of 45 s); the dead-man runs it |

Details of the options in the table:

- `-X kick`: per removal the kit reads the module's `station removed (command 201 ...)` line, its firmware status (must be 0) and the seconds until a station is listed again, counted from 2 s after the kick. The line `kick: ap_kicks before: N` comes first, so `ap_kicks +N` at the end is read from a stated baseline (a handshake retry may have counted a removal before kick 1).
- `-X starts`, per start: the `BSS start waits`, `BSS start refused` and `BSS started` lines, `ap_bss_failed` before and after, and whether a `BSS started` line named the security of the file (`started as WPA2-PSK: yes` or `no`, from the `wpa=` line: 1 WPA-PSK, 2 WPA2-PSK, 3 WPA/WPA2-PSK).
- `-X starts`, after each of the two hostapd stops of a try: the `BSS started ... open` lines (`after hostapd stop: open BSS +N`). At the end `open BSS after hostapd stop: N of M` (M is 2 per try). It is counted apart from `first` and `repeat`, so a repeat start that logged nothing and an open BSS after the stop are two readings. The open BSS is a measurement, not a failure.
- `-X starts`, wait and hold: `-t` is the wait limit after a start (default `CYWFM_START_WAIT`). The wait is polled once a second and ends when the line is there (limit 30 s, 60 s while `hw.cywfm.debug` is on). Once the line is in, the rest of the limit is slept as a hold, so `-W mixedtt -X starts -n 1 -t 30` is a hold with no client.
- `-X starts`, summary: it names the slowest start (`slowest start: N s (start 1 first)`; only starts that logged the line count). `CYWFM_STOPHOLD=N` holds hostapd down for N s after each of its two stops in a try (`hostapd down, held N s`), so a second board can scan while the access point is off. At the end `gate lines after stop: not-up N, to-INIT N, not-restarted-open N` (see below).
- `-w`: for a step on someone else's schedule, since `-t` ends the BSS when the scenario ends.
- `-H`: in a plain run it is set before the BSS start, also with `-S wpa` (before `hostapd`). With `kick` and `vapcycle` it is set after the client came (the start is repeated); with `vapcycle` also after each create and before the BSS start. With `kick` the removals run on the hidden BSS.
- `-X ping300`: per direction the driver counters, the firmware's `sta_info` words (`tx_pkts`, `tx_failures`, `rx_ucast_pkts`, version 4 layout: offsets 0x34, 0x38, 0x3c) before and after, the ICMP requests and replies `tcpdump` saw, and a failure above `CYWFM_LOSS_PCT` percent loss.

Lessons built in, each from a failure of the first two campaigns (measured on 2026-11-30) and each with a case in `tests/test_hostap_scen.sh` that fails without it (the cases are named `lesson ...`):

- Scans are counted by `hw.cywfm.scans` and the result list, never by a "scan N ended" line.
- New log lines come from one helper, `dnew`, never from `dmesg | tail`. It reads `/var/log/messages` by a byte offset saved at the mark (`CYWFM_SYSLOG` names another file), and takes the `dmesg` ring, by the last two lines and the line count, only when that file is unreadable; the kit says which at the start (`kernel lines: ...`). With `hw.cywfm.debug` the module logs every CMD53, the ring overflowed within a start and the kit reported 0 of 5 starts that the syslog file held 5 of 5 times (the tester's report of 2026-11-30). Tested with a flooded ring, a shrunk file and the fallback; host-tested, not run on a board.
- Modules and channel for hostapd: `wlan_xauth` loaded, the channel set before every start. Tested by the order of the calls, also after each vap re-create.
- `wpa_supplicant` has no `-f`.
- devd stops only for static test addresses and starts again at the end; a DHCP run and the way home never stop it.
- Hidden SSID by `hidessid`, after the start and after every re-create; the kit says so when the hostapd file carries `ignore_broadcast_ssid`.
- Tag and dead-man: a tag is refused when its `.dead` or `.done` file exists (before the board is touched), the dead-man is killed at a clean end and kept when the board did not come home, and the watchdog is a background shell. `timeout(1)` is not used anywhere: it waits for every descendant, devd and hostapd that the run restarts included (the first kit runs ended with exit 124 after the whole limit).
- The kit's scan count (`scans +N` in the lines of `hostap-probe.sh`) is in units of `hw.cywfm.scans`, the escan requests sent to the firmware, not user scans: one `ifconfig wlan0 up scan` reads +4 or +5 (measured, `pi5-ap4-p4.txt`), and the check `scans +1 or more` means only that a scan ran.
- `ap_kicks` counts every removal sent, hostapd's own after a failed handshake too (10 kicks read 11, measured, `zero-ap2-k3-ap-seq.txt`): the kit compares it with the number of `station removed` lines, not with the number of kicks.
- Secrets: the passphrase is read from `CYWFM_PSK`, written only into the mode 600 file and masked in every line; the home network's name is never read by the way home (it checks the status and an address), so no log of the kit can hold it. MAC addresses are masked as before.

Changes after run ap5 (Pi 4 as access point, no client, 2026-11-30), each from a finding of the tester and each with cases in `tests/test_hostap_ap5.sh`; host-tested with stub commands, not run on a board:

- `-H` in a plain run (no `kick`, no `vapcycle`) is passed on to the start; it was dropped, so the run showed `closednet` 0 and no `hidessid` line.
- `-N` with `-X vapcycle` for a run without a client (above).
- The wait after a hostapd start is a limit, not a sleep. `waitLog` (`hostap-read.sh`) reads the new kernel lines every second and returns when the `BSS started` line is there, after 30 s at most and 60 s with `hw.cywfm.debug` (starts took 24 s and 39 s on the Pi 4 with the console logging).
  - A try that has no line says so (`no BSS started line within N s`) and fails.
  - At its stop the kit waits for `BSS not started: <if> to INIT`, the last line of a stop, up to the same limit. A late `BSS started` of that try is read there (`late: ...`) and never counted in the next try.
  - The per-try line ends with `line after N s`.
- `ifconfig wlan0 channel N` before a hostapd start: a refusal is printed with the text of `ifconfig` (`channel set failed: ...`), the call is repeated up to 3 times 1 s apart, and the run ends with `channel set retries: N` (2 for a call refused three times in a row). Three refusals fail with `channel set failed 3 times, no BSS start tried`, not with `BSS start refused`. The count is the measurement of a suspected race in the driver or net80211 (seen once in 15 creates, right after the create); it is not a pass or a fail by itself.
- At each `hostapd` stop the module prints `BSS stopped`, then `BSS not started: <if> is not up and running (net80211 dropped its stop)` and `BSS not started: <if> to INIT` (10 of 10 stops on the Pi 4); `BSS not restarted open` is the third gate line. `-X starts` counts them over all stops (`gate lines after stop: not-up N, to-INIT N, not-restarted-open N`); they are expected and never a failure.
- A refused tag names the files to remove (`rm <dead> <done>`) and, for a `.dead` file, says to kill the pid in it first; the kit removes nothing.

Changes after run ap6 (Zero 2 W as access point, Pi 5 as client, 15 runs, 2026-11-30), each from a finding of the tester and each with cases in `tests/test_hostap_ap6.sh`; host-tested with stub commands, not run on a board:

- `dnewSyslog` (`hostap-read.sh`) no longer calls `head -c 0` when no new bytes arrived: FreeBSD `head` refuses a count of 0 (`head: illegal byte count -- 0`, 8 to 16 times a run). The host stub `head` refuses it too, so the test fails on the old code.
- After a join the kit waits for the supplicant (`supWait`, `hostap-check.sh`): it polls `kill -0` once a second until the process is gone and its control socket file with it, at most `CYWFM_SUP_WAIT` seconds (20). The socket is `CYWFM_CTRL_DIR/wlan0`, else the `ctrl_interface` of the `-f` file, else `/var/run/wpa_supplicant/wlan0`. A supplicant still running at the limit is a failure (`supplicant still running after N s`) and is killed with `-9`; a socket still there with the process gone is its own failure (`control socket still there after N s`). This replaces the fixed 2 s after a wpa join, which was too short for join 2 of `-j 2` (`Failed to add interface wlan0`).
- The default wait after a hostapd start is 30 s (60 s with `hw.cywfm.debug`); one first start took 18 s on the Zero 2 W (1 of 12). Each start prints `line after N s` and `-X starts` ends with `slowest start: N s (<try>)`.
- `CYWFM_STOPHOLD` seconds of hold after each hostapd stop in `-X starts`; the dead-man limit adds `CYWFM_STOPHOLD` times 2 times `-n`.
- The `-D` hostapd log is of one run (`-D` in the table above).
- `-P percent` (the tester's `-p` was taken by the peer address): the least answered share of pings; `pings N of M` is always printed.

## The join summary line of the test scripts

`tools/reload-test.sh` and `tools/irqfix-test.sh` write one `join-summary:` line per cycle to their log, after the unload (written, host-tested in `tests/test_join_summary.sh`, not run on a board). The facts come from the syslog (`/var/log/messages`, or `CYWFM_SYSLOG`), read from the line count taken before the `kldload`, not from `dmesg`: the kernel message buffer is a ring that wraps, a syslog file does not within a cycle (a rotation by newsyslog in the middle of a cycle is detected, the file is then read whole). The lines are classified by `tools/join-count.awk` (`mode=cycle`), the code `tools/join-count.sh` uses; `tools/join-summary.sh` is the shell part both scripts source. `CYWFM_SUMMARY_WAIT` (default 2 s) is the pause that lets syslogd write the last lines. Nothing is read from the module's sysctls and the driver is unchanged. The module's lines must reach the syslog (the default `debug=0` logs the join lines too; the syslog must not filter `kern.*`).

```
join-summary: start=Nov_29_00:20:00 version=0.1.0-a first=auth-timeout attempts=2 ok_attempt=2 ok_secs=3
```

| key | value |
|---|---|
| `start` | syslog time of the module's version line, `Mon_DD_HH:MM:SS` (`-` when the line has no stamp) |
| `version` | module version of that line |
| `first` | result of the first join of the load: `ok`, `auth-timeout`, `auth-noack`, `assoc-timeout`, `assoc-noack`, `other` (every other failure), `cut` (a join result with no start in the excerpt), `none` (no join seen, or the load stopped before net80211) |
| `attempts` | all join attempts of the load |
| `ok_attempt` | the attempt that was the first success, `-` when none |
| `ok_secs` | seconds from `wlan0 created` to that success, `-` when none or not known (a load of the boot's rc stamps the time of the boot) |

The line has no SSID, MAC or LAN address (a MAC-shaped string would be masked as in the other lines). Without `tools/join-summary.sh` next to the script (a copy of the script alone) the run goes on and the line reads `join-summary: not available (...)`. `sh tools/join-count.sh -l LOG...` counts these lines from a test log (totals, or `-t` one line per cycle) the way `join-count.sh` counts a syslog.

## Lifetime of the locks

The lock order inside the module is written at the top of `driver/cywfm_poll.c`: bus access owned by the poll thread, then `sc->pollMtx`, then `sc->reqMtx`; `sc->evMtx` and `sc->txMtx` are leaves.

The softc is static, but its mutexes are not: `cywfmInit()` creates them and the end of `cywfmStop()` destroys them. On `mmcbr` that is the module's load and unload event. On `sdiob` it is the attach and the detach, and the module can stay loaded without them: no card, a detach by `devctl`, an attach that failed. The entry points that use those locks pass one gate (compiled for both buses, not run):

- `cywfmLifeSx`, an sx lock set up by `SX_SYSINIT` in `driver/cywfm.c`. It exists from before any SYSINIT of the module that can attach (`SI_SUB_LOCK`) until after the module's sysctls are unregistered (`kern/kern_linker.c` of 15.0, line 773 `linker_file_unregister_sysctls()` before line 774 `linker_file_sysuninit()`; read in source).
- Under it, the state `NONE`, `UP` (from `cywfmInit()`) or `STOPPING` (from the first line of `cywfmStop()`, kept after an `EBUSY` for the retry), back to `NONE` after the mutexes are destroyed. The transitions and the errno are `cywfmLifeNext()` and `cywfmLifeErrno()` in `driver/cywfm_start.c`, tested in `tests/test_start.c`.
- A handler takes the gate shared (`cywfmLifeEnter()`), gets `ENXIO` and touches nothing in any state but `UP`, and keeps the gate until it no longer uses the locks (`cywfmLifeExit()`). `cywfmInit()` and `cywfmStop()` change the state with the gate held exclusive, so `cywfmStop()` waits for the handlers inside (at most one firmware command timeout each, `hw.cywfm.ctl_timeout_ms`, or 1 s for `chip_state`) before it stops anything.
- Lock order: `cywfmLifeSx`, then `cywfmMonSx`, then `sc->pollMtx`. The poll thread, the tasks and the bring-up never take the gate.
- The retry of a dropped interface-up (`cywfmApRetryRun()` in `driver/cywfm_aptry.c`, not compiled) adds no lock.
  - It is a task on net80211's own queue, queued from `cywfmApEnd()` with the com lock held, so it runs after the transition that queued it.
  - It takes `cywfmWlSx` shared through `cywfmWlVapHoldAp()` and then the com lock, the order of the give-up task and of `cywfm_aplive.c`. It calls `ieee80211_start_locked()`, which only queues the parent task.
  - It needs no drain at unload: `ieee80211_ifdetach()` frees that queue after the vaps are gone, and the queue's thread runs what is left before it exits (`subr_taskqueue.c` 827-839 of 15.1). A check that runs then finds no vap.
- The check of a station's association request (`cywfmAssocReqCheck()` in `driver/cywfm_assoc.c`, compiled in `0.22.2-t78`, not run) adds no lock.
  - The join keeps its `wpaie` in static storage before it sends the `join` command. The event task reads it after the association event that command brings, as with `cywfmJoinLast`.
  - A join that overlaps the check can only make the one log line wrong.
  - Nothing in it sleeps; it runs once per association, outside the data path.
- The monitor interface (`driver/cywfm_monvap.c`, compiled on the Pi 4 for both buses, never loaded) adds no lock.
  - It sends `SET_MONITOR` through `cywfmMonSx` from `ic_parent`, the vap delete and the unload, never under a mutex.
  - The poll thread reads its flag again inside the net epoch, and the vap delete clears the flag before its `NET_EPOCH_WAIT()` ([monitor-mode.md](monitor-mode.md), section 8.8).
  - The receive radiotap header has one writer, the poll thread. The attach clears `ic_rxchan` so net80211's unlocked `ieee80211_radiotap_chan_change()` skips it. The channel task hands over the channel as one 32-bit word with a release store and an acquire load, no lock ([monitor-mode.md](monitor-mode.md) 8.12; not compiled).

Why an sx lock and not NULL checks or a mutex: the handlers sleep while they use the locks (a firmware command, the wait for the poll thread), which a mutex may not be held across; an sx lock may, and its exclusive side is the wait for running handlers that `cywfmStop()` needs. `cywfmMonSx` already works this way for `mon_set`. A check of `sc->pollTd` or a flag without a lock that outlives the mutexes cannot be made under any lock, so it would race with the destroy.

States: (a) before `cywfmInit()`, (b) from `cywfmInit()` to the end of the bring-up, (c) bring-up failed, stopped or cancelled with the device attached and idle, (d) running, (e) during `cywfmStop()` or after it returned `EBUSY`, (f) after `cywfmStop()`. On `mmcbr` (a) does not occur: the module's sysctls are enabled after its SYSINITs (`kern_linker.c` line 513 after line 501; read in source), and (f) lasts from the end of the unload event (line 746 `module_unload()`) to line 773. On `sdiob` (a) and (f) last as long as the module stays loaded without a card.

| entry point | what it touches | states where that does not exist | before the gate | with the gate |
|---|---|---|---|---|
| `hw.cywfm.chip_state` (`cywfm_warm.c`) | `sc->pollMtx`, the poll thread's request | a, f | took a mutex never initialised or already destroyed: undefined, a panic or hang expected (not run) | `ENXIO` in a, e, f; `no poll thread` in b, c as before |
| `hw.cywfm.fw_get`, write (`cywfm_fwget.c`) | the control channel under `sc->pollMtx` | a, f | as above, through `cywfmCtlCallIf()` | `ENXIO` in a, e, f, summary unchanged; a text that does not parse gets `EINVAL` or `EPERM` first; in b, c the command fails with errno 6 in the summary as before |
| `hw.cywfm.fw_get`, read | static text | none | safe | unchanged |
| `hw.cywfm.mon_set`, write (`cywfm_mon.c`) | `cywfmMonSx` (static), the control channel | a, f | safe only through the probe's flags: radio down in a (`ENETDOWN`), unload seen in f (`ENXIO`); `EPERM` without the tunable | `ENXIO` in a, e, f before the other checks |
| `hw.cywfm.mon_set`, read | static value | none | safe | unchanged |
| `hw.cywfm.bus` (`cywfm_bus.c`) | `cywfmSc.bus`, a pointer to static operations or NULL | none | safe (`none`) | unchanged |
| `hw.cywfm.cores`, `hw.cywfm.erom` (`cywfm_cores.c`) | arrays in the static softc | none | safe; during the core scan in b the list may be partial | unchanged |
| `hw.cywfm.ap_dfs_state` (`cywfm_apdfs.c`) | a static atomic | none | safe | unchanged |
| every plain value sysctl (`SYSCTL_INT`, `UINT`, `STRING`, `BOOL`, `U64`, also `hw.cywfm.start`) | static storage, read without a lock | none | safe; a value may be read while it changes | unchanged |
| net80211 methods and interface ioctls (`cywfm_wlan.c`) | the com, its vaps, the control channel | a, b before stage `net80211`, c, f | exist only from `cywfmWlAttach()` to `ieee80211_ifdetach()` in `cywfmWlDetach()`, which runs with the poll thread and the locks still there | unchanged |
| tasks on `taskqueue_thread` (country, keys, EAPOL, scan and join timeouts, link, offload, access point) and the `ifaddr_event_ext` handler | the com, the control channel | as above | queued only while the com exists; each drained or deregistered in `cywfmWlDetach()` | unchanged |
| event task (`sc->evTq`, `cywfm_events.c`) | `sc->evMtx`, the com | a, f | created by `cywfmEvStart()`, drained and freed by `cywfmEvStop()`, the second step of `cywfmStop()` | unchanged |
| poll thread (`cywfm_poll.c`) | the chip, every lock | a, f | started at stage `poll`, stopped and waited for in `cywfmPollStop()` before the locks go | unchanged |
| card interrupt (`mmcbr`, `cywfmCardIntrSignal()`) | `sc->pollMtx` | a, f | enabled after the poll thread starts, switched off by `cywfmCardIntrStop()` after it is gone and before the locks go (design of the card interrupt, not re-checked here) | unchanged |
| module event (`mmcbr`, `cywfmModEvent()`) | creates and destroys the states | — | a second unload after `EBUSY` runs `cywfmStop()` again on existing locks | the gate stays shut between the two |
| attach and start thread (`sdiob`) | `cywfmInit()`, then `cywfmStart()` in the thread | — | the attach returns while the bring-up runs (b) | unchanged |
| detach (`sdiob`) | waits for the start thread, then `cywfmStop()` | — | waits up to 60 s, also for a thread blocked in `firmware_get()` (detach section below) | up to 5 s for a thread inside the file read |

18 rows: 2 entry points were unsafe (`chip_state`, `fw_get` write) in states a and f, on `sdiob` for as long as the module stays loaded without a card and on `mmcbr` in the short window of an unload; `mon_set` was safe only through flags of its own and now uses the gate too. What the gate does not cover: sysctl(9) counts running handlers only for dynamic OIDs (`kern/kern_sysctl.c` line 184, read in source), so a handler of the module's static OIDs that entered before line 773 can still be in the module's code when the file is unmapped. Every handler now returns at once in states e and f, which keeps that window as short as the kernel allows; it applies to every module with static sysctls.

### Detach of `sdiob` and the kernel linker lock

Read in the 15.0 sources (`/root/t29b/src/sys` on the Pi 5): `cywfmFwGet()` (`driver/cywfm_firmware.c`) reads every file through `firmware_get_flags(name, FIRMWARE_GET_NOWARN)`; the module calls no `vn_open` itself. `firmware_get_flags()` (`kern/subr_firmware.c` line 389) returns at once for a name already registered (line 397); for any other it queues `loadimage()` on the firmware taskqueue (line 421) and sleeps without a limit (line 422). `loadimage()` first calls `linker_reference_module()` (line 354), which takes the kernel linker lock `kld_sx` exclusive (`kern/kern_linker.c` line 559), and only when that finds no module reads `/boot/firmware/<name>` with `vn_open` (`try_binary_file()`, lines 299 and 359). `FIRMWARE_GET_NOWARN` only silences the messages (lines 284, 356). So every first read of a file after boot, and every bring-up for a board-specific name that is not installed, waits for `kld_sx`.

Who holds it: a `kldunload` holds `kld_sx` exclusive through the unload event of each module of the file (`linker_file_unload()` asserts it at line 695 and calls `module_unload()` at line 746). The driver module's unload event detaches the device (`kern/subr_bus.c` line 5279 `devclass_delete_driver()`), so `cywfmSdiobDetach()` runs with `kld_sx` held. The load event runs without it: `linker_file_sysinit()` drops `kld_sx` around the SYSINITs (`kern_linker.c` lines 231 and 246). That is why the `mmcbr` route, whose whole bring-up runs inside its load event, reads its files without trouble, and why a `sdiob` start thread started by a `kldload` does too.

A `kldunload` while the start thread is inside `firmware_get()` cannot end that read, and the detach waited its 60 s and returned `EBUSY`; no deadlock, because the detach's wait has a limit, and after the unload fails and drops `kld_sx` the read completes, the thread sees the cancel at stage `firmware` and ends; the next `kldunload` detaches. The change (compiled, not run): the module marks the time inside `firmware_get_flags()` (`cywfmFirmwareReading()`), and the detach waits for a thread inside the read at most 5 s from its start (`CYWFM_SDIOB_DETACH_FILES_MS`, decision in `cywfmDetachNext()`), then returns `EBUSY` with a message that names the cause. Outside a `kldunload` (`devctl detach`) the read ends by itself within that time. Reading the files in the attach was not done: the names depend on the chip revision (chip 0x4345 is the CYW43455 or the CYW43456 by revision, and board choices are per revision), which only the chip tells, and the attach sends no command.

## Firmware files

The firmware files are kept in `firmware/` under their upstream names, with the vendors' licence texts ([firmware/README.md](../firmware/README.md)). They come from `RPi-Distro/firmware-nonfree` at a fixed commit ([findings.md](findings.md), section 3). `tools/fetch-firmware.sh` copies them under the names the module asks for and refuses any file whose SHA-256 differs from `tools/firmware.list`; a file missing in `firmware/` is downloaded. The board-named copies it leaves in `firmware/` are ignored by git. `tests/test_firmware.sh` checks the kept files against the list.

## Repository layout

```
driver/   kernel module sources (cywfm)
tests/    host-side tests for the kernel-independent code
tools/    scripts for the target: firmware fetch (files and sums in firmware.list), package.sh (the release archive) with stage-card.sh (the cywfm/ folder of the card and of the archive), reload and
          filter tests (join-summary.sh: their per-cycle join line; join-count.sh and its awk files count first joins), vcio-clocks.c (read-only firmware clock rates, get tags only), fw-counters.sh (decodes the firmware counters of `fw_get=counters/x` dumps in a log), under-voltage reader, pi5-recon.sh (what a Pi 5 looks like before a load),
          board-report.sh (what a board profile needs, read from the device tree of any board),
          self-test.sh (one run of the module on this board as a report for an issue),
          standalone reproducer of the shared SDHCI interrupt (sdhci-irq-repro/),
          serial-run.py for a board reached over its serial console only,
          udp-echo-probe.c with udp-echo-server.py (paced UDP echo from a board through
          the access point to another machine);
          for another computer: prepare-card.sh and prepare-card.ps1, with card-install.sh
          as the script they put on the card
release/  the built module for cards prepared without a build on the board
man/      the manual page cywfm(4), mdoc; `make install-man`
docs/     background, card installation, serial console, hardware, boards, Pi 5 first run, sysctl reference, kernel stacks,
          driver plan, net80211 design, findings, draft bug report
patches/  proposed FreeBSD kernel patches
```


The repository is laid out as a monorepo.
