# SPDX-License-Identifier: BSD-2-Clause
#
# Decoder behind tools/fw-counters.sh.  Layout: docs/sysctl.md, "The
# counters answer".  A dump is checked against the bytes it has before any
# value is read from it, so u16() and u32() never leave those bytes.

function hexVal(s,   i, c, v) {
	v = 0
	for (i = 1; i <= length(s); i++) {
		c = index("0123456789abcdef", substr(s, i, 1))
		if (c == 0)
			return -1
		v = v * 16 + c - 1
	}
	return v
}

function u16(o) { return byteAt[o] + byteAt[o + 1] * 256 }
function u32(o) { return u16(o) + u16(o + 2) * 65536 }

function fail(msg) {
	printf "fw-counters: dump %d: %s\n", dumpNo, msg > "/dev/stderr"
	bad++
}

# Tagged form: offset of the data of the block of the driver's own
# counters (772 bytes) inside the first total bytes, or -1.
function taggedBlock(total,   p, len) {
	p = 4
	while (p + 4 <= total) {
		len = u16(p + 2)
		if (p + 4 + len > total)
			return -1
		if (len == 772)
			return p + 4
		p = p + 4 + int((len + 3) / 4) * 4
	}
	return -1
}

# Checks the bytes of the dump just ended and stores its values.
function finishDump(   ver, len, base, k, off) {
	if (!inDump)
		return
	inDump = 0
	if (broken)
		return
	if (haveBytes < 4) {
		fail("too short, " haveBytes " bytes present")
		return
	}
	ver = u16(0)
	len = u16(2)
	if (ver == 6 || ver == 7 || ver == 8 || ver == 10) {
		form = "flat"
		if ((ver == 6 && len != 740) || (ver == 7 && len != 744) ||
		    (ver == 8 && len != 804) || (ver == 10 && len != 848)) {
			fail("length word " len " does not fit version " ver)
			return
		}
		if (len > haveBytes) {
			fail("too short: length word " len ", " haveBytes " bytes present")
			return
		}
		base = 0
	} else {
		form = "tagged"
		if (len + 4 > haveBytes) {
			fail("too short: length word " len " plus 4, " haveBytes " bytes present")
			return
		}
		base = taggedBlock(len + 4)
		if (base < 0) {
			fail("length word " len " leaves no block of 772 bytes")
			return
		}
	}
	if (stored == 0) {
		firstForm = form; firstVer = ver; firstLen = len
	} else if (form != firstForm || ver != firstVer) {
		fail("form or version differs from the first dump")
		return
	}
	for (k = 1; k <= nNames; k++) {
		off = (form == "flat") ? flatOff[k] : tagOff[k]
		val[stored, k] = (off < 0) ? "absent" : u32(base + off)
	}
	stored++
}

function startDump() {
	finishDump()
	delete byteAt
	dumpNo++
	haveBytes = 0
	expect = 0
	shortRow = 0
	broken = 0
	inDump = 1
}

BEGIN {
	# Offsets of the flat form: offsetof() in wl_cnt_ver_six_t to
	# wl_cnt_ver_ten_t of the Infineon header whd_wlioctl.h (structures at
	# lines 2215, 2447, 2680 and 2961 of the master read on 2026-11-30,
	# NFIFO taken as 6, the size of version 10 then comes out as 848).
	# rxf0ovfl ("Number of receive fifo 0 overflows") is at 364 in all
	# four versions and is not in wl_cnt_ver_30_t, so it is absent in
	# the tagged form.
	# Offsets of the tagged form: offsetof() in wl_cnt_ver_30_t of the
	# same header (lines 1998-2214, NREINITREASONCOUNT 8 as at its line
	# 1977, NFIFO 6; size 772), compiled on the host on 2026-11-30.
	# txfrag 192, txmulti 196 and txnoack 224 included; -1: not there.
	nNames = split("txframe txbyte txretrans txerror txnobuf rxframe rxbyte rxerror rxnobuf txallfrm txackfrm rxbadfcs rxdfrmucastmbss rxmfrmucastmbss rxcfrmucast rxackucast rxbeaconmbss rxbeaconobss rxrsptmout txfrag txmulti txfail txretry txretrie txnoack rxdup rxfrag rxmulti rxcrc rxf0ovfl", names, " ")
	split("4 8 12 16 32 64 68 72 80 196 208 272 288 292 296 308 344 352 356 424 428 432 436 440 456 444 460 464 468 364", fo, " ")
	split("0 4 8 12 28 60 64 68 76 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 192 196 200 204 208 224 212 228 232 236 -1", to, " ")
	dumpNo = 0; stored = 0; bad = 0; inDump = 0
	for (i = 1; i <= nNames; i++) {
		flatOff[i] = fo[i] + 0
		tagOff[i] = to[i] + 0
	}
}

{
	p = index($0, "fw_get counters +")
	if (p == 0)
		next
	rest = substr($0, p + 17)
	c = index(rest, ":")
	if (c == 0)
		next
	off = hexVal(tolower(substr(rest, 1, c - 1)))
	if (off < 0)
		next
	n = split(substr(rest, c + 1), tok, " ")
	row = 0
	for (i = 1; i <= n; i++) {
		if (length(tok[i]) != 2 || hexVal(tolower(tok[i])) < 0)
			break
		row++
		tmp[row] = hexVal(tolower(tok[i]))
	}
	if (off == 0)
		startDump()
	if (!inDump || broken)
		next
	if (off != expect || shortRow) {
		fail("line +" sprintf("%03x", off) " where +" sprintf("%03x", expect) " was expected, a line is missing")
		broken = 1
		next
	}
	for (i = 1; i <= row; i++)
		byteAt[off + i - 1] = tmp[i]
	haveBytes += row
	expect = off + row
	shortRow = (row < 16)
}

END {
	finishDump()
	if (dumpNo == 0) {
		print "fw-counters: no counters dump found" > "/dev/stderr"
		exit 1
	}
	if (bad)
		exit 1
	if (stored == 1) {
		printf "form %s, version %d, length word %d\n", firstForm, firstVer, firstLen
		for (k = 1; k <= nNames; k++)
			printf "%-16s %s\n", names[k], (val[0, k] == "absent") ? "absent" : sprintf("%.0f", val[0, k])
		exit 0
	}
	last = stored - 1
	printf "form %s, version %d, length word %d, %d dumps\n", firstForm, firstVer, firstLen, stored
	printf "%-16s %12s %12s %12s\n", "counter", "first", "last", "difference"
	for (k = 1; k <= nNames; k++) {
		if (val[0, k] == "absent") {
			printf "%-16s %12s %12s %12s\n", names[k], "absent", "absent", "absent"
			continue
		}
		d = val[last, k] - val[0, k]
		if (d < 0)
			d += 4294967296
		printf "%-16s %12.0f %12.0f %12.0f\n", names[k], val[0, k], val[last, k], d
	}
}
