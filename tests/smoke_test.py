#!/usr/bin/env python3
"""End-to-end smoke test of the simulated OnlyKey over the socket backend.

    make -C onlykey-simulator && python3 onlykey-simulator/tests/smoke_test.py

Starts a fresh device and checks: first-use PIN setup with button presses,
replug, unlock, slot password typed as keyboard reports, CTAPHID/CTAP2
getInfo, YubiKey-style HMAC-SHA1 challenge-response, and a CPU reset (lock
and restart). No root needed.
"""
import os
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
from okclient import *  # noqa: E402

SIM = os.path.join(HERE, "..", "build", "onlykey-sim")
PIN = "1234561"


class Device:
    def __init__(self, state, sock):
        self.state, self.sock = state, sock
        self.proc = None

    def start(self):
        self.log = open(os.path.join(self.state, "sim.log"), "a")
        self.proc = subprocess.Popen(
            [SIM, "-b", "socket", "--socket", self.sock, "-s", self.state],
            stdin=subprocess.PIPE, stdout=self.log, stderr=self.log, text=True)
        time.sleep(5.5)  # boot: touch calibration rainbow
        return SimClient(self.sock)

    def press(self, seq):
        self.proc.stdin.write(seq + "\n")
        self.proc.stdin.flush()

    def wait_log(self, text, timeout):
        deadline = time.time() + timeout
        while True:
            self.log.flush()
            if text in open(self.log.name).read():
                return True
            if time.time() >= deadline:
                return False
            time.sleep(0.2)

    def stop(self):
        if self.proc:
            self.press("quit")
            self.proc.wait(5)
            self.proc = None


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        raise SystemExit(1)


def set_primary_pin(dev, c):
    c.ok_command(OKPIN)
    check(c.read_text() == "OnlyKey is ready, enter your PIN", "PIN setup started")
    dev.press(PIN)
    time.sleep(1.5)
    c.ok_command(OKPIN)
    check(c.read_text() == "Successful PIN entry", "PIN entered on buttons")
    c.ok_command(OKPIN)
    c.read_text()
    dev.press(PIN)
    time.sleep(1.5)
    c.ok_command(OKPIN)
    check(c.read_text(8) == "Successfully set PIN", "PIN confirmed")


def typed_text(c, timeout=15):
    plain = {**{0x04 + i: chr(97 + i) for i in range(26)}, **{0x1E + i: "1234567890"[i] for i in range(10)}}
    shifted = {**{0x04 + i: chr(65 + i) for i in range(26)}, **{0x1E + i: "!@#$%^&*()"[i] for i in range(10)}}
    out, last, deadline = "", None, time.time() + timeout
    while time.time() < deadline:
        r = c.read_report(IF_KEYBOARD, 2)
        if r is None:
            break
        if r[2] and r != last:
            out += (shifted if r[0] & 0x22 else plain).get(r[2], "?")
        last = r
    return out


def ctap_getinfo(c):
    nonce = os.urandom(8)
    c.out_report(IF_FIDO, b"\xff\xff\xff\xff\x86\x00\x08" + nonce)
    r = c.read_report(IF_FIDO, 3)
    if not r or r[7:15] != nonce:
        return None
    cid = r[15:19]
    c.out_report(IF_FIDO, cid + b"\x90\x00\x01\x04")
    r = c.read_report(IF_FIDO, 3)
    n = struct.unpack(">H", r[5:7])[0]
    data, seq = r[7:], 0
    while len(data) < n:
        data += c.read_report(IF_FIDO, 3)[5:]
        seq += 1
    return data[:n]


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc


def hmac_challenge(dev, c, chal):
    """ykchalresp -2: HMAC-SHA1 on YubiKey slot 2, as ykpers sends it."""
    payload = chal.ljust(64, b"\0")
    crc = crc16(payload)
    frame = payload + bytes([0x38, crc & 0xFF, crc >> 8]) + b"\0\0\0"
    for seq in range(10):
        part = frame[seq * 7:seq * 7 + 7]
        if seq not in (0, 9) and not any(part):
            continue
        # Like ykpers: wait for the write flag to clear before each frame.
        while c.get_feature(IF_KEYBOARD)[7] & 0x80:
            time.sleep(0.01)
        c.set_feature(IF_KEYBOARD, part + bytes([0x80 | seq]))
    # Polling starts the operation; touch once the device waits for it
    # (status 0xA1-0xAF; it may first finish an LED fade).
    resp, pressed, deadline = b"", False, time.time() + 15
    while time.time() < deadline and len(resp) < 28:
        r = c.get_feature(IF_KEYBOARD)
        if not pressed and 0xA1 <= r[7] <= 0xAF:
            dev.press("1")
            pressed = True
        if r[7] & 0x40:  # response frames 0xC0.. (waiting states 0xA1-0xAF lack this bit)
            resp += r[:7]
        else:
            time.sleep(0.05)
    c.get_feature(IF_KEYBOARD)
    return resp[:20] if crc16(resp[:22]) == 0xF0B8 else None


def main():
    if not os.path.exists(SIM):
        sys.exit("build the simulator first: make -C onlykey-simulator")
    with tempfile.TemporaryDirectory(prefix="oksim-") as state:
        dev = Device(state, os.path.join(state, "s.sock"))
        try:
            c = dev.start()
            check(c.connect().startswith("UNINITIALIZED"), "new device reports UNINITIALIZED")
            set_primary_pin(dev, c)
            dev.stop()

            c = dev.start()  # replug
            check(c.read_text(3) == "INITIALIZED", "replugged device is locked")
            dev.press(PIN)
            time.sleep(3)
            check(c.read_text(2).startswith("UNLOCKED"), "PIN unlocks the device")
            time.sleep(4)  # let the unlock fade finish

            c.ok_command(OKSETSLOT, bytes([1, 5]) + b"Hunter2!")
            check(c.read_text(3) == "Successfully set Password", "slot 1 password set")
            dev.press("1")
            check(typed_text(c) == "Hunter2!", "button 1 types the password")

            info = ctap_getinfo(c)
            check(info is not None and info[0] == 0 and b"FIDO_2_0" in info, "CTAP2 getInfo")

            time.sleep(1)
            chal = os.urandom(32)
            r1 = hmac_challenge(dev, c, chal)
            time.sleep(2)
            r2 = hmac_challenge(dev, c, chal)
            check(r1 is not None and r1 == r2, "HMAC-SHA1 challenge-response is valid and repeatable")

            # Hold 3: lock (also sends the host's lock-screen keys), CPU reset.
            # Holds are ignored while the LED fades, so retry once.
            for _ in range(2):
                time.sleep(4)
                dev.press("3!")
                if dev.wait_log("device reset", 10):
                    break
            check(dev.wait_log("device reset", 0), "button 3 hold resets the device")
            time.sleep(6)
            check(dev.proc.poll() is None, "simulator survived the CPU reset")
            c = SimClient(dev.sock)
            check(c.read_text(3) == "INITIALIZED", "device is locked again after the reset")
        except BaseException:
            print("--- simulator log (last 40 lines) ---")
            print("".join(open(os.path.join(state, "sim.log")).readlines()[-40:]))
            raise
        finally:
            if dev.proc:
                dev.proc.kill()
    print("all checks passed")


if __name__ == "__main__":
    main()
