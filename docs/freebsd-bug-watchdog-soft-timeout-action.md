# Draft: FreeBSD bug report, the software watchdog ignores `--softtimeout-action`

Status: **draft, not submitted.** To be filed by the owner on bugs.freebsd.org (Base System, component `kern`), if he wants to. Written on 2026-11-29 from sources. Nothing in it ran on a board: the software watchdog has not been used in this repository's test boots ([pi5-hang-diagnostics.md](pi5-hang-diagnostics.md), section 4, has it as a measure, not run). No patch is attached.

Disclosure: the analysis and this text were prepared with an AI assistant. FreeBSD's policy on LLM-generated text and code is still changing. Read the current contribution guidelines before sending, say in the report that the text was drafted with an AI assistant and checked by you, and delete anything you cannot confirm yourself.

## What was checked

The claim in [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md) **holds as stated.** Decisive: `wd_softtimeout_act` occurs exactly twice in `sys/dev/watchdog/watchdog.c`, at its definition (line 72) and at the assignment in the `WDIOC_SETSOFTTIMEOUTACT` case (345 on `main`, 343 on 15.x); `wd_timeout_cb()`, the handler of both callouts, tests only `wd_pretimeout_act` (lines 250-261 on `main`).

| Tree | Commit | Date |
| --- | --- | --- |
| `releng/15.0` | `2b7df8c16dc7` | 2026-09-28 |
| `releng/15.1` | `bb03631fe3b7` | 2026-11-16 |
| `main` | `47372db703f5` | 2026-11-29 |

All read from `git.freebsd.org/src.git` on 2026-11-29. Files: `sys/dev/watchdog/watchdog.c` (in full), `sys/sys/watchdog.h`, `usr.sbin/watchdogd/watchdogd.c`, `usr.sbin/watchdogd/watchdogd.8`, `share/man/man4/watchdog.4`, `share/man/man9/watchdog.9`. 15.0 and 15.1 differ in `watchdog.c` by two type fixes (lines 113 and 145; `d08cb1dc174` on `main`); `main` adds `#ifdef COMPAT_FREEBSD14` around `wd_ioctl_patpat()` (`5b63afc09a8`), which moves the lines after it down by two. `watchdog.h` and `watchdogd.c` are identical in all three; `watchdogd.8` differs on `main` only in an e-mail address; `watchdog.4` on `main` documents the new sbintime ioctls, with the same `WDIOC_SETSOFTTIMEOUTACT` text.

History: `git log -S wd_softtimeout_act` finds one commit, `4b9b732ac00` (2013-02-27, "watchdogd(8) and watchdog(4) enhancements", r247405), which added both actions, both callouts and the shared callback; its `wd_timeout_cb()` already tested only `wd_pretimeout_act` (lines 178-189 of that version). It has never read the soft action.

---

```
Title: watchdog(4): software watchdog timeout ignores the action set
       with WDIOC_SETSOFTTIMEOUTACT (watchdogd --softtimeout-action)

System:
  Code: the same in releng/15.0 (2b7df8c16dc7), releng/15.1
        (bb03631fe3b7) and main (47372db703f5); unchanged since
        4b9b732ac00 (r247405, 2013)
  Seen: not run by me; an earlier report of the symptom is linked
        below

Steps to reproduce (not run; no hardware watchdog needed, watchdog.c
is "standard" in sys/conf/files; stop any running watchdogd first):
  1. watchdogd --softtimeout --softtimeout-action printf -t 8 -s 2 \
         -e false
     (-e false: the test command fails, so the daemon stops patting
     and the software callout fires about 8 s later)
  2. After 10 s: dmesg | tail -3; then pkill watchdogd
  3. Optional, on a test machine only:
     watchdogd --softtimeout --softtimeout-action panic -t 8 -s 2 \
         -e false

Expected (watchdogd(8): "--softtimeout-action action  Set the
  timeout action for the softtimeout"; watchdog(4):
  "WDIOC_SETSOFTTIMEOUTACT int  Set the action when a soft timeout
  occurs"):
  1. "watchdog soft-timeout, WD_SOFT_PRINTF" on the console;
  3. a panic.
Actual (from the code):
  1. only "watchdog soft-timeout, WD_SOFT_LOG" (log(9), the default
     of the pre-timeout action);
  3. the same log line, no panic.
  Adding --pretimeout-action printf (or panic) gives the printf line
  (or the panic) for the soft timeout.

Analysis (line numbers for main; 15.x in brackets where different):
  sys/dev/watchdog/watchdog.c
     67 static int wd_pretimeout_act = WD_SOFT_LOG;
     72 static int wd_softtimeout_act = WD_SOFT_LOG;  /* action for
                                                       the software
                                                       timeout */
    162 (void) callout_reset_sbt(&wd_softtimeo_handle,
    163     sbt, 0, wd_timeout_cb, "soft", 0);
    245 [243] wd_timeout_cb(void *arg)
    250 [248] if ((wd_pretimeout_act & WD_SOFT_DDB)) {
    257 [255] if ((wd_pretimeout_act & WD_SOFT_LOG))
    259 [257] if ((wd_pretimeout_act & WD_SOFT_PRINTF))
    261 [259] if ((wd_pretimeout_act & WD_SOFT_PANIC))
    312 [310] (void) callout_reset_sbt(&wd_pretimeo_handle,
    313 [311]     timeout_left, 0, wd_timeout_cb, "pre", 0);
    342 [340] case WDIOC_SETSOFTTIMEOUTACT:
    345 [343]         wd_softtimeout_act = u;
    350 [348] case WDIOC_SETPRETIMEOUTACT:
    353 [351]         wd_pretimeout_act = u;

  Both callouts run wd_timeout_cb(); the argument only changes the
  word in the message.  wd_softtimeout_act is written at line 345 and
  read nowhere.  watchdogd(8) does send the ioctl
  (usr.sbin/watchdogd/watchdogd.c:420-428).

  The example in watchdogd(8) ("--softtimeout --softtimeout-action
  log,printf --pretimeout 15 --pretimeout-action log,printf") sets
  both actions to the same value, so it behaves as documented.

Earlier report of the symptom (no PR found): freebsd-hardware@,
  October 2024, "Re: watchdog timer programming (progress)":
  https://lists.freebsd.org/archives/freebsd-hardware/2024-October/000133.html
  https://lists.freebsd.org/archives/freebsd-hardware/2024-October/000134.html
  https://lists.freebsd.org/archives/freebsd-hardware/2024-October/000135.html
  The second message notes that watchdog.c does not seem to use
  wd_softtimeout_act; in the third, the panic was reached with
  "--pretimeout-action panic --softtimeout --softtimeout-action
  panic", which fits the code above.

Impact: a software-only watchdog configured to panic (to get a dump
  or a reboot after a hang) only writes a log line, unless the
  pre-timeout action is set to the same value.

What a fix could look like (no patch attached): let wd_timeout_cb()
  choose the action by the callout that fired, wd_softtimeout_act for
  the "soft" callout and wd_pretimeout_act for "pre" (for example by
  passing the action, or a pointer to it, as the argument).  Setups
  that rely on --pretimeout-action alone to make the soft timeout
  panic would then need --softtimeout-action as well; a line in the
  release notes would cover that.

The analysis and this text were drafted with an AI assistant and
checked against the sources by me.
```

## Duplicate search, 2026-11-29

- Bugzilla REST `quicksearch` with the `ALL` prefix (open and closed, summaries): `watchdogd` (6 PRs), `watchdog soft`, `watchdog timeout action`, `softtimeout`, `pretimeout` (none), and every `watchdog` PR since 2013 by summary: none about the actions. Comment search (`longdesc`): `wd_softtimeout_act`, `WDIOC_SETSOFT`: none; `wd_timeout_cb`: [176597](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=176597) (2013, typo in debug code, fixed) and [288777](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=288777) (open, 14.3 freezes; its panics come from a pre-timeout with `--pretimeout-action log,printf,panic`, so the action worked as set); `softtimeout-action`, `softtimeout`: [255289](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=255289) (an MMC panic; its reporter runs `--softtimeout --softtimeout-action printf,log`, which by this code only logs), [237331](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=237331), [258727](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=258727) (the `da(4)` `softtimeout` sysctl, unrelated); `WD_SOFT_PANIC`: 288777 only.
- reviews.freebsd.org global search (public): `wd_softtimeout_act`, `wd_timeout_cb`: no result; `softtimeout`: D13713 (make `SW_WATCHDOG` dynamic) and two `da(4)` reviews; `watchdog pretimeout`: [D60468](https://reviews.freebsd.org/D60468) (open, "watchdog: Just pat existing watchdogs when dumping"; its diff returns early from `wdog_kern_pat_sbt()` while dumping and does not touch the callback); `watchdogd`: D2556, D57231, unrelated.
- Mailing lists, through a web search engine: the freebsd-hardware@ thread above (September/October 2024), which ends with a suggestion of a documentation PR; none was found in Bugzilla. Not reached: a full-text search of the new-style archives, freebsd-hackers@ and freebsd-current@ beyond the search engine, IRC, forums.

## Before sending

1. Run steps 1-2 on a stock system and paste the `dmesg` line; step 3 only on a machine that may panic.
2. Recheck the line numbers against the branch you quote.
3. Mention the 2024 thread as prior discussion; no names are needed.

Seen on the way, **not** part of this report: `watchdogd.c` declares `pretimeout` as `u_int` (line 79) and passes its address to `WDIOC_SETPRETIMEOUT` (line 430), which `sys/watchdog.h:44` defines as `_IOW('W', 57, sbintime_t)` (8 bytes) in all three trees, and the kernel takes the value as an `sbintime_t` (`watchdog.c:404-405` on `main`). Traced separately: a defect of its own, drafted separately in [freebsd-bug-watchdogd-pretimeout-type.md](freebsd-bug-watchdogd-pretimeout-type.md).

Context in this repository: [pi5-hang-diagnostics.md](pi5-hang-diagnostics.md) (section 4, Watchdog; measure 5).
