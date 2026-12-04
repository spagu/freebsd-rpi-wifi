# Vap teardown, scans during a join, transmit drops and btc_mode: board test plan

Steps for the board runs of [vap-teardown-and-scan-design.md](vap-teardown-and-scan-design.md) (sections 9 and 10), against the requirements FR-1 to FR-13 and NFR-1 to NFR-4 of [teardown-and-scan-findings.md](teardown-and-scan-findings.md) (section 6). Steps 1, 2, 4, 6 and 7 ran on the boards listed for them (results in [boards.md](boards.md#pi-4-teardown-join-scans-and-tcp-02213-t90)); step 3 did not run. The scripts are host-tested with stub commands (`tests/test_teardown_race.sh`, `test_first_join_delay.sh`, `test_join_summary.sh`, `test_join_count.sh`, `test_btc_mode.sh`, `test_tcp_throughput.sh`), which checks how the scripts run, count and mask, and says nothing about the kernel or the radio.

## 1. Boards and consent

| Board | Steps | Needs |
| --- | --- | --- |
| Pi 5 | 1, 2, 4, 6, 7; 3 on request | Owner's consent in the session before each step that loads the module. Step 1 and the race run need a dump device set on the board for the session (a runtime `dumpon`; no boot file changes) |
| Zero 2 W | 2, 6, 7 | The serial console answers before `wlan0` is removed |
| Pi 4 | 2, 4, 5, 6, 7 | Owner's consent in the session before the first load of each step |

One session works on a board at a time. The race run goes to the Pi 5 first, because the abort was seen there.

## 2. Preparation for every step

- Build the module on the board from the commit under test and read `sysctl -n hw.cywfm.version` after the load. The new counters (`ioctl_refused`, `vap_delete_waits`, `vap_delete_wait_ms`, `scan_join_cancels`, `tx_drop.queue_full_credit`, `_flow`, `_round`) exist only in that build; an older module shows `-` for them and the scripts say so.
- Copy the scripts with their helpers into one directory on the board. `board-lib.sh` and `kenv-keep.sh` go with every script; `join-summary.sh` and `join-count.awk` with `first-join-delay.sh`; `sysctl-read.c` with `btc-mode-test.sh`.
- `wpa_supplicant.conf` stays outside the repository (it holds the passphrase). Country GB everywhere.
- The scripts remove `wlan0`, the only way in when the board sits on Wi-Fi. Start them detached (`daemon -f -o LOG ...`), keep the serial console at hand, and read the log afterwards. At the end each script restores the boot module and the network from `rc.conf`; it never restarts the board and never writes `/etc/rc.conf`, `/boot/loader.conf` or `/boot/modules`.
- No script sets `hw.bcm2835.sdhci.pio_mode`, and none loads with `card_guard` and `irq_fix` both 0.
- Each result is a count over a denominator, with the log name and the module's SHA-256 and version beside it.

## 3. Steps

### Step 1: a way to read the fault (FR-5), Pi 5

Set a dump device for the session (`dumpon` on a swap partition it accepts), then check what the script sees:

```
dumpon -l
CYWFM_REQUIRE_DUMP=1 sh teardown-race-test.sh ...    # in step 2
```

The first lines of the race log are `panic-check:` lines: the dump device, the exit status of `savecore -C` (run without arguments, because `-C` takes dump devices and not the crash directory; 0 for a waiting dump and 1 for none is not yet checked against savecore(8) on the board **[U]**), the newest `info.N` with its panic string, and `kern.panic_reboot_wait_time`. With no device and `CYWFM_REQUIRE_DUMP=1` the script exits 2 before it loads anything.

PASS: `dumpon -l` names a device and the race run starts with `CYWFM_REQUIRE_DUMP=1`. Whether `savecore` runs at the next boot with a runtime `dumpon` is open; if it does not, run `savecore /var/crash <device>` by hand after the first panic, before anything else uses the swap partition. After a panic and a reboot, `sh teardown-race-test.sh -p` prints the last step of the log and the panic string of a newer `info.N`.

### Step 2: the teardown race (FR-1 to FR-5, NFR-1)

Boards: Pi 5, then Zero 2 W, then Pi 4. Per load: join with DHCP, then one of three teardowns. R kills `wpa_supplicant` and `dhclient` without waiting and starts `ifconfig wlan0 down` and `destroy` together. W waits for both processes, then destroys alone (control). S runs four readers (`ifconfig wlan0`, `wpa_cli status`) while `down` and `destroy` start together, with `wpa_supplicant` still alive.

```
CYWFM_WPA=/root/wpa.conf CYWFM_RACE_MODES="R W S" CYWFM_REQUIRE_DUMP=1 \
    daemon -f -o /var/tmp/race.out sh teardown-race-test.sh 20 /root/<dir>/cywfm.ko
```

Twenty loads per mode, 60 in all. The log goes to `/var/tmp`, so it survives a reboot, and each step is flushed to the disk before the next one. A destroy that has not returned after `CYWFM_DESTROY_LIMIT` (60 s) is logged as `HANG` and the run stops without a restore; the board then needs a reboot.

Expected per load: `joined 1, destroy exit 0`, no new `Fatal` or `panic` line, `restarts` unchanged. The summary has one line per mode and a line that says whether the race was hit: `vap_delete_waits` raised in at least one R or S load.

PASS: 60 of 60 loads joined and ended with a destroy that returned 0, 0 hangs, 0 `Fatal` or `panic` lines, 0 restarts, and 20 of 20 unloads. The hit line is reported next to it. "Race not hit" means the loads proved no more than the control did; repeat with more loads before a board counts as covered. The longest wait is `vap_delete_wait_ms`; a destroy that waited longer than 5 s also leaves a line `destroy waits for N ioctl(s) in progress` in the syslog.

A failure or a hang is reported with the log, the `panic-check:` lines and the stack from the dump.

### Step 3: the same on the old module (optional), Pi 5

Mode R only, 20 loads, on the module built from `main`. It gives a before-and-after count of aborts. Counts only; no pass criterion. Run it only if the owner asks for it.

### Step 4: joins and refused scans (FR-6, FR-7, FR-8, NFR-3), Pi 4 and Pi 5

```
sysctl -d hw.cywfm.scans
CYWFM_WPA=/root/wpa.conf CYWFM_DHCP=1 daemon -f -o /var/tmp/fjd.out sh first-join-delay.sh 10 /root/<dir>/cywfm.ko
CYWFM_STAGE=net80211 CYWFM_NET=1 daemon -f -o /var/tmp/reload.out sh reload-test.sh 20 /root/<dir>/cywfm.ko
```

`first-join-delay.sh` runs 10 loads at each of the delays 2, 8 and 30 s (30 loads). `reload-test.sh` runs 20 cycles with the network of `rc.conf`. Each load writes a `join-summary:` line that ends with `busy=N`, the `scan N not started: errno 16` lines of that load, and `first-join-delay.sh` compares them with `scan_busy`: `same` or `differs` only when `restarts` did not move in the load, `restarts-moved` or `n/a` otherwise. `scan_busy` also counts the refusals of a probe burst, which leave no log line, so with `join_seq_burst` other than 0 a mismatch is logged as `differs-burst` and is information, not a failure.

PASS per board: `busy=0` on 30 of 30 and 20 of 20 `join-summary:` lines; no `restarts-moved` or `differs` (`differs-burst` does not count); `scan_join_cancels` and the join times logged. The median seconds to `COMPLETED` is not above the median of the last run on record for that board, from the `first-join-delay.sh` summary and [boards.md](boards.md). `sysctl -d hw.cywfm.scans` gives the new description (scan numbers taken, refused ones and probe bursts included). If `busy` stays above 0, or the join times get worse, the cancel at join start is the suspect (design section 3).

### Step 5: transmit drop classes while receiving TCP (FR-9, NFR-4), Pi 4

The module under test is loaded and joined on 5 GHz channel 36; the throughput script loads nothing.

```
sh tcp-throughput.sh -d to -n 3 -s 1          # on the board
python3 tcp-throughput-host.py -d to -n 3 <board>   # on the host
```

Each run prints a `tx-class: credit=a flow=b round=c waits_per_poll=w poll_us_max=u` line and leaves its samples in `<log>.samples` (one line per second, counters only, no address). The class with most drops names the bound; `waits_per_poll` and `poll_us_max` confirm credit or round. The sampling starts when the board listens, so the wait for the client is part of it.

PASS: 3 of 3 runs complete, each with a `tx-class:` line (not `not available`), and for each run `a + b + c` equals the rise of `tx_drop.queue_full` between the first and the last sample line. The throughput is recorded against the earlier runs on this board; the queue and `ENOBUFS` stay as they are, so a lower rate than before is a finding. The result picks the backlog row for the queue; this step changes no behaviour.

### Step 6: btc_mode after each step of bring-up (FR-11, FR-12, FR-13), all boards

```
daemon -f -o /var/tmp/btc.out sh btc-mode-test.sh 3 /root/<dir>/cywfm.ko
```

After the load checks each load creates `wlan0` without a country, sets `country GB`, brings it up, and reads `hw.cywfm.btc_mode` and `fw_get=btc_mode/x` at each point. The log has `btc-step: load=A create=B country=C up=D` and the same for the firmware word; the summary counts the first step at which 1 appears.

PASS per board: `equal` and `equalcreate` 3 of 3, the other checks 3 of 3, and the `btc-step:` lines name the step that sets 1 (or say it never came). An `equalcreate` failure is a result, not an error in the script: the sysctl and the firmware disagreed after create. The wording in [bt-coex.md](bt-coex.md), [sysctl.md](sysctl.md) and `cywfm(4)` follows these values.

### Step 7: the gate on every board

Load, bring-up to `net80211`, the function, unload, in a loop: `reload-test.sh 20` with `CYWFM_STAGE=net80211 CYWFM_NET=1`, since each board boots onto Wi-Fi from `rc.conf`. On the Pi 4 and the Pi 5 this is the reload run of step 4; the Zero 2 W runs it on its own.

PASS: 20 of 20 cycles per board with the module loaded again at the end, 0 panics, 0 hangs, 0 restarts. With `CYWFM_NET=1` the script unloads while `wlan0` is up (read in its header, not run), so the loop also covers the unload with a vap in place (FR-3).

## 4. Requirements and steps

| Requirement | Board step | Host test |
| --- | --- | --- |
| FR-1 destroy waits for ioctls in progress | 2 (R and S loads, `vap_delete_waits`) | `test_wlgate.c` |
| FR-2 wrapper reads the vap only under the gate | 2 (S readers) | review of `cywfm_keys.c` |
| FR-3 unload stays correct | 7, and 2 (20 of 20 unloads) | `test_wlgate.c` |
| FR-4 teardown race test | 2 | `test_teardown_race.sh` |
| FR-5 a way to read the fault | 1 | `test_teardown_race.sh` (dump check, `-p`) |
| FR-6 no scan during a join | 4 (`busy=0`, `scan_join_cancels`) | `test_wlscan.c` |
| FR-7 no refused-scan line per join, join times | 4 | `test_join_summary.sh`, `test_join_count.sh` |
| FR-8 counter and log from the same start | 4 (`same`) | `test_first_join_delay.sh` |
| FR-9 classes of transmit drops | 5 | `test_data.c`, `test_tcp_throughput.sh` |
| FR-11 documents state the btc_mode values | 6 (values), documentation pass | none |
| FR-12 probe of the step | 6 | `test_btc_mode.sh` |
| FR-13 equality after create | 6 (`equalcreate`) | `test_btc_mode.sh` |
| NFR-1 bound or log line on the wait | 2 (`vap_delete_wait_ms`) | `test_wlgate.c` (wait step) |
| NFR-2 no sleep under a mutex | none | review of the lock comment and `development.md` |
| NFR-3 `scans` description matches its count | 4 (`sysctl -d`) | `test_wlscan.c` |
| NFR-4 queue and `ENOBUFS` unchanged | 5 | review of `cywfm_ifnet.c` |

NFR-2 has no test: the check is the review of the lock comment, and a kernel with `WITNESS` would be the only runtime check. FR-11 is a documentation change with no automated test; its values come from step 6.
