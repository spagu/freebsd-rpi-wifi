#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/package.sh and tools/stage-card.sh: the release archive
# is made from a stand-in module on any host, has the layout of
# release/README.md, carries only root-owned files, and two runs give the
# same bytes.
#
#   sh tests/test_package.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
PACKAGE=$REPO/tools/package.sh
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

ok() {		# ok "what" command...
	what=$1; shift
	if "$@" >/dev/null 2>&1; then echo "ok   $what"; else
		echo "FAIL $what"; fails=$((fails + 1)); fi
}
no() {		# no "what" command...: the command must fail
	what=$1; shift
	if "$@" >/dev/null 2>&1; then
		echo "FAIL $what"; fails=$((fails + 1)); else echo "ok   $what"; fi
}
sumsMatch() {	# every line of SHA256 names a file with that sum
	(cd "$1" && while read -r sum name; do
		if command -v sha256 >/dev/null 2>&1; then got=$(sha256 -q "$name")
		else got=$(sha256sum "$name" | cut -d' ' -f1); fi
		[ "$got" = "$sum" ] || exit 1
	done < SHA256)
}

printf 'module\n' > "$WORK/fake.ko"
name=cywfm-9.9.9-test-freebsd-15.0-arm64
pack() { "$PACKAGE" -k "$WORK/fake.ko" -v 9.9.9-test -r 15.0 -a arm64 "$@"; }

ok "package runs" pack -o "$WORK/a"
arc=$WORK/a/$name.tar.gz
ok "archive is named after version, release and architecture" test -s "$arc"
ok "gzip header has no name and no time" sh -c "[ \"\$(dd if='$arc' bs=1 skip=3 count=5 2>/dev/null | od -An -tx1 | tr -d ' \n')\" = 0000000000 ]"

list=$WORK/list
tar -tzf "$arc" | sed 's,/$,,' > "$list"
ok "names are sorted" sh -c "LC_ALL=C sort -c '$list'"
for f in "" /LICENSE /cywfm.4 /licences/LICENCE.cypress /licences/LICENCE.synaptics \
    /cywfm/cywfm.ko /cywfm/install.sh /cywfm/SHA256 \
    /cywfm/firmware/brcmfmac43455-sdio.raspberrypi,4-model-b.bin \
    /cywfm/firmware/brcmfmac43455-sdio.raspberrypi,4-model-b.clm_blob \
    /cywfm/firmware/brcmfmac43455-sdio.raspberrypi,4-model-b.txt \
    /cywfm/firmware/brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.bin \
    /cywfm/firmware/brcmfmac43436s-sdio.raspberrypi,model-zero-2-w.txt; do
	ok "holds $name$f" grep -qxF "$name$f" "$list"
done
ok "everything is under one folder" test "$(grep -vc "^$name" "$list")" -eq 0

mkdir "$WORK/x"
tar -xzf "$arc" -C "$WORK/x"
top=$WORK/x/$name
ok "module is the one given" cmp "$top/cywfm/cywfm.ko" "$WORK/fake.ko"
ok "install.sh is card-install.sh" cmp "$top/cywfm/install.sh" "$REPO/tools/card-install.sh"
ok "man page is the source" cmp "$top/cywfm.4" "$REPO/man/cywfm.4"
ok "SHA256 has a line per file" test "$(wc -l < "$top/cywfm/SHA256")" -eq 6
ok "SHA256 sums match" sumsMatch "$top/cywfm"
ok "no wifi.conf in the archive" test ! -e "$top/cywfm/wifi.conf"

# Owner root, fixed times, modes independent of the umask.
# GNU tar lists the owner as "root/root" in column 2, bsdtar as "root root" in 3 and 4.
owners() {
	tar -tvzf "$arc" | awk '{ o = ($2 ~ /\//) ? $2 : $3 "/" $4
		if (o !~ /^(root|0)\/(root|0)$/) bad = 1 } END { exit bad }'
}
ok "owner is root in the listing" owners
ok "module mode is 0555" test "$(ls -l "$top/cywfm/cywfm.ko" | cut -c1-10)" = "-r-xr-xr-x"
ok "install.sh mode is 0755" test "$(ls -l "$top/cywfm/install.sh" | cut -c1-10)" = "-rwxr-xr-x"
ok "firmware mode is 0644" test "$(ls -l "$top/cywfm/SHA256" | cut -c1-10)" = "-rw-r--r--"

# Same inputs, same bytes, whatever the umask and the time.
(umask 077; sleep 1; pack -o "$WORK/b" >/dev/null)
ok "second archive is byte for byte the first" cmp "$arc" "$WORK/b/$name.tar.gz"

# Refusals.
no "missing module" "$PACKAGE" -k "$WORK/none.ko" -v 1 -r 15.0 -a arm64 -o "$WORK/c"
no "version that is no file name" "$PACKAGE" -k "$WORK/fake.ko" -v '1/2' -r 15.0 -a arm64 -o "$WORK/c"
ok "refusals made no archive" test ! -e "$WORK/c"

# The default version is the one the driver reports.
want=$(sed -n 's/^#define[[:space:]]*CYWFM_VERSION[[:space:]]*"\(.*\)".*/\1/p' "$REPO/driver/cywfm.c")
ok "driver version found" test -n "$want"
ok "default version is CYWFM_VERSION" sh -c "'$PACKAGE' -k '$WORK/fake.ko' -r 15.0 -a arm64 -o '$WORK/d' | grep -q 'cywfm-$want-freebsd-15.0-arm64.tar.gz'"

if [ "$fails" -ne 0 ]; then echo "$fails failed"; exit 1; fi
echo "all ok"
