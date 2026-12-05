# SPDX-License-Identifier: BSD-2-Clause
#
# Model of the module for tests/test_sae_test.sh (sourced, not run): what
# `hw.cywfm.sae_cap` and the log lines of a load are for a given kenv
# (hw.cywfm.sae, hw.cywfm.mfp in $S/env) and firmware route (STUB_ROUTE, 1
# default), and the answers of `sysctl hw.cywfm.fw_get=...`.  Files in $S
# steer the answers:
#   fw.<name>            the whole summary of a read of <name> (an errno line)
#   fwset.<name>         the whole summary of a write to <name>
#   model.state.second   the first read form of event_msgs_ext is refused
#   model.state.evoff    the answer has a 4-byte header before the mask
#   model.state.maskbytes  bytes in the answer (default 24)
# The model keeps wpa_auth and the event mask between a write and the next
# read of the same load (model.state.wpa_auth, model.state.mask).

modelEnv() {
	sed -n "s/^hw\.cywfm\.$1=//p" "$S/env" | tail -1
}

modelCap() {
	[ "$(modelEnv sae)" = 1 ] && [ "$(modelEnv mfp)" = 1 ] && [ "${STUB_ROUTE:-1}" = 1 ] && echo 1 || echo 0
}

# The module lines of one load (without the time or the cycle prefix).
modelLines() {
	[ "$(modelEnv sae)" = 1 ] || return 0
	if [ "$(modelEnv mfp)" != 1 ]; then
		echo "cywfm: sae: needs hw.cywfm.mfp=1, external SAE stays off"
	elif [ "${STUB_ROUTE:-1}" != 1 ]; then
		echo "cywfm: sae: no firmware route, external SAE stays off"
	else
		echo "cywfm: event mask: 52 events on (firmware had 49)"
		echo "cywfm: event_msgs_ext: events 187 to 189 on"
	fi
}

modelOnLoad() {
	rm -f "$S/model.state.wpa_auth" "$S/model.state.mask"
	modelCap > "$S/sysctl.hw.cywfm.sae_cap"
	for ctr in sae_requests sae_aborts sae_rx sae_rx_dropped sae_tx sae_tx_refused sae_status sae_tx_status; do
		echo 0 > "$S/sysctl.hw.cywfm.$ctr"
	done
	echo none > "$S/sysctl.hw.cywfm.fault"
	echo net80211 > "$S/stage"
	modelLines | sed 's/^/Dec  1 10:00:00 generic kernel: /' >> "$CYWFM_SYSLOG"
}

modelLog() {
	echo "Dec  1 10:00:00 generic kernel: cywfm: $1" >> "$CYWFM_SYSLOG"
}

# Bytes as "xx xx ..." rows of 16 with the offset, as the module logs them.
modelHexRows() {	# modelHexRows name hex
	off=0
	rest=$2
	while [ -n "$rest" ]; do
		row=$(echo "$rest" | cut -c1-32)
		rest=$(echo "$rest" | cut -c33-)
		modelLog "fw_get $1 +$(printf '%03x' $off): $(echo "$row" | sed 's/../& /g; s/ $//')"
		off=$((off + 16))
	done
}

# One write of fw_get: $1 is the text after "hw.cywfm.fw_get=".
fwAnswer() {
	q=$1
	kind=get
	name=$q
	data=
	case $q in
	*:*) kind=set; name=${q%%:*}; data=${q#*:} ;;
	*+*) kind=in; name=${q%%+*}; data=${q#*+} ;;
	esac
	sum=$S/sysctl.hw.cywfm.fw_get
	if [ "$kind" = set ]; then
		if [ -f "$S/fwset.$name" ]; then
			cat "$S/fwset.$name" > "$sum"
		else
			echo "$name: set $((${#data} / 2)) bytes, errno 0" > "$sum"
			case $name in
			wpa_auth) echo "$data" > "$S/model.state.wpa_auth" ;;
			event_msgs_ext) echo "$data" | cut -c9- > "$S/model.state.mask" ;;
			esac
		fi
		modelLog "fw_get $(cat "$sum")"
		return 0
	fi
	if [ -f "$S/fw.$name" ]; then
		cat "$S/fw.$name" > "$sum"
		modelLog "fw_get $(cat "$sum")"
		return 0
	fi
	case $name in
	cap)
		words=${STUB_CAPWORDS:-ap6}
		echo "cap: 100 bytes, word 0x36, text \"$words\"" > "$sum"
		modelLog "fw_get $(cat "$sum")" ;;
	wpa_auth)
		b=$(cat "$S/model.state.wpa_auth" 2>/dev/null || echo 00000000)
		w=$(printf '%x' "0x$(echo "$b" | cut -c7-8)$(echo "$b" | cut -c5-6)$(echo "$b" | cut -c3-4)$(echo "$b" | cut -c1-2)")
		echo "wpa_auth: 4 bytes, word 0x$w, text \"\"" > "$sum"
		modelLog "fw_get $(cat "$sum")" ;;
	event_msgs_ext)
		if [ -f "$S/model.state.second" ] && [ "$data" = 01001818 ]; then
			echo "event_msgs_ext: errno 5" > "$sum"
			modelLog "fw_get $(cat "$sum")"
			return 0
		fi
		mask=$(cat "$S/model.state.mask" 2>/dev/null || printf '%048d' 0)
		hex=$mask
		[ ! -f "$S/model.state.evoff" ] || hex=01001800$mask
		n=$(cat "$S/model.state.maskbytes" 2>/dev/null || echo 24)
		[ -f "$S/model.state.evoff" ] || hex=$(echo "$hex" | cut -c1-$((n * 2)))
		echo "event_msgs_ext: $((${#hex} / 2)) bytes, word 0x1, text \"\"" > "$sum"
		modelLog "fw_get $(cat "$sum")"
		modelHexRows event_msgs_ext "$hex" ;;
	*)
		echo "$name: 4 bytes, word 0x5, text \"\"" > "$sum"
		modelLog "fw_get $(cat "$sum")" ;;
	esac
}

# What the driver logs when wlan0 goes away during an external authentication:
# the auth_status line on an error ($S/authfail holds the errno) or with
# hw.cywfm.debug=1.  $S/debugignored makes the write of debug have no effect.
modelAuthStatus() {
	d=$(grep '^hw.cywfm.debug=' "$S/sysctl.set" 2>/dev/null | tail -1)
	[ ! -f "$S/debugignored" ] || d=
	if [ -f "$S/authfail" ]; then
		echo "Dec  1 10:00:09 generic kernel: cywfm: sae: leave: auth_status fail: errno $(cat "$S/authfail")" >> "$CYWFM_SYSLOG"
	elif [ "$d" = hw.cywfm.debug=1 ]; then
		echo "Dec  1 10:00:09 generic kernel: cywfm: sae: leave: auth_status fail written" >> "$CYWFM_SYSLOG"
	fi
}
