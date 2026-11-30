#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of the manual page and of the Makefile targets that install it:
# man/cywfm.4 passes mandoc -Tlint (when mandoc is installed), has the
# sections of a section 4 page, and install-man / install-module put
# their files into a temporary DESTDIR while uninstall-man /
# uninstall-module remove them.
#
#   sh tests/test_man.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

ok() {		# ok "what" command...
	what=$1; shift
	if "$@" >/dev/null 2>&1; then echo "ok   $what"; else
		echo "FAIL $what"; fails=$((fails + 1)); fi
}

MAN=$REPO/man/cywfm.4
ok "page exists" test -s "$MAN"
ok "page is section 4" grep -q '^\.Dt CYWFM 4' "$MAN"
for sec in NAME SYNOPSIS DESCRIPTION HARDWARE "LOADER TUNABLES" "SYSCTL VARIABLES" \
    FILES EXAMPLES DIAGNOSTICS "SEE ALSO" HISTORY AUTHORS CAVEATS BUGS; do
	ok "section $sec" grep -q "^\.Sh $sec\$" "$MAN"
done
# Only "manual not found" notes (the cross references of a host without
# FreeBSD's pages) are tolerated.
if command -v mandoc >/dev/null 2>&1; then
	bad=$(mandoc -Tlint "$MAN" 2>&1 | grep -v 'manual not found' | grep -v 'outdated mandoc.db')
	ok "mandoc -Tlint is clean" test -z "$bad"
else
	echo "skip mandoc -Tlint: mandoc not installed"
fi

# A stand-in module: the targets copy a file and do not build one.
printf 'module\n' > "$WORK/fake.ko"
mk() { make -C "$REPO" DESTDIR="$WORK/root" MODULE="$WORK/fake.ko" "$@"; }

ok "install-man" mk install-man
page=$WORK/root/usr/local/share/man/man4/cywfm.4.gz
ok "page installed compressed" test -s "$page"
ok "page decompresses to the source" sh -c "gzip -dc '$page' | cmp - '$MAN'"
ok "page mode is 0444" test "$(ls -l "$page" | cut -c1-10)" = "-r--r--r--"

ok "install-module" mk install-module
mod=$WORK/root/boot/modules/cywfm.ko
ok "module installed" cmp "$mod" "$WORK/fake.ko"

ok "uninstall-man" mk uninstall-man
ok "page removed" test ! -e "$page"
ok "module kept by uninstall-man" test -e "$mod"
ok "uninstall-module" mk uninstall-module
ok "module removed" test ! -e "$mod"
ok "uninstall again is harmless" mk uninstall-man uninstall-module

# MANDIR and MODDIR move the files.
ok "install-man into MANDIR" mk MANDIR=/m/man4 install-man
ok "page in MANDIR" test -s "$WORK/root/m/man4/cywfm.4.gz"
ok "install-module into MODDIR" mk MODDIR=/m/mod install-module
ok "module in MODDIR" test -s "$WORK/root/m/mod/cywfm.ko"

if [ "$fails" -ne 0 ]; then echo "$fails failed"; exit 1; fi
echo "all ok"
