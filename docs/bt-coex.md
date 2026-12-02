# The firmware's coexistence mode, read at load

The Wi-Fi firmware has a setting for sharing the antenna with the Bluetooth radio of the same chip, `btc_mode`. The module reads it once at load and reports it. It writes no coexistence setting. The read runs on all three boards (section 3).

| Mark | Meaning |
| --- | --- |
| **[R]** | from this repo or read on a board (file or command named) |
| **[U]** | unverified: to be checked on the chip, with the probe given |

## 1. What the module does

- **Read-only report at load.** In the stage `settings` the module reads `btc_mode` once and logs it (`cywfm: btc_mode = 1 (...)`); `hw.cywfm.btc_mode` (read only, integer) shows the value, or -1 if the firmware did not answer. A failed read is logged and never stops the load. Code: `driver/cywfm_btc.c`, one call from `cywfmFwSettings()` in `driver/cywfm_fwinit.c`.
- **No write.** The firmware keeps the value of the NVRAM file.
- The other coexistence variables are readable by hand with `hw.cywfm.fw_get` ([sysctl.md](sysctl.md)): `btc_flags`, and a `btc_params` register with its number as input, e.g. `btc_params+08000000` for register 8.

## 2. The firmware's coexistence variables

**Names in the firmware images** (`strings`, RAM part only; the ROM may hold more, see [net80211-design.md](net80211-design.md), "Absence proves nothing") **[R]**:

| Image | Names |
| --- | --- |
| Pi 4, Pi 5: `cyfmac43455-sdio-standard.bin` 7.45.286 | `btc_mode`, `btc_params%d`, `btc_flags`, `btc_lescan_params`, `btc_dos_status` |
| CYW43456: `brcmfmac43456-sdio.bin` 7.45.96.252 | `btc_mode`, `btc_params%d`, `btc_flags` |
| Zero 2 W: `brcmfmac43436s-sdio.bin` 7.45.96.s1 | `btc_mode`, `btc_params%d`, `btc_flags` |

`btc_params%d` is the form in which the firmware reads NVRAM entries such as `btc_params8`. The word list of `cap` has no coexistence word on either board (it has `btamp`, which is Bluetooth AMP, a different feature) ([net80211-design.md](net80211-design.md), section 9) **[R]**.

**NVRAM defaults** ([firmware/](../firmware/)) **[R]**:

| Entry | Pi 4 (`brcmfmac43455-sdio.txt`; the Pi 5 uses the same file, it has no own list in `driver/cywfm_board.c`) | CYW43456 (`brcmfmac43456-sdio.txt`) | Zero 2 W (`brcmfmac43436s-sdio.txt`) |
| --- | --- | --- | --- |
| `btc_mode` | 1 (lines 17 and 95, given twice) | 1 (17 and 95) | 1 (65) |
| `btc_params8` | `0x4e20` (96) | `0x4e20` (96) | `0x4e20` (66) |
| `btc_params1` | `0x7530` (97) | `0x7530` (97) | `0x7530` (67) |
| `btc_params50` | `0x972c` (98) | not set | not set |
| `boardflags` | `0x00480201`, comment "bit1 for btcoex" (21-22) | same | `0x00404201` (14) |

The block of the last three entries is headed "Improved Bluetooth coexistence parameters" (from Cypress, on the CYW43455 files). What each `btc_params` number means and what `btc_mode` 1 selects is not in any source read here **[U]**. The `boardflags` comment numbers its bit in a way the value does not settle (bit 1, value 2, is clear in all three files) **[U]**. The `ltecx*` entries of the CYW43455 files are LTE coexistence (WCI-2), not Bluetooth, and `muxenab=0x1` of the Zero 2 W file is the firmware's pin mux ("0x1 for UART enable"), not the Bluetooth UART of the SoC; neither is touched.

## 3. Probes for the board session

Read only; the module loaded, no `wlan0` needed.

1. **[U]** The firmware answers `btc_mode` with the NVRAM value 1 on every board. Probe: `dmesg | grep btc_mode` after a load, then `sysctl hw.cywfm.btc_mode`; expected 1 on the Pi 4, Pi 5 and Zero 2 W. **[R]** **Measured, the answer is 0, not 1:** on the Pi 4, the Pi 5 and the Zero 2 W, every read gives 0, while the NVRAM files give 1 (`firmware/brcm/brcmfmac43455-sdio.txt`, lines 17 and 95, read in the source). Why the firmware reports 0 is not known: the value may be set after the NVRAM is read, or the variable may mean something other than the NVRAM entry **[U]**. A later read on the Pi 4 points at the time of the read: in one load of `0.22.11-t88`, with `wlan0` created and down, `sysctl hw.cywfm.fw_get=btc_mode/x` answered 1 while `hw.cywfm.btc_mode` still showed the 0 read at load **[R]**. A write of 0 and of 1 through `fw_get` read back as written and survived `wlan0 up`. Whether the firmware holds 0 at the moment of the module's read is not checked **[U]**.
2. **[U]** The NVRAM's `btc_params` reached the firmware. Probe: `sysctl hw.cywfm.fw_get=btc_params+08000000; sysctl hw.cywfm.fw_get` (the answer goes to the log in hex; expected first word `0x4e20`, bytes `20 4e 00 00`), the same with `01000000` (`0x7530`) and, on the Pi 4 only, `32000000` for register 50 (`0x972c`). Also `fw_get=btc_flags`. Errno 45 means the firmware does not know the name.

## 4. Hypotheses for the flow control stall on the Pi 4

None of these is tested. The stall is described in [net80211-design.md](net80211-design.md) (flow control stall) and in [boards.md](boards.md); no cause was found in the module.

1. **[U]** `btc_mode` reads 0 where the NVRAM file gives 1, so the firmware may run without the coexistence mode the file asks for, and the stall at 2.4 GHz may follow from that. The stalls on record were all on channel 11 and none at 5 GHz, which fits a 2.4 GHz cause but does not show one.
2. **[U]** `obss_coex` is not set: it is not in the NVRAM file and no code of the module sends it (read in the source).
3. **[U]** `bcn_timeout` is not set: only the diagnostic tunable `init_set` (bit 8, off by default, `driver/cywfm_joindiag.c`) sends it, so the firmware keeps its own value, and the chip may lose its access point without a host event.

None has a probe yet. A test needs enough loads to see a stall.
