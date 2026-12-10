# Firmware files

The Wi-Fi chip runs its own program, loaded by `cywfm` at start. These are those files, unchanged, as the board vendor's distribution ships them. They are **not** under this repository's BSD-2-Clause licence.

## Files and licences

| File | Chip, boards | Version | Copyright | Licence |
| --- | --- | --- | --- | --- |
| `cypress/cyfmac43455-sdio-standard.bin` | CYW43455: Pi 4, Pi 5, Pi 3 B+/A+ | 7.45.286 | Cypress Semiconductor Corporation | [LICENCE.cypress](LICENCE.cypress) |
| `cypress/cyfmac43455-sdio.clm_blob` | CYW43455, regulatory data | | Cypress Semiconductor Corporation | [LICENCE.cypress](LICENCE.cypress) |
| `brcm/brcmfmac43455-sdio.txt` | CYW43455, board settings (NVRAM) | | Cypress Semiconductor Corporation | [LICENCE.cypress](LICENCE.cypress) |
| `brcm/brcmfmac43456-sdio.bin` | CYW43456: Pi 400, some Compute Module 4 | 7.45.96.252 | Synaptics | [LICENCE.synaptics](LICENCE.synaptics) |
| `brcm/brcmfmac43456-sdio.clm_blob` | CYW43456, regulatory data | | Synaptics | [LICENCE.synaptics](LICENCE.synaptics) |
| `brcm/brcmfmac43456-sdio.txt` | CYW43456, board settings (NVRAM) | | Synaptics | [LICENCE.synaptics](LICENCE.synaptics) |
| `brcm/brcmfmac43436s-sdio.bin` | Pi Zero 2 W and Pi 3 Model B (chip `0xa9a6` rev 1) | 7.45.96.s1 | Synaptics | [LICENCE.synaptics](LICENCE.synaptics) |
| `brcm/brcmfmac43436s-sdio.txt` | Pi Zero 2 W, board settings (NVRAM) | | Synaptics | [LICENCE.synaptics](LICENCE.synaptics) |
| `cypress/cyfmac43430-sdio.clm_blob` | Pi 3 Model B (chip `0xa9a6` rev 1), regulatory data | | Cypress Semiconductor Corporation | [LICENCE.cypress](LICENCE.cypress) |
| `brcm/brcmfmac43430-sdio.txt` | Pi 3 Model B, board settings (NVRAM) | | Cypress Semiconductor Corporation | [LICENCE.cypress](LICENCE.cypress) |

Copyright holder and licence per file are taken from `debian/copyright` of the source repository (stanzas `debian/added-firmware/*/*43455*`, `*43456*`, `*43436*`, `*43430*`). The two licence texts here are copied from that file word for word.

## What the licences say

Both texts have the same terms. In short, and not as legal advice:

- You may **reproduce and distribute** the files **in object code form only**.
- **Only for use with** the integrated circuits of the licensor.
- You may **not** modify them, make derivative works, decompile, disassemble or reverse engineer them.
- No warranty. The licence ends if its terms are broken.
- Export control laws apply.

Read the full text before you pass these files on. If you do not accept the terms, delete this directory: the module's sources do not need it, and `tools/fetch-firmware.sh` then downloads the files instead.

## Source

`RPi-Distro/firmware-nonfree`, directory `debian/added-firmware/`, at the commit named in [tools/firmware.list](../tools/firmware.list). That file also holds the SHA-256 of every file. `tools/fetch-firmware.sh` and `tools/prepare-card.ps1` check the sum before they use a file, whether it comes from here or from the network. `make test` checks the files in this directory against the list.

## Names

The files keep their upstream names. The module asks `firmware(9)` for `brcmfmac<chip>-sdio.<board>.<suffix>`; `tools/fetch-firmware.sh` copies them under those names (into this directory, ignored by git, and with `-i` into `/boot/firmware`).
