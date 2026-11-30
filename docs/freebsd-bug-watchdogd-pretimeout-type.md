# Draft: FreeBSD bug report, `watchdogd --pretimeout` passes a 4-byte count of seconds to an 8-byte `sbintime_t` ioctl

Status: **draft, not submitted.** To be filed by the owner on bugs.freebsd.org (Base System, component `bin`), if he wants to. Written on 2026-11-29 from sources. Nothing in it ran on a board or any other machine. No patch is attached; the fix is two lines, stated below.

Disclosure: the analysis and this text were prepared with an AI assistant. FreeBSD's policy on LLM-generated text and code is still changing. Read the current contribution guidelines before sending, say in the report that the text was drafted with an AI assistant and checked by you, and delete anything you cannot confirm yourself.

A separate report from [freebsd-bug-watchdog-soft-timeout-action.md](freebsd-bug-watchdog-soft-timeout-action.md): that one is the kernel's callback reading the wrong action, this one is the daemon passing the wrong type. Different files, different fixes.

## What was checked

The mismatch **is real in all three trees** and is a defect on little-endian platforms. The decisive lines: `static u_int pretimeout` (`watchdogd.c:79`) is passed by address to `WDIOC_SETPRETIMEOUT` (`watchdogd.c:430`), whose `_IOW` encodes `sizeof(sbintime_t)` = 8 (`watchdog.h:44`, `ioccom.h:64` on 15.x, `:65` on `main`). The kernel copies 8 bytes from that address and passes them on as an `sbintime_t` (`watchdog.c:403` on 15.x, `:405` on `main`).

| Tree | Commit | Date |
| --- | --- | --- |
| `releng/15.0` | `2b7df8c16dc7` | 2026-09-28 |
| `releng/15.1` | `bb03631fe3b7` | 2026-11-16 |
| `main` | `47372db703f5` | 2026-11-29 |

Read from the GitHub mirror of `freebsd-src` at those commits on 2026-11-29. Files: `usr.sbin/watchdogd/watchdogd.c` and `watchdogd.8`, `sys/sys/watchdog.h`, `sys/sys/ioccom.h`, `sys/dev/watchdog/watchdog.c`, `sys/kern/sys_generic.c`, `share/man/man4/watchdog.4`. `watchdogd.c` and `watchdog.h` are byte-identical in the three trees (and in `stable/15` at `0f5a6a0ec860`, 2026-11-28). `stable/14` still has `WDIOC_SETPRETIMEOUT _IOW('W', 47, int)` (`watchdog.h:43`), so 14.x is not affected. A code search of `main` finds no other user of `WDIOC_SETPRETIMEOUT` than `watchdogd.c`.

Copy-in, by tree: `size = IOCPARM_LEN(com)` and `copyin(uap->data, data, (u_int)size)` in `sys_ioctl()` (`sys_generic.c:679` and `:705` on 15.0 and 15.1); on `main` the same in `user_ioctl()` (`:747` and `:773`). The size comes only from the command word; the kernel cannot know that userland's object is 4 bytes.

History: `26d6617f3e5` ("watchdog: Convert to using sbintime_t format", D49183, authored 2025-02-26, committed 2025-08-14) changed `WDIOC_SETPRETIMEOUT` from `_IOW('W', 47, int)` to `_IOW('W', 57, sbintime_t)` and converted `WDIOC_SETTIMEOUT` in `watchdogd.c`, but left `u_int pretimeout` and its `ioctl()` call as they were. Before that commit the types matched (4 and 4 bytes, seconds on both sides: the old kernel case multiplied by `SBT_1S`, as `WDIOC_SETPRETIMEOUT_14` still does at `watchdog.c:363` on `main`). The file has had no commit since.

Other ioctls in `watchdogd.c`, checked for the same pattern: `WDIOC_SETSOFT` (`int softtimeout_set`, `:410`), `WDIOC_SETSOFTTIMEOUTACT` (`int`, `:421`), `WDIOC_SETPRETIMEOUTACT` (`int`, `:438`) and `WDIOC_CONTROL` (`u_int control`, `:388`, defined with `int`) match in size and meaning; `WDIOC_SETTIMEOUT` gets an `sbintime_t` (`:379`). Only `WDIOC_SETPRETIMEOUT` is wrong.

---

```
Title: watchdogd(8): --pretimeout passes a u_int of seconds to
       WDIOC_SETPRETIMEOUT, which takes an sbintime_t

System:
  Code: the same in releng/15.0 (2b7df8c16dc7), releng/15.1
        (bb03631fe3b7) and main (47372db703f5); since 26d6617f3e5
        (2025-08-14).  stable/14 is not affected.
  Seen: not run; read from the sources.

Analysis (line numbers for main; 15.x in brackets where different):
  usr.sbin/watchdogd/watchdogd.c (same lines in all three trees)
     79 static u_int pretimeout = 0;
    708                 pretimeout = fetchtimeout(0, lopt, optarg, 0);
    430         error = ioctl(fd, WDIOC_SETPRETIMEOUT, &pretimeout);
    740         if (pretimeout >= timeout_sec) {   /* seconds */
  sys/sys/watchdog.h (all three trees)
     44 #define WDIOC_SETPRETIMEOUT _IOW('W', 57, sbintime_t)
  sys/kern/sys_generic.c
    747 [679] size = IOCPARM_LEN(com);                     /* 8 */
    773 [705] copyin(udata, data, size)
  sys/dev/watchdog/watchdog.c
    405 [403] error = wd_set_pretimeout(*(sbintime_t *)data, false);
    280 [278] if (newtimeout >= utime) { ... return EINVAL;
    298 [296] timeout_left = utime - newtimeout;
    312 [310] callout_reset_sbt(&wd_pretimeo_handle, timeout_left, ...

  The kernel copies 8 bytes from &pretimeout, a 4-byte static.  The
  other 4 bytes are whatever object the compiler and linker placed
  after it (it is in .bss, not on the stack); the source does not say
  which.  The value is then taken as 32.32 fixed point (SBT_1S is
  1 << 32), while watchdogd means whole seconds.

Effect (inferred from the code, not observed), little-endian
  (amd64, arm64, armv7, riscv64, i386), watchdogd --pretimeout 10:
  the u_int becomes the low half, the fraction: 10 / 2^32 s, about
  2.3 ns.  The high half, the seconds, is the neighbouring 4 bytes.
  - If they are 0: the call succeeds and the pre-timeout callout is
    armed 2.3 ns before the timeout itself (re-armed at every pat,
    watchdog.c:183), so the pre-timeout action runs together with
    the timeout, too late for a log line or a dump before a hardware
    reset.
  - If they hold a number of seconds >= the timeout (for example
    timeout_sec, declared right after pretimeout at line 80): EINVAL,
    watchdogd prints "setting WDIOC_SETPRETIMEOUT 10: Invalid
    argument", disables the watchdog (line 452) and exits with
    "patting the dog" (line 143).
  - Otherwise: a pre-timeout of that many seconds, unrelated to the
    argument.
  Big-endian (powerpc64): the u_int lands in the high half, so the
  pre-timeout is the requested seconds plus less than one second; it
  works by accident.
  Which case a given build hits depends on its data layout.

How to observe (not run): with any watchdog(4) backend, or with
  --softtimeout, start
    watchdogd --pretimeout 10 -t 30
  and read the value back with a few lines of C:
    #include <sys/types.h>
    #include <sys/ioctl.h>
    #include <sys/watchdog.h>
    #include <fcntl.h>
    #include <stdio.h>
    int main(void) {
        sbintime_t s;
        int fd = open("/dev/" _PATH_WATCHDOG, O_RDWR);
        if (fd < 0 || ioctl(fd, WDIOC_GETPRETIMEOUT, &s) < 0)
            return (1);
        printf("%#jx\n", (uintmax_t)s);
        return (0);
    }
  Expected: 0xa00000000 (10 s).  If watchdogd exits at start, the
  EINVAL case above is the one.  With
    watchdogd --softtimeout --pretimeout 20 --pretimeout-action log \
        -t 30 -s 2 -e false
  the expected log line "watchdog pre-timeout, WD_SOFT_LOG" comes
  10 s after the last pat, before "watchdog soft-timeout".

Suggested fix (two lines in watchdog_onoff(), watchdogd.c:429-430):
    if (pretimeout_set) {
            sbintime_t pre = (sbintime_t)pretimeout * SBT_1S;
            error = ioctl(fd, WDIOC_SETPRETIMEOUT, &pre);
  The warn() at 432-433 can keep printing pretimeout.  Changing the
  type of the variable instead would also touch the seconds check at
  line 740.

Documentation: watchdog(4) on 15.0 and 15.1 still lists
  WDIOC_SETPRETIMEOUT with an int argument; main has sbintime_t.

Related, not duplicates: PR 292616 (14 userland on a 15 kernel, fixed
  by d08cb1dc174, EN-26:28.watchdog) and PR 294490 (WDIOCPATPAT
  renamed, manual not updated), both follow-ups of 26d6617f3e5.

The analysis and this text were drafted with an AI assistant and
checked against the sources by me.
```

## Duplicate search, 2026-11-29

- Bugzilla REST `quicksearch` with the `ALL` prefix (open and closed): `WDIOC_SETPRETIMEOUT`, `pretimeout`, `watchdogd pretimeout`, `watchdogd sbintime`, `watchdog sbintime`: no hit. Comment search (`longdesc`): `WDIOC_SETPRETIMEOUT`, `wd_set_pretimeout`: none; `pretimeout`: 176597 (2013, fixed typo), 288777 (14.3, before the change), 224359 (2017, `ipmi` panic): none about the type. Every `watchdog` PR opened since 2025 by summary: [292616](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=292616) and [294490](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=294490), named in the report; neither mentions `--pretimeout`.
- The review of the change, [D49183](https://reviews.freebsd.org/D49183): its page text has no mention of `pretimeout` (inline comments that load separately were not read). The global search of reviews.freebsd.org did not return usable results to a script (the query was not applied), so it was **not run**; terms to try by hand: `pretimeout`, `WDIOC_SETPRETIMEOUT`, `watchdogd sbintime`.
- Commit history of `watchdogd.c`, `watchdog.h` and `watchdog.c` on `main`: no commit after `26d6617f3e5` touches the pretimeout path in the daemon.
- Mailing lists, through a web search engine restricted to lists.freebsd.org, bugs, reviews and the forums: only the EN-26:28.watchdog notice (PR 292616) and older pretimeout threads. Not reached: the archives' own full text, freebsd-current@ and freebsd-hackers@ beyond the search engine, IRC.

## Before sending

1. Run the read-back on a stock 15.x system (amd64 or arm64) and paste the value, or the two error lines if the daemon exits; say which architecture.
2. Recheck the line numbers against the branch you quote.
3. If [freebsd-bug-watchdog-soft-timeout-action.md](freebsd-bug-watchdog-soft-timeout-action.md) is filed first, mention its PR number here: the soft-timeout test there uses no `--pretimeout`, so the two do not mix.

Seen on the way, **not** part of this report (each read from source only):
- `-x exit_timeout` has been parsed but never used since `69f7d6912a2` (Control ioctl, 2025), which replaced `watchdog_patpat(exit_timeout)` with `watchdog_control(WD_CTRL_DISABLE)`; it is also a `u_int` holding an `sbintime_t` (`watchdogd.c:78`, `:701`), whose low 32 bits are 0 for whole seconds; `watchdogd.8` still documents `-x`.
- The error message of the seconds check prints `ts.tv_sec` from an uninitialised local `struct timespec ts` (`watchdogd.c:639`, `:744`).
- `timeout < WD_TO_1SEC` (`watchdogd.c:737`) compares an `sbintime_t` with 30, a power-of-two-nanoseconds exponent.
- `WDIOC_GETTIMELEFT` returns the seconds since the last pat, not the seconds left (`wd_get_time_left()`, `watchdog.c:240` on `main`, `:238` on 15.x).
