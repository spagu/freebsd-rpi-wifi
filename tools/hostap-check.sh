# SPDX-License-Identifier: BSD-2-Clause
#
# The verdict on a ping for tools/hostap-test.sh, read by it (not run
# alone).  It uses say, fail and pingMin of the main file.

# pingCheck label summary: says "pings N of M" from a ping summary line and
# fails when fewer than pingMin percent were answered (-P, default 100).
pingCheck() {
	pk=$(echo "$2" | awk '/transmitted/ { for (i = 1; i < NF - 1; i++) {
	    if ($(i + 1) == "packets" && $(i + 2) == "transmitted,") t = $i
	    if ($(i + 1) == "packets" && $(i + 2) == "received,") r = $i }
	    print r + 0, t + 0 }')
	if [ -z "$pk" ] || [ "${pk#* }" -eq 0 ]; then fail "$1: no ping summary"; return; fi
	say "$1: pings ${pk% *} of ${pk#* }"
	[ $((${pk% *} * 100)) -ge $((${pk#* } * pingMin)) ] ||
	    fail "$1: pings lost: ${pk% *} of ${pk#* } answered, $pingMin % needed"
}
