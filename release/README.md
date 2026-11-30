# Released module

A built `cywfm.ko` for cards prepared without a compiler on the board ([docs/install-card.md](../docs/install-card.md)). `tools/prepare-card.sh` and `tools/prepare-card.ps1` take the module from here and check it against `SHA256` first.

| Directory | Module version | Built on | SHA-256 |
| --- | --- | --- | --- |
| `freebsd-15.0-arm64/` | `0.16.1-t36` | FreeBSD 15.0-RELEASE-p13, GENERIC arm64 (`kern.osreldate` 1500068), on a Raspberry Pi Zero 2 W, 2026-11-28, from the driver sources of the commit that brought this file | `9fc84b49b0a58c76397d6629c3c968c01f7497d760a138a84e0fda2326bb9bbf` |

The file is the one that ran on the Zero 2 W in T36 ([docs/boards.md](../docs/boards.md)): two boots from `rc.conf` and the TCP runs of that section. It was copied from `/boot/modules` of that board on 2026-11-28 and its SHA-256 compared on both sides; the driver sources it was built from were sent from this repository. The long run of T35b (8 h 50 min) was made with `0.16.0-t35`, which differs in the receive order counters only.

## Which kernels it loads on

- FreeBSD 15.0-RELEASE, GENERIC arm64, any patch level: run on p13.
- A kernel older than the build (`kern.osreldate` below 1500068) refuses the module: a module records the kernel version it was built on as its minimum.
- FreeBSD 15.1-RELEASE: the same sources, built on 15.1-RELEASE-p7, run on both boards ([docs/boards.md](../docs/boards.md#freebsd-151-on-both-boards-2026-11-28)). The file kept here, built on 15.0, was loaded on 15.1-RELEASE-p7 on both boards: 3 of 3 cycles to a WPA2 association with a lease on the Zero 2 W, 2 of 2 on the Pi 4.
- FreeBSD 15.2 and later 15.x: **unverified.**
- A kernel with `options MMCCAM`: no, see [docs/kernel-stacks.md](../docs/kernel-stacks.md).

This version ran on a Raspberry Pi 4 as a build made on that board ([docs/boards.md](../docs/boards.md#raspberry-pi-4-regression-with-0161-t36-t33b-2026-11-28)); the file kept here was loaded there on 15.1 (see below).

## Making a new one

On the board, with the kernel sources in `/usr/src/sys`:

```
make release    # builds driver/cywfm.ko, copies it here, writes SHA256
```

Then update the table above. The chip's firmware files are not in this directory: they are in [firmware/](../firmware/README.md) with their own licences and pinned checksums (`tools/firmware.list`).

## The release archive

`make package` packs one archive for one FreeBSD release and architecture. The release 0.1.0 waits for the hardening and the long run (T21); no archive has been published and nothing here is tagged.

```
make package    # builds driver/cywfm.ko, then runs tools/package.sh
tools/package.sh -k path/to/cywfm.ko    # packs a module that is already built
```

The archive lands in this directory (`-o dir` changes that; `*.tar.gz` here is ignored by git) and is named `cywfm-<module version>-freebsd-<release>-<arch>.tar.gz`, for example `cywfm-0.21.13-t29i-freebsd-15.1-arm64.tar.gz`. The version is `CYWFM_VERSION` of `driver/cywfm.c`, the release and architecture are `uname -r` (cut at the dash) and `uname -m` of the machine that packs; `-v`, `-r` and `-a` set them. Build on the target release: a module records the kernel version it was built on as its minimum (see above), and the module must come from the checkout of the tag, so that `hw.cywfm.version` matches the tag.

```
cywfm-<version>-freebsd-<release>-<arch>/
    cywfm/cywfm.ko              the module you built
    cywfm/firmware/             firmware files of the Pi 4 / Pi 5 (CYW43455) and the Zero 2 W (43436s), as fetch-firmware.sh names them
    cywfm/SHA256                sums of the files above
    cywfm/install.sh            tools/card-install.sh
    cywfm.4                     the manual page (mdoc source)
    LICENSE                     of this repository (BSD-2-Clause)
    licences/LICENCE.cypress    licences of the firmware files (firmware/README.md)
    licences/LICENCE.synaptics
```

The `cywfm/` folder is made by `tools/stage-card.sh`, the same script `tools/prepare-card.sh` uses for the card, so the layout is one. To install from the archive: unpack, add `cywfm/wifi.conf` (lines `ssid=`, `psk=`, `country=`; see [docs/install-card.md](../docs/install-card.md)) and run `sh cywfm/install.sh` on the board as root. The firmware files come from `firmware/` in the checkout, checked against `tools/firmware.list`; a file missing there is downloaded, so pack with the network up or with the files in place. The CYW43456 files (Pi 400) are not packed: the module has not been run on one.

The archive is reproducible: sorted names, owner root (uid 0), modes 0755 for directories and `install.sh`, 0555 for `cywfm.ko`, 0644 for the rest, every modification time 2020-01-01 00:00, `gzip -n`. The same module, sources and `tar` give the same bytes (GNU tar and bsdtar order the header fields differently, so the two do not give each other's bytes). `tests/test_package.sh` checks the layout and the repeat with a stand-in module on any host.

## Install on a board that builds the module itself

```
make install            # builds driver/cywfm.ko, installs it into /boot/modules, runs kldxref, installs cywfm(4)
make install-firmware   # the firmware files, a separate step
make uninstall          # module and manual page out again; the firmware files stay
```

`make install-module MODULE=release/freebsd-15.0-arm64/cywfm.ko` installs a module that is already built. `MODDIR` (default `/boot/modules`), `MANDIR` (default `/usr/local/share/man/man4`) and `DESTDIR` move the targets; with `DESTDIR` set nothing runs `kldxref`.
