#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# What a Raspberry Pi 5 running FreeBSD looks like before the module is
# loaded (docs/pi5.md, step 1): kernel, MMC stack, controllers, the
# kernel's SDIO bus.  Read-only.  Serial numbers and MAC addresses are
# masked in the output.
#
#   sh tools/pi5-recon.sh > pi5-recon.txt

set -u

section() {
	printf '\n== %s\n' "$1"
}

mask() {
	sed -E -e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/xx:xx:xx:xx:xx:xx/g' \
	    -e 's/([Ss]erial[^:=]*[:=] *)[0-9A-Za-z]+/\1MASKED/g'
}

{
	section "system"
	uname -a
	sysctl -n hw.fdt.model 2>/dev/null || echo "hw.fdt.model: none (no device tree)"
	kenv -q smbios.system.product 2>/dev/null

	section "MMC stack"
	if sysctl -n kern.conftxt 2>/dev/null | grep -q '^options[[:space:]]*MMCCAM'; then
		echo "MMCCAM kernel: bus sdiob"
	else
		echo "classic MMC stack (or kern.conftxt missing): no SDIO bus"
	fi
	ls /dev/mmcsd* /dev/sdda* 2>/dev/null

	section "controllers and SDIO devices (devinfo -v)"
	devinfo -v 2>/dev/null | grep -Ei 'sdhci|mmc|sdiob|cywfm|sdda'

	section "CAM devices"
	camcontrol devlist -v 2>/dev/null

	section "boot log: sdhci, mmc, sdio, gpio, regulator"
	dmesg | grep -Ei 'sdhci|mmc|sdio|sdda|gpio|regulator|wl[-_]on'

	section "device tree: Wi-Fi slot"
	sysctl -n hw.fdt.dtb >/dev/null 2>&1 && ofwdump -p /axi/mmc@1100000 2>/dev/null

	section "module"
	kldstat | grep -E 'cywfm|sdio' || echo "cywfm not loaded"
	sysctl hw.cywfm 2>/dev/null
} | mask
