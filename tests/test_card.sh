#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/prepare-card.sh and tools/card-install.sh against
# directories that stand for the card's partitions.  No network: the
# firmware files are made up.  The install part needs sysrc(8) and
# sha256(1) and is skipped where they are missing (any host but FreeBSD).
#
#   sh tests/test_card.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
PREPARE=$REPO/tools/prepare-card.sh
WORK=$(mktemp -d)
fails=0

check() {	# check "what" command...
	what=$1; shift
	if "$@" >/dev/null 2>&1; then
		echo "ok   $what"
	else
		echo "FAIL $what"
		fails=$((fails + 1))
	fi
}

refuses() {	# refuses "what" command...: the command must fail
	what=$1; shift
	if "$@" >/dev/null 2>&1; then
		echo "FAIL $what"
		fails=$((fails + 1))
	else
		echo "ok   $what"
	fi
}

card() {	# card name: a FAT stand-in with the stock config.txt
	mkdir -p "$WORK/$1"
	printf 'arm_64bit=1\ndtoverlay=mmc\ndtoverlay=disable-bt\n' > "$WORK/$1/config.txt"
}

sumsMatch() {	# every line of SHA256 names a file with that sum
	(cd "$1" && while read -r sum name; do
		if command -v sha256 >/dev/null 2>&1; then got=$(sha256 -q "$name")
		else got=$(sha256sum "$name" | cut -d' ' -f1); fi
		[ "$got" = "$sum" ] || exit 1
	done < SHA256)
}

fw=$WORK/fw
mkdir -p "$fw"
for f in brcmfmac43455-sdio.raspberrypi,4-model-b.bin \
    brcmfmac43455-sdio.raspberrypi,4-model-b.clm_blob \
    brcmfmac43455-sdio.raspberrypi,4-model-b.txt \
    brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.bin \
    brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.txt; do
	echo "stand-in for $f" > "$fw/$f"
done
export CYWFM_PSK='pass "phrase" $1'

# Pi 4: staged files, config.txt untouched.
card pi4
check "pi4: runs" "$PREPARE" -b pi4 -m "$WORK/pi4" -s 'My Net' -c GB -f "$fw"
s=$WORK/pi4/cywfm
check "pi4: module is the released one" cmp "$s/cywfm.ko" "$REPO/release/freebsd-15.1-arm64/cywfm.ko"
check "pi4: three firmware files" test "$(ls "$s/firmware" | wc -l)" -eq 3
check "pi4: install.sh staged" cmp "$s/install.sh" "$REPO/tools/card-install.sh"
check "pi4: sums match" sumsMatch "$s"
check "pi4: four sums" test "$(wc -l < "$s/SHA256")" -eq 4
check "pi4: ssid" grep -qx 'ssid=My Net' "$s/wifi.conf"
check "pi4: passphrase kept as typed" grep -qxF "psk=$CYWFM_PSK" "$s/wifi.conf"
check "pi4: country" grep -qx 'country=GB' "$s/wifi.conf"
check "pi4: config.txt keeps dtoverlay=mmc" grep -qx 'dtoverlay=mmc' "$WORK/pi4/config.txt"
check "pi4: no config.txt copy" test ! -e "$WORK/pi4/config.txt.cywfm-bak"

# Zero 2 W: its firmware, dtoverlay=mmc removed, copy kept, second run safe.
card zero
check "zero2w: runs" "$PREPARE" -b zero2w -m "$WORK/zero" -s Net -f "$fw"
check "zero2w: two firmware files" test "$(ls "$WORK/zero/cywfm/firmware" | wc -l)" -eq 2
check "zero2w: dtoverlay=mmc removed" test "$(grep -c mmc "$WORK/zero/config.txt")" -eq 0
check "zero2w: other lines kept" test "$(wc -l < "$WORK/zero/config.txt")" -eq 2
check "zero2w: copy has the stock file" grep -qx 'dtoverlay=mmc' "$WORK/zero/config.txt.cywfm-bak"
check "zero2w: empty country" grep -qx 'country=' "$WORK/zero/cywfm/wifi.conf"
check "zero2w: second run" "$PREPARE" -b zero2w -m "$WORK/zero" -s Net -f "$fw"
check "zero2w: copy still the stock file" grep -qx 'dtoverlay=mmc' "$WORK/zero/config.txt.cywfm-bak"

# Refusals.
card bad
refuses "unknown board" "$PREPARE" -b pi9 -m "$WORK/bad" -s Net -f "$fw"
refuses "no ssid" "$PREPARE" -b pi4 -m "$WORK/bad" -f "$fw"
refuses "not a card" "$PREPARE" -b pi4 -m "$WORK/fw" -s Net -f "$fw"
refuses "country in small letters" "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -c gb -f "$fw"
refuses "no firmware in the directory" "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -f "$WORK/bad"
refuses "missing module" "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -f "$fw" -k "$WORK/none.ko"
refuses "root that is no root" "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -f "$fw" -r "$WORK/fw"
refuses "short passphrase" env CYWFM_PSK=short "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -f "$fw"
refuses "no passphrase, no terminal" env CYWFM_PSK= "$PREPARE" -b pi4 -m "$WORK/bad" -s Net -f "$fw" </dev/null
check "refusals staged nothing" test ! -e "$WORK/bad/cywfm"

if command -v sysrc >/dev/null 2>&1 && command -v sha256 >/dev/null 2>&1; then
	. "$REPO/tests/test_card_install.sh"
else
	echo "skip install part: needs sysrc and sha256 (FreeBSD)"
fi

rm -r "$WORK"
[ "$fails" -eq 0 ] || { echo "$fails failed"; exit 1; }
echo "all passed"
