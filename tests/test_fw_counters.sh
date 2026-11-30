#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/fw-counters.sh.  Fixtures (tests/fixtures/):
#   fw-counters-pi4.txt     real, one dump of the Pi 4, flat form, version 10
#   fw-counters-zero2w.txt  real, two dumps of the Zero 2 W, flat form
#   fw-counters-tagged.txt  built by hand from docs/sysctl.md, two dumps of
#                           the tagged form (one wraps rxcrc)
# Covers one dump, two dumps with a difference, a wrap, a truncated dump, a
# wrong length word, a missing line, noise and syslog prefixes around a
# dump, both forms.
#
#   sh tests/test_fw_counters.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
DEC=$REPO/tools/fw-counters.sh
FIX=$REPO/tests/fixtures
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then
		echo "ok   $1"
	else
		echo "FAIL $1"
		fails=$((fails + 1))
	fi
}

status() {	# status "what" expected command...
	what=$1; want=$2; shift 2
	"$@" >/dev/null 2>&1
	got=$?
	if [ "$got" -eq "$want" ]; then
		echo "ok   $what"
	else
		echo "FAIL $what (status $got, expected $want)"
		fails=$((fails + 1))
	fi
}

out=$WORK/out.txt
err=$WORK/err.txt

# One real dump, flat form.
sh "$DEC" "$FIX/fw-counters-pi4.txt" > "$out"
has "one dump: form" "$out" 'form flat, version 10, length word 848'
has "one dump: txframe" "$out" 'txframe          4'
has "one dump: txbyte" "$out" 'txbyte           664'
has "one dump: rxframe" "$out" 'rxframe          19'
has "one dump: rxcrc" "$out" 'rxcrc'

# rxf0ovfl sits at offset 364 (0x16c, the last four bytes of row +160).
# Real dumps read 0 there; known bytes 78 56 34 92 decode to 0x92345678.
has "rxf0ovfl: 0 in the real dump" "$out" 'rxf0ovfl         0'
sed 's/^\(cywfm: fw_get counters +160: 00 00 00 00 00 00 00 00 00 00 00 00\) 00 00 00 00$/\1 78 56 34 92/' \
    "$FIX/fw-counters-pi4.txt" > "$WORK/ovfl"
sh "$DEC" "$WORK/ovfl" > "$out"
has "rxf0ovfl: known bytes at offset 364" "$out" 'rxf0ovfl         2452903544'
has "rxf0ovfl: neighbour rxcrc untouched" "$out" 'rxcrc            0'

# A dump cut right after the bytes of rxf0ovfl (23 rows, 368 bytes) is
# refused like any short dump, not read with a missing value.
sed -n '1,24p' "$WORK/ovfl" > "$WORK/ovflShort"
status "rxf0ovfl: dump cut after it refused" 1 sh "$DEC" "$WORK/ovflShort"
sh "$DEC" "$WORK/ovflShort" > "$out" 2> "$err"
has "rxf0ovfl: short dump message" "$err" 'too short: length word 848, 368 bytes present'
status "rxf0ovfl: short dump prints no value" 0 test ! -s "$out"

# Two real dumps: first, last, difference.
sh "$DEC" "$FIX/fw-counters-zero2w.txt" > "$out"
has "two dumps: form" "$out" 'form flat, version 10, length word 848, 2 dumps'
has "two dumps: txframe" "$out" 'txframe                    96          100            4'
has "two dumps: txbyte" "$out" 'txbyte                  23745        24369          624'

# Stdin, and the same dump behind syslog prefixes and between other lines.
sed 's/^cywfm: /Nov 29 12:00:00 generic kernel: cywfm: /' "$FIX/fw-counters-pi4.txt" > "$WORK/prefixed"
{
	echo "Nov 29 11:59:59 generic kernel: cywfm: fw_get counters: 448 bytes too short, read again with 896"
	cat "$WORK/prefixed"
	echo "Nov 29 12:00:01 generic kernel: wlan0: link state changed to UP"
} > "$WORK/noise"
sh "$DEC" < "$WORK/noise" > "$out"
has "noise and syslog prefix, stdin: txbyte" "$out" 'txbyte           664'

# Noise inside the dump (a line of another module between two rows).
sed '5a Nov 29 12:00:00 generic kernel: some other line' "$FIX/fw-counters-pi4.txt" > "$WORK/inside"
sh "$DEC" "$WORK/inside" > "$out"
has "noise between rows: txbyte" "$out" 'txbyte           664'

# Tagged form: absent is not 0, wrap of rxcrc (4294967295 to 2).
sh "$DEC" "$FIX/fw-counters-tagged.txt" > "$out"
has "tagged: form" "$out" 'form tagged, version 30, length word 776, 2 dumps'
has "tagged: txframe" "$out" 'txframe                  1000         1500          500'
has "tagged: rxnobuf" "$out" 'rxnobuf                     7            9            2'
has "tagged: absent counter" "$out" 'txallfrm               absent       absent       absent'
has "tagged: rxf0ovfl absent" "$out" 'rxf0ovfl               absent       absent       absent'
has "tagged: wrap" "$out" 'rxcrc              4294967295            2            3'
has "tagged: txfail from its own offset" "$out" 'txfail                      3            3            0'

# txfrag, txmulti and txnoack are in wl_cnt_ver_30_t at 192, 196 and 224
# (dump offsets 200, 204, 232 after the 8 bytes of headers): known bytes
# there, in both dumps, and the neighbours stay as they were.
sed -e 's/^\(cywfm: fw_get counters +0c0: 00 00 00 00 00 00 00 00\) 00 00 00 00 00 00 00 00$/\1 05 00 00 00 06 00 00 00/' \
    -e 's/^\(cywfm: fw_get counters +0e0: 00 00 00 00 00 00 00 00\) 00 00 00 00/\1 0a 00 00 00/' \
    "$FIX/fw-counters-tagged.txt" > "$WORK/tagMib"
sh "$DEC" "$WORK/tagMib" > "$out"
has "tagged: txfrag at 192" "$out" "$(printf '%-16s %12s %12s %12s' txfrag 5 5 0)"
has "tagged: txmulti at 196" "$out" "$(printf '%-16s %12s %12s %12s' txmulti 6 6 0)"
has "tagged: txnoack at 224" "$out" "$(printf '%-16s %12s %12s %12s' txnoack 10 10 0)"
has "tagged: txfail beside them" "$out" 'txfail                      3            3            0'
has "tagged: rxdup beside them" "$out" "$(printf '%-16s %12s %12s %12s' rxdup 0 0 0)"
sh "$DEC" "$FIX/fw-counters-tagged.txt" > "$out"
has "tagged: txfrag 0, not absent" "$out" "$(printf '%-16s %12s %12s %12s' txfrag 0 0 0)"

# Two files read as one log.
sh "$DEC" "$FIX/fw-counters-pi4.txt" "$FIX/fw-counters-zero2w.txt" > "$out"
has "two files: three dumps" "$out" 'form flat, version 10, length word 848, 3 dumps'

# A dump of 848 bytes exactly (no zero tail) is whole.
sed -n '1,54p' "$FIX/fw-counters-pi4.txt" > "$WORK/exact"
sh "$DEC" "$WORK/exact" > "$out"
has "exactly the length word: accepted" "$out" 'txbyte           664'

# Truncated: 52 rows = 832 bytes of 848.
sed -n '1,53p' "$FIX/fw-counters-pi4.txt" > "$WORK/short"
status "truncated dump refused" 1 sh "$DEC" "$WORK/short"
sh "$DEC" "$WORK/short" > "$out" 2> "$err"
has "truncated: message" "$err" 'too short: length word 848, 832 bytes present'
status "truncated: no values printed" 0 test ! -s "$out"

# Under 4 bytes.
sed -n '1,2p' "$FIX/fw-counters-pi4.txt" | cut -c1-40 > "$WORK/tiny"
status "dump of 2 bytes refused" 1 sh "$DEC" "$WORK/tiny"

# Wrong length word: 850 (flat, version 10) and 0x0250 vs the table.
sed 's/+000: 0a 00 50 03/+000: 0a 00 52 03/' "$FIX/fw-counters-pi4.txt" > "$WORK/badlen"
sh "$DEC" "$WORK/badlen" > "$out" 2> "$err"
status "wrong length word refused" 1 sh "$DEC" "$WORK/badlen"
has "wrong length word: message" "$err" 'length word 850 does not fit version 10'

# Tagged form with a data length longer than the bytes present.
sed 's/+000: 1e 00 08 03/+000: 1e 00 f8 0f/' "$FIX/fw-counters-tagged.txt" > "$WORK/tagLong"
sh "$DEC" "$WORK/tagLong" > "$out" 2> "$err"
has "tagged, length word beyond the bytes: message" "$err" 'too short: length word 4088 plus 4'

# Tagged form whose block is not the 772 bytes.
sed 's/+000: 1e 00 08 03 02 00 04 03/+000: 1e 00 08 03 02 00 00 03/' "$FIX/fw-counters-tagged.txt" > "$WORK/tagBlock"
sh "$DEC" "$WORK/tagBlock" > "$out" 2> "$err"
has "tagged, no block of 772: message" "$err" 'leaves no block of 772 bytes'

# A missing row.
sed '10d' "$FIX/fw-counters-pi4.txt" > "$WORK/gap"
sh "$DEC" "$WORK/gap" > "$out" 2> "$err"
status "missing row refused" 1 sh "$DEC" "$WORK/gap"
has "missing row: message" "$err" 'line +090 where +080 was expected'

# One good dump and one bad one: refused as a whole, the bad one named.
cat "$FIX/fw-counters-pi4.txt" "$WORK/short" > "$WORK/mixed"
sh "$DEC" "$WORK/mixed" > "$out" 2> "$err"
has "mixed: the bad dump is named" "$err" 'dump 2: too short'

# Forms mixed in one log.
cat "$FIX/fw-counters-pi4.txt" "$FIX/fw-counters-tagged.txt" > "$WORK/forms"
sh "$DEC" "$WORK/forms" > "$out" 2> "$err"
has "mixed forms refused" "$err" 'form or version differs from the first dump'

# No dump at all.
echo "nothing here" > "$WORK/none"
status "no dump refused" 1 sh "$DEC" "$WORK/none"

if [ "$fails" -ne 0 ]; then
	echo "$fails test(s) failed"
	exit 1
fi
echo "all tests passed"
