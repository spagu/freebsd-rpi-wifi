# Draft: FreeBSD bug report, interface routes stay behind in the old FIB

Status: **draft, not filed.** To be filed by the owner. Not driver-related: no Wi-Fi driver or third-party module takes part in the reproducer.

What was and was not verified (2026-11-29):

- Measured on two machines with [tools/fib-route-repro.sh](../tools/fib-route-repro.sh): machine 1, FreeBSD 15.1-RELEASE-p7 GENERIC arm64, 18 cases, raw output `data/zero2w-t44b-run.txt`; machine 2, FreeBSD 15.0-RELEASE GENERIC arm64, 8 cases, raw output `data/pi5-t44c-run.txt` (see "Second machine"). The tables and outputs below are from machine 1 unless they say otherwise.
- Source analysis read on machine 1 in the 15.1-RELEASE tree (`/usr/src/sys`, from `src.txz`). Line numbers are from that tree. The two points that were open in the first draft were read later in a separate `releng/15.1` tree (see "Points traced in the releng/15.1 tree"); their line numbers are from that tree. Nothing was built or run from `main`. The `main` comparison below is from the earlier reading of a mirror. It was not repeated here.
- Decision: **comment on [PR 250552](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=250552), do not open a new PR.** Same root cause. Reasons under "PR 250552".

## Comment text for PR 250552

```
Still present on 15.1-RELEASE-p7 (GENERIC arm64), and with the
default net.add_addr_allfibs=0 it is wider than the loopback route:
the prefix route stays too, destroying the interface does not remove
either route, and the same address cannot be added again afterwards
("File exists"). Same for IPv6. Details, matrix and source reading
below; the reproducer script is attached.
```

The whole comment, ready to paste (plain text, 72 columns): [freebsd-bug-fib-stale-routes-comment.txt](freebsd-bug-fib-stale-routes-comment.txt). Attachments: `tools/fib-route-repro.sh` and `data/freebsd-bug-fib-stale-routes-output.txt` (run output, kept outside the repository) (lo and epair, IPv4, `moved` and `control`, cut from the capture).

If a developer prefers a separate PR, the fields would be:

```
Product:   Base System
Component: kern
Version:   15.1-RELEASE
Hardware:  Any
Summary:   [net] [fib] interface routes stay in the old FIB after
           "ifconfig IF fib N"; address cannot be added again (EEXIST)
See also:  250552
```

### Environment

```
FreeBSD generic 15.1-RELEASE-p7 FreeBSD 15.1-RELEASE-p7
  releng/15.1-n283696-bb03631fe3b7 GENERIC arm64
net.fibs: 2 (raised at run time with sysctl)
net.add_addr_allfibs: 0 (default)
```

Binary install, stock GENERIC kernel. Only scratch interfaces (`lo9`, `epair9a`, `tap9`) and documentation addresses are used.

### Steps to reproduce

```sh
sysctl net.fibs=2
ifconfig lo9 create
ifconfig lo9 inet 198.51.100.9/24
ifconfig lo9 fib 1
ifconfig lo9 inet 198.51.100.9 -alias
ifconfig lo9 destroy
netstat -rn -f inet -F 0        # 198.51.100.9 is still there
ifconfig lo9 create
ifconfig lo9 inet 198.51.100.9/24   # File exists
```

The script runs the same steps with `REPRO_IF=lo|epair|tap`, `REPRO_AF=inet|inet6`, `REPRO_FROM`/`REPRO_TO` (FIBs) and `REPRO_ALLFIBS`, and has the modes `moved`, `control` (no FIB move), `aliasonly` (no destroy) and `cleanup` (manual `route delete` before the re-add).

### Expected

Removing an address removes the routes it installed, whatever FIB the interface is in at that moment. The same address can be added again.

### Actual

`sh fib-route-repro.sh moved` (lo9, IPv4, FIB 0 to 1):

```
== address added in FIB 0
--- netstat -rn -f inet -F 0 (lines with 198.51.100.)
198.51.100.9       link#3             UH              lo9
== after: ifconfig lo9 fib 1
198.51.100.9       link#3             UH              lo9
== after: ifconfig lo9 inet 198.51.100.9 -alias
198.51.100.9       link#3             UH              lo9
== after: ifconfig lo9 destroy
198.51.100.9       link#3             UH              ---
== create lo9 again in FIB 0 and add 198.51.100.9
ifconfig: ioctl (SIOCAIFADDR): File exists
route -n get 198.51.100.9:  interface: lo9  flags: <UP,HOST,DONE,PINNED>
kernel: in_scrubprefix: err=65, prefix delete failed
```

FIB 1 stays empty throughout (`(none)` lines omitted above). The same with epair (broadcast interface), after the destroy:

```
198.51.100.0/24    link#3             U               ---
198.51.100.9       link#1             UHS             lo0
ifconfig: ioctl (SIOCAIFADDR): File exists
kernel: in_scrubprefix: err=51, prefix delete failed
```

Traffic to the stale route, with lo9 destroyed and with a new lo9 without an address: `ping: sendto: Device not configured`.

### Matrix

All on 15.1-RELEASE-p7, `net.add_addr_allfibs=0` unless stated. "Stale" means routes left in the FIB the address was added in.

| Case | Stale after `-alias` and destroy | Re-add of the address |
| --- | --- | --- |
| lo, IPv4, FIB 0 to 1 | host route via lo9 | `File exists` |
| epair, IPv4, FIB 0 to 1 | /24 prefix route and loopback route via lo0 | `File exists` |
| tap, IPv4, FIB 0 to 1 | same as epair | `File exists` |
| lo, IPv6, FIB 0 to 1 | /64 prefix route and loopback route via lo0 | `File exists` |
| epair, IPv6, FIB 0 to 1 | /64 prefix route and loopback route via lo0 | `File exists` |
| lo and epair, IPv4, FIB 1 to 0 | same routes, left in FIB 1 | `File exists` (in FIB 1) |
| lo, IPv4, `add_addr_allfibs=1` | none | works |
| epair, IPv4, `add_addr_allfibs=1` | loopback route via lo0 only | `File exists` |
| lo and epair, `-alias` only, no destroy, then `ifconfig IF fib 0` | routes already there after `-alias` | `File exists` |
| lo and epair, `route -n delete -fib 0` of the stale routes, then re-add | removed by `route delete` | works |
| Control (no FIB move): lo, epair, tap, IPv4; lo, epair, IPv6 | none | works |

What the matrix shows:

- `-alias` is enough. The destroy does not clean up afterwards.
- It happens in both directions, so it is about the FIB changing, not about FIB 0.
- With `add_addr_allfibs=1` the prefix route is added to and deleted from every FIB, so only the loopback route stays. The loopback route follows `if_fib` alone. This is the case 250552 describes.
- In the `add_addr_allfibs=1` epair case, `route get` after the failed re-add shows the default route: the failed add removed the stale loopback route on its way out. A second add was not tried.
- Manual `route -n delete -fib N` of the stale routes is a working cleanup.

### Second machine (2026-11-29)

Hardware: Raspberry Pi 5, 8 GB (4 x Cortex-A76), arm64. Machine 1 is a Raspberry Pi Zero 2 W.

```
FreeBSD generic 15.0-RELEASE FreeBSD 15.0-RELEASE releng/15.0-n280995-7aedc8de6446 GENERIC arm64
net.fibs: 1 at the start, raised to 2 at run time for the test
net.add_addr_allfibs: 0 (default)
```

Binary install, stock GENERIC kernel, the same `tools/fib-route-repro.sh`, same addresses and interface names. Cases: `moved` and `control`, on lo and epair, IPv4 and IPv6 (8 runs, FIB 0 to 1). Raw output of all 8: `data/pi5-t44c-run.txt`.

| Case | Result on machine 2 | Machine 1 |
| --- | --- | --- |
| lo, IPv4, moved | host route via lo9 stays (`---` after destroy), `File exists`, kernel: `in_scrubprefix: err=65, prefix delete failed`, exit 1 | same |
| epair, IPv4, moved | /24 prefix route and loopback route via lo0 stay, `File exists`, kernel: `in_scrubprefix: err=51`, exit 1 | same |
| lo, IPv6, moved | /64 prefix route and loopback route via lo0 stay, `File exists`, exit 1 | same |
| epair, IPv6, moved | /64 prefix route and loopback route via lo0 stay, `File exists`, exit 1 | same |
| lo, epair, IPv4 and IPv6, control | no stale route, address added again, exit 0 | same |

What was the same: every route listing after each step, every `RESULT` line, the `File exists` error of `SIOCAIFADDR`, the two kernel messages, and the exit statuses.

What differed:

- The kernel is 15.0-RELEASE (`releng/15.0-n280995`), not 15.1-RELEASE-p7. The behaviour is the same on both, so it is not new in 15.1. Whether it is the same on 14.x was not tested.
- The hardware differs (SoC, memory, Wi-Fi hardware on the board). The run did not use the Wi-Fi interface, and nothing in the reproducer depends on it.
- Only 8 of the 18 cases were run here. Not run on this machine: `tap`, FIB 1 to 0, `add_addr_allfibs=1`, `aliasonly`, `cleanup`.
- `net.fibs` was 1 at the start here, and was raised to 2 for the test. On machine 1 it was already 2.
- The script's own cleanup removed the two scratch interfaces after each run; afterwards no `198.51.100.` or `2001:db8:9:` route was left in FIB 0 or FIB 1 and the interface list was back to `lo0` and the Wi-Fi interface.

### Source analysis (15.1-RELEASE tree, read, consistent with the runs)

Why the routes stay at `-alias`:

- `sys/net/if.c`, `ifhwioctl()`, `SIOCSIFFIB` (line 2600): only `ifp->if_fib = ifr->ifr_fib;`. The routes of addresses already on the interface are not moved.
- `sys/netinet/in.c`, `in_handle_ifaddr_route()` (line 1012, FIB taken at 1044 from `ifa->ifa_ifp->if_fib`) serves both the add and the delete of the prefix route. `in_scrubprefix()` (1160) deletes in the new FIB, the delete finds nothing, and the error is only logged (line 1253, `err=65` EHOSTUNREACH for a host route, `err=51` ENETUNREACH for a prefix route, set in `rib_handle_ifaddr_info()`, `sys/net/route/route_ifaddrs.c` line 99).
- `sys/net/route/route_ifaddrs.c`, `ifa_maintain_loopback_route()` (line 135): `rib_action(ifp->if_fib, ...)` at line 161 for the loopback route, also without `add_addr_allfibs`.
- IPv6 by the same pattern: `sys/netinet6/nd6_rtr.c`, `nd6_prefix_offlink()` (2159) deletes the prefix route in `ifp->if_fib` (2181); `sys/netinet6/in6.c`, `in6_purgeaddr()` (1417) removes the loopback route through `ifa_del_loopback_route()`.

Why the destroy does not remove them:

- `sys/net/if.c`, `if_detach_internal()` calls `rt_flushifroutes(ifp)` (line 1233). It walks every FIB (`rib_foreach_table_walk_del()`, `sys/net/route/route_helpers.c`) with `rt_ifdelroute()` (`sys/net/route.c` 337) as filter.
- But `rib_walk_del()` (`sys/net/route/route_ctl.c` 1474) deletes with `.prio = NH_PRIORITY_NORMAL` (1490), and `rt_delete_conditional()` (1006) refuses routes of higher priority (line 1034, `EADDRINUSE`). Interface routes are `RTF_PINNED`, which is `NH_PRIORITY_HIGH`. So the walk passes over them. The loopback route also has `nh_ifp` = lo0, so `rt_ifdelroute()` would not match it anyway.
- The nexthop keeps the old ifindex: netstat shows `---` after the destroy and the new interface's name once the index is reused. That is consistent with "Device not configured" on send.

Which step returns `EEXIST` on the re-add:

- `sys/netinet/in.c`, `in_aifaddr_ioctl()` (475) calls `in_addprefix()` (647). That goes through `in_handle_ifaddr_route()` and `rib_handle_ifaddr_info()` to `rib_add_route()`. `add_route_byinfo()` (`route_ctl.c` 726) sets `RTM_F_REPLACE` for a pinned route (781). `add_route_flags()` (787) then finds the old route pinned and returns `EEXIST` (line 824, "Old path is better"). The ioctl fails through `fail1`.
- With `add_addr_allfibs=1` the prefix add succeeds, and `ifa_add_loopback_route()` hits the stale loopback route instead. `ifa_maintain_loopback_route()` returns the `EEXIST` without logging, and `in_aifaddr_ioctl()` goes to `fail2` (line 664). `fail2` calls `in_scrubprefix()`, which deletes the loopback route. That matches the `route get` seen after the failed add.
- The IPv6 re-add and the userland `route delete` were traced afterwards, see "Points traced in the releng/15.1 tree" below.

### Points traced in the releng/15.1 tree (read only)

Line numbers are from a `releng/15.1` source tree (`sys/`), except `sbin/route/route.c`, which was read from the `releng/15.1` branch on GitHub, not from the tree. Read, not run; nothing here was run on a 15.1 kernel under a debugger or with tracing.

Which step returns `EEXIST` when the IPv6 address is added again:

- In IPv6 the first route operation of the add is the loopback route, not the prefix route. `in6_update_ifa()` (`sys/netinet6/in6.c` 787) calls `in6_update_ifa_internal()` (line 801, defined at 1052), which ends in `in6_notify_ifa()` (line 1101, defined at 1550). In `in6_notify_ifa()`, line 1617: `error = ifa_add_loopback_route((struct ifaddr *)ia, ...)`, under `if (!(ia->ia_flags & IFA_RTSELF) && V_nd6_useloopback)`. A new address has no `IFA_RTSELF` flag.
- `ifa_add_loopback_route()` is `ifa_maintain_loopback_route(RTM_ADD, ...)` (`sys/net/route/route_ifaddrs.c` 135). It sets `RTF_HOST | RTF_STATIC | RTF_PINNED` and calls `rib_action(ifp->if_fib, cmd, &info, &rc)` (line 161). The stale loopback host route is in FIB 0, and the new interface is in FIB 0 again.
- `rib_action()` calls `rib_add_route()`, then `add_route_byinfo()` sets `RTM_F_REPLACE` for a `RTF_PINNED` request (`sys/net/route/route_ctl.c` 781). `add_route_flags()` finds the old route with high priority and sets `error = EEXIST` (lines 823-826, comment "Old path is "better" (e.g. has PINNED flag set)").
- `ifa_maintain_loopback_route()` returns that error unchanged (line 165-167, `(cmd == RTM_ADD && error == EEXIST)` returns `error` without logging). `in6_notify_ifa()` goes to `done:` (line 1622) with the error. `in6_update_ifa()` returns it (lines 801-808, it also calls `in6_unlink_ifa()` for a new address), and the ioctl fails with `File exists`.
- `in6_broadcast_ifa()` (line 1114, called at 811 only when `error == 0`) is not reached, so the IPv6 prefix route is not added in that call. This is read from the control flow. It was not checked with a trace that the prefix add is never attempted.
- The IPv4 path is the one in the earlier section (`in_aifaddr_ioctl()` through `add_route_flags()` line 826). In both families the `EEXIST` has the same origin: `add_route_flags()` refusing to replace a pinned route.

How `route delete` from userland gets past the `RTF_PINNED` priority check:

- It passes the check because the delete request carries `RTF_PINNED` itself. `route(8)`, `sbin/route/route.c` line 1558 (in `rtmsg()`, `else { cmd = RTM_DELETE; flags |= RTF_PINNED; }`) sets the flag on every delete.
- rtsock: `sys/net/rtsock.c` line 694 `info->rti_flags = rtm->rtm_flags;`, then `rib_action(fibnum, RTM_DELETE, &info, &rc)` at line 1184. `rib_del_route()` (`route_ctl.c` 924) computes `int prio = get_prio_from_info(info);` (line 965). `get_prio_from_info()` returns `NH_PRIORITY_HIGH` if `info->rti_flags & RTF_PINNED` (lines 230-234). `rt_delete_conditional()` (line 1006) refuses only when `prio < nhop_get_prio(nh)` (line 1034), and a pinned route has `NH_PRIORITY_HIGH`, so a request with `NH_PRIORITY_HIGH` is not refused.
- The netlink path does the same in a different place: `sys/netlink/route/rt.c` `rtnl_handle_delroute()` (1015) calls `rib_del_route_px()` with `(attrs.rta_rtflags & RTF_PINNED) ? RTM_F_FORCE : 0` (lines 1036-1038), and `rib_del_route_px()` turns `RTM_F_FORCE` into `NH_PRIORITY_HIGH` (`route_ctl.c` 586). Whether `route(8)` on 15.1 takes the rtsock or the netlink path was not checked (the source has both, `#ifdef WITHOUT_NETLINK`). Both give the same result.
- The difference to `rib_walk_del()` is therefore the caller's choice of priority: the interface teardown walk is hard-coded to `NH_PRIORITY_NORMAL` (line 1490), the userland delete states its own. This matches the `cleanup` mode working in the matrix.

A fix would either move or re-create the routes of existing addresses in `SIOCSIFFIB`, or refuse `SIOCSIFFIB` while the interface has addresses. The draft patch on 250552 (attachment 219032, 12-STABLE API, deletes the loopback route in all other FIBs) covers only the loopback route. No patch is offered here.

### Not tested

Machines other than the two arm64 boards above, other architectures; 14.x, 15.0, CURRENT/`main` (reading only, see below); vlan, bridge, gif; `setfib(1)` (it sets the process FIB and does not change `if_fib`; read, not run); `ifconfig down/up` or moving back before `-alias` (moving back after `-alias` is the `aliasonly` case); `route flush`; a second re-add after the `fail2` cleanup.

`main` (mirror fetched 2026-11-29, earlier reading): `in_handle_ifaddr_route()`, `in_scrubprefix()` and `SIOCSIFFIB` were textually identical to `releng/15.1`; `route_ifaddrs.c` differed only by an `#include`. `route_ctl.c` (`rib_walk_del()` priority) was not compared.

## PR 250552

Read through the Bugzilla REST API on 2026-11-29 (the HTML page is behind bot protection):

- Status New, version 12.2-STABLE, assigned to net@, opened 2020-10-23, last change 2020-11-08. Summary "[net] [fib] dangling route table entry after destroying interface".
- Reported on 12.1-RELEASE-p10 and 12.2-RC2 with `net.fibs=4`: `ifconfig tap0 create fib 1`, address `192.0.2.1/24`, `ifconfig tap0 fib 2`, address delete, destroy. The loopback route `192.0.2.1 link#4 UHS lo0` stays in FIB 1. The prefix route is gone there.
- One attachment, 219032, "Draft patch to fix 12 STABLE". It changes `ifa_maintain_loopback_route()` in `sys/net/if.c` so that `RTM_DELETE` is repeated in every other FIB. Not obsolete, never reviewed in the PR.

Comparison: same trigger (`ifconfig IF fib N` with an address on it) and same root cause (the delete uses the current `if_fib`). 250552 shows only the loopback route because its prefix route was removed. That matches the `add_addr_allfibs=1` case here. The PR does not say which `add_addr_allfibs` value was set, so this match is **unverified**. New here: the prefix route with the default `add_addr_allfibs=0`, IPv6, routes surviving the destroy (pinned routes skipped by `rt_flushifroutes()`), and the `EEXIST` on re-add. That is an extension of the same defect, so the decision is a comment there. Whether a fix landed after 2020 was not established from the commit log, but the 15.1 behaviour shows the PR's case is not fixed there.

## Instructions for the owner

Where: bugs.freebsd.org, an account is needed. Add the comment to 250552. Attach the script and the `moved` and `control` output (from `data/zero2w-t44b-run.txt`, or your own run). Optionally ask in the comment whether the summary should be widened.

Before sending:

1. Run `sh tools/fib-route-repro.sh` and `... control` yourself (root, `sysctl net.fibs=2`; it cannot be lowered again without a reboot) and check that your output matches. A second machine (15.0-RELEASE) has been run already; if you can, also run it on a CURRENT snapshot, and report the result either way.
2. Keep only the test addresses (198.51.100.0/24, 2001:db8:9::/64) and `generic` as host name in what you paste.
3. Check the line numbers against the branch you quote.

Follow-ups: answer with commands and output, keep to the question asked. If a developer asks for a test, run it and report both outcomes. If it stays quiet, one polite ping after a few weeks, or a short mail to freebsd-net@ pointing at the PR. A "works as intended" decision from the area's developers is theirs to make.

Disclosure: the analysis and this text were prepared with an AI assistant. FreeBSD's policy on LLM-generated text and code is still changing. Read the current contribution guidelines before sending. Say in the comment that the text was drafted with an AI assistant and checked by you. You must have reproduced the behaviour yourself and understood each claim; delete anything you cannot confirm. Do not submit generated code as if written by hand.

## Other PRs checked (2026-11-29, earlier search)

| PR | State | Same problem? |
| --- | --- | --- |
| [211106](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=211106) | New | Related: loopback route is added only to the interface FIB when `add_addr_allfibs=1`. Different symptom (route missing, not stale) |
| [271308](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=271308) | Closed, Fixed | `File exists` on `SIOCAIFADDR`, but caused by a prefix learned from a routing daemon in FIB 0, no FIB move involved |
| [282744](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=282744) | Closed, Works As Intended | `setfib 1 route add default` failing; not about stale routes |
| [264858](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=264858), [274483](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=274483) | various | other FIB/route interactions found by search; not read in detail |

Searched with the Bugzilla REST `quicksearch` for `SIOCSIFFIB`, `fib stale`, `if_fib`, `fib dangling`, `fib route interface destroy`, `ifconfig fib alias`, `add_addr_allfibs`. Not searched: reviews.freebsd.org, the commit log of the files.
