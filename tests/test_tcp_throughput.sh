#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Test of tools/tcp-throughput.sh and tools/tcp-throughput-host.py.  No
# board: nc is a python stand-in on the loopback (tests/fixtures/nc-stub.py),
# sockstat and dd are stubs, the host tool connects to 127.0.0.1.  dd reports
# the seconds listed in a file, so the Mbit/s figures are fixed numbers.
#
#   sh tests/test_tcp_throughput.sh

set -u

REPO=$(cd "$(dirname "$0")/.." && pwd)
BOARD=$REPO/tools/tcp-throughput.sh
HOST=$REPO/tools/tcp-throughput-host.py
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0
S=$WORK/state; bin=$WORK/bin; out=$WORK/out.txt; hout=$WORK/host.txt
mkdir "$bin" "$S" "$WORK/tmp"
DD=$(command -v dd)
export STUB_STATE=$S TMPDIR=$WORK/tmp CYWFM_TCP_LOG=$WORK/tcp.log

has() {		# has "what" file "fixed text"
	if grep -qF -- "$3" "$2"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}
hasnot() {
	if grep -qF -- "$3" "$2"; then echo "FAIL $1"; fails=$((fails + 1))
	else echo "ok   $1"; fi
}
is() {		# is "what" got expected
	if [ "$2" = "$3" ]; then echo "ok   $1"; else
		echo "FAIL $1 (got $2, expected $3)"; fails=$((fails + 1)); fi
}
matches() {	# matches "what" file regex
	if grep -qE -- "$3" "$2"; then echo "ok   $1"; else
		echo "FAIL $1"; fails=$((fails + 1)); fi
}

cp "$REPO/tests/fixtures/nc-stub.py" "$bin/nc"; chmod +x "$bin/nc"
cat > "$bin/dd" <<EOF
#!/bin/sh
# Only the 64k dd of the script is measured; the one-byte dd passes through.
case " \$* " in *" bs=64k "*) ;; *) exec $DD "\$@" ;; esac
S=$S
$DD "\$@" 2> \$S/dd.err
n=\$(sed -n 's/^\([0-9]*\) bytes.*/\1/p' \$S/dd.err | tail -1)
c=\$(cat \$S/count 2>/dev/null || echo 0); c=\$((c + 1)); echo \$c > \$S/count
s=\$(sed -n "\${c}p" \$S/secs 2>/dev/null)
[ -n "\$s" ] || s=1.000000
echo "\$n bytes transferred in \$s secs (1 bytes/sec)" >&2
EOF
cat > "$bin/sockstat" <<EOF
#!/bin/sh
S=$S
for a in "\$@"; do
	case \$a in
	-l) [ -f \$S/listening ] && echo "root nc 1 3 tcp4 *:9 *:*" ;;
	-c) [ -f \$S/connected ] && echo "root nc 1 3 tcp4 l:9 r:9" ;;
	esac
done
exit 0
EOF
chmod +x "$bin/dd" "$bin/sockstat"

freePort() {
	python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'
}

# secs "list": what the stub dd reports for run 1, 2, ...
secs() { rm -f "$S/count" "$S/connected" "$S/listening"; printf '%s\n' "$@" > "$S/secs"; }

# board args...: the board script in the background, stdout in $out.
board() { PATH=$bin:$PATH sh "$BOARD" "$@" > "$out" 2>&1 & bpid=$!; }
# host args...: the host tool in the foreground, stdout in $hout.
host() { python3 -I "$HOST" "$@" > "$hout" 2>&1; echo $?; }
# runBoth dir port bytes runs: board and host together; prints both exit codes.
runBoth() {
	board -d "$1" -p "$2" -b "$3" -n "$4"
	hrc=$(host -d "$1" -p "$2" -b "$3" -n "$4" -w 20 127.0.0.1)
	wait $bpid; brc=$?
	echo "$brc $hrc"
}
leftover() {	# processes of the stand-in listener still there
	pgrep -f "$bin/nc -l" | wc -l | tr -d ' '
}

# 1. Argument handling.
secs 1.0
for args in "" "-d up" "-d to -b 100" "-d to -b 0" "-d to -n 0" "-d to -n x" "-d to -p 70000" "-d to -p 0" "-x" "-d to stray"; do
	PATH=$bin:$PATH sh "$BOARD" $args > "$out" 2>&1; rc=$?
	is "board refuses [$args]" "$rc" 64
done
has "usage line" "$out" "usage:"
mkdir "$WORK/nobin"
PATH=$WORK/nobin /bin/sh "$BOARD" -d to > "$out" 2>&1; rc=$?
is "missing tool" "$rc" 2
has "missing tool named" "$out" "not found"
touch "$S/listening"
PATH=$bin:$PATH sh "$BOARD" -d to -p 9100 -b 65536 -n 1 > "$out" 2>&1; rc=$?
is "port in use" "$rc" 1
has "port in use said" "$out" "is in use"
rm -f "$S/listening"
is "host without direction" "$(host 127.0.0.1)" 2
is "host without address" "$(host -d to)" 2
is "host bad bytes" "$(host -d to -b 100 127.0.0.1)" 2
is "host bad port" "$(host -d to -p 0 127.0.0.1)" 2

# 2. Both directions, three runs, fixed seconds: 6553600 bytes in 0.5, 1 and
#    2 s are 104.86, 52.43 and 26.21 Mbit/s.
for d in to from; do
	secs 0.5 1.0 2.0
	port=$(freePort)
	is "$d: exit codes of board and host" "$(runBoth $d "$port" 6553600 3)" "0 0"
	has "$d: run 1" "$out" "run 1/3 $d: 6553600 bytes in 0.500 s = 104.86 Mbit/s"
	has "$d: run 2" "$out" "run 2/3 $d: 6553600 bytes in 1.000 s = 52.43 Mbit/s"
	has "$d: run 3" "$out" "run 3/3 $d: 6553600 bytes in 2.000 s = 26.21 Mbit/s"
	has "$d: summary" "$out" "summary $d: 3 of 3 runs complete, median 52.43 Mbit/s, min 26.21, max 104.86"
	has "$d: result" "$out" "result $d: PASS"
	matches "$d: host run line" "$hout" "^run 1/3 $d: 6553600 bytes in [0-9.]+ s = [0-9.]+ Mbit/s$"
	matches "$d: host summary" "$hout" "^summary $d: 3 of 3 runs complete, median [0-9.]+ Mbit/s, min [0-9.]+, max [0-9.]+$"
	is "$d: no listener left" "$(leftover)" 0
	hasnot "$d: log holds no address" "$out" "127.0.0.1"
	if grep -qE '[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+' "$out"; then
		echo "FAIL $d: dotted address in the output"; fails=$((fails + 1))
	else echo "ok   $d: no dotted address in the output"; fi
	has "$d: log file written" "$WORK/tcp.log" "summary $d:"
done

# 3. Two runs: the median is the mean of the two.  Environment variables
#    stand for the options.
secs 0.5 0.25
port=$(freePort)
CYWFM_TCP_DIR=to CYWFM_TCP_PORT=$port CYWFM_TCP_BYTES=6553600 CYWFM_TCP_RUNS=2 \
    CYWFM_TCP_LOG=$WORK/own.log PATH=$bin:$PATH sh "$BOARD" > "$out" 2>&1 & bpid=$!
is "host with the settings from the environment" "$(CYWFM_TCP_PORT=$port CYWFM_TCP_BYTES=6553600 CYWFM_TCP_RUNS=2 CYWFM_TCP_DIR=to host -w 20 127.0.0.1)" 0
wait $bpid; is "even count: exit code" "$?" 0
has "even count: summary" "$out" "summary to: 2 of 2 runs complete, median 157.29 Mbit/s, min 104.86, max 209.72"
has "log file named by CYWFM_TCP_LOG" "$WORK/own.log" "result to: PASS"

# 4. The least median.
secs 0.5
port=$(freePort)
CYWFM_TCP_MIN=200 PATH=$bin:$PATH sh "$BOARD" -d to -p "$port" -b 6553600 -n 1 > "$out" 2>&1 & bpid=$!
host -d to -p "$port" -b 6553600 -n 1 -w 20 127.0.0.1 >/dev/null
wait $bpid; is "median below CYWFM_TCP_MIN: exit code" "$?" 1
has "median below CYWFM_TCP_MIN: result" "$out" "result to: FAIL, median 104.86 is below 200 Mbit/s"
secs 0.5
port=$(freePort)
CYWFM_TCP_MIN=100 PATH=$bin:$PATH sh "$BOARD" -d to -p "$port" -b 6553600 -n 1 > "$out" 2>&1 & bpid=$!
host -d to -p "$port" -b 6553600 -n 1 -w 20 127.0.0.1 >/dev/null
wait $bpid; is "median above CYWFM_TCP_MIN: exit code" "$?" 0

# 5. A short run towards the board: the client sends half and closes.
secs 0.5
port=$(freePort)
board -d to -p "$port" -b 6553600 -n 1
host -d to -p "$port" -b 3276800 -n 1 -w 20 127.0.0.1 >/dev/null
wait $bpid; is "short run: exit code" "$?" 1
has "short run: line" "$out" "run 1/1 to: short, 3276800 of 6553600 bytes in 0.500 s, not counted"
has "short run: summary" "$out" "summary to: 0 of 1 runs complete, no result"

# 6. No client: the run ends after the wait and the limit, nothing is left.
for d in to from; do
	secs 1.0
	port=$(freePort)
	CYWFM_TCP_WAIT=2 CYWFM_TCP_LIMIT=2 PATH=$bin:$PATH sh "$BOARD" -d $d -p "$port" -b 65536 -n 1 > "$out" 2>&1; rc=$?
	is "$d: no client: exit code" "$rc" 1
	has "$d: no client: line" "$out" "run 1/1 $d: FAILED, no connection or no data"
	is "$d: no client: no listener left" "$(leftover)" 0
done
is "host without a board" "$(host -d to -p "$(freePort)" -w 1 127.0.0.1)" 1
has "host without a board: line" "$hout" "FAILED, no connection in 1 s"

# 7. A signal during a run (INT is ignored by a background job, so only TERM
#    and HUP are sent): the listener and the work directory are gone.
for sig in TERM HUP; do
	secs 1.0
	port=$(freePort)
	rm -rf "$WORK/tmp"; mkdir "$WORK/tmp"
	PATH=$bin:$PATH sh "$BOARD" -d from -p "$port" -b 65536 -n 1 > "$out" 2>&1 &
	bpid=$!
	t=0; while [ ! -s "$out" ] && [ $t -lt 50 ]; do sleep 0.1; t=$((t + 1)); done
	sleep 0.5
	kill -$sig $bpid; wait $bpid; rc=$?
	case $sig in TERM) want=143 ;; HUP) want=129 ;; esac
	is "$sig: exit code" "$rc" "$want"
	is "$sig: no listener left" "$(leftover)" 0
	is "$sig: work directory removed" "$(ls "$WORK/tmp" | wc -l | tr -d ' ')" 0
done

# 8. The host tool's arithmetic on fixed numbers.
cat > "$WORK/arith.py" <<EOF
import importlib.util, sys
spec = importlib.util.spec_from_file_location("host", "$HOST")
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
r = []
r.append(round(m.mbit(12500000, 1.0), 2))
r.append(round(m.mbit(268435456, 21.512), 2))
r.append(m.mbit(1, 0))
r.append(m.summarize([3.0, 1.0, 2.0]))
r.append(m.summarize([4.0, 1.0, 2.0, 3.0]))
print(r)
EOF
is "host arithmetic" "$(python3 -I "$WORK/arith.py")" "[100.0, 99.83, None, (2.0, 1.0, 3.0), (2.5, 1.0, 4.0)]"

# 9. Neither script touches the system configuration or the module.
if grep -nE 'rc\.conf|loader\.conf|/boot/modules|kldload|kldunload|ifconfig|pio_mode|sysctl|kenv' "$BOARD" "$HOST" | grep -v '^[^:]*:[0-9]*:#' | grep -q .; then
	echo "FAIL a script names the configuration, the module or the interface"; fails=$((fails + 1))
else echo "ok   no configuration, module or interface in the code"; fi
sh -n "$BOARD" && echo "ok   sh -n" || { echo "FAIL sh -n"; fails=$((fails + 1)); }

echo
if [ "$fails" -eq 0 ]; then echo "all passed"; else echo "$fails failed"; exit 1; fi
