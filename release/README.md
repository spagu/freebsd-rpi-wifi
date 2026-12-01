# Released module

A built `cywfm.ko` for cards prepared without a compiler on the board ([docs/install-card.md](../docs/install-card.md)). `tools/prepare-card.sh` and `tools/prepare-card.ps1` take the module from here and check it against `SHA256` first.

| Directory | Module | Built on | SHA-256 |
| --- | --- | --- | --- |
| `freebsd-15.0-arm64/` | an older build, before the Pi 5 board profile | FreeBSD 15.0-RELEASE-p13, GENERIC arm64 (`kern.osreldate` 1500068), on a Raspberry Pi Zero 2 W | `9fc84b49b0a58c76397d6629c3c968c01f7497d760a138a84e0fda2326bb9bbf` |

The file was copied from `/boot/modules` of that board and its SHA-256 compared on both sides (measured). It is not the current module: it has no Pi 5 profile, so do not use it on a Pi 5, and its version string is not the current `CYWFM_VERSION`. Check a copy with the `SHA256` file beside it. The two prepare-card scripts still read the module from this directory.

The current release archives are on the GitHub releases page of [spagu/freebsd-rpi-wifi](https://github.com/spagu/freebsd-rpi-wifi/releases). The pre-release there carries one archive per FreeBSD release: the 15.0 archive holds a module built on a Pi 5 that has not been loaded, and the 15.1 archive holds a module built on a Zero 2 W (taken from the maintainer's report on that pre-release, not re-checked here).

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

The archive lands in this directory (`-o dir` changes that; `*.tar.gz` here is ignored by git) and is named `cywfm-<module version>-freebsd-<release>-<arch>.tar.gz`, for example `cywfm-0.22.2-t78-freebsd-15.1-arm64.tar.gz`. The version is `CYWFM_VERSION` of `driver/cywfm.c`, the release and architecture are `uname -r` (cut at the dash) and `uname -m` of the machine that packs; `-v`, `-r` and `-a` set them. Build on the target release: a module records the kernel version it was built on as its minimum (see above), and the module must come from the checkout of the tag, so that `hw.cywfm.version` matches the tag.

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
