#!/usr/bin/env python3
"""A board that never had anything on it: does it start by itself, say what to do, and work after choosing an ECU? And safe mode.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_empty.py --erase --shots <folder>

ERASES the settings, profiles, pictures, logs and Wi-Fi passwords of the dashboard. Make a backup of the whole flash first, and put
it back afterwards. Needs firmware with tools/bench_hooks, and the simulator (`ecu me442`, 250 kbit/s) on the bus.

    first start   it formats the storage once, starts its own Wi-Fi with a password of its own, and shows both on the screen
    second start  nothing is made again, the password stays
    an ECU        after choosing one the values are there, also after a restart
    safe mode     three crashes in a row: the standard screen, with values; three more: no values; a restart: everything as before

--shots keeps what is on the screen as pictures: look at them. There is a Wi-Fi password in the first ones, which is erased with the rest.
"""

import argparse
import json
import os
import re
import struct
import subprocess
import sys
import time
import zlib

import bench
from bench import DASH_VID, SIM_VID, find_port, report
from bench_drive import Listener

SIDE = 466
REGIONS = (("0x9000", "0x5000"), ("0x610000", "0x9E0000"), ("0xFF0000", "0x10000"))  # NVS, LittleFS, the last crash


def png(path, rows):
    data = b"".join(b"\0" + r for r in rows)
    chunk = lambda kind, c: struct.pack(">I", len(c)) + kind + c + struct.pack(">I", zlib.crc32(kind + c))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIDE, SIDE, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(data)) + chunk(b"IEND", b""))


def rgb(line):
    raw, out = bytes.fromhex(line), bytearray()
    for i in range(0, len(raw), 2):
        v = raw[i] << 8 | raw[i + 1]
        out += bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
    return bytes(out)


class Board:
    def __init__(self, args):
        self.port, self.shots, self.dash = args.dash or find_port(DASH_VID), args.shots, None
        self.sim = bench.Console(args.sim or find_port(SIM_VID), "simulator")

    def listen(self):
        self.dash = Listener(self.port)
        self.dash.start()
        time.sleep(0.5)

    def erase(self):
        for at, size in REGIONS:
            subprocess.run([sys.executable, "-m", "esptool", "--port", self.port, "--chip", "esp32s3", "--baud", "921600", "--after", "no-reset",
                            "erase-region", at, size], check=True, capture_output=True)

    def say(self, line, seconds=1.5):
        t = time.time()
        self.dash.write(line)
        time.sleep(seconds)
        return "\n".join(m.string for _, m in self.dash.since(t, r".*"))

    def get(self, path, body=None):
        t = time.time()
        if body is not None:
            self.dash.write("bclear")
            self.dash.write("b+ " + json.dumps(body, separators=(",", ":")).encode().hex())
            time.sleep(0.1)
        self.dash.write("%s %s" % ("bget" if body is None else "bpost", path))
        if self.dash.wait(t, r"\[end \d+", 20) is None:
            return 0, ""
        lines = [m.string for _, m in self.dash.since(t, r".*")]
        end = next(i for i, x in enumerate(lines) if re.search(r"\[end \d+", x))
        text = "\n".join(lines[:end + 1])
        return int(re.search(r"\[end (\d+)", text).group(1)), text

    def started(self, t, what, limit=40):
        """Waits until the dashboard runs after a start at `t`; no other start, and nothing that looks like a crash."""
        ok = self.dash.wait(t, r"=== CAN dashboard ===", limit) is not None and self.dash.wait(t, r"\[wifi\] access point '", limit) is not None
        time.sleep(6)
        starts = len(self.dash.since(t, r"=== CAN dashboard ==="))
        bad = [m.string for _, m in self.dash.since(t, r"Guru|abort\(\)|panic|assert|WDT|Stack canary|CORRUPT")]
        report(ok and starts == 1 and not bad, "empty: %s: it starts, once%s" % (what, "" if ok and starts == 1 and not bad else " (%s starts, %s)" % (starts, bad[:3])))
        return "\n".join(m.string for _, m in self.dash.since(t, r".*"))

    def reboot(self, what, line="reboot"):
        t = time.time()
        self.dash.write(line)
        time.sleep(1)
        return self.started(t + 0.5, what)

    def password(self):
        m = re.search(r"password '?([^\s',]+)", self.say("wifi"))
        return m and m.group(1)

    def values(self):
        """How many values have a number now."""
        return len(re.findall(r"^[ \t]*\d+[ \t]+\w+[ \t]+-?\d+(?:\.\d+)?\b.*$", self.say("values"), re.M))

    def shot(self, name):
        if not self.shots:
            return
        self.dash.write("bshadow")
        time.sleep(4)
        t = time.time()
        self.dash.write("bshot")
        self.dash.wait(t, r"\[shot\]", 60)
        rows = [m.string for _, m in self.dash.since(t, r"^[0-9a-f]{%d}$" % (SIDE * 4))]
        if len(rows) == SIDE:
            png(os.path.join(self.shots, name + ".png"), [rgb(r) for r in rows])
        print("      %s: %d rows" % (name, len(rows)))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--erase", action="store_true", help="yes, everything on the dashboard may go")
    p.add_argument("--shots")
    p.add_argument("--pins", help="'<tx> <rx>' of the CAN transceiver, when the bench is not wired as a new board expects")
    p.add_argument("--dash")
    p.add_argument("--sim")
    args = p.parse_args()
    if not args.erase:
        sys.exit("This erases the dashboard's settings, profiles, pictures and logs: only with --erase, and with a backup.")
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    if args.shots:
        os.makedirs(args.shots, exist_ok=True)
    b = Board(args)
    for line in ("ecu me442", "bitrate 250", "scenario drive", "ack on", "crowd off", "start"):
        b.sim.cmd(line)

    b.erase()
    b.listen()
    t = time.time()
    b.dash.reset()
    text = b.started(t, "the first start", 90)
    report("formatted" in text, "empty: the storage is made: %s" % (re.findall(r".*(?:mounted|formatted|CANNOT).*", text) or ["nothing said"])[0].strip())
    first = b.password()
    text = b.say("storage") + b.say("profile list")
    report("work" in text.lower() and "me442" in text, "empty: the storage works and the built-in ECUs are there")
    report(bool(first) and len(first) >= 8, "empty: its own Wi-Fi has a password of %d characters" % len(first or ""))
    b.shot("1-new")
    for path in ("/api/info", "/api/profiles", "/api/screen", "/api/device", "/api/background", "/api/logs", "/api/wifi"):
        code, _ = b.get(path)
        report(code == 200, "empty: %s answers %d" % (path, code))
    text = b.reboot("the second start")
    report("formatted" not in text and b.password() == first, "empty: the password is still the same")

    if args.pins:
        b.say("pins " + args.pins)
    code, _ = b.get("/api/profiles/active", {"id": "me442"})
    time.sleep(10)
    report(code == 200 and "running" in b.say("stats"), "empty: an ECU can be chosen")
    n = b.values()
    report(n >= 10, "empty: %d values after choosing the ECU" % n)
    b.shot("2-ecu")
    b.reboot("after choosing the ECU")
    time.sleep(3)
    report(b.values() >= 10, "empty: the values are there after a restart")

    for i in range(1, 7):
        b.reboot("crash %d" % i, "test crash")
        stats = b.say("stats")
        report(("SAFE MODE" in stats) == (i >= 3), "empty: after crash %d %s" % (i, "safe mode" if "SAFE MODE" in stats else "no safe mode"))
        if i in (3, 6):
            time.sleep(4)
            n = b.values()
            report((n >= 10) == (i == 3), "empty: safe mode after crash %d: %d values" % (i, n))
            code, text = b.get("/api/screen")
            report(code == 200 and "Safe mode" in text, "empty: the web page is told why")
            b.shot("3-safe" if i == 3 else "4-safe-no-values")
    b.reboot("a restart by hand")
    time.sleep(3)
    report("SAFE MODE" not in b.say("stats") and b.values() >= 10 and b.password() == first, "empty: everything as before the crashes")
    b.shot("5-after")
    b.dash.stop = True
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
