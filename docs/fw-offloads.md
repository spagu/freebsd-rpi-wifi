# Firmware offloads: packet filter, ARP and ND, keep-alive, PNO, wake-up

What the chip's firmware can do on its own while the host sleeps or is busy, what FreeBSD offers to drive each of these, and what `cywfm` does about it. The code of sections 2 to 4 has run on the Zero 2 W, the Pi 4 and the Pi 5 (section 7); the Pi 5 runs were made on FreeBSD 15.0 and have not been repeated on 15.1. The hand-over beside an access point is compiled for `mmcbr` and was never loaded. Order of the sections: first what helps a running board in power save (`hw.cywfm.pm`), then preferred network scans, then wake-up.

## Sources and marks

| Mark | Meaning |
| --- | --- |
| **[L]** | Linux `drivers/net/wireless/broadcom/brcm80211/brcmfmac` (`torvalds/linux` master): `core.c`, `cfg80211.c`, `pno.c`, `pno.h`, `fwil_types.h`, `feature.c`, `feature.h`, `fweh.h`; `Documentation/devicetree/bindings/net/wireless/brcm,bcm4329-fmac.yaml` |
| **[O]** | OpenBSD `sys/dev/ic/bwfm.c`, `bwfmreg.h` (master) |
| **[H]** | the public Infineon Wi-Fi host driver header `whd_wlioctl.h` (`WHD/COMPONENT_WIFI6/src/include`, master, written for newer firmware than 7.45): names and layouts only, every one also **[U]** for 7.45 |
| **[F]** | FreeBSD 15.1-RELEASE sources, `sys/`, and `contrib/wpa/src/drivers/driver_bsd.c` of `releng/15.1`; file and line given |
| **[R]** | a measurement on a board or a firmware file |
| **[U]** | unverified: to be checked on the chip, with the probe given |

Facts only, no code taken over. A quoted name is a firmware variable (`GET_VAR` 262, `SET_VAR` 263). All integers little endian, 32 bits unless said.

## 1. What the two firmware files offer

Build tags and capability words from [net80211-design.md](net80211-design.md), section 9 **[R]**:

| Offload | Pi 4 / Pi 5, 7.45.286 | Zero 2 W, 7.45.96.s1 |
| --- | --- | --- |
| ARP offload | tag `aoe` | tag `aoe` |
| ND offload | no `ndoe` in tag or `cap` | tag and `cap` word `ndoe` |
| packet filter | tag `pktfilter` | tag `pktfilter` |
| keep-alive | no `keepalive` in the tag | tag `keepalive` |
| PNO | tag `pno`, `cap` words `epno pfnx` | tag `pno`, `cap` words `epno pfnx` |
| wake on wireless | tag `wowlpf`, `gtkoe` | no `wowl` in the tag |

The images are RAM patches over ROM code (`-roml`), so a missing word proves nothing: only the chip's answer does (the probes in section 7).

## 2. ARP and neighbour discovery offload

### Firmware side

- `arp_ol` takes mode bits: 1 agent, 2 snoop, 4 host auto reply, 8 peer auto reply (`BRCMF_ARP_OL_*` in `fwil_types.h`) **[L]**, the same values as `ARP_OL_*` **[H]**. `arpoe` switches the engine on or off. Linux sets `arp_ol` = agent | peer auto reply (9), then `arpoe` 1; if `arp_ol` fails it takes the feature as absent (`brcmf_configure_arp_nd_offload()`, `core.c`) **[L]**. `ndoe` switches neighbour discovery offload, in the same function **[L]**.
- Host table: `arp_hostip` with one IPv4 address (4 bytes, network order) adds it, `arp_hostip_clear` with no value empties the table; a read of `arp_hostip` returns up to 8 addresses (`ARPOL_MAX_ENTRIES`, `brcmf_inetaddr_changed()`) **[L]**. IPv6: `nd_hostip_clear`, then `nd_hostip` with each 16-byte address (`_brcmf_update_ndtable()`), at most 8 (`NDOL_MAX_ENTRIES`) **[L]**. Further names: `arp_version`, `arp_peerage`, `arp_table_clear`, `arp_stats`, `arp_stats_clear` **[H]**; Linux reads `arp_version` and on version 1 sends the table to interface 0 only **[L]**.
- When: Linux switches the offloads on in the default configuration of the interface (`brcmf_config_dongle()`, `cfg80211.c`), off while an access point runs (`brcmf_cfg80211_start_ap()`) and on again at its stop; also off in promiscuous mode (`core.c`, after `SET_PROMISC`) **[L]**. OpenBSD sets `arp_ol`, `arpoe`, `ndoe` to 0 at every init and never on (`bwfm_init()`) **[O]**. `cywfm` sets the three to 0 at an access point start and restores the values read before the first start at the stop (`driver/cywfm_wlapcfg.c`) **[R]**; the station offloads are switched off before that read and on again after the stop (below).
- No event: the firmware answers ARP requests and neighbour solicitations for the listed addresses without telling the host.

### FreeBSD side

- Address changes reach a driver through the event `ifaddr_event_ext` (`net/if_var.h:357-360`, `IFADDR_EVENT_ADD` 0, `IFADDR_EVENT_DEL` 1) **[F]**. IPv4 invokes it after an address is added (`netinet/in.c:685`, in `in_aifaddr_ioctl()`, with the `in_control` lock held) and after one is removed (`netinet/in.c:806`, `in_difaddr_ioctl()`) **[F]**. IPv6 invokes it on `SIOCDIFADDR_IN6` (`netinet6/in6.c:595`) and from `in6_notify_ifa()` after an address is set up (`netinet6/in6.c:1627`, which warns that the handler may sleep) **[F]**. Autoconfigured addresses (link-local, SLAAC) take the same path.
- The addresses of one interface: `if_foreach_addr_type(ifp, AF_INET or AF_INET6, cb, arg)` (`net/if_var.h:683`), which walks the list inside the network epoch (`net/if.c:4733-4742`) **[F]**.
- An IPv6 address is first tentative while duplicate address detection runs (`IN6_IFF_TENTATIVE`, `IN6_IFF_NOTREADY` in `netinet6/in6_var.h:492-505`) **[F]**, and the end of the detection raises no address event. In the kernel a link-local address carries its zone in bytes 2-3; `in6_clearscope()` removes it (`netinet6/scope6.c:453`, `scope6_var.h:61`) **[F]**.

### Decision and code

Implemented behind `hw.cywfm.arp_offload` and `hw.cywfm.nd_offload` (both 0 by default; 0 sends nothing). `driver/cywfm_offload.c` registers an `ifaddr_event_ext` handler that only queues a task; the task also runs when the station enters or leaves RUN, at an access point's start and stop, and when net80211 switches the promiscuous mode (below). With the gate open (station in RUN, no access point start in hand, interface not promiscuous; `cywfmWlOflGateOf()` in `driver/cywfm_wlofl.c`) it collects the vap's IPv4 addresses and its IPv6 unicast addresses that passed detection (scope cleared, anycast left out), and while one is tentative it looks again every second, ten times at most. `driver/cywfm_offloadfw.c` then sends the plan of `driver/cywfm_wlofl.c`:

| Plan | ARP | ND |
| --- | --- | --- |
| on | `arp_ol` 9, `arpoe` 1, `arp_hostip_clear`, `arp_hostip` per address | `ndoe` 1, `nd_hostip_clear`, `nd_hostip` per address |
| addresses changed | `arp_hostip_clear`, `arp_hostip` per address | `nd_hostip_clear`, `nd_hostip` per address |
| leave RUN, access point start, promiscuous, unload | `arp_hostip_clear`, `arpoe` 0, `arp_ol` 0 | `nd_hostip_clear`, `ndoe` 0 |

The table is always rewritten whole (KIS; at most 9 commands). More than 8 addresses: the first 8 go in, `offload_over` counts it. A plan stops at the first refused step; a refused start is not tried again before the next association.

**A firmware without ND offload.** The first "unsupported" answer (firmware status -23, errno `EOPNOTSUPP`) to a step of the ND plan marks ND offload absent for the rest of the load: `cywfmWlOflNdAbsent()` (`driver/cywfm_wlofl.c`, host test in `tests/test_wlofl.c`) decides, `cywfmOflRun()` (`driver/cywfm_offloadfw.c`) logs one line (`offload: nd: step N (name) answered unsupported, this firmware has no ND offload, none is sent again`), sets the read-only `hw.cywfm.offload_nd_absent` to 1 and does not count it in `offload_errors`; the table function then sends no ND step, neither at an address change nor at the leave. `ndoe` 1, accepted before the refused `nd_hostip_clear`, is left as it is (sending `ndoe` 0 would be another ND step). The state resets at module load only. Every other error, and any "unsupported" answer to an ARP, packet filter or keep-alive step, stays a counted error: this document names only ND as lacking on the CYWFM chips, keep-alive on the CYW43455 is uncertain, and it was accepted. The control path is not changed: the one probe still counts once in `ctl_fw_errors` per load. **[R]** Pi 5 (CYW43455, 7.45.286): `nd_hostip_clear` answers -23; Zero 2 W (43430 family): ND offload works, the table follows the address events. The rule ran on the Pi 4, the Pi 5 and the Zero 2 W (section 7).

**Beside an access point.** `arp_ol`, `arpoe` and `ndoe` have one owner at a time. From an access point's BSS start (on either interface) to the end of its stop they belong to the access point plans; otherwise to the offload task. At the start, before `cywfmApSaveRead()` reads the values the stop writes back, `cywfmOffloadAp()` runs the task and waits for it: the gate is closed, so whatever the module had on goes off with the plans of the last table row (and the packet filter and keep-alive with it, as at a leave). The values the stop restores are therefore never the module's own. At the end of the stop the task is queued again; with the station still in RUN it sends the "on" plans. Linux does the same hand-over (`brcmf_cfg80211_start_ap()`, `brcmf_cfg80211_stop_ap()`) **[L]**. Compiled, never run.

**Promiscuous mode.** The driver sets `ic_update_promisc`, which only queues the task; the task reads `IFF_PROMISC` of the station interface and closes the gate while it is set (the host wants every frame, the packet filter would drop some), as Linux switches the offloads off after `SET_PROMISC` **[L]**. As far as known from net80211 (not checked against the 15.1 source **[U]**), a member of a bridge reaches `ic_update_promisc` only with `IFF_PPROMISC`; the task reads the interface flag either way, at its next run. Side effect with defaults: net80211's own callback printed "need promiscuous mode update callback" at each switch; that line is gone.

Gain: with power save on, an ARP request or a neighbour solicitation for the board no longer wakes the host and the bus. Without power save the gain is the host's own reply.

## 3. Packet filter

### Firmware side

- `pkt_filter_add`: id, type (0 pattern match), negate match, then the pattern: offset from the first byte of the Ethernet header, size n, n bytes of mask, n bytes of pattern (`struct brcmf_pkt_filter_le`, `brcmf_pkt_filter_pattern_le`) **[L]**, the same as `wl_pkt_filter_t` **[H]**. `pkt_filter_enable`: id and enable (`brcmf_pkt_filter_enable_le`) **[L]**. Linux defines the structures and sends none of them **[L]**; OpenBSD has none **[O]**.
- `pkt_filter_delete`, `pkt_filter_mode`, `pkt_filter_list`, `pkt_filter_stats` (matched, forwarded, discarded), `pkt_filter_clear_stats` exist as names **[H]**. Neither the layout of `pkt_filter_delete` (taken to be the id) nor the meaning of the values of `pkt_filter_mode` is in any source read: the module takes 1 to mean "forward only frames that match an enabled filter" **[U]**.

### FreeBSD side

No interface gives a driver a set of frames the host wants beyond the multicast list (`if_foreach_llmaddr()`, already sent as `mcast_list` by `driver/cywfm_mcast.c`) and `IFF_ALLMULTI`. BPF filters run on the host. So the filter can only drop what the stack would drop anyway.

### Decision and code

`hw.cywfm.pkt_filter` = 1 (default 0) installs five rules with ids 100-104 in RUN: every unicast frame (mask `01` on the first byte, pattern `00`), and group frames with EtherType IPv4, ARP, IPv6 or EAPOL (14-byte pattern: group bit and type). Then it reads `pkt_filter_mode`, keeps the value and sets 1. At the leave it writes the kept mode back, disables and deletes the five rules. Group frames of any other EtherType (which `ether_input()` drops) stay in the firmware. The gain is small and the meaning of the mode is open, so this waits for probe P3 before anyone turns it on.

## 4. Keep-alive

### Firmware side

`mkeep_alive`, packed: version (16 bits, 1), length of the fixed part (16 bits), period in ms (32 bits), data length (16 bits), id (8 bits, 0-3), then the frame (`struct brcmf_mkeep_alive_pkt_le`) **[L]**; `WL_MKEEP_ALIVE_VERSION` 1, `WL_MKEEP_ALIVE_FIXED_LEN` = offset of the data (11), precision 500 ms **[H]**. Linux sends version 1, period 30 s, no data (a null data frame) and leaves the length 0, only when the system suspends with wake-up configured (`brcmf_keepalive_start()`, `brcmf_cfg80211_suspend()`) **[L]**. The module sends the length 11 **[U]**.

### FreeBSD side

net80211 in station mode sends no frame of its own to keep an idle association alive, and with this FullMAC chip the access point sees only what the stack sends. No interface sets such a period; it is a setting of the chip.

### Decision and code

`hw.cywfm.keepalive_ms` (default 0): a period, clamped to 1000-3600000 ms, sent as entry 0 with no data when the station enters RUN; period 0 for entry 0 at the leave (taken to switch it off **[U]**).

## 5. Preferred network offload (PNO)

### Firmware side

Order in Linux (`pno.c`) **[L]**: `pfn` 0 and `pfnclear` (stop and empty), `pfn_set` with `brcmf_pno_param_le` (version 2, scan period, lost timeout, flags, RSSI margin, bestn, mscan, repeat, exponent, slow period; Linux sets the immediate scan and adaptive scan bits, repeat 4, exponent 3), `pfn_cfg` with `brcmf_pno_config_le` (report type, channel list), `pfn_macaddr` (random address), `pfn_add` per network (`brcmf_pno_net_param_le`: SSID, flags, infra, auth, `wpa_auth`, `wsec`), at most 16 (`BRCMF_PNO_MAX_PFN_COUNT`), period 10-508 s, then `pfn` 1. The firmware reports a match with event `PFN_NET_FOUND` (33) and a loss with `PFN_NET_LOST` (34) (`fweh.h`), payload `brcmf_pno_scanresults_le` and `brcmf_pno_net_info_le` records **[L]**. The same structures are `wl_pfn_param_t`, `wl_pfn_t`, `wl_pfn_net_info_t` **[H]**.

### FreeBSD side

- `wpa_supplicant`'s BSD back end has no scheduled scan: its operations table has `scan2` and `get_scan_results2`, no `sched_scan` or `stop_sched_scan` (`driver_bsd.c:1855-1889`, `releng/15.1`) **[F]**. It sets roaming to manual (`IEEE80211_IOC_ROAMING`, `IEEE80211_ROAMING_MANUAL`, `driver_bsd.c:1409`) **[F]**, so the decision to scan and to roam is `wpa_supplicant`'s.
- net80211 has background scan (`IEEE80211_C_BGSCAN`, `_ieee80211.h:498`; `IEEE80211_IOC_BGSCAN`, `_BGSCAN_IDLE`, `_BGSCAN_INTERVAL`, `ieee80211_ioctl.h:674-676`), started by received beacons in RUN (`startbgscan()`, `ieee80211_sta.c:1355-1368`, `1640-1658`) and refused unless the driver sets the capability (`ieee80211_ioctl.c:2608-2610`, `3178-3184`) **[F]**. With `IEEE80211_FEXT_SCAN_OFFLOAD` (`ieee80211_var.h:696`), which `cywfm` sets (`driver/cywfm_wlan.c`), net80211 hands each scan to the driver (`ieee80211_scan_sw.c:484`) **[F]**. Roaming by net80211 needs `IEEE80211_ROAMING_AUTO` (`_ieee80211.h:130-132`, `ieee80211_sta.c:151`) **[F]**.
- `IEEE80211_IOC_SCAN_REQ` (103) takes flags, a duration and SSIDs (`ieee80211_ioctl.h:706`, `790-810`): a single scan, no period, no list of networks to wake on **[F]**.

### Decision

**Specification only, no code.** FreeBSD has no request that carries a list of networks and a period, and nothing in userland would send one. A background scan through net80211 is a one-shot scan the module already offloads; PNO is not needed for it. A module tunable with SSIDs would be a private configuration of networks beside `wpa_supplicant.conf`, which owns the networks.

## 6. Wake on wireless

### Firmware side

`wowl` takes a mask (`BRCMF_WOWL_MAGIC` bit 0, `NET` 1, `DIS` 2, `RETR` 3, `BCN` 4, `GTK_FAILURE` 10, `ARPOFFLOAD` 12, `UNASSOC` 24, `PFN_FOUND` 27, ...; `fwil_types.h`), `wowl_pattern` with `add`/`clr`, `wowl_wakeind` (read the reason, write `clear`), `wowl_activate` 1, `wowl_clear` at resume; before it Linux sets `SET_PM` to maximum and starts the keep-alive (`brcmf_configure_wowl()`, `cfg80211.c`) **[L]**. Linux offers it only when the bus says it can wake the host (`bus_if->wowl_supported`, `feature.c:309`) and reads `wowl_cap` **[L]**. The chip wakes the host through the out-of-band line `host-wake` of the device tree node (`interrupts`, `interrupt-names = "host-wake"`, `brcm,bcm4329-fmac.yaml`) **[L]**.

### FreeBSD side

- **The boards do not suspend.** The only suspend path of the kernel is `power_pm_suspend()` (`kern/subr_power.c:76-90`), which does nothing unless a power manager registered; only ACPI registers one (`dev/acpica/acpi.c:727`, `4763`), and the arm64 ACPI sleep entry returns -1 (`arm64/acpica/acpi_wakeup.c:41-44`) **[F]**. PSCI is used only for `CPU_SUSPEND` (idle) (`dev/psci/psci.h:78`, `90`) **[F]**. So there is no state from which Wi-Fi could wake the board.
- **No wake line.** On the Zero 2 W the node `wifi@1` under `mmcnr@7e300000` has only `reg`, `compatible` (`brcm,bcm4329-fmac`) and `phandle`, no `interrupts` (`ofwdump`) **[R]**. Pi 4 and Pi 5 not read **[U]**.
- **The interface exists but has nothing behind it.** `IFCAP_WOL_UCAST`, `IFCAP_WOL_MCAST`, `IFCAP_WOL_MAGIC` (`net/if.h:235-237`, `277-279`, `310`) **[F]**; `SIOCSIFCAP` on a vap reaches the driver through `ic_ioctl` before `ether_ioctl()` (`net/if.c:2643-2649`, `net80211/ieee80211_ioctl.c:3716-3724`) **[F]**; no file in `sys/net80211` uses `IFCAP_WOL` **[F]**.

### Decision

**Specification only, no code.** A wake-up capability on a board that cannot sleep and has no wake line would be a flag with no effect. When FreeBSD gains suspend on these boards, the route is `IFCAP_WOL_MAGIC` on the vap through `ic_ioctl`, the `wowl` sequence above at the kernel's suspend event, and a device tree with a `host-wake` interrupt.

## 7. Probes for the board session

With the module loaded, station associated, `hw.cywfm.pm=1` (docs/sysctl.md for the forms):

| # | Probe | Settles |
| --- | --- | --- |
| P1 | before any tunable: `fw_get=arp_ol`, `arpoe`, `ndoe`, `arp_version`, `pkt_filter_mode`, `mkeep_alive+00`, `pfn`, `wowl`, `wowl_cap` on both chips | which offloads the ROM has, firmware defaults |
| P2 | `arp_offload=1`, `nd_offload=1`, join; `fw_get=arp_hostip/x`, `nd_hostip/x`; `arp_stats/x` before and after `arping` from a second host; `ifconfig wlan0 alias` add and delete, read the table again | the table follows the address events; peer replies counted; ND refused on the Pi 4 or not |
| P3 | `pkt_filter=1`, join; `fw_get=pkt_filter_list/x`, `pkt_filter_stats+64000000/x`; unicast ping, DHCP renew, an `ndp` exchange, an EtherType 0x88b5 broadcast from a second host | the meaning of mode 1; that wanted frames pass and the test frame is dropped; the layout of `pkt_filter_delete` |
| P4 | `keepalive_ms=10000`, join; capture null data frames from a second host; leave and check that they stop | length 11 accepted; period 0 stops the entry |
| P5 | leave and unload with each tunable 1: no error lines, `offload_errors` 0 | the off plans |
| P6 | each tunable 1, station in RUN; create and start an access point on `wlan1`, read `fw_get=arpoe`, `arp_ol`, `ndoe` on interface 0 and the access point's, `pkt_filter_list`; stop and destroy it, read again; then `tcpdump -i wlan0` (promiscuous) and stop it | off plans logged before `firmware values kept for the stop`, which shows no module value; on plans after the stop; off and on around the promiscuous run; whether the three variables are per interface or global |

### What the boards show

All **[R]**, all with `pm=1` as the probes say, no `EINVAL` from any probe. CYW43455 (firmware 7.45.286): Pi 4 and Pi 5. 43430 family (7.45.96.s1): Zero 2 W. Every board ran through a router: the host that sent the traffic was behind a NAT, so there was no second host on the board's network.

- **Firmware defaults (P1).** CYW43455, the same on both boards: `arp_ol` 0, `arpoe` 0, `ndoe` 0, `arp_version` `0x20120910`, `pkt_filter_mode` 1, `mkeep_alive+00` word `0xb0001`, `pfn` 0, `wowl` 0, `wowl_cap` `0x1b00041f`. 43430: `arp_ol`, `arpoe`, `ndoe` exist and read 0; `arp_version` answers; `pkt_filter_mode` 1; `mkeep_alive+00` answers `01 00 0b 00`, period 0; `pfn` and `wowl` exist and read 0; `wowl_cap` and `pkt_filter_enable` without input answer errno 45; the `arp_peerage` word is `0x4b0`.
- **ARP (P2).** With `arp_offload=1`: `arp_ol` 9, `arpoe` 1, the table follows an alias (1, 2, 1 addresses) on all three boards, `offload_errors` 0, the `arp_stats` words rise with traffic. A ping to the alias through the router is answered.
- **ND (P2).** CYW43455: `nd_hostip_clear` answers errno 45 (unsupported). With the rule of section 2 the load logs one line `answered unsupported`, `offload_nd_absent` reads 1, `offload_errors` stays 0, `ctl_fw_errors` is 1 (the one probe) and no ND step is sent after it. 43430: ND works, the table holds 3 addresses (link-local and two autoconfigured), 4 with an IPv6 alias, 3 after its removal, and `nd off` follows each leave; `offload_nd_absent` 0 and `offload_errors` 0 over join, leave, join, leave.
- **Packet filter (P3).** With `pkt_filter=1` the load logs `packet filter on (mode before: 1)`; the statistics of the filters count; unicast ping, DHCP renew, IPv6 neighbour exchange and the router's link-local answer as without the filter. `pkt_filter_list` shows none of the five rules (empty on the 43430). The firmware's `pkt_filter_mode` reads 1 before the module sets it, so "set 1" changes nothing readable; what mode 1 means is unknown.
- **Keep-alive (P4).** `keepalive_ms=10000`: `offload: keep-alive every 10000 ms: errno 0`, 0 at the leave, length 11 accepted, the period `0x2710` read back, `offload_errors` 0. In 60 s idle on the Zero 2 W the firmware's `txallfrm` rose 33 with it and 20 without (one sample each). The tag-based reading of section 1 (no `keepalive` in the CYW43455 tag) did not hold as far as the command goes: the entry is accepted and read back; whether frames go out was not observed.
- **Leave and unload (P5).** With each switch on and with all four: every leave logs the off plans, every `kldunload` returns 0, `offload_errors` 0 and `offload_over` 0 (on the CYW43455 errors come only from the ND step).
- **Wake side.** The 43430 has the `wowl` variable although its tag lacks `wowl`; only `wowl_cap` is refused there. The CYW43455 reports `wowl_cap` `0x1b00041f`. The module has no wake code (section 6).
- **Beside an access point (P6).** Not run on any board.

Not observable from a host behind a NAT, and therefore open on every board: that the firmware answers an ARP request or a neighbour solicitation from a second host without waking the host (the counters moved, but with the router's requests only); that the packet filter drops an unwanted frame (the EtherType `0x88b5` broadcast was not sent) and that wanted group frames of other types still pass; that keep-alive frames go out on the air and stop at period 0 (no capture). Also open: the layouts of `arp_stats` and `pkt_filter_stats` (the words rise with traffic; no field is named), whether `pkt_filter_delete` removes the five rules (the leave answers errno 0, and `pkt_filter_list` shows no rule before or after), P6, and the power drawn with any switch on (not measured).

## 8. Tunables and counters (for docs/sysctl.md)

`arp_offload`, `nd_offload`, `pkt_filter` (0 or 1), `keepalive_ms` (0 or 1000-3600000), all default 0 and *live* (read at the next association, address change, access point start or stop, or promiscuous switch); counters `offload_v4`, `offload_v6`, `offload_plans`, `offload_errors`, `offload_over`.
