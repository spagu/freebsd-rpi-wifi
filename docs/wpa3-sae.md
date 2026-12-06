# WPA3-SAE: the driver side of external authentication

What the module does so that a `wpa_supplicant` with external SAE can use the Pi 4 and Pi 5 chips once FreeBSD userland gains that path. The analysis behind it is in [net80211-design.md](net80211-design.md), section 9 ("The two routes", "What userland lacks for external SAE"). The step plan and the board procedure are in [wpa3-sae-plan.md](wpa3-sae-plan.md).

Status: the driver side is compiled for `mmcbr` and `sdiob` on all three boards. Steps B1 and B2 ran on the Pi 5 and the Zero 2 W (`sae=0` and `sae=1`, 20 cycles each, measured). On the Pi 5 the build after review joined 20 of 20 with `sae_cap` 1, but `sae_rx_dropped` rose in 3 of those 20 cycles (section 10); the Pi 4 did not run. Events 187 and 188, the `mgmt_frame` and `auth_status` paths and the join with AKM 8 have not run, because no WPA3 access point has been available. Each claim carries one of these marks:

- *measured*: a chip answer recorded in net80211-design.md section 9;
- *source*: read in the file named, with its line or function (the module, the FreeBSD tree, `hostap` as in `contrib/wpa`, OpenBSD `bwfm(4)`);
- *[U]*: not settled by those, and checked in the board procedure. Values from the Infineon Wi-Fi Host Driver headers (`whd_events.h`, `whd_wlioctl.h`, Apache-2.0) count as [U] too. They point at a likely value; the chip decides.

## Scope

- Station mode, primary interface, AKM 8 (SAE with SHA-256), hunting-and-pecking only. `extsae_pwe` (hash-to-element) is unsupported on 7.45.286 (*measured*).
- AKM 24 (SAE-EXT-KEY), 9 and 25 (FT) stay refused. No accepted source gives a `wpa_auth` value for them, and the chip's `cap` has no word for them (*measured*).
- Pi 4 and Pi 5: firmware 7.45.286, whose `cap` lists `sae_ext` (*measured* on the Pi 4; the Pi 5 loads the same file). The Zero 2 W firmware has no route: `mgmt_frame`, `auth_status` and `extauth_enable` are unsupported there, and `event_msgs_ext` is refused (*measured*).
- Behind `hw.cywfm.sae`, default 0. With 0 the module behaves as now. The join refuses an SAE element with "WPA3-SAE is not supported" (`driver/cywfm_assoc.c` 319-326, `cywfmWlAkmSae()` in `driver/cywfm_wlkey.c` 210-214, *source*), and the private requests below go on to net80211, which refuses an unknown request with `EINVAL` (board step B1 checks it).
- 802.11w is the existing `hw.cywfm.mfp` path (*source*: `driver/cywfm_keys.c` 267-309, `driver/cywfm_assoc.c` 332-369). `sae=1` takes effect only together with `mfp=1`.
- An external authentication that the firmware starts itself while the state is `DONE` or the vap is in RUN (a re-authentication, a roam) is refused as `NOT_ACTIVE`: the event is counted in `sae_rx_dropped`, nothing goes up and nothing is written.

## 1. Place in the module

| File | Change |
| --- | --- |
| `driver/cywfm_extauth.h` (new) | The private userland interface: numbers and structures, no kernel dependencies, for a `wpa_supplicant` patch and `tools/sae-probe.c` to include. |
| `driver/cywfm_wlsae.c`, `.h` (new) | Kernel-independent: `cap` word match, `event_msgs_ext` encoding, decoding of events 187 and 188, the `mgmt_frame` and `auth_status` buffers, the state machine, the record ring. Host test `tests/test_wlsae.c`. |
| `driver/cywfm_sae.c` (new) | Kernel glue: switch and counters, the lock, the event handlers, the private requests, the routing message, reset and stop. |
| `driver/cywfm_wlkey.c` | `cywfmWlRsnSecurity()` gets an argument "SAE allowed"; with it, AKM 8 returns `wpa_auth` `0x40000` instead of `CYWFM_WL_UNSUPPORTED`. The function is extended, not copied. |
| `driver/cywfm_assoc.c` | `cywfmAssocSend()`: for an accepted AKM 8, `extauth_enable` 1, authentication type 3, and the state machine armed. `cywfmAssocNewState()`: leaving AUTH ends an external authentication in progress. |
| `driver/cywfm_evhandlers.c` | Three table entries (187, 188, 189) with a new flag `sae`; `cywfmEventMask()` writes `event_msgs_ext` after every write of `event_msgs` once the capability is on (whether the firmware keeps the bits from 144 up across that write is not known, so it is applied again). |
| `driver/cywfm_keys.c` | `cywfmKeysIoctl()` hands the private `i_type` numbers to `cywfm_sae.c` before `ieee80211_ioctl()`, as it already does for the IGTK. |
| `driver/cywfm_country.c` | One flag: a `country` write succeeded since the load (a guard for `mgmt_frame`, section 5). |
| `driver/cywfm.c` | `cywfmSaeReset()` in `cywfmStaticsReset()`, `cywfmSaeStop()` in `cywfmStop()`, `CYWFM_VERSION`. |
| `driver/Makefile`, `tests/Makefile` | The new sources for both bus layers; the new test. |

Bring-up stage: `events`. The `cap` read and the `event_msgs_ext` write run inside `cywfmEventMask()`, which already runs at that stage (`driver/cywfm.c` 296, *source*). A failure there turns the capability off and logs one line. The stage still completes, so `hw.cywfm.stop_after=events` and every later stage behave as with `sae=0`.

`cywfmStop()`: `cywfmSaeStop()` comes right after `cywfmWlDetach()` (`driver/cywfm.c` 450). By then `cywfmEvStop()` has stopped the event task, and the vap delete has closed the ioctl gate and waited for the requests inside it (`driver/cywfm_wlgate.c`), so neither an event nor a request can reach the state. The stop clears the state and the ring with `explicit_bzero()` and sends no command. The firmware side was already ended by the vap delete: it moved the vap out of AUTH while the poll thread was still running (section 5). After a start that never reached `events` the state is all zero and the stop has nothing else to do.

## 2. The two bus layers

Everything here sits above the control channel: firmware variables through `cywfmVarSet()` and `cywfmVarGet()`, events through the event queue. No part is specific to `mmcbr` or `sdiob`, both must compile, and `sdiob` lacks nothing this feature needs. The Pi 5 `sdiob` route does not reach the `events` stage today, so there the capability cannot turn on: the feature is compiled for `sdiob` and cannot run on it.

## 3. Boards

No new field in `driver/cywfm_board.c`. Whether the route exists depends on the firmware, and the chip says so itself: the module reads `cap` and looks for the word `sae_ext`. The Pi 4 and the Pi 5 load the same firmware file. On the Zero 2 W, `cap` has `extsae` and no `sae_ext` (*measured*), so the capability stays off without a board entry. A board field would be a second source for the same fact. If a board default ever becomes 1 after 20 loads, that board gets a field resolved by `cywfmBoardTune()` under the rule of [board-defaults.md](board-defaults.md), and the tunable then accepts -1.

The word match is exact and space-delimited, so `extsae` matches neither `sae` nor `sae_ext`.

## 4. The userland interface

### Mechanism

Requests go down through the ioctl path of the vap: `SIOCG80211` and `SIOCS80211` with `struct ieee80211req` and private `i_type` numbers, caught in `cywfmKeysIoctl()` before `ieee80211_ioctl()`. Records come up in two parts. A routing message (`RTM_IEEE80211` with a private `ifan_what`, posted by `rt_ieee80211msg()`) announces them, and one more request fetches them.

Reasons:

- `driver_bsd.c` already has both ends. It sends `SIOCG80211` and `SIOCS80211` through `bsd_get80211()` and `bsd_set80211()`, and its routing socket handler `bsd_wireless_event_receive()` dispatches `RTM_IEEE80211` by `ifan_what` (*source*: `contrib/wpa/src/drivers/driver_bsd.c` on `main`, about lines 84-140 and 553-605). That switch has no `default`, so a `wpa_supplicant` or `hostapd` without the patch ignores the new message. The patch adds cases and opens no new descriptor.
- The module already wraps the vap's ioctl handler, inside the gate that keeps the vap alive for the call (`driver/cywfm_keys.c` 333-381, *source*). No kernel patch is needed.
- `rt_ieee80211msg()` is what net80211's own notifications use, and its `what` takes any number. It copies the payload into a plain mbuf from `m_get()` and does not check the length against that mbuf's size (*source*: `sys/net/rtsock.c`, `rt_ieee80211msg()`, `releng/15.1`). An Authentication frame does not always fit: an SAE commit for group 21 is longer than an mbuf without a cluster. The routing message therefore carries only an 8-byte notice, and the frame comes with a request. The module checks the notice size against `MLEN` at compile time.
- devctl(4) was not taken. Its messages are text and devd is its one reader, so `wpa_supplicant` would have to parse strings and depend on devd to get binary frames. A character device was not taken either: it needs node lifetime and poll or kqueue code in the module, and a second descriptor in `wpa_supplicant`.

### Numbers and structures (`driver/cywfm_extauth.h`)

All numbers live in this one header. net80211 uses `ifan_what` 100 to 116 (`sys/net80211/ieee80211_freebsd.h`, `releng/15.1`) and `i_type` up to 210, `IEEE80211_IOC_IC_NAME` (`sys/net80211/ieee80211_ioctl.h`, *source*). The private block starts well above both:

| Name | Value | Direction | Carries |
| --- | --- | --- | --- |
| `CYWFM_XA_RTM` | `0xcf00` (`ifan_what`) | up | `struct cywfmXaNotify`: version, kind, sequence number |
| `CYWFM_XA_IOC_CAPS` | `0xcf00` (`SIOCG80211`) | get | `struct cywfmXaCaps`: version, flags (`CYWFM_XA_CAP_SAE`: AKM 8 usable), largest frame body |
| `CYWFM_XA_IOC_RECV` | `0xcf01` (`SIOCG80211`) | get | the oldest record: `struct cywfmXaRecord`, followed by the frame for a received one; `ENOENT` when none is left; `EMSGSIZE` when the buffer is too short, the record stays on the ring and no size comes back (`sys_ioctl()` copies the request out only on success). The buffer must hold `sizeof(struct cywfmXaRecord)`, 24 and the `bodyMax` of `CAPS` bytes |
| `CYWFM_XA_IOC_TX` | `0xcf02` (`SIOCS80211`) | set | one Authentication frame, 24-byte header and body, as `send_mlme()` receives it |
| `CYWFM_XA_IOC_STATUS` | `0xcf03` (`SIOCS80211`) | set | `struct cywfmXaStatus`: status code, BSSID, SSID, PMKID, and whether the PMKID is valid |

`struct cywfmXaRecord` is 56 bytes in host byte order: version, kind (1 external authentication request, 2 received Authentication frame), sequence number, payload length, frequency of the join's channel in MHz (0 if unknown), AKM suite selector (`0x000fac08`), action (1 start, 2 abort), SSID length, BSSID, SSID (32 bytes). The host test checks every size and offset with `_Static_assert`.

Each structure starts with `CYWFM_XA_VERSION` (1); a request with another version gets `EINVAL`.

Privilege: every set request and `RECV` check `PRIV_NET80211_VAP_MANAGE`, the privilege net80211 checks for `SIOCS80211` and the IGTK path checks too (`driver/cywfm_keys.c` 285, 301). `CAPS` needs none. A request on a vap that is not a station, or not the primary interface, gets `EOPNOTSUPP`.

### How a `wpa_supplicant` patch would use it

Against the `hostap` driver interface (*source*: `contrib/wpa/src/drivers/driver.h` on `main`: `struct external_auth`, `send_mlme()`, `send_external_auth_status()`, `struct rx_mgmt`):

| `hostap` | Through |
| --- | --- |
| capabilities in `wpa_driver_bsd_get_capa()` | `CAPS`. With `CYWFM_XA_CAP_SAE`: `WPA_DRIVER_FLAGS_SAE` and `WPA_DRIVER_CAPA_KEY_MGMT_SAE`, without `WPA_DRIVER_FLAGS_SME`. Another driver answers `EINVAL`, and nothing changes for it. |
| `EVENT_EXTERNAL_AUTH` (action, BSSID, SSID, AKM) | the `CYWFM_XA_RTM` notice, then `RECV` until `ENOENT`; a kind-1 record fills `struct external_auth` |
| `EVENT_RX_MGMT` | a kind-2 record: `frame` is the payload, `freq` the record's frequency |
| `send_mlme()` | `TX`; 0 on success, -1 on any errno |
| `send_external_auth_status()` | `STATUS` with `status`, `bssid`, `ssid`, `pmkid` |

The association and the 4-way handshake stay as for WPA2: `IEEE80211_IOC_APPIE` with the RSN element (AKM 8, MFPR or MFPC) and `IEEE80211_MLME_ASSOC`. The build side (`sme.c` and `CONFIG_SME`) is item 1 of "What userland lacks".

### Moving to numbers agreed in net80211

If FreeBSD defines requests and messages for this (item 4 of "What userland lacks"), only the dispatch table in `driver/cywfm_sae.c` and the `rt_ieee80211msg()` call change: the table maps a request number to its handler, and the notice type is one constant. The private numbers stay answered for one more release, so that a patched `wpa_supplicant` keeps working, and go after that. If net80211 instead calls a driver method of its own, the handlers move behind that method unchanged.

## 5. Firmware side

### At the `events` stage (only with `sae=1` and `mfp=1`)

1. `cap` is read into a 448-byte buffer, the size `hw.cywfm.fw_get` uses (*source*: `driver/cywfm_fwget.c`). Without the word `sae_ext` the capability stays off, with one line "sae: firmware offers no external SAE".
2. `event_msgs_ext` gets events 187, 188 and 189. Its layout is [U]. The WHD header names a structure of version (1), command, length, largest answer size and mask, with the commands "set bit", "reset bit" and "set mask". The module reads first, with that 4-byte header as input (version 1, command 0, length 24). On success it writes "set mask" with the bits read plus 187 to 189. A refused read or write turns the capability off with one line giving the errno. Each encoding is one function in `cywfm_wlsae.c`, so a different layout found on the chip changes one place. The plain read recorded in section 9 (errno 5, *measured*) carried no input, which may be why it was refused. Probe P2 settles the layout before any code depends on it.
3. With the capability on, `hw.cywfm.sae_cap` reads 1.

The WHD header gives the numbers 187 (external authentication request), 188 (received authentication frame) and 189 (management frame transmit status) [U]. Event 190 is not in that header and is not enabled.

### Join with AKM 8

In `cywfmAssocSend()`, only with the capability on:

- `cywfmWlRsnSecurity()` returns `wpa_auth` `0x40000` [U: `WPA3_AUTH_SAE_PSK` in the WHD header; probe P3 writes it] and `mfp` from the element: 2 with MFPR, 1 with MFPC only, as for WPA2.
- The authentication type is 3 instead of 0 [U: `WL_AUTH_SAE` in the WHD header; board step B3 checks it].
- `extauth_enable` 1 goes out before `wpaie`. The variable reads 1 after a load, takes writes of 0 and 1, and read 0 during a WPA2 association (*measured*). WPA2 joins have always run with the load's value of 1, so the module writes 1 before each SAE join and never writes 0.
- The state machine is armed with the join's SSID, BSSID, channel and AKM (state `ARMED`).

With `sae=1` and the capability off, or with `mfp=0`, the refusal stays. Its log line then names the reason: "WPA3-SAE is not supported" followed by "(no firmware route)" or "(needs hw.cywfm.mfp=1)".

### Events

The handlers run in the event dispatch task (`cywfmEvDispatch()`, `driver/cywfm_evhandlers.c` 260-279, *source*).

- 187 in `ARMED` or `ACTIVE`: state `ACTIVE` with a new generation, a kind-1 record and a notice. The event's address is the BSSID; if it is all zero, the armed BSSID is used. Event data of 60 bytes or more is read with the `auth_status` layout: flags, peer, SSID length at offset 8, SSID, PMKID (the 60-byte size is *measured*, the field order [U]). Flags 2 (abort, `WL_EXTAUTH_ABORT` in the WHD header, [U]) give a kind-1 record with action abort and the state `ARMED`. Shorter data means start. In any other state, and on an interface that is not the primary one (events 187 and 188), the event is counted in `sae_rx_dropped` and dropped.
- 188 in `ACTIVE`: the frame is located by its contents, at the first even offset from 0 to 64 where the frame control is `0x00b0`, the transmitter and the BSSID equal the active BSSID, and the authentication algorithm is 3. The header in front of the frame is [U]. Board step B4 records the offset found; from then on the module tries only that one. A match goes into the ring as a kind-2 record, followed by a notice. No match, a frame over the size limit or a full ring: the frame is counted and dropped, with one line under `hw.cywfm.debug`.
- 189: counted (`sae_tx_status`), its status logged under `hw.cywfm.debug`, not passed up. `sme.c` does not read the transmit status on this path ("What userland lacks", item 3).

The ring holds 4 entries of at most 1024 bytes of frame each. One command can carry more: `CYWFM_BCDC_TX_MAX` is 1518 (`driver/cywfm_bcdc.h` 58), less the BCDC header, the name `mgmt_frame` with its NUL, and the 32-byte header. Received event data can reach 2048 bytes (`CYWFM_EV_DATA_MAX`, `driver/cywfm_var.h` 137, *source*), so the 1024-byte limit applies on receive as well. When the ring is full, the new frame is dropped and counted.

### `TX` request (`mgmt_frame`)

Checked under the lock in this order. Each refusal is counted in `sae_tx_refused` and nothing reaches the firmware:

1. the state is `ACTIVE` (else `ENOTCONN`);
2. a `country` write succeeded since the load (else `ENOTCONN`). Without one, every write of 12 bytes or more halted the firmware (*measured*);
3. the frame has at least 24 + 6 bytes and a body of at most 1024, frame control type management and subtype authentication, the active BSSID as destination, authentication algorithm 3 (else `EINVAL`);
4. no other command of this feature is in flight (else `EBUSY`).

The module then marks the command in flight, drops the lock and writes `mgmt_frame`: a 32-byte header (version 0, dwell time, body length, frame control, channel, destination, BSSID, 2 bytes of padding, packet id) and the body without its 802.11 header. Section 9 of net80211-design.md took that layout from a host driver outside the sources accepted here, so it is [U], and every write made so far was outside an external authentication and halted the firmware (*measured*). Dwell time 0 and the join's channel number are [U] as well; step B4 checks both. The firmware's answer goes back to the caller; a command timeout returns `ETIMEDOUT`.

The write can still halt the firmware. The guards remove the cases measured so far, and a write that races an abort remains possible. A halt takes the existing fault path (`hw.cywfm.fault`, `hw.cywfm.recover`); with `recover` 0 it costs a reload.

### `STATUS` request (`auth_status`)

The state must be `ACTIVE` and the BSSID the active one (else `ENOTCONN` or `EINVAL`). The request is encoded into 60 bytes: flags 4 (success) for status 0, otherwise 3 (fail); peer; SSID length and SSID; PMKID or zeros. The firmware takes a 60-byte write and refuses 4 bytes with "bad length" (*measured*); what it does with flags 3 or 4 is [U]. After success the state becomes `DONE` and the join continues through the existing association events. After a fail it becomes `IDLE`, and the firmware's failed join event leads to SCAN as today.

### End, timeout, abort

No new timer. The join timeout of 8 s (`CYWFM_JOIN_TIMEOUT_MS`, `driver/cywfm_assoc.c` 130) also bounds an external authentication, and the firmware keeps its own `sae_external_auth_timeout` (the name is in the file, *measured*; probe P1 reads it, nothing writes it). When the vap leaves AUTH for anything but RUN with the state `ACTIVE`, `cywfmAssocNewState()` works in net80211's task, before the existing `DISASSOC`. It sets the state to `LEAVING` and waits for a command in flight (`msleep()` on the lock, at most `ctl_timeout_ms` plus 100 ms). Then it writes `auth_status` with flags 3, logs a refusal if there is one and carries on (if a command is still in flight after that wait, the write is skipped, counted in `sae_status_skipped` and logged once, because a write racing a `mgmt_frame` may halt the firmware), sets the state to `IDLE`, and queues a kind-1 record with action abort for userland.

### Locks and threads

One new lock, `cywfmSaeMtx` in `driver/cywfm_sae.c`. It is set up with `MTX_SYSINIT` and lives as long as the module image, like `cywfmWlIoMtx`. It guards the state machine, the copy of the join, the ring, the sequence number and the in-flight flag. It is a leaf: never held with another driver lock, never across a firmware command, `copyin()`, `copyout()`, `malloc()` or `rt_ieee80211msg()`. Its only sleep is `msleep()` on itself in the leave path. It is taken by:

- the event task, for 187, 188 and 189;
- the ioctl wrapper, inside the vap gate and with no driver lock held (the wrapper's rule, `driver/cywfm_poll.c` 54-65);
- net80211's task, for the arming in `cywfmAssocSend()` and the leave in `cywfmAssocNewState()`;
- `cywfmSaeReset()` and `cywfmSaeStop()`.

The poll thread never takes it, and nothing new runs in the poll thread. Firmware commands from the ioctl thread go through `cywfmCtlCall()`, like those of `hw.cywfm.fw_get`. The counters are plain read-only statics, so their sysctls need no `cywfmLifeSx` gate (development.md, "Locks"). The scope and the place in the order go into the header comment of `driver/cywfm_poll.c` and into development.md together with the code.

`RECV` allocates its buffer with `malloc(M_CYWFM, M_WAITOK)` before taking the lock, copies the record out of the ring under the lock, and calls `copyout()` after dropping it.

## 6. net80211

No com or vap method is added or replaced. The vap stays in AUTH during the external authentication, as during any firmware join. Success ends in the existing move from AUTH to RUN after the association event, and `RTM_IEEE80211_ASSOC` reaches `wpa_supplicant` as for WPA2. A failure or timeout ends in SCAN as now. Channels and regulation stay with the firmware; this feature does not touch them.

## 7. Switch and counters

| Name | Kind | Meaning |
| --- | --- | --- |
| `hw.cywfm.sae` | loader tunable, read at load, default 0 | 1: offer external SAE when the firmware has the route and `mfp` is 1 |
| `hw.cywfm.sae_cap` | read-only | 1 when the capability is on for this load |
| `sae_requests`, `sae_aborts` | read-only | events 187 taken as start, as abort |
| `sae_rx`, `sae_rx_dropped` | read-only | Authentication frames passed up, events and records dropped |
| `sae_req_dropped`, `sae_frame_dropped` | read-only | the part of `sae_rx_dropped` that was event 187, event 188 |
| `sae_tx`, `sae_tx_refused` | read-only | `mgmt_frame` writes, `TX` requests refused before the firmware |
| `sae_status`, `sae_status_skipped`, `sae_tx_status` | read-only | `auth_status` writes, writes of a leave skipped because a command was still in flight, events 189 |

Text for [sysctl.md](sysctl.md) and `man/cywfm.4`: "`sae` (default 0): 1 lets the module run WPA3-SAE joins whose authentication `wpa_supplicant` performs (external authentication), on firmware whose `cap` lists `sae_ext`, with `mfp` 1. FreeBSD's `wpa_supplicant` cannot do this yet; the switch only prepares the module. With 0 an SAE join is refused as before." The man page also gets a short paragraph that names the private requests and refers to this document, with `.Xr wpa_supplicant 8`.

## 8. Host-testable part (`driver/cywfm_wlsae.c`)

Pure functions without kernel headers, host test `tests/test_wlsae.c`, at least 98% of lines and branches (100% when only a few lines are missing):

- `cap` word match: word at the start, middle and end; `extsae` against `sae_ext`; no NUL; empty text.
- `event_msgs_ext`: the read input and the "set mask" encoding, bits 187 to 189 at the right byte and bit, a buffer too small, the merge with the mask read.
- event 187: no data, data shorter than 60 bytes, 60 bytes with flags 1, 2 and others, an SSID length over 32.
- event 188: frame at offset 0 and behind a header, not found, wrong algorithm, wrong BSSID, truncated body, over the limit.
- `mgmt_frame`: every refusal of the `TX` check, the header fields at their offsets, the body copied without the 802.11 header.
- `auth_status`: success and fail flags, with and without PMKID, the SSID length clamp, exactly 60 bytes.
- state machine: `IDLE`, `ARMED`, `ACTIVE`, `LEAVING`, `DONE` against every event, a new generation on a repeated start, a BSSID mismatch on `STATUS`, the in-flight flag.
- drops: every refusal counted in `sae_rx_dropped` and in the counter of its event (187 or 188), the drop of an event from another interface, the state names of the debug line.
- ring: push, pop, full (drop counted), oldest first, `EMSGSIZE` with the record kept, wrap-around.
- ABI header: size and offsets of every structure in `cywfm_extauth.h`.

`tests/test_wlkey.c` gets the cases of `cywfmWlRsnSecurity()` with SAE allowed (AKM 8 with MFPR, with MFPC only, with neither; AKM 24, 9 and 25 still refused) and keeps the refusal when SAE is not allowed.

## 9. Error paths

- Firmware file missing: the bring-up ends before `events` and `sae_cap` stays 0. The stop clears a state that is all zero.
- `cap` or `event_msgs_ext` refused, or a command timeout at the `events` stage: the capability stays off with one line, and the stage completes as with `sae=0`.
- No answer during `TX` or `STATUS`: the caller gets `ETIMEDOUT`. The state stays `ACTIVE` until the firmware's events or the join timeout end it.
- Firmware halt: the existing fault path. The poll thread ends, later requests return `ENXIO`, and `recover` decides about a restart. A restart begins with `cywfmStaticsReset()`, so the state starts again at `IDLE`.
- Unload or `wlan0 destroy` during an external authentication: the vap delete moves the vap to INIT, which takes the leave path (`auth_status` fail, then `DISASSOC`). The gate waits for a `TX` or `STATUS` in progress, and `cywfmSaeStop()` clears the ring. Board step B5 runs this.
- Partial start: every stop step works on a state that was never armed.
- No userland listener: `rt_ieee80211msg()` builds no message when the routing socket has no listener (*source*: `rt_makeifannouncemsg()`). Records wait in the ring, new ones are dropped and counted once it is full, and the join times out as a WPA2 join would.

## 10. Open observation: an SAE event on a WPA2 network

Measured on the Pi 5 (module `0.22.14-t91`, step B2 with `sae=1` and `mfp=1`, 20 cycles on a WPA2-PSK network, [boards.md](boards.md#pi-5-external-sae-steps-b1-and-b2-02214-t91)). In 3 of the 20 cycles `sae_rx_dropped` rose to 1. Each time the board was joining again after a flow control stall. The firmware sent event 187 or 188 although no external authentication was running, and the module dropped the event and counted it, as section 9 says (read in source). Which of the two events it was is not known, because that module's counter did not separate them, and neither is why the firmware sent one on a WPA2 network. The WPA2 joins still completed. The same run had one cycle without kernel log lines, with address and ping fine; the reason is not known.

What it settles: an event outside an exchange does occur on the Pi 5's firmware, so the refusal in the state machine is reached on a board. What it leaves open: whether the same events arrive on the Pi 4, and what they carry.

From `0.22.15-t92` the module tells the two apart (compiled for `mmcbr` and `sdiob` on the Pi 4, not run). `sae_req_dropped` and `sae_frame_dropped` split `sae_rx_dropped` by event, and with `hw.cywfm.debug` 1 every dropped event 187 or 188 logs one line:

```
cywfm: sae: event <187|188> (<kind>) dropped on interface <slot> in state <state>: <reason>; status <n> reason <n> auth <n> flags 0x<n> len <n>
```

The line names the kind (`request start`, `request abort` or `frame`), the interface slot, the state the event met, the reason, and the event's status, reason, authentication type, flags and data length. It carries no address. The module writes `extauth_enable` only as 1, before an AKM 8 join; on a WPA2 join the firmware keeps the value it has after a load (*source*: `driver/cywfm_assoc.c`, the comment before that write; the value itself was not read on the chip). Whether a WPA2 join should write 0 waits on a B2 run with these lines. Step B3 with `hw.cywfm.ev_dump` on a WPA3 network shows the event data.
