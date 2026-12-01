# SPDX-License-Identifier: BSD-2-Clause
#
# Sourced by tools/reload-test.sh and tools/irqfix-test.sh (not run on its
# own): remember the kenv value of hw.cywfm.<name> variables and put exactly
# that back, a value as well as "was unset".  Copy this file to the board
# together with the scripts.
#
#   kenvSave name ...   read hw.cywfm.<name> for each name (call it before
#                       the first change)
#   kenvRestore         set each saved variable to its saved value, or
#                       remove it with kenv -u when it was unset
#
# Names are plain identifiers (letters, digits, underscore).

kenvNames=

kenvSave() {
	for kenvN in "$@"; do
		if kenvV=$(kenv "hw.cywfm.$kenvN" 2>/dev/null); then
			eval "kenvHad_$kenvN=1; kenvKeep_$kenvN=\$kenvV"
		else
			eval "kenvHad_$kenvN=0"
		fi
		kenvNames="$kenvNames $kenvN"
	done
}

kenvRestore() {
	for kenvN in $kenvNames; do
		eval "kenvH=\$kenvHad_$kenvN; kenvV=\$kenvKeep_$kenvN"
		if [ "$kenvH" = 1 ]; then
			kenv "hw.cywfm.$kenvN=$kenvV" >/dev/null
		else
			kenv -u "hw.cywfm.$kenvN" 2>/dev/null
		fi
	done
}
