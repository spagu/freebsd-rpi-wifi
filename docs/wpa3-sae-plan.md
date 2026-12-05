# WPA3-SAE: step plan and board procedure

The plan for the design in [wpa3-sae.md](wpa3-sae.md). The change carries version `0.22.14-t91`, the next number after `0.22.13-t90` on `main`; if another change takes `t91` first, it takes the next free number.

## Probes before the code (no module change)

The probes settle [U] values the code depends on. They use the existing `hw.cywfm.fw_get` on the Pi 4 with the module of `main` and no association. Loading the module on the Pi 4 needs the owner's consent in the session and the board lock.

- P1, reads: `fw_get=cap` (look for `sae_ext`), `fw_get=sae_external_auth_timeout`, `fw_get=extsae_transition_mode`, `fw_get=extauth_enable`. Expected: `sae_ext` is there and the other names answer. None of these can halt the firmware.
- P2, `event_msgs_ext`: a read with input, `fw_get=event_msgs_ext+01001818` (version 1, command 0, length 24, largest answer 24), then `+01000000` if that is refused. Only after a read answers comes a write: `fw_get=event_msgs_ext:01031800` followed by the 24 mask bytes read, with byte 23 ORed with `0x38` (events 187, 188, 189). Then read again and scan (`ifconfig wlan0 create wlandev cywfm0 country GB up; ifconfig wlan0 scan`) to show that the lower events still arrive. The write may halt the firmware; if it does, stop and record it. The result fixes the two encoders in `cywfm_wlsae.c`. If no form is accepted, the capability cannot turn on, and the steps stop after step 4 until another form is found.
- P3, `wpa_auth` `0x40000`, without `wlan0`: `fw_get=wpa_auth:00000400`, read back, then `fw_get=wpa_auth:00000000`. If the chip accepts it and reads back `0x40000`, the value is settled; a refusal means the join cannot use it.

P1 to P3 belong to test-rpi4. The results go into net80211-design.md section 9, with the version of the module that ran them.

## Steps

Every step can be checked on its own. Where a step needs a board, it says which; the rest runs on any host.

1. test-author, host tests first: `tests/test_wlsae.c` with every case of design section 8 (red until step 2), the ABI size and offset checks, the new cases in `tests/test_wlkey.c`, and the entry in `tests/Makefile`. Check: `make test` builds the test, and it fails only on the missing functions.
2. driver-dev, the pure part: `driver/cywfm_extauth.h`, `driver/cywfm_wlsae.c` and `.h`, with the encoders P2 settled. Check: `make test` green; `make coverage` shows at least 98% of lines and branches for `cywfm_wlsae.c` (100% when only a few lines are missing).
3. driver-dev, RSN with SAE: `cywfmWlRsnSecurity()` takes the "SAE allowed" argument, and its caller passes false for now. Check: `tests/test_wlkey.c` green, `cywfm_wlkey.c` stays at 98% or more, the module behaves as before.
4. driver-dev, the kernel part: `driver/cywfm_sae.c` (switch, counters, `cywfmSaeMtx`, handlers, requests, notice, reset and stop); the table entries and `event_msgs_ext` in `driver/cywfm_evhandlers.c`; the join changes in `driver/cywfm_assoc.c`; the dispatch in `driver/cywfm_keys.c`; the country flag in `driver/cywfm_country.c`; reset and stop in `driver/cywfm.c`; `CYWFM_VERSION` `0.22.14-t91`; `driver/Makefile`. The lock goes into the header comment of `driver/cywfm_poll.c` and into development.md, "Locks". Check: the host tests stay green; step 6 compiles the module.
5. driver-dev, `tools/sae-probe.c`: a small program that includes only FreeBSD headers and `driver/cywfm_extauth.h`, built on the board with `cc -I driver -o sae-probe tools/sae-probe.c`. It opens its routing socket before it starts anything, so no record can arrive before it listens, and it is the only reader of the ring during a test. It masks the BSSID to its last two bytes and never prints the SSID. Subcommands:
   - `caps <if>`: print the `CAPS` answer or the errno;
   - `listen <if> [seconds]`: print each notice and every record `RECV` returns (kind, action, SSID length, frame length, the first 8 body bytes);
   - `join <if> <ssid> <bssid> fail|badcommit|hold [seconds]`: start a join with AKM 8 without `wpa_supplicant`, the way `driver_bsd.c` starts a WPA2 one (`IEEE80211_IOC_WPA` 2, `IEEE80211_IOC_APPIE` with an RSN element of CCMP, AKM 8, MFPC and MFPR, `IEEE80211_MLME_ASSOC`). Then it waits for a start record and does one of three things. `fail` sends `STATUS` with status 1. `badcommit` sends `TX` with an SAE commit for group 1, which SAE does not allow, prints what comes back, then sends `STATUS` with status 1. `hold` sends nothing and keeps listening, for the teardown step. Records are printed throughout;
   - `tx <if>`: send a well-formed commit with no external authentication running; the expected answer is `ENOTCONN`.

   No host test: the program needs the net80211 headers. Check: it compiles on each board in step 6 with 0 warnings.
6. build-engineer, builds from the commit: Pi 4 `mmcbr`, Zero 2 W `mmcbr`, Pi 5 `mmcbr`, and a compile for `sdiob` against the Pi 5 kernel sources, each with 0 warnings; `tools/sae-probe.c` on each board; `make test` and `make coverage` on the host. Boards: all three, build only.
7. test-rpi4, test-zero2w and test-rpi5: B1 and B2 below. Boards: all three; the Pi 4 load needs the owner's consent.
8. test-rpi4: B3 to B5. This needs an access point that offers WPA3-Personal, SAE only or WPA2/WPA3 transition. test-rpi5 repeats B3 when the Pi 5 is free; it loads the same firmware file.
9. reviewer: the lock rules against `driver/cywfm_poll.c`, stop symmetry, each refusal path of `TX`, the `sae=0` path unchanged, no SSID, MAC address or key in a log line outside `hw.cywfm.debug`, and never a PMKID.
10. docs-writer: `docs/sysctl.md` and `man/cywfm.4` from design section 7 (`mandoc -Tlint` clean). tech-writer: README (one line in the feature table), `CHANGELOG.md`, `docs/test-matrix.md` (the WPA3-SAE row per board: driver side on the Pi 4 and the Pi 5, "no firmware route" on the Zero 2 W), `docs/boards.md` (runs B1 to B5), `docs/limits.md` (the WPA3-SAE line: the driver side exists behind `hw.cywfm.sae`, FreeBSD's `wpa_supplicant` still lacks its part), and net80211-design.md section 9 (a link to wpa3-sae.md under "What the module would then do", the line "Not implemented", open question 1 with the B4 result).

## Board procedure

Country GB. SSID, passphrase and addresses stay out of every log that goes into the repo.

- B1, regression with `sae=0`, all three boards: `tools/reload-test.sh`, 20 cycles, `CYWFM_NET=1`, the usual WPA2 network. Pass: every cycle joins as before, no line starts with `cywfm: sae`, `sae_cap` and every `sae_*` counter read 0, and `sae-probe caps wlan0` gets `EINVAL`.
- B2, `sae=1` without a WPA3 network:
  - Pi 4 and Pi 5 with `mfp=1`: `sae_cap` 1, the event mask line followed by the `event_msgs_ext` line, and `sae-probe caps` shows SAE. 20 WPA2 reload cycles join as in B1, and a scan returns networks. Then `sae-probe tx wlan0`: `ENOTCONN`, `sae_tx_refused` 1, `sae_tx` 0, `ctl_fw_errors` unchanged, `hw.cywfm.fault` still `none`. No `mgmt_frame` reaches the firmware.
  - Pi 4 with `sae=1` and `mfp=0`: `sae_cap` 0 and one line that names `mfp`.
  - Zero 2 W with `sae=1` and `mfp=1`: `sae_cap` 0, one line "no firmware route", no SAE in `sae-probe caps`, WPA2 joins as in B1.
- B3, the request event (Pi 4, WPA3 network): stop `wpa_supplicant`, `ifconfig wlan0 roaming manual`, scan, `sysctl hw.cywfm.debug=1`, `sysctl hw.cywfm.ev_dump=8`, then `sae-probe join wlan0 <ssid> <bssid> fail 30`. Pass: a start record within 2 s of the join, `sae_requests` 1, the dump shows the event number and its data (which settles 187 and the data layout), `sae_status` 1, the join ends in SCAN, no halt. Also note `join_ie_differs` and `join_ie_rejoins` of the run: the request element of an AKM 8 join carries a PMKID the given element lacks, and the comparison counts that as no difference, so both must stay 0 (a rejoin would end the external authentication). If no event comes, authentication type 3 is the first suspect. The join line and the firmware's join result then go into the run record, and the design is revisited before B4.
- B4, `mgmt_frame` inside an external authentication (Pi 4, after B3 passed): `sae-probe join wlan0 <ssid> <bssid> badcommit 30`, 5 loads. Pass: `TX` returns 0, `sae_tx` 1, no halt within 6 s, and a received record whose body has algorithm 3, sequence 1 and a non-zero status. The standard asks for 77 (unsupported group); what this access point sends is [U]. The dump gives the header offset of event 188, which becomes the only offset the module tries. A halt ends the step and is recorded with the dump. `join_ie_differs` and `join_ie_rejoins` are read again here: both stay 0. This answers open question 1 of net80211-design.md section 9.
- B5, teardown during an external authentication (Pi 4): `sae-probe join wlan0 <ssid> <bssid> hold 30`, and after the start record `ifconfig wlan0 destroy` in 5 loads, `kldunload cywfm` in 5 loads. Pass: every destroy and unload returns 0, the leave writes `auth_status` fail (with `hw.cywfm.debug` 1 the line `auth_status fail written`, on an error `auth_status fail: errno N`; a skipped write does not count), 0 panics, hangs and board restarts.

Every run records loads and passes as counts out of the total, with the module version.

## What stays unverified until `wpa_supplicant` can do external SAE

- a full SAE exchange, commit and confirm with real values, through `TX` and the records;
- what the firmware does with `auth_status` flags 4, and the association after it;
- the PMKSA and PMKID path, and the 4-way handshake with the PMK from SAE;
- 802.11w with `mfp` 2 on a WPA3-only network, and the IGTK there;
- a WPA2/WPA3 transition network joined as WPA3, and what `extsae_transition_mode` changes;
- the `driver_bsd.c` patch itself, including its handling of `EMSGSIZE` and `ENOENT`.
