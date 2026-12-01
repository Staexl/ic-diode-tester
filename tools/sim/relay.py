#!/usr/bin/env python3
"""Expose the simulator as a serial port so host/tester.py can talk to it like a real Uno.
Unix only (pty). Env vars from sim_main.cpp apply (DUT, R1_ACT, ...).

    python3 tools/sim/relay.py &                       # prints the port, e.g. /dev/pts/3
    python3 host/tester.py --port /dev/pts/3 sweep 0.05 20 40 --plot
"""
import os
import pty
import subprocess
import threading
import tty

from test_sim import BIN, build

build()
master, slave = pty.openpty()
tty.setraw(master)
tty.setraw(slave)
print(os.ttyname(slave), flush=True)
p = subprocess.Popen([str(BIN)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)


def to_sim():
    while True:
        data = os.read(master, 1024)
        if not data:
            break
        p.stdin.write(data.replace(b"\r", b""))
        p.stdin.flush()


threading.Thread(target=to_sim, daemon=True).start()
while True:
    data = os.read(p.stdout.fileno(), 1024)
    if not data:
        break
    os.write(master, data)
