# Draft: FreeBSD bug report, `hw.usb.ucom.cons_unit` from the loader never makes `ucom` an active console

Status: **draft, not submitted.** To be filed by the owner on bugs.freebsd.org (Base System, component `usb`), if he wants to. Written on 2026-11-29 from sources; the one observation on a board is the `kern.console` line of the first boot of the second stopped-boot run on the Raspberry Pi 5 ([pi5-hang-diagnostics.md](pi5-hang-diagnostics.md), section 1). Nothing was built or run for this page. No patch is attached.

Disclosure: the analysis and this text were prepared with an AI assistant. FreeBSD's policy on LLM-generated text and code is still changing. Read the current contribution guidelines before sending, say in the report that the text was drafted with an AI assistant and checked by you, and delete anything you cannot confirm yourself.

## What was checked

The claim in [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md) **holds, with one narrowing**: the loader tunable alone never makes `ucom` active, but a write to `kern.console` from userland (`conscontrol add ucom`) does, because `cnadd()` does not look at the probe priority (`kern_cons.c:230-258`). The decisive lines: `ucom_cnprobe()` tests `ucom_cons_unit != -1` (`usb_serial.c:1653`) from `cninit()`, which runs inside `initarm()`/`hammer_time()`, while the `CTLFLAG_RWTUN` value is copied from the kernel environment only in `sysctl_register_all()`, a `SYSINIT` at `SI_SUB_KMEM` (`kern_sysctl.c:988` on 15.x, `:989` on `main`), that is in `mi_startup()`, after `initarm()`/`hammer_time()` have returned.

| Tree | Commit | Date |
| --- | --- | --- |
| `releng/15.0` | `2b7df8c16dc7` | 2026-09-28 |
| `releng/15.1` | `bb03631fe3b7` | 2026-11-16 |
| `main` | `47372db703f5` | 2026-11-29 |

All read from `git.freebsd.org/src.git` on 2026-11-29. `sys/dev/usb/serial/usb_serial.c` differs between 15.1 and `main` only in the SYSINIT order change `413346fddb5` (2026-08-10); every line quoted below has the same number in all three trees. `share/man/man4/ucom.4` is the same in 15.0 and 15.1; on `main` it gained a SYNOPSIS list of tunables, still without the `cons_*` ones. Paths are relative to `sys/` unless they start with `share/`.

Call order, by tree (line numbers 15.0 / 15.1 / `main`):

| Step | arm64 `arm64/arm64/machdep.c` | amd64 `amd64/amd64/machdep.c` |
| --- | --- | --- |
| loader environment installed as the static kenv (`init_static_kenv(loader_envp, 0)`, `arm64/arm64/machdep_boot.c:211 / 212 / 212`; amd64 in `native_parse_preload_data()`, `:1156 / 1155 / 1190`) | `parse_boot_param()` `:770 / 794 / 796` | `parse_preload_data()` `:1311 / 1310 / 1371` |
| `init_param1()`, which reads a dozen loader tunables with `TUNABLE_INT_FETCH` (`kern/subr_param.c:179-330`) | `:824 / 850 / 852` | `:1365 / 1366 / 1431` |
| `cninit()` | `:867 / 893 / 898` | `:1537 / 1536 / 1602` (or the late call `:1552 / 1551 / 1617`), right after `TUNABLE_INT_FETCH("debug.late_console", ...)` `:1535 / 1534 / 1600` |
| `mi_startup()`, which runs the SYSINITs | `arm64/arm64/locore.S:185` (`bl initarm`) then `:198` (`bl mi_startup`) on `main` | `amd64/amd64/locore.S:84` then `:86` on `main` |

So a `TUNABLE_INT_FETCH()` or `kern_getenv()` in `ucom_cnprobe()` would already see the loader value: `kern_getenv()` falls back to the static environment until `SI_SUB_KENV` (`kern/kern_environment.c:579 / 579 / 621`), and `uart(4)` reads `hw.uart.console` the same way from its console probe (`dev/uart/uart_subr.c:211` on `main`). Other architectures were not checked.

History (`git log` of `usb_serial.c` on `main`): console support came in `655dc9d00a7` (2009-09-28, "experimental support for usb serial console"), with `cn_pri = CN_NORMAL` unconditionally and the variable set by `TUNABLE_INT("hw.usb.ucom.cons_unit", ...)`. `acf4080f439` (2009-11-01) made the probe return `CN_DEAD` while `ucom_cons_unit == -1`; `TUNABLE_INT` was then, as now, a `SYSINIT` at `SI_SUB_TUNABLES` (`sys/kernel.h` at `acf4080f439`, line 288-290). `015bb88ff2b` (2010-11-03) added `cons_subunit`; `83cadd7dcca` (2012) and `af3b2549c4b` (2014, the `CTLFLAG_TUN` fetch rework) moved all three to `CTLFLAG_RWTUN`. Both mechanisms run after `cninit()` in today's call order; whether `cninit()` ran this early on every platform in 2009 was not checked. The probe has not changed since `acf4080f439`.

Not affected by the attach: `ucom_attach_tty()` takes the port into console mode when unit and subunit match (`usb_serial.c:451-471`) but calls `cnadd()` only in the USB device-mode branch (`:473-489`); a host-side adapter never re-enters the console list.

---

```
Title: ucom(4): hw.usb.ucom.cons_unit set in loader.conf never makes
       ucom an active console; cons_* tunables undocumented

System:
  Seen on: FreeBSD 15.0-RELEASE, arm64 (Raspberry Pi 5), kernel
           GENERIC-MMCCAM plus "device ucom" and "device uchcom"
  Code:    the same in releng/15.0 (2b7df8c16dc7), releng/15.1
           (bb03631fe3b7) and main (47372db703f5)

Steps to reproduce (only step 3 was seen by us; the rest follows
from the sources and was not run):
  1. Build a kernel with the USB serial layer compiled in, e.g.
       include GENERIC
       ident   GENERIC-UCOM
       device  ucom
       device  uftdi        # or the driver of the adapter at hand
     (GENERIC has ucom only as a module, and a console driver in a
     module is never in the kernel's cons_set.)
  2. In /boot/loader.conf:  hw.usb.ucom.cons_unit="0"
     (boot_multicons="YES" if other consoles should stay active).
  3. Boot and run:
       sysctl hw.usb.ucom.cons_unit kern.console
     Seen on the Pi 5:  kern.console: ttyu0,/ttyu0,ucom,ttyv0,
     ucom is listed after the "/" (available), not before it
     (active), although hw.usb.ucom.cons_unit reads 0.
  4. "conscontrol add ucom" makes it active; kernel printf() output
     then goes to ttyU0 (not run by us).

Expected: with the tunable set from the loader, ucom is probed as a
  live console in cninit() and kernel messages reach ttyU<unit> once
  the adapter has attached.
Actual:   ucom stays CN_DEAD; nothing but a write to kern.console
  from userland makes it a console.

Analysis:
  sys/dev/usb/serial/usb_serial.c (same lines in all three trees):
    130 static int ucom_cons_unit = -1;
    135 SYSCTL_INT(_hw_usb_ucom, OID_AUTO, cons_unit, CTLFLAG_RWTUN,
    136     &ucom_cons_unit, 0, "console unit number");
   1651 ucom_cnprobe(struct consdev  *cp)
   1653         if (ucom_cons_unit != -1)
   1654                 cp->cn_pri = CN_NORMAL;
   1655         else
   1656                 cp->cn_pri = CN_DEAD;

  ucom_cnprobe() is called from cninit() (kern/kern_cons.c:182-188),
  which arm64 calls in initarm() (arm64/arm64/machdep.c:898 on main)
  and amd64 in hammer_time() (amd64/amd64/machdep.c:1602 or 1617),
  both before mi_startup().  A CTLFLAG_TUN sysctl gets its loader
  value when it is registered, in sysctl_register_all(), which is
  SYSINIT(sysctl, SI_SUB_KMEM, ...) (kern/kern_sysctl.c:977-989 on
  main).  So the probe always sees -1.

  The kernel environment is available at that point: init_param1()
  and the debug.late_console fetch just before cninit() use
  TUNABLE_INT_FETCH, and uart(4) reads hw.uart.console with
  kern_getenv() from its probe.

  The attach path (ucom_attach_tty(), usb_serial.c:451-471) does read
  the loaded tunable and puts the port into console mode (it opens
  the tty and keeps it for console output), but for a host-side
  adapter it never calls cnadd(), so the port is a console that the
  kernel does not write to until kern.console is changed.

  ucom_cnprobe() has looked like this since acf4080f439 (2009-11-01);
  the variable was a TUNABLE_INT (SI_SUB_TUNABLES) then and is a
  CTLFLAG_RWTUN sysctl since af3b2549c4b (2014).

Documentation:
  ucom(4) (SYSCTL VARIABLES; on main also SYNOPSIS) lists
  hw.usb.ucom.debug, device_mode_console and pps_mode only.
  hw.usb.ucom.cons_unit, cons_subunit and cons_baud appear in no
  manual page under share/man, and nothing says that a ucom console
  needs "device ucom" in the kernel rather than ucom.ko.

Impact: a USB serial adapter cannot be made a kernel console from
  loader.conf alone.  With the tunable set, the matching port is
  taken over at attach and no longer works as a tty, yet receives no
  kernel output either.

What a fix could look like (no patch attached):
  - fetch the tunable in ucom_cnprobe() with TUNABLE_INT_FETCH()
    (and the subunit and speed with it), as uart(4) does with
    hw.uart.console;
  - choose a priority that does not take the primary console away
    from uart(4) or vt(4) without boot_multicons: output before the
    adapter attaches is dropped (ucom_cnputc() returns while
    ucom_cons_softc is NULL, usb_serial.c:1712-1719);
  - document the three tunables in ucom(4), with the need for
    "device ucom" and the adapter's driver in the kernel.

The analysis and this text were drafted with an AI assistant and
checked against the sources by me.
```

## Duplicate search, 2026-11-29

- Bugzilla REST `quicksearch` with the `ALL` prefix (open and closed, summaries): `ucom_cnprobe`, `cons_unit`, `hw.usb.ucom.cons_unit`, `cons_subunit`, `cons_baud`, `ucom console`, `usb serial console`, `ucom_cons_softc`, `ucom(4) console`, `kern.console`, `serial console usb`: no hit. `ucom`: 44 PRs, none about the console; `conscontrol`: 4 PRs, none about `ucom` ([191080](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=191080) is `conscontrol add /dev/ttyu0` returning ENXIO for a `uart`). Comment search (`longdesc`) for `cons_unit`: 6 PRs, all with the value in a `sysctl` dump or advice, among them [149283](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=149283) (2010, "Works As Intended": a left-over `hw.usb.ucom.cons_unit=0` made the port unusable as a tty, consistent with the attach path above) and [158650](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=158650); `ucom_cnprobe`: none.
- reviews.freebsd.org global search (public): `ucom_cnprobe`, `cons_unit`, `ucom console`, `usb_serial`. Only the commits that added the tunables and four unrelated `usb: serial:` reviews (D47950-D47952, D9183); no review about the console probe.
- Mailing lists, through a web search engine (the archives have no search of their own that I could use): freebsd-usb@ [2011-10, "serial console on USB ?"](https://lists.freebsd.org/pipermail/freebsd-usb/2011-October/010726.html), `cons_unit=0` and `cons_baud` in `loader.conf` on RELENG_8, "it did not work"; the [one reply](https://lists.freebsd.org/pipermail/freebsd-usb/2011-October/010727.html) says USB drivers become functional late in boot, nothing about the probe. freebsd-hackers@ [2017-11, "Is ddb(4) over a USB-to-Serial port possible?"](https://lists.freebsd.org/pipermail/freebsd-hackers/2017-November/051735.html), where the tunables are recommended and, in a [later reply](https://lists.freebsd.org/pipermail/freebsd-hackers/2017-November/051770.html), said to go in `loader.conf`, kenv or sysctl "before attaching the device"; no result reported.
- Not reached: freebsd-arm@ beyond the web search engine (no thread found), the new-style archives' full text, IRC, forums.

## Before sending

1. Rerun step 3 on the kernel you report from and paste the `kern.console` line; if you can, run step 4 and say whether kernel lines arrived (the repository's harness has the `conscontrol add ucom` step written, not run).
2. Recheck the line numbers against the branch you quote.
3. Keep the Wi-Fi driver out of it: the report needs only the kernel config of step 1.

Context in this repository: [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md) (section 1, the adapter as a console), [serial-console.md](serial-console.md).
