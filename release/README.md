# Released module

A built `cywfm.ko` for cards prepared without a compiler on the board ([docs/install-card.md](../docs/install-card.md)). `tools/prepare-card.sh` and `tools/prepare-card.ps1` take the module from here and check it against `SHA256` first.

| Directory | Module | Built on | SHA-256 |
| --- | --- | --- | --- |
| `freebsd-15.0-arm64/` | `0.22.11-t88` | FreeBSD 15.0-RELEASE, GENERIC arm64 (`kern.osreldate` 1500068), on a Raspberry Pi 5 | `c7ee81e5d25c1e008597a0ef645661f5f8eb0f5a99d14abd5339fd741c96d9d0` |

This directory holds the module released so far, built on 15.0; releases from the next one on are built for 15.1. The file was copied from `/boot/modules` of that board and its SHA-256 compared on both sides (measured). The board was up on its Wi-Fi with `hw.cywfm.version` `0.22.11-t88` when the copy was made. This file was not loaded on a Pi 4 or a Zero 2 W, and not on FreeBSD 15.1. Check a copy with the `SHA256` file beside it. The two prepare-card scripts read the module from this directory.

The release archives are on the GitHub releases page of [spagu/freebsd-rpi-wifi](https://github.com/spagu/freebsd-rpi-wifi/releases), one archive per FreeBSD release. In pre-release `0.22.11` the 15.0 archive holds the file above (kept for the record; current work is on 15.1). The 15.1 archive holds a module built on 15.1-RELEASE-p7 (SHA-256 `6396ecbc6aa9a24c28c78478cbf24e4338a09e22c9bc03192d45e929d68d471b`): the build on the Pi 4 and the build on the Zero 2 W gave the same bytes, and that file is in `/boot/modules` of both boards and was loaded on both (measured).

## Which kernels a module loads on

- A kernel older than the one the module was built on refuses it: a module records the kernel version it was built on as its minimum (`kern.osreldate` 1500068 for the file in this tree, read from the build).
- Build on the release you run; the archive name carries the release.
- A kernel with `options MMCCAM`: no, see [docs/kernel-stacks.md](../docs/kernel-stacks.md).

## Making a new one

On the board, with the kernel sources in `/usr/src/sys`:

```
make release    # builds driver/cywfm.ko, copies it here, writes SHA256
```

Then update the table above. The chip's firmware files are not in this directory: they are in [firmware/](../firmware/README.md) with their own licences and pinned checksums (`tools/firmware.list`).

## The release archive

`make package` packs one archive for one FreeBSD release and architecture. Published archives are on the releases page named above.

```
make package    # builds driver/cywfm.ko, then runs tools/package.sh
tools/package.sh -k path/to/cywfm.ko    # packs a module that is already built
```

The archive lands in this directory (`-o dir` changes that; `*.tar.gz` here is ignored by git) and is named `cywfm-<module version>-freebsd-<release>-<arch>.tar.gz`, for example `cywfm-0.22.11-t88-freebsd-15.1-arm64.tar.gz`. The version is `CYWFM_VERSION` of `driver/cywfm.c`, the release and architecture are `uname -r` (cut at the dash) and `uname -m` of the machine that packs; `-v`, `-r` and `-a` set them. Build on the target release: a module records the kernel version it was built on as its minimum (see above), and the module must come from the checkout of the tag, so that `hw.cywfm.version` matches the tag.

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
