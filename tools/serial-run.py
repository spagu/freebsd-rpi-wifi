#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Run commands on a board that is reached over its serial console only.

    tools/serial-run.py [-p port] [-t seconds] run 'command'
    tools/serial-run.py [-p port] put local-file remote-path

run   logs in if a login prompt is showing (user root, password from the
      environment variable SERIAL_PASSWORD), switches the shell to
      /bin/sh, runs the command and prints what the console showed until
      the command ended: its output and the kernel messages of that
      time.  The exit status is the command's.
put   sends a file as base64 text in paced pieces and compares the
      SHA-256 on both sides.  The console has no flow control, so the
      pieces are small and each one is acknowledged.

Needs pyserial.  The port defaults to /dev/ttyUSB0 at 115200 8N1.
"""

import argparse
import base64
import hashlib
import os
import sys
import time

import serial

BAUD = 115200
PIECE_LINES = 12        # base64 lines per acknowledged piece
LINE_BYTES = 57         # bytes per base64 line (76 characters)


class Console:
    """The serial console of the board, with a marker-based command run."""

    def __init__(self, port):
        self.ser = serial.Serial(port, BAUD, timeout=0.2)
        self.seq = int(time.time()) % 100000

    def readFor(self, seconds):
        """Everything the console sends during the next seconds."""
        end = time.time() + seconds
        got = b""
        while time.time() < end:
            got += self.ser.read(4096)
        return got.decode("utf-8", "replace")

    def readUntil(self, marker, timeout):
        """Read until marker shows; returns (text, found)."""
        end = time.time() + timeout
        got = ""
        while time.time() < end:
            got += self.ser.read(4096).decode("utf-8", "replace")
            if marker in got:
                return got, True
        return got, False

    def send(self, text):
        self.ser.write(text.encode())
        self.ser.flush()

    def logIn(self):
        """Reach a /bin/sh prompt, logging in when the board asks."""
        self.send("\r")
        text = self.readFor(1.0)
        if "login:" in text:
            password = os.environ.get("SERIAL_PASSWORD")
            if password is None:
                sys.exit("login prompt: set SERIAL_PASSWORD")
            self.send("root\r")
            self.readUntil("assword:", 10)
            self.send(password + "\r")
            self.readFor(3.0)
        self.send("exec /bin/sh\r")
        self.readFor(0.5)

    def run(self, command, timeout):
        """Run one command; returns (console text, exit status or None)."""
        self.seq += 1
        # The quotes keep the marker out of the echoed command line.
        end = "__END_%d_" % self.seq
        self.send("%s; echo __END_''%d_$?_\r" % (command, self.seq))
        text, found = self.readUntil(end, timeout)
        if not found:
            return text, None
        tail = text[text.index(end) + len(end):]
        while "_" not in tail:
            tail += self.readFor(0.2)
        body = text[:text.index(end)]
        # Drop the echoed command line.
        body = body.split("\n", 1)[1] if "\n" in body else ""
        return body, int(tail.split("_", 1)[0])

    def put(self, local, remote):
        """Send a file as base64 text; True when the SHA-256 matches."""
        with open(local, "rb") as f:
            data = f.read()
        want = hashlib.sha256(data).hexdigest()
        self.run("stty -echo; rm -f %s.b64" % remote, 10)
        lines = [base64.b64encode(data[i:i + LINE_BYTES]).decode()
                 for i in range(0, len(data), LINE_BYTES)]
        for i in range(0, len(lines), PIECE_LINES):
            piece = "\n".join(lines[i:i + PIECE_LINES])
            _, status = self.run("cat >> %s.b64 << '__EOF__'\n%s\n__EOF__\n"
                                 "true" % (remote, piece), 30)
            if status != 0:
                self.run("stty echo", 10)
                return False
        text, _ = self.run("b64decode -r %s.b64 > %s; rm %s.b64; "
                           "sha256 -q %s; stty echo" %
                           (remote, remote, remote, remote), 120)
        return want in text


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-p", "--port", default="/dev/ttyUSB0")
    ap.add_argument("-t", "--timeout", type=float, default=60)
    ap.add_argument("action", choices=("run", "put"))
    ap.add_argument("args", nargs="+")
    opts = ap.parse_args()

    con = Console(opts.port)
    con.logIn()
    if opts.action == "put":
        if len(opts.args) != 2:
            ap.error("put takes a local file and a remote path")
        ok = con.put(opts.args[0], opts.args[1])
        print("ok" if ok else "FAILED: checksum differs", opts.args[1])
        sys.exit(0 if ok else 1)
    text, status = con.run(" ".join(opts.args), opts.timeout)
    sys.stdout.write(text.replace("\r", ""))
    if status is None:
        sys.exit("no end of command within %g s" % opts.timeout)
    sys.exit(status)


if __name__ == "__main__":
    main()
