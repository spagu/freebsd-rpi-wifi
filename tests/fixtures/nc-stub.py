#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# Stand-in for `nc -l PORT' in tests/test_tcp_throughput.sh: listens on the
# loopback, copies stdin to the connection and the connection to stdout,
# and keeps $STUB_STATE/connected while a client is there (what sockstat
# shows on a board).  Like nc without -N it does not close the connection
# when stdin ends; it ends when the peer closes.
import os
import select
import socket
import sys

state = os.environ["STUB_STATE"]
if len(sys.argv) != 3 or sys.argv[1] != "-l":
    sys.exit("usage: nc -l port")
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", int(sys.argv[2])))
srv.listen(1)
conn, _ = srv.accept()
srv.close()
mark = os.path.join(state, "connected")
open(mark, "w").close()
try:
    stdin = True
    while True:
        fds = [conn] + ([0] if stdin else [])
        ready, _, _ = select.select(fds, [], [])
        if 0 in ready:
            data = os.read(0, 65536)
            if data:
                conn.sendall(data)
            else:
                stdin = False
        if conn in ready:
            data = conn.recv(65536)
            if not data:
                break
            os.write(1, data)
except OSError:
    pass
finally:
    try:
        os.unlink(mark)
    except OSError:
        pass
