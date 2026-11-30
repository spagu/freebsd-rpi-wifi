# SPDX-License-Identifier: BSD-2-Clause
# The sdiob module to one stage after another: for each stage named in
# $D/stages (default "identified chipid", boot 2 of T29b) load with
# hw.cywfm.stop_after set, read the state, unload.  Tunables for the
# module, one "name=value" per line (e.g. hw.cywfm.sdiob_block=0), from
# $D/tunables.  Sourced by boottest.sh, which sets D and defines run.
KO=$D/obj-sdiob/cywfm.ko
cw() {
	sysctl hw.cywfm 2>&1 | grep -v -i -e mac -e addr -e ssid -e bssid
	dmesg | grep -i -e cywfm -e sdiob -e sdhci -e cam | tail -60
}
if [ -f $D/tunables ]; then
	while read -r t; do
		[ -n "$t" ] && run kenv "$t"
	done < $D/tunables
fi
for stage in $(cat $D/stages 2>/dev/null || echo identified chipid); do
	run kenv hw.cywfm.stop_after=$stage
	run kldload $KO
	run cw
	run kldunload cywfm
	run sh -c 'dmesg | tail -15'
done
