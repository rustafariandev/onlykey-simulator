#!/usr/bin/env python3
"""Talk to onlykey-sim's socket backend (tests and scripting, no root needed).

    onlykey-sim -b socket &           # listens on $XDG_RUNTIME_DIR/onlykey-sim.sock
    okclient.py connect               # OKCONNECT: prints UNINITIALIZED / UNLOCKED ...
    okclient.py send 0xE5 [hexdata]   # any OnlyKey raw HID command, prints replies

Set ONLYKEY_SIM_SOCKET if the simulator was started with --socket PATH.

As a library:

    from okclient import SimClient
    c = SimClient()
    c.ok_command(0xE4, time_bytes)
    print(c.read_text())
"""
import os
import socket
import struct
import sys
import time

IF_KEYBOARD, IF_FIDO, IF_ONLYKEY = 0, 1, 2

OKPIN, OKPINSD, OKPINSEC, OKCONNECT, OKGETLABELS = 0xE1, 0xE2, 0xE3, 0xE4, 0xE5
OKSETSLOT, OKWIPESLOT, OKGETPUBKEY, OKSIGN, OKWIPEPRIV, OKSETPRIV = 0xE6, 0xE7, 0xEC, 0xED, 0xEE, 0xEF
OKDECRYPT, OKRESTORE, OKGETRESPONSE, OKPING = 0xF0, 0xF1, 0xF2, 0xF3


def default_socket():
    if os.environ.get("ONLYKEY_SIM_SOCKET"):
        return os.environ["ONLYKEY_SIM_SOCKET"]
    return os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "onlykey-sim.sock")


class SimClient:
    def __init__(self, path=None, timeout=5.0):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        deadline = time.time() + timeout
        while True:
            try:
                self.s.connect(path or default_socket())
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if time.time() > deadline:
                    raise
                time.sleep(0.1)
        self.pending = []  # messages read while waiting for something else

    # -- raw transport
    def out_report(self, iface, report):
        report = bytes(report).ljust(64, b"\0")
        self.s.send(b"O" + bytes([iface]) + report)

    def set_feature(self, iface, data):
        self.s.send(b"S" + bytes([iface]) + bytes(data).ljust(8, b"\0"))

    def get_feature(self, iface, timeout=2.0):
        self.s.send(b"G" + bytes([iface]))
        return self._wait(lambda k, i: k == "F" and i == iface, timeout)

    def read_report(self, iface, timeout=2.0):
        """Next IN report on iface, or None."""
        return self._wait(lambda k, i: k == "I" and i == iface, timeout)

    def _wait(self, match, timeout):
        for n, (k, i, d) in enumerate(self.pending):
            if match(k, i):
                del self.pending[n]
                return d
        deadline = time.time() + timeout
        while True:
            left = deadline - time.time()
            if left <= 0:
                return None
            self.s.settimeout(left)
            try:
                m = self.s.recv(1024)
            except socket.timeout:
                return None
            if not m:
                raise ConnectionError("simulator closed the connection")
            k, i, d = chr(m[0]), m[1], m[2:]
            if match(k, i):
                return d
            self.pending.append((k, i, d))

    # -- OnlyKey protocol (interface 2)
    def ok_command(self, cmd, payload=b""):
        self.out_report(IF_ONLYKEY, b"\xff\xff\xff\xff" + bytes([cmd]) + bytes(payload))

    def read_text(self, timeout=2.0):
        """Next reply on the OnlyKey interface as text (hidprint), or None."""
        r = self.read_report(IF_ONLYKEY, timeout)
        if r is None:
            return None
        return r.split(b"\0", 1)[0].decode("latin-1")

    def connect(self):
        self.ok_command(OKCONNECT, struct.pack(">I", int(time.time())))
        return self.read_text()


def main(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help"):
        print(__doc__)
        return 0
    c = SimClient()
    if argv[1] == "connect":
        print(c.connect())
    elif argv[1] == "send":
        cmd = int(argv[2], 0)
        data = bytes.fromhex(argv[3]) if len(argv) > 3 else b""
        c.ok_command(cmd, data)
        while True:
            r = c.read_report(IF_ONLYKEY, 2.0)
            if r is None:
                break
            text = r.split(b"\0", 1)[0]
            print(text.decode("latin-1") if text and all(32 <= b < 127 for b in text) else r.hex())
    else:
        print("unknown command", argv[1], file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
