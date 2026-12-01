#!/bin/sh
#
# Load and unload cywfm N times while a writer appends to a file on the
# SD card and calls fsync(1) after every line (Finding 4, run 3 of
# docs/hardware.md).  A write lost to the shared SDHCI interrupt stops the
# writer; the script notices that its counter stands still and says so.
#
# Every line goes to stdout (watch it over ssh) and to a log on /tmp
# (tmpfs; CYWFM_LOG names another file), never to the card, so the test
# itself writes only the writer's file.  All other temporary files (writer
# counter, dmesg marks, the DHCP files) are in a private directory made by
# mktemp(1) under $TMPDIR (default /tmp) that is removed when the script
# exits.  The code that saves and restores the kenv values is
# tools/kenv-keep.sh; it must sit next to this script (exit 2 if not).  After each load the script records the stage,
# hw.cywfm.irq_fix_active and hw.cywfm.irq_hidden (reads in which the
# module's filter hid data bits, i.e. events the stock kernel mishandles).
#
# Tunables are passed through kenv before each load:
#   CYWFM_GUARD       hw.cywfm.card_guard   (default 1)
#   CYWFM_IRQ_FIX     hw.cywfm.irq_fix      (default 1)
#   CYWFM_PINS        hw.cywfm.manage_pins  (default 1)
#   CYWFM_STOP_AFTER  hw.cywfm.stop_after   (default unset)
#   CYWFM_DEBUG       hw.cywfm.debug        (default 0)
#   CYWFM_CARD_INTR   hw.cywfm.card_intr    (default unset: board profile)
#   CYWFM_F2_BLOCK    hw.cywfm.f2_block     (default unset: board profile)
#   CYWFM_BUS_HS      hw.cywfm.bus_hs       (default unset: board profile)
#   CYWFM_DWELL       seconds the module stays loaded, polling, with the
#                     writer checked every 2 s (default 2)
#
# CYWFM_CARD_INTR, CYWFM_F2_BLOCK and CYWFM_BUS_HS that are not given are
# removed with kenv -u for the script's loads, so the board profile
# decides.  On the Pi 4 a run without CYWFM_CARD_INTR therefore exercises
# the card interrupt (the profile default); CYWFM_CARD_INTR=0 is the old
# behaviour.  The script reads the kenv value (set or unset) of each
# hw.cywfm variable it sets, the three above and the others of this list,
# before its first load and puts exactly that back when it exits, also
# after a failed load, a stalled writer or an interrupt (INT, TERM, HUP),
# so a value the operator set in loader.conf is there again afterwards.
#
# From stage `poll' on (iteration 5) each cycle also records the frame
# counters of the poll thread, and from iteration 6 on the firmware
# version, MAC address, regulatory blob version and command counters.
# CYWFM_FW_GET names a firmware variable that is read once per cycle
# through hw.cywfm.fw_get (for example an unknown name, which must
# return an error and not hang).
#
# CYWFM_EV_DUMP sets hw.cywfm.ev_dump (event frames dumped in hex);
# each cycle records the event counters.
#
# From iteration 9b on: CYWFM_SCAN=N creates wlan0 on cywfm0 after each
# load and runs `ifconfig wlan0 up scan', then `ifconfig wlan0 scan'
# every 3 s, N scans in all, logging per scan the number of networks,
# how many on 2.4 and on 5 GHz, the firmware scans so far and the memory
# of the net80211 scan cache (vmstat -m, 80211scan); BSSIDs and SSIDs
# stay out of the log.  CYWFM_DESTROY=1 destroys wlan0 before the
# unload; otherwise the unload removes it.  CYWFM_WLANDEBUG sets the
# net80211 debug flags of wlan0 (wlandebug, for example +scan+state).
#
# From iteration 10 on: CYWFM_WPA=<file> creates wlan0 after each load
# and starts wpa_supplicant with that configuration file (it must set
# ctrl_interface=/var/run/wpa_supplicant; keep it outside the
# repository, it holds the passphrase).  The run waits up to
# CYWFM_WPA_WAIT seconds (default 40) for wpa_state COMPLETED and logs
# the state, key management and ciphers once per 2 s, plus the interface
# status and the driver's packet counters; SSIDs, BSSIDs and keys stay
# out of the log.  CYWFM_WPA_HOLD seconds (default 10) then keep the
# association before wpa_supplicant is stopped.  CYWFM_WPA_DEBUG=1 runs
# it with -dd (never -K, so no keys) into CYWFM_WPA_LOG (default
# /tmp/cywfm-wpa.log), which names the network: keep it out of the
# repository.  A wrong passphrase
# must end in a state other than COMPLETED, never in a hang.
#
# From iteration 11b on: CYWFM_JOIN_DOWN (default 1) sets
# hw.cywfm.join_down (0: no DOWN/UP before joins after the first), and
# the module's "join sent" and "join: ... after N ms" lines are logged
# with the other timed lines.
#
# From iteration 11 on: CYWFM_COUNTRY=XX sets hw.cywfm.country (two
# letters, unset otherwise) and CYWFM_LINK_MS hw.cywfm.link_ms.
# CYWFM_LINK=1 logs, at every 2 s step of the association hold, the
# link statistics the driver cached (hw.cywfm.link_rssi, link_noise,
# link_rate in 500 kbit/s, link_chan, link_txpower in half dBm) next to what net80211 reports
# (`ifconfig wlan0' status, media line, and the channel, rate, signal and idle columns
# of `ifconfig wlan0 list sta'; addresses stay out of the log), and the
# country lines of the module's log.  CYWFM_COUNTRY_SET=XX runs
# `ifconfig wlan0 country XX' after wlan0 is created and before it goes
# up, and logs the regdomain line, the channel counts and the module's
# country lines before and after (and `wlanstat', when installed).
#
# CYWFM_DHCP=1 then gets a lease on wlan0 without touching the rest of
# the machine (but note: with ifconfig_DEFAULT="DHCP" in rc.conf, devd
# starts the system's dhclient on wlan0 as well when its link comes up): wlan0 goes into routing table (FIB) 1 (net.fibs is raised
# to 2 when needed), and dhclient runs with its own configuration, lease
# file and a script that sets the address only: no routes, no
# /etc/resolv.conf.  With the lease, 20 pings to the router named in it
# go out through FIB 1, so over the radio both ways, then in the first
# cycle CYWFM_PINGS (default 0) more as a flood; the hold follows (ping the logged address
# from another machine then), and the address is removed again.
# CYWFM_DHCP_SOLO=1 stops the system's dhclient on wlan0 before the
# test's own starts, so only one DHCP client runs there.  An address
# that client had already set is removed before wlan0 moves to FIB 1;
# without CYWFM_DHCP_SOLO the system's client can set it again later.
# CYWFM_READD=1 removes the leased address and adds it again before the
# pings, as a second DHCP client on the interface does.
#
# From iteration 10b on: CYWFM_PM (power save, default 0: off) and
# CYWFM_ROAM_OFF (default 1: the firmware does not roam by itself) set
# hw.cywfm.pm and hw.cywfm.roam_off for the joins, CYWFM_ASSOC_INFO
# (default 1) hw.cywfm.assoc_info.  The flood runs in
# the first CYWFM_FLOOD_CYCLES cycles (default 1), with CYWFM_PRELOAD
# packets in flight (ping -l; at a 10 ms round trip one at a time takes
# about 17 minutes for 100 000).  After each cycle
# the timed lines of the driver (flow control changes, key installs,
# lost links, roam events, multicast filter) since that load are logged,
# MAC addresses masked.
#
# Each cycle from stage `poll' on also logs the module version, the
# board, the chip, the bus layer (hw.cywfm.bus), hw.cywfm.mmc_unit, poll_tx_ms, tx_waits and the
# receive order counters ("-" for a module that does not have them).
#
# CYWFM_STALL_GRACE=N (default 0) gives the writer N more seconds after
# the two of each check before the run ends with "WRITER STALLED"; a
# pause that ends in that time is logged.  For cards that pause by
# themselves (Pi 5, T31: 5 pauses of about 2 s in 240 s, module unloaded).
#
# From T43b on: CYWFM_LEAVE_DISASSOC (default 1) sets
# hw.cywfm.leave_disassoc (0: the module sends no DISASSOC when it
# leaves the network) and CYWFM_LEAVE_WAIT_MS hw.cywfm.leave_wait_ms
# (wait after the DISASSOC before the next command, default 0).
# CYWFM_GAP=N waits N seconds between an unload and the next load,
# CYWFM_WPA_DELAY=N waits N seconds with wlan0 up before wpa_supplicant
# starts (a first join later after the firmware's start).  The
# module's "leave:" lines are logged, those of the unload too.
# CYWFM_FW_GET=counters/x logs the firmware's frame counters in hex.
#
# From T43c on: CYWFM_JOIN_COUNTERS=1 sets hw.cywfm.join_counters (the
# counters that changed from each join to its authentication result
# are logged), CYWFM_JOIN_WAIT_MS hw.cywfm.join_wait_ms (wait after a
# join's UP) and CYWFM_INIT_SET hw.cywfm.init_set (start settings of
# other drivers, a mask; docs/sysctl.md); each is set only when given.
# CYWFM_RECONNECT=N runs N times `wpa_cli disconnect` and `reconnect`
# after the hold of a cycle that reached COMPLETED, each waiting up to
# CYWFM_WPA_WAIT seconds for COMPLETED again.
#
# The run compares the mbuf zones (in use) before the first load and
# after the last unload.
#
# Every cycle also logs one "join-summary:" line: start, module version,
# result of the first join, attempts, attempt and time of the first
# success, from the syslog, which survives a message buffer that wraps
# (tools/join-summary.sh; format in docs/development.md;
# tools/join-count.sh -l counts them).  Written, host-tested, not run on
# a board.
#
# usage: [CYWFM_CARD_INTR=n] [CYWFM_F2_BLOCK=n] [CYWFM_BUS_HS=n] ...
#        irqfix-test.sh [cycles] [module] [writer file]

cycles=${1:-30}
module=${2:-/tmp/cywfm.ko}
wfile=${3:-/root/cywfm-writer.txt}
log=${CYWFM_LOG:-/tmp/cywfm-irqfix.log}
wpaLog=${CYWFM_WPA_LOG:-/tmp/cywfm-wpa.log}

kenvKeepFile=$(dirname "$0")/kenv-keep.sh
if [ ! -r "$kenvKeepFile" ]; then
	echo "irqfix-test: $kenvKeepFile missing (copy tools/kenv-keep.sh next to the script)" >&2
	exit 2
fi
. "$kenvKeepFile"

# Every hw.cywfm kenv variable this script sets.
kenvVars="card_guard irq_fix manage_pins debug ev_dump pm roam_off assoc_info
    link_ms join_down leave_disassoc leave_wait_ms join_counters join_wait_ms
    init_set card_intr f2_block bus_hs country stop_after"

# Private work directory, removed on exit.
work=$(mktemp -d "${TMPDIR:-/tmp}/cywfm-irqfix.XXXXXX") || exit 1
cnt=$work/writer.count
dmMark0=$work/dm0.mark
dmMark1=$work/dm1.mark
dhScript=$work/dhclient-script
dhConf=$work/dhclient.conf
dhLeases=$work/dhclient.leases
dhPid=$work/dhclient.pid
leaseFile=$work/lease
wpaPid=$work/wpa.pid

if [ -r "$(dirname "$0")/join-summary.sh" ]; then
	joinToolsDir=$(dirname "$0")
	. "$(dirname "$0")/join-summary.sh"
else	# a copy of the script alone: the run goes on without the line
	joinSyslogMark() { echo 0; }
	joinSummary() { echo "join-summary: not available (tools/join-summary.sh missing)"; }
fi

maskMac() {	# MAC addresses and network names out of what is logged
	sed -E -e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/xx:xx:xx:xx:xx:xx/g' \
	    -e 's/(ssid|join of) "[^"]*"/\1 "<removed>"/g'
}

say() {
	echo "$(date +%H:%M:%S) $*" | tee -a "$log"
}

# Writer: one line and one fsync per iteration, counter kept on tmpfs.
writer() {
	n=0
	while :; do
		n=$((n + 1))
		echo "line $n $(date +%s)" >> "$wfile"
		fsync "$wfile"
		echo "$n" > "$cnt"
	done
}

count() {
	cat "$cnt" 2>/dev/null || echo 0
}

# mbufs and packets in use (mbuf, mbuf_packet zones).
mbufs() {
	vmstat -z | awk -F'[:,] *' '/^mbuf(_packet)?:/ { printf "%s %s ", $1, $4 }'
}

# Allocations and memory of the net80211 scan cache.
scanmem() {
	vmstat -m | awk '$1 == "80211scan" { print $2 " allocations " $3 }'
}

# One `ifconfig wlan0 [args] scan': networks in all, at 2.4 GHz, at
# 5 GHz.
scan_once() {
	ifconfig wlan0 "$@" scan 2>&1 | awk '
	    { for (f = 1; f < NF; f++) if ($f ~ /^([0-9a-f][0-9a-f]:){5}[0-9a-f][0-9a-f]$/) {
		n++; if ($(f + 1) + 0 <= 14) g++; else a++; break } }
	    END { printf "%d networks, %d at 2.4 GHz, %d at 5 GHz", n, g, a }'
}

wlan_scan() {
	if ! ifconfig wlan0 create wlandev cywfm0 >/dev/null 2>&1; then
		say "cycle $i: wlan0 not created"
		return
	fi
	if [ -n "${CYWFM_WLANDEBUG:-}" ]; then
		wlandebug -i wlan0 "$CYWFM_WLANDEBUG" >/dev/null
	fi
	# `up scan' in one go: the scan waits for the first full scan.
	say "cycle $i: scan 1: $(scan_once up), scan cache $(scanmem), refused $(sysctl -n hw.cywfm.scan_refused) stale $(sysctl -n hw.cywfm.scan_stale)"
	s=2
	while [ "$s" -le "$CYWFM_SCAN" ]; do
		# The station scans on its own while it finds no network to
		# join; later scans show the cache that keeps it.
		sleep 3
		say "cycle $i: scan $s: $(scan_once), scans $(sysctl -n hw.cywfm.scans), scan cache $(scanmem), refused $(sysctl -n hw.cywfm.scan_refused) stale $(sysctl -n hw.cywfm.scan_stale)"
		s=$((s + 1))
	done
}

# wpa_supplicant's view, without SSID or BSSID.
wpa_state() {
	wpa_cli -i wlan0 status 2>/dev/null | awk -F= '
	    $1 == "wpa_state" || $1 == "key_mgmt" || $1 == "pairwise_cipher" ||
	    $1 == "group_cipher" { printf "%s=%s ", $1, $2 }'
}

wlan_counters() {
	echo "status $(ifconfig wlan0 2>/dev/null | awk '$1 == "status:" { print $2 }'), tx $(sysctl -n hw.cywfm.tx_packets) rx $(sysctl -n hw.cywfm.rx_packets) rx_data $(sysctl -n hw.cywfm.rx_data) rx_drop $(sysctl hw.cywfm.rx_drop | awk -F'[.:] *' '$5 != 0 { printf "%s=%s ", $4, $5 }')tx_drop down/flush $(sysctl -n hw.cywfm.tx_drop.down)/$(sysctl -n hw.cywfm.tx_drop.flush)"
}

# Cached link statistics next to net80211's view, without addresses.
wlan_link() {
	echo "driver rssi $(sysctl -n hw.cywfm.link_rssi) dBm noise $(sysctl -n hw.cywfm.link_noise) dBm rate $(sysctl -n hw.cywfm.link_rate) x 500 kbit/s channel $(sysctl -n hw.cywfm.link_chan) txpower $(sysctl -n hw.cywfm.link_txpower) x 0.5 dBm; net80211: $(ifconfig wlan0 2>/dev/null | awk '$1 == "status:" || $1 == "media:" { sub(/^[ \t]+/, ""); printf "%s; ", $0 } { for (f = 1; f < NF; f++) if ($f == "txpower") printf "txpower %s; ", $(f + 1) }')$(ifconfig wlan0 list sta 2>/dev/null | awk 'NR == 2 { print "sta CHAN RATE RSSI IDLE: " $3 " " $4 " " $5 " " $6 }')"
}

# The message buffer is a ring: once full its line count stays put, so
# new lines are found after the last three lines seen before (all lines
# when those are gone).
dmesg_mark() {
	dmesg | tail -3 > "$1"
}

dmesg_since() {
	dmesg | awk -v mark="$1" '
	    BEGIN { while ((getline line < mark) > 0) m[++nm] = line }
	    { l[NR] = $0
	      if (NR >= nm && nm > 0) {
		ok = 1
		for (k = 1; k <= nm; k++) if (l[NR - nm + k] != m[k]) ok = 0
		if (ok) p = NR } }
	    END { for (k = p + 1; k <= NR; k++) print l[k] }'
}

# Channels net80211 offers now: in all, at 2.4 GHz, at 5 GHz.
wlan_chans() {
	ifconfig wlan0 list chan 2>/dev/null | awk '
	    { for (f = 1; f <= NF; f++) if ($f == "Channel") {
		n++; if ($(f + 1) + 0 <= 14) g++; else a++ } }
	    END { printf "%d channels, %d at 2.4 GHz, %d at 5 GHz", n, g, a }'
}

# `ifconfig wlan0 country XX' with the interface down (T20): what
# ifconfig says, the firmware's answer and the channel list afterwards.
wlan_country() {
	say "cycle $i: before: $(ifconfig wlan0 2>/dev/null | awk '$1 == "regdomain" || $1 == "country" { sub(/^[ \t]+/, ""); print; exit }'), $(wlan_chans)"
	dmesg_mark "$dmMark1"
	r=$(ifconfig wlan0 country "$CYWFM_COUNTRY_SET" 2>&1)
	say "cycle $i: ifconfig wlan0 country $CYWFM_COUNTRY_SET: exit $? ${r:-(no output)}"
	sleep 2
	dmesg_since "$dmMark1" | grep -E 'country|channel' |
	    while read -r line; do say "cycle $i: $line"; done
	say "cycle $i: after: $(ifconfig wlan0 2>/dev/null | awk '$1 == "regdomain" || $1 == "country" { sub(/^[ \t]+/, ""); print; exit }'), $(wlan_chans)"
	if command -v wlanstat >/dev/null 2>&1; then
		wlanstat -i wlan0 2>&1 | head -5 |
		    while read -r line; do say "cycle $i: wlanstat: $line"; done
	else
		say "cycle $i: wlanstat not installed"
	fi
}

wlan_dhcp() {
	if [ "$(sysctl -n net.fibs)" -lt 2 ] &&
	    ! sysctl net.fibs=2 >/dev/null 2>&1; then
		say "cycle $i: no second routing table, no DHCP"
		return
	fi
	if [ "${CYWFM_DHCP_SOLO:-0}" = 1 ]; then
		n=$(pgrep -f 'dhclient: wlan0' | wc -l | tr -d ' ')
		pkill -f 'dhclient: wlan0' 2>/dev/null
		say "cycle $i: system dhclient on wlan0 stopped ($n processes)"
	fi
	# An address set while wlan0 is in FIB 0 (by the system's dhclient)
	# leaves its routes there when the interface moves to FIB 1: they
	# outlive the address and the interface, and the next wlan0 cannot
	# take the same address ("File exists", no lease after a reload in
	# place).  Take such addresses off before the move.
	for a in $(ifconfig wlan0 inet 2>/dev/null | awk '$1 == "inet" { print $2 }'); do
		ifconfig wlan0 inet "$a" -alias
		say "cycle $i: address of FIB 0 removed before the move to FIB 1"
	done
	ifconfig wlan0 fib 1
	{
		echo '#!/bin/sh'
		echo "leaseFile=$leaseFile"
		cat <<'EOS'
# cywfm test: the address only, no routes, no resolv.conf.
case $reason in
BOUND|RENEW|REBIND|REBOOT)
	ifconfig "$interface" inet "$new_ip_address" netmask "$new_subnet_mask"
	echo "$new_ip_address $new_routers" > "$leaseFile" ;;
PREINIT)
	ifconfig "$interface" up ;;
esac
exit 0
EOS
	} > "$dhScript"
	chmod 700 "$dhScript"
	echo "script \"$dhScript\";" > "$dhConf"
	rm -f "$leaseFile"
	dhclient -b -c "$dhConf" -l "$dhLeases" -p "$dhPid" wlan0 \
	    >/dev/null 2>&1
	d=0
	while [ "$d" -lt 60 ] && [ ! -s "$leaseFile" ]; do
		sleep 1
		d=$((d + 1))
	done
	if [ ! -s "$leaseFile" ]; then
		say "cycle $i: no lease: $(wlan_counters)"
		return
	fi
	read -r addr router < "$leaseFile"
	say "cycle $i: lease <removed> after $d s, router <removed>:$(wlan_counters)"
	if [ "${CYWFM_READD:-0}" = 1 ]; then
		# What a second DHCP client does: address off and on again.
		ifconfig wlan0 inet "$addr" -alias
		ifconfig wlan0 inet "$addr" netmask 255.255.255.0
		say "cycle $i: address removed and added again"
	fi
	p=$(setfib 1 ping -c 20 -q "$router" 2>&1 | grep -E 'packets|round-trip' | tr '\n' ' ')
	say "cycle $i: ping: $p"
	case "$p" in
	*" 0 packets received"*)
		say "cycle $i: STALL: no answer, flood skipped"
		return ;;
	esac
	if [ "${CYWFM_PINGS:-0}" -gt 0 ] && [ "$i" -le "${CYWFM_FLOOD_CYCLES:-1}" ]; then
		say "cycle $i: flood before: mbufs $(mbufs)"
		say "cycle $i: flood: $(setfib 1 ping -f ${CYWFM_PRELOAD:+-l "$CYWFM_PRELOAD"} -c "$CYWFM_PINGS" -q "$router" 2>&1 | grep -E 'packets|round-trip' | tr '\n' ' ')"
		say "cycle $i: flood after: mbufs $(mbufs) $(wlan_counters)"
	fi
}

wlan_dhcp_stop() {
	kill "$(cat "$dhPid" 2>/dev/null)" 2>/dev/null
	if [ -s "$leaseFile" ]; then
		read -r addr router < "$leaseFile"
		ifconfig wlan0 inet "$addr" -alias 2>/dev/null
	fi
}

wlan_wpa() {
	if ! ifconfig wlan0 >/dev/null 2>&1 &&
	    ! ifconfig wlan0 create wlandev cywfm0 >/dev/null 2>&1; then
		say "cycle $i: wlan0 not created"
		return
	fi
	if [ -n "${CYWFM_WLANDEBUG:-}" ]; then
		wlandebug -i wlan0 "$CYWFM_WLANDEBUG" >/dev/null
	fi
	if [ -n "${CYWFM_COUNTRY_SET:-}" ]; then
		wlan_country
	fi
	ifconfig wlan0 up
	if [ "${CYWFM_WPA_DELAY:-0}" -gt 0 ]; then
		say "cycle $i: ${CYWFM_WPA_DELAY} s before wpa_supplicant"
		sleep "$CYWFM_WPA_DELAY"
	fi
	if [ "${CYWFM_WPA_DEBUG:-0}" = 1 ]; then
		# -dd without -K: no key material in the log.
		wpa_supplicant -dd -t -i wlan0 -c "$CYWFM_WPA" \
		    > "$wpaLog" 2>&1 < /dev/null &
		echo $! > "$wpaPid"
	else
		wpa_supplicant -B -i wlan0 -c "$CYWFM_WPA" \
		    -P "$wpaPid" >/dev/null 2>&1
	fi
	t=0
	while [ "$t" -lt "${CYWFM_WPA_WAIT:-40}" ]; do
		check_writer "cycle $i wpa, ${t} s"
		t=$((t + 2))
		st=$(wpa_state)
		say "cycle $i: ${t} s: $st$(wlan_counters)"
		case "$st" in
		*wpa_state=COMPLETED*) break ;;
		esac
	done
	if [ "${CYWFM_DHCP:-0}" = 1 ]; then
		case "$st" in
		*wpa_state=COMPLETED*) wlan_dhcp ;;
		esac
	fi
	h=0
	while [ "$h" -lt "${CYWFM_WPA_HOLD:-10}" ]; do
		check_writer "cycle $i associated, ${h} s"
		if [ "${CYWFM_LINK:-0}" = 1 ]; then
			say "cycle $i: link ${h} s: $(wlan_link)"
		fi
		h=$((h + 2))
	done
	say "cycle $i: after hold: $(wpa_state)$(wlan_counters)"
	case "$st" in
	*wpa_state=COMPLETED*) wlan_reconnect ;;
	esac
	if [ "${CYWFM_DHCP:-0}" = 1 ]; then
		wlan_dhcp_stop
	fi
	kill "$(cat "$wpaPid" 2>/dev/null)" 2>/dev/null
	sleep 1
}

# CYWFM_RECONNECT later joins of the same load.
wlan_reconnect() {
	r=1
	while [ "$r" -le "${CYWFM_RECONNECT:-0}" ]; do
		wpa_cli -i wlan0 disconnect >/dev/null 2>&1
		check_writer "cycle $i reconnect $r"
		wpa_cli -i wlan0 reconnect >/dev/null 2>&1
		t=0
		while [ "$t" -lt "${CYWFM_WPA_WAIT:-40}" ]; do
			sleep 1
			t=$((t + 1))
			case "$(wpa_state)" in
			*wpa_state=COMPLETED*) break ;;
			esac
		done
		say "cycle $i: reconnect $r: $(wpa_state) after $t s"
		r=$((r + 1))
	done
}

# Fail when the writer did not move within two seconds, plus up to
# CYWFM_STALL_GRACE more (a pause that ends within the grace is logged).
check_writer() {
	before=$(count)
	sleep 2
	after=$(count)
	grace=0
	while [ "$after" = "$before" ] && [ "$grace" -lt "${CYWFM_STALL_GRACE:-0}" ]; do
		sleep 1
		grace=$((grace + 1))
		after=$(count)
	done
	if [ "$after" = "$before" ]; then
		say "WRITER STALLED at $after ($1)"
		exit 2
	fi
	[ "$grace" -eq 0 ] || say "writer paused $((grace + 2)) s at $before ($1)"
}

# One hw.cywfm value, "-" when this module does not have it.
sv() {
	sysctl -n "hw.cywfm.$1" 2>/dev/null || echo -
}

setenv() {
	kenv "hw.cywfm.$1=$2" >/dev/null
}

cleanup() {
	kill $wpid 2>/dev/null
	kenvRestore
	rm -rf "$work"
}

: > "$log"
kenvSaveAll $kenvVars
: > "$wfile"
echo 0 > "$cnt"
writer &
wpid=$!
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
check_writer "before the first load"
mb0=$(mbufs)
say "writer running, guard=${CYWFM_GUARD:-1} irq_fix=${CYWFM_IRQ_FIX:-1} pins=${CYWFM_PINS:-1} stop_after=${CYWFM_STOP_AFTER:-}"

i=1
while [ "$i" -le "$cycles" ]; do
	setenv card_guard "${CYWFM_GUARD:-1}"
	setenv irq_fix "${CYWFM_IRQ_FIX:-1}"
	setenv manage_pins "${CYWFM_PINS:-1}"
	setenv debug "${CYWFM_DEBUG:-0}"
	setenv ev_dump "${CYWFM_EV_DUMP:-0}"
	setenv pm "${CYWFM_PM:-0}"
	setenv roam_off "${CYWFM_ROAM_OFF:-1}"
	setenv assoc_info "${CYWFM_ASSOC_INFO:-1}"
	setenv link_ms "${CYWFM_LINK_MS:-1000}"
	setenv join_down "${CYWFM_JOIN_DOWN:-1}"
	setenv leave_disassoc "${CYWFM_LEAVE_DISASSOC:-1}"
	setenv leave_wait_ms "${CYWFM_LEAVE_WAIT_MS:-0}"
	for v in JOIN_COUNTERS JOIN_WAIT_MS INIT_SET CARD_INTR F2_BLOCK BUS_HS; do
		eval "val=\${CYWFM_$v:-}"
		name=$(echo "$v" | tr 'A-Z' 'a-z')
		if [ -n "$val" ]; then
			setenv "$name" "$val"
		else
			kenv -u "hw.cywfm.$name" 2>/dev/null
		fi
	done
	if [ -n "${CYWFM_COUNTRY:-}" ]; then
		setenv country "$CYWFM_COUNTRY"
	else
		kenv -u hw.cywfm.country 2>/dev/null
	fi
	if [ -n "${CYWFM_STOP_AFTER:-}" ]; then
		setenv stop_after "$CYWFM_STOP_AFTER"
	else
		kenv -u hw.cywfm.stop_after 2>/dev/null
	fi
	say "cycle $i: kldload, writer $(count)"
	dmesg_mark "$dmMark0"
	syslogMark=$(joinSyslogMark)
	if ! kldload "$module"; then
		say "cycle $i: kldload failed"
		exit 1
	fi
	say "cycle $i: stage $(sysctl -n hw.cywfm.stage) irq_fix_active $(sysctl -n hw.cywfm.irq_fix_active) irq_hidden $(sysctl -n hw.cywfm.irq_hidden) writer $(count)"
	if [ "${CYWFM_SCAN:-0}" -gt 0 ]; then
		wlan_scan
	fi
	if [ -n "${CYWFM_WPA:-}" ]; then
		wlan_wpa
	fi
	t=0
	while [ "$t" -lt "${CYWFM_DWELL:-2}" ]; do
		check_writer "cycle $i loaded, ${t} s"
		t=$((t + 2))
	done
	if [ "$(sysctl -n hw.cywfm.polling 2>/dev/null)" = 1 ]; then
		say "cycle $i: polls $(sysctl -n hw.cywfm.polls) poll_us $(sysctl -n hw.cywfm.poll_us) rx control/event/data/glom/other $(sysctl -n hw.cywfm.rx_control)/$(sysctl -n hw.cywfm.rx_event)/$(sysctl -n hw.cywfm.rx_data)/$(sysctl -n hw.cywfm.rx_glom)/$(sysctl -n hw.cywfm.rx_other) rx_errors $(sysctl -n hw.cywfm.rx_errors) tx $(sysctl -n hw.cywfm.tx_frames) ctl_rtt_us $(sysctl -n hw.cywfm.ctl_rtt_us) mailbox $(sysctl -n hw.cywfm.mailbox)"
		say "cycle $i: fw '$(sysctl -n hw.cywfm.fw_version)' mac $(sysctl -n hw.cywfm.mac | maskMac) clm '$(sysctl -n hw.cywfm.clm_version)' clm_chunks $(sysctl -n hw.cywfm.clm_chunks) clm_ms $(sysctl -n hw.cywfm.clm_ms) ctl calls/timeouts/fw_errors/dropped $(sysctl -n hw.cywfm.ctl_calls)/$(sysctl -n hw.cywfm.ctl_timeouts)/$(sysctl -n hw.cywfm.ctl_fw_errors)/$(sysctl -n hw.cywfm.ctl_dropped)"
		say "cycle $i: events frames/bad/dropped/handled $(sysctl -n hw.cywfm.ev_frames)/$(sysctl -n hw.cywfm.ev_bad)/$(sysctl -n hw.cywfm.ev_dropped)/$(sysctl -n hw.cywfm.ev_handled) scans $(sysctl -n hw.cywfm.scans) scan_results $(sysctl -n hw.cywfm.scan_results) scan cache $(scanmem)"
		say "cycle $i: data tx $(sysctl -n hw.cywfm.tx_packets) pkts $(sysctl -n hw.cywfm.tx_bytes) bytes, queued $(sysctl -n hw.cywfm.tx_queued) peak $(sysctl -n hw.cywfm.tx_queue_peak), queue_full $(sysctl -n hw.cywfm.tx_drop.queue_full) bus $(sysctl -n hw.cywfm.tx_drop.bus), rx $(sysctl -n hw.cywfm.rx_packets), flow stops $(sysctl -n hw.cywfm.flow_stops) mask $(sysctl -n hw.cywfm.fc_mask)"
		# Counters and names newer modules have; "-" when absent.
		say "cycle $i: version $(sv version) board '$(sv board)' chip $(sv chip_name) bus $(sv bus) mmc_unit $(sv mmc_unit) poll_tx_ms $(sv poll_tx_ms) tx_waits $(sv tx_waits) rx_bad_seq $(sv rx_bad_seq) rx_seq early/lost/back $(sv rx_seq_early)/$(sv rx_seq_lost)/$(sv rx_seq_back)"
		if [ -n "${CYWFM_FW_GET:-}" ]; then
			sysctl "hw.cywfm.fw_get=$CYWFM_FW_GET" >/dev/null 2>&1
			say "cycle $i: fw_get $(sysctl -n hw.cywfm.fw_get)"
		fi
		dmesg_since "$dmMark0" |
		    grep -E 'flow control|EAPOL|join sent|join: |join failed|key .* at [0-9]+ ms|link lost|event roam|multicast|radio (up|down)|assoc_info|country|leave: |fw_get .* \+[0-9a-f]+: |join counters|init_set' |
		    maskMac | tail -80 |
		    while read -r line; do say "cycle $i: $line"; done
	fi
	dmesg_mark "$dmMark0"
	if [ "${CYWFM_DESTROY:-0}" = 1 ]; then
		ifconfig wlan0 destroy 2>/dev/null && say "cycle $i: wlan0 destroyed"
	fi
	# By file name: a module loaded from another file name keeps it.
	if ! kldunload "$(basename "$module")"; then
		say "cycle $i: kldunload failed"
		exit 1
	fi
	say "cycle $i: unloaded, $(dmesg | grep 'irq fix removed' | tail -1), writer $(count)"
	say "cycle $i: $(dmesg | grep 'net80211 device detached' | tail -1), wlan0 $(ifconfig wlan0 >/dev/null 2>&1 && echo left || echo gone)"
	dmesg_since "$dmMark0" | grep -E 'leave: |radio (up|down)' |
	    while read -r line; do say "cycle $i: unload: $line"; done
	say "cycle $i: $(joinSummary "$syslogMark")"
	check_writer "cycle $i unloaded"
	if [ "${CYWFM_GAP:-0}" -gt 0 ] && [ "$i" -lt "$cycles" ]; then
		say "cycle $i: gap ${CYWFM_GAP} s before the next load"
		sleep "$CYWFM_GAP"
	fi
	i=$((i + 1))
done
say "done: $cycles cycles, writer $(count) lines, file $(wc -l < "$wfile") lines"
say "mbufs in use before: $mb0"
say "mbufs in use after:  $(mbufs)"
