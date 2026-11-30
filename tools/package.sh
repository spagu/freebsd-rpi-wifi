#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Pack the release archive (release/README.md): the built module, the
# firmware files of the tested boards, the licence texts, the install
# script and the manual page, in one tar.gz named after the module
# version, the FreeBSD release and the architecture.  The same inputs
# give the same bytes: sorted names, owner root, modes and times fixed,
# gzip -n.
#
#   tools/package.sh [-k module] [-o dir] [-v version] [-r release] [-a arch]
#
#   -k module   cywfm.ko to pack (default driver/cywfm.ko)
#   -o dir      where the archive goes (default: release/)
#   -v version  module version (default: CYWFM_VERSION of driver/cywfm.c)
#   -r release  FreeBSD release, as in 15.0 (default: uname -r, cut at the dash)
#   -a arch     architecture, as in arm64 (default: uname -m)
#
# The cywfm/ folder in the archive is made by tools/stage-card.sh, the
# one the card scripts use: copy it to a FAT partition or any directory,
# add wifi.conf and run install.sh (docs/install-card.md).  Prints the
# archive's path.

set -eu

TOOLS=$(cd "$(dirname "$0")" && pwd)
REPO=$(dirname "$TOOLS")
KO=$REPO/driver/cywfm.ko
OUT=$REPO/release
VERSION=; REL=; ARCH=
CHIPS="43455 43436s"
STAMP=202001010000	# fixed modification time of every file

die() {
	echo "package.sh: $*" >&2
	exit 1
}

while getopts "a:k:o:r:v:" opt; do
	case $opt in
	a) ARCH=$OPTARG ;;
	k) KO=$OPTARG ;;
	o) OUT=$OPTARG ;;
	r) REL=$OPTARG ;;
	v) VERSION=$OPTARG ;;
	*) die "usage: package.sh [-k module] [-o dir] [-v version] [-r release] [-a arch]" ;;
	esac
done

[ -n "$VERSION" ] || VERSION=$(sed -n 's/^#define[[:space:]]*CYWFM_VERSION[[:space:]]*"\(.*\)".*/\1/p' "$REPO/driver/cywfm.c")
[ -n "$REL" ] || REL=$(uname -r | sed 's/-.*//')
[ -n "$ARCH" ] || ARCH=$(uname -m)
for v in "$VERSION" "$REL" "$ARCH"; do
	case $v in
	"" | *[!0-9A-Za-z._-]*) die "not usable in a file name: '$v'" ;;
	esac
done
[ -f "$KO" ] || die "no module: $KO (make module first)"

name=cywfm-$VERSION-freebsd-$REL-$ARCH
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
top=$work/$name
mkdir -p "$top/licences" "$OUT"

fw=$work/fw
for chip in $CHIPS; do
	"$TOOLS/fetch-firmware.sh" -c "$chip" -d "$fw" >/dev/null
done
"$TOOLS/stage-card.sh" -k "$KO" -f "$fw" -c "$CHIPS" "$top/cywfm"
cp "$REPO/man/cywfm.4" "$REPO/LICENSE" "$top/"
cp "$REPO"/firmware/LICENCE.* "$top/licences/"

# Modes and times do not depend on the checkout or the umask.
find "$top" -type d -exec chmod 0755 {} +
find "$top" -type f -exec chmod 0644 {} +
chmod 0555 "$top/cywfm/cywfm.ko"
chmod 0755 "$top/cywfm/install.sh"
find "$top" -exec touch -t "$STAMP" {} +

(cd "$work" && find "$name" | LC_ALL=C sort > list)
if tar --version 2>/dev/null | grep -q bsdtar; then
	own="--uid 0 --gid 0 --uname root --gname root"
else
	own="--owner=0 --group=0 --numeric-owner"
fi
# shellcheck disable=SC2086
(cd "$work" && tar -cf - --no-recursion $own -T list) | gzip -n9 > "$OUT/$name.tar.gz"
echo "$OUT/$name.tar.gz"
