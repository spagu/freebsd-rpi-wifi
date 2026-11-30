---
name: Board report
about: A board the module has no profile for, or a run on a board not listed as tested
title: "Board report: <board model>"
labels: board
---

<!--
Run on the board (FreeBSD, as root); it only reads:

    sh tools/board-report.sh -d dump.txt > report.md

Paste report.md below and attach dump.txt. The dump is saved without
serial numbers and MAC addresses; check both files before posting.
Do not load the module on a board without a profile: see the README warning.
-->

## Report of tools/board-report.sh

<!-- paste report.md here -->

## Report of tools/self-test.sh

<!--
Only on a board the module has a profile for, and on a machine you can reach physically:

    sh tools/self-test.sh -m driver/cywfm.ko > test.md

Paste test.md here, or write "not run".
-->

## System

<!-- uname -a, the image the board was started from, changes to config.txt -->
