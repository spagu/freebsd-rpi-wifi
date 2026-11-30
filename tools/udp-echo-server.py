#!/usr/bin/env python3
"""Far side of tools/udp-echo-probe.c (T38).

Sends one "hello" datagram to the board's probe port, so that a NAT in
front of this machine opens a mapping, then echoes every datagram that
comes back until none came for --idle seconds.  Prints how many it echoed.

Usage: udp-echo-server.py <board address> <probe port> [--idle 5]
"""
import argparse
import socket


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("board")
    ap.add_argument("port", type=int)
    ap.add_argument("--idle", type=float, default=5.0)
    ap.add_argument("--start", type=float, default=30.0,
                    help="seconds to wait for the first datagram")
    a = ap.parse_args()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
    s.bind(("0.0.0.0", 0))
    s.sendto(b"hello", (a.board, a.port))
    echoed = 0
    s.settimeout(a.start)
    try:
        while True:
            data, src = s.recvfrom(65535)
            s.sendto(data, src)
            echoed += 1
            s.settimeout(a.idle)
    except socket.timeout:
        pass
    print(f"echoed {echoed}")


if __name__ == "__main__":
    main()
