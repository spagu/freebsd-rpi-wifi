# SPDX-License-Identifier: BSD-2-Clause
#
# Sourced by tools/reload-test.sh, tools/irqfix-test.sh and tools/board-lib.sh (not run on its
# own): remember the kenv value of hw.cywfm.<name> variables and put exactly
# that back, a value as well as "was unset".  Copy this file to the board
# together with the scripts.
#
#   kenvSave name ...   read hw.cywfm.<name> for each name (call it before
#                       the first change); a name given twice is read once
#   kenvSaveAll name... read every hw.cywfm.* variable the kernel
#                       environment holds (kenv with no argument) and the
#                       names given too, so a variable that is unset now
#                       but set by the run is removed again; the scripts
#                       use this one, not a fixed list
#   kenvRestore         set each saved variable to its saved value, or
#                       remove it with kenv -u when it was unset
#
# Names are letters, digits, underscore and dots; the dots are only a
# part of the kenv name, the saved copies are kept under names with an
# underscore in their place.

kenvNames=

kenvKey() {
	echo "$1" | tr -c 'A-Za-z0-9_\n' '_'
}

# The names after hw.cywfm. of every variable in the kernel environment.
kenvList() {
	kenv 2>/dev/null | sed -n 's/^hw\.cywfm\.\([A-Za-z0-9_.]*\)=.*/\1/p'
}

kenvSave() {
	for kenvN in "$@"; do
		case " $kenvNames " in
		*" $kenvN "*) continue ;;
		esac
		kenvK=$(kenvKey "$kenvN")
		if kenvV=$(kenv "hw.cywfm.$kenvN" 2>/dev/null); then
			eval "kenvHad_$kenvK=1; kenvKeep_$kenvK=\$kenvV"
		else
			eval "kenvHad_$kenvK=0"
		fi
		kenvNames="$kenvNames $kenvN"
	done
}

kenvSaveAll() {
	kenvSave $(kenvList) "$@"
}

kenvRestore() {
	for kenvN in $kenvNames; do
		kenvK=$(kenvKey "$kenvN")
		eval "kenvH=\$kenvHad_$kenvK; kenvV=\$kenvKeep_$kenvK"
		if [ "$kenvH" = 1 ]; then
			kenv "hw.cywfm.$kenvN=$kenvV" >/dev/null
		else
			kenv -u "hw.cywfm.$kenvN" 2>/dev/null
		fi
	done
}
