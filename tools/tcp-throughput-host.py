#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""TCP throughput over wlan0, client side (python3 standard library only).

Counterpart of tools/tcp-throughput.sh on the board: it connects to the
board's listener, sends or reads the bytes, and times them.  Direction is
seen from the board, as in the board script:

  to     towards the board: this machine sends, then waits for the board
         to close the connection
  from   from the board: this machine reads until it has the bytes

  python3 tools/tcp-throughput-host.py -d to   [-p port] [-b bytes] [-n runs] <board>
  python3 tools/tcp-throughput-host.py -d from [-p port] [-b bytes] [-n runs] <board>

Start the board script first; between runs this client retries the
connection until the board listens again.  Settings come from the same
CYWFM_TCP_* variables as on the board (DIR, PORT, BYTES, RUNS, WAIT); an
option wins.  The output is the board script's: one line per run, then

  summary to: 3 of 3 runs complete, median 99.87 Mbit/s, min 98.10, max 101.20

The address is used to connect and is not printed.  Exit status: 0 every
run complete, 1 a run failed, 2 wrong arguments.
"""

import argparse
import os
import socket
import statistics
import sys
import time

BLOCK = 65536


def mbit(nbytes, secs):
    """Mbit/s of nbytes in secs seconds; None when the time is not positive."""
    if secs <= 0:
        return None
    return nbytes * 8 / secs / 1e6


def summarize(rates):
    """Median, least and greatest of a list of rates."""
    return statistics.median(rates), min(rates), max(rates)


def connect(host, port, wait):
    """Connect, retrying until `wait` seconds are over; None when it fails."""
    end = time.monotonic() + wait
    while time.monotonic() < end:
        sock = socket.socket()
        sock.settimeout(1.5)
        try:
            sock.connect((host, port))
        except OSError:
            sock.close()
            time.sleep(0.3)
            continue
        sock.settimeout(30)
        return sock
    return None


def sendTo(sock, nbytes):
    """Send nbytes zeros, then wait for the board to close; (bytes, secs)."""
    buf = b"\0" * BLOCK
    start = time.monotonic()
    left = nbytes
    try:
        while left > 0:
            left -= sock.send(buf[: min(left, BLOCK)])
        sock.shutdown(socket.SHUT_WR)
        while sock.recv(BLOCK):
            pass
    except OSError:
        pass
    return nbytes - left, time.monotonic() - start


def readFrom(sock, nbytes):
    """Read until nbytes or the end of the stream; (bytes, secs)."""
    got = 0
    start = time.monotonic()
    try:
        while got < nbytes:
            chunk = sock.recv(min(262144, nbytes - got))
            if not chunk:
                break
            got += len(chunk)
    except OSError:
        pass
    return got, time.monotonic() - start


def envInt(name, default):
    return int(os.environ.get("CYWFM_TCP_" + name, default))


def parse(argv):
    p = argparse.ArgumentParser(description="TCP throughput, client side")
    p.add_argument("-d", dest="dir", choices=("to", "from"),
                   default=os.environ.get("CYWFM_TCP_DIR") or None)
    p.add_argument("-p", dest="port", type=int, default=envInt("PORT", 9100))
    p.add_argument("-b", dest="bytes", type=int, default=envInt("BYTES", 268435456))
    p.add_argument("-n", dest="runs", type=int, default=envInt("RUNS", 3))
    p.add_argument("-w", dest="wait", type=int, default=envInt("WAIT", 120))
    p.add_argument("host", help="the board's address or name")
    args = p.parse_args(argv)
    if args.dir not in ("to", "from"):
        p.error("-d to|from is required")
    if not 1 <= args.port <= 65535 or args.runs < 1 or args.wait < 1:
        p.error("port, runs or wait out of range")
    if args.bytes < BLOCK or args.bytes % BLOCK:
        p.error("bytes must be a multiple of 65536")
    return args


def main(argv):
    args = parse(argv)
    rates = []
    for i in range(1, args.runs + 1):
        head = "run %d/%d %s:" % (i, args.runs, args.dir)
        sock = connect(args.host, args.port, args.wait)
        if sock is None:
            print("%s FAILED, no connection in %d s" % (head, args.wait), flush=True)
            continue
        if args.dir == "to":
            got, secs = sendTo(sock, args.bytes)
        else:
            got, secs = readFrom(sock, args.bytes)
        sock.close()
        rate = mbit(got, secs)
        if got != args.bytes or rate is None:
            print("%s short, %d of %d bytes in %.3f s, not counted"
                  % (head, got, args.bytes, secs), flush=True)
        else:
            print("%s %d bytes in %.3f s = %.2f Mbit/s" % (head, got, secs, rate), flush=True)
            rates.append(round(rate, 2))
        time.sleep(1)
    if not rates:
        print("summary %s: 0 of %d runs complete, no result" % (args.dir, args.runs))
        return 1
    med, low, high = summarize(rates)
    print("summary %s: %d of %d runs complete, median %.2f Mbit/s, min %.2f, max %.2f"
          % (args.dir, len(rates), args.runs, med, low, high))
    return 0 if len(rates) == args.runs else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
