# Draft: FreeBSD bug report, ip6_output() panic after an interface is removed

Status: **draft, not filed.** To be filed by the owner on bugs.freebsd.org. Not driver-related: the faulting code is in the IPv6 output path and the route lookup of FreeBSD 15.1, and `cywfm` is only the interface that was being removed. The measurements are in [boards.md](boards.md#raspberry-pi-3-model-b), the limit in [limits.md](limits.md).

What was and was not verified:

- Seen on a Raspberry Pi 3 Model B, FreeBSD 15.1-RELEASE-p7 `GENERIC`, during removal of `wlan0`; the faulting instruction was resolved with `addr2line` on the board's kernel debug file **[R]**.
- Reproduced with a test program that binds a UDP socket to the interface's IPv6 address and keeps sending, 2 of 2 runs; avoided with `net.route.algo.inet6.algo=radix6`, 12 of 12 removals **[R]**. The test program is not in the repository; attach it when filing, or use the `nc(1)` steps below, which were **not run**.
- Source lines below are from `releng/15.1`, checked again on 2026-12-11 **[F]**.
- On `main` (`a1819083a501`), `in6_ifstat_inc()` reads `ifp->if_inet6` with no NULL check (`sys/netinet6/in6_var.h:582-586`) and `lradix6_change_cb()` still returns `FLM_REBUILD`. Whether `if_inet6` can be NULL at that point on `main` was not checked, and nothing was run on `main`.
- The analysis was done with the help of an LLM and checked line by line against the source. The report says so.

## Duplicate search

Bugzilla REST `quicksearch` with the `ALL` prefix (2026-12-11): `in6_ifstat_inc`, `if_afdata`, `radix6_lockless`, `ifs6_out_request`, `ip6_output detach`, `ip6_output panic`. Nearest: [279653](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=279653) (page fault in `in6_selecthlim()` after iwlwifi detaches, our comment is on it), the same kind of NULL `if_afdata[AF_INET6]` after detach on another path; [230950](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=230950) (closed, 2018, `ip6_output` route cache after r338306) and [301389](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=301389) (stale `CSUM_TSO`) are different. Filing it as a comment on 279653 instead of a new PR is the owner's choice.

Not searched: Phabricator, mailing lists.

## Fields

```
Product:   Base System
Component: kern
Version:   15.1-RELEASE
Hardware:  arm64
Summary:   ip6_output(): NULL if_afdata[AF_INET6] after interface removal,
           radix6_lockless still returns the removed route
See also:  https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=279653
```

## Description (paste)

```
System:
  FreeBSD 15.1-RELEASE-p7 GENERIC arm64, Raspberry Pi 3 Model B
  (Wi-Fi interface wlan0 from an out-of-tree driver; the interface
  type does not matter, see below), ipv6_enable="YES".

Symptom:
  Removing an interface while a UDP socket bound to one of its IPv6
  addresses still sends panics the kernel:
    Fatal data abort, read of address 0, in ip6_output()
  The faulting instruction is sys/netinet6/ip6_output.c:807,
    in6_ifstat_inc(ifp, ifs6_out_request);
  with ifp->if_afdata[AF_INET6] == NULL. The registers show a send
  from udp6_send() (flags IP_NODEFAULTFLOWID) whose nexthop came
  from fib6_lookup() at line 754.

Cause, read in releng/15.1:
  1. if_detach_internal() (sys/net/if.c) calls rt_flushifroutes()
     (line 1233) and then zeroes ifp->if_afdata; its comment
     (around line 1258) expects threads to see NULL if_afdata.
  2. The default IPv6 lookup algorithm, radix6_lockless, is a copy
     of the table; lradix6_change_cb() (sys/netinet6/in6_fib_algo.c
     :219-223) returns FLM_REBUILD, and the rebuild runs later from
     a callout (sys/net/route/fib_algo.c). Until then fib6_lookup()
     still returns the nexthop of the removed route.
  3. A socket bound to the removed address keeps sending, reaches
     line 807 with that nexthop's ifp and dereferences NULL.

Measured:
  - dtrace on ip6_output() during six removals of wlan0: IPv6
    senders were ntpd (five of its six IPv6 sockets bound to an
    address) and kernel timers.
  - A program binding a UDP socket to wlan0's IPv6 address and
    sending one datagram every 300 us to an address behind the
    default route, while "service netif stop wlan0" and
    "ifconfig wlan0 destroy" run: panic in the first removal,
    2 of 2 runs.
  - The same with sysctl net.route.algo.inet6.algo=radix6:
    12 of 12 removals, no panic.
  - Without a bound socket: no panic in 300 create/destroy cycles
    of a tap(4) interface and 19 removals of wlan0 under a stream
    from an unbound socket.

Steps (not run in this form; the run used the program above):
  1. ifconfig tap0 create inet6 2001:db8:1::2/64 up
     route -6 add default 2001:db8:1::1
  2. yes | nc -6 -u -s 2001:db8:1::2 2001:db8:2::1 9 &
  3. ifconfig tap0 destroy

Expected: the send fails (EHOSTUNREACH or similar).
Actual:   kernel panic in ip6_output().

Workaround: sysctl net.route.algo.inet6.algo=radix6

On main, in6_ifstat_inc() now uses ifp->if_inet6 without a NULL
check (sys/netinet6/in6_var.h); not tested there.

Possibly related: PR 279653 (in6_selecthlim() after iwlwifi detach).

This analysis was done with the help of an AI assistant and checked
against the source by hand.
```
