#!/usr/bin/env python3
"""Firmware updates on the real dashboard: a good file, wrong and damaged ones, uploads that break off, resets at any moment, back to
the version before, and new firmware that does not start.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_ota.py --good a.bin [--crash b.bin] [--dead c.bin] [--other d.bin ...] [case ...]

Files: --good has to have tools/bench_hooks in it as well, or the page is closed after the first update; --crash is firmware that
crashes at the start and --dead firmware whose web server never starts (apply.py --broken=crash|dead); --other are files that have
to be refused, such as the simulator's firmware and a bootloader.

Cases: refused, broken_off, good (also: the settings are the same after it), previous, trial (a reset while the new firmware is on
trial), resets (--count, at random moments of the upload and right after it), crash, dead.

The page has to be open for this PC (`bopen`, docs in tools/bench_hooks). Afterwards the slots and the choice between them are not as
they were: flash the wanted firmware over USB at the end.
"""

import argparse
import hashlib
import json
import random
import socket
import sys
import threading
import time
import urllib.error

import bench
from bench import report
from bench_power import Bench, Damaged
from bench_store import refused, until

PATH = "/api/update"


class Ota:
    def __init__(self, b, args):
        self.b, self.d, self.args = b, b.dash, args
        self.good = open(args.good, "rb").read()
        self.settings = self.all_settings()

    def answers(self):
        try:
            return self.state()
        except OSError:
            return None

    def state(self):
        return self.d.get("/api/update")

    def all_settings(self):
        d = self.d
        return hashlib.sha256(json.dumps([d.get("/api/screen")["config"], d.get("/api/device"), d.get("/api/profiles")["active"], sorted(p["id"] for p in d.get("/api/profiles")["profiles"]),
                                          d.get("/api/background")["files"]], sort_keys=True).encode()).hexdigest()

    def back(self, timeout=60):
        """After a restart: when the page answers, and what it says of the update."""
        took, _ = self.b.back(timeout)
        return took, self.state()

    def kept(self):
        """Until the firmware that runs has proven itself."""
        return until(lambda: None if self.state()["pendingVerify"] else self.state(), 40)

    def upload(self, data):
        return json.loads(self.d.raw("POST", PATH, data, 180))

    def cut(self, data, share, linger=0.0):
        """An upload of which only a part comes."""
        s = socket.create_connection((self.d.host, 80), timeout=20)
        s.sendall(("POST %s HTTP/1.1\r\nHost: %s\r\nContent-Type: application/octet-stream\r\nContent-Length: %d\r\n\r\n" % (PATH, self.d.host, len(data))).encode())
        s.sendall(data[:int(len(data) * share)])
        time.sleep(linger)
        s.close()


def patched(data, at, value):
    out = bytearray(data)
    out[at:at + len(value)] = value
    return bytes(out)


def case_refused(o):
    good, before = o.good, o.state()
    marker = good.index(b"#CANDASH-FW#app=canchecked-screen;hw=")
    files = [("empty", b""), ("text", b"hello " * 500), ("half of a good one", good[:len(good) // 2]), ("all but the last byte", good[:-1]),
             ("a byte more", good + b"\0"), ("for another board", patched(good, marker + 37, b"X")), ("of another app", patched(good, marker + 16, b"X")),
             ("without the marker", patched(good, marker, b"?")), ("for another chip", patched(good, 12, b"\x05\x00")), ("too large", good + b"\0" * (4 << 20))]
    rnd = random.Random(1)
    for k in range(4):
        at = rnd.randrange(300, len(good) - 40)
        files.append(("with one changed byte at %d" % at, patched(good, at, bytes([good[at] ^ 0x5A]))))
    files += [("another file (%s)" % name, open(name, "rb").read()) for name in o.args.other]
    for name, data in files:
        try:
            code, text = refused(o.d, "POST", PATH, data, 180)
        except OSError as e:
            code, text = 0, "the connection was closed: %s" % e
        # It reads what is left of the file before it answers anybody else.
        now = until(lambda: o.answers(), 150, 1) or o.state()
        report(400 <= code < 500 and bool(text) and now["running"] == before["running"] and not now["uploading"], "ota: a file %s: %s %s" % (name, code, text))
    report(o.d.get("/api/info")["device"]["uptimeS"] > 5 and o.state()["running"] == before["running"], "ota: the same firmware still runs")


def case_broken_off(o):
    before = o.state()
    for share in (0.0, 0.02, 0.5, 0.97, 0.9999):
        o.cut(o.good, share)
        # What Windows still had to send arrives first: up to half a minute.
        free = until(lambda: (o.answers() or {"uploading": True})["uploading"] is False, 90, 0.5)
        now = o.state()
        report(bool(free) and now["running"] == before["running"], "ota: broken off at %.2f %%: nothing changed, and another update can begin" % (share * 100))


def case_good(o):
    before = o.state()
    t0 = time.time()
    said = o.upload(o.good)
    sent = time.time() - t0
    time.sleep(2.5)
    took, now = o.back()
    report(now["running"] == before["next"], "ota: %d KB sent in %.0f s; %.1f s later the new firmware's page answers (%s)" % (len(o.good) // 1024, sent, took, said["version"]))
    now = o.kept()
    report(now["last"]["result"] == "installed" and now.get("previous", {}).get("version"), "ota: it is kept, and the page can go back to %s" % now.get("previous"))
    report(o.all_settings() == o.settings, "ota: all settings, profiles and pictures are as they were")


def case_previous(o):
    now = o.kept()
    if not now.get("previous"):
        return report(False, "ota: there is no previous firmware: run the case `good` first")
    code, text = refused(o.d, "POST", "/api/update/previous", b'{"version":"9.9.9"}')
    report(code == 409, "ota: back to a version that is not there: %d %s" % (code, text))
    o.d.call("POST", "/api/update/previous", {"version": now["previous"]["version"]})
    time.sleep(2.5)
    o.back()
    after = o.kept()
    report(after["running"] == now["next"] and after["last"]["result"] == "installed" and o.all_settings() == o.settings, "ota: back on the previous firmware (%s), with the same settings" % after["version"])


def case_trial(o):
    o.kept()
    before = o.state()
    o.upload(o.good)
    time.sleep(2.5)
    o.back()
    trying = o.state()["pendingVerify"]
    o.b.reset()
    time.sleep(1)
    o.back()
    now = o.kept()
    report(trying and now["running"] == before["running"] and now["last"]["result"] == "rolledBack", "ota: a reset while it was on trial (%s): back on the firmware before, and the page says so (%s)" % (trying, now["last"]))
    report(o.all_settings() == o.settings, "ota: with the same settings")


def case_resets(o):
    rnd, wrong, new, longest = random.Random(o.args.seed), [], 0, 0.0
    t0 = time.time()
    o.upload(o.good)
    whole = time.time() - t0
    time.sleep(2.5)
    o.back()
    for i in range(o.args.count):
        before = o.kept()
        late = i % 3 == 2  # a third around the end: the check, the switch and the restart
        after = rnd.uniform(whole - 1.5, whole + 5) if late else rnd.uniform(0, whole)

        def work():
            try:
                o.upload(o.good)
            except Exception:
                pass

        o.d.most = whole + 15
        t = threading.Thread(target=work, daemon=True)
        t.start()
        time.sleep(after)
        o.b.reset()
        try:
            took, now = o.back(90)
            t.join(60)
            o.d.most = None
            longest = max(longest, took)
            now = o.kept()
            is_new = now["running"] == before["next"]
            new += is_new
            what = []
            if now["running"] not in (before["running"], before["next"]):
                what.append("runs from %s" % now["running"])
            if o.all_settings() != o.settings:
                what.append("the settings are not as they were")
            info = o.d.get("/api/info")["device"]
            if info["safeMode"] or info["crashesInARow"]:
                what.append("crashed")
        except (Damaged, OSError) as e:
            what = ["%s: %s" % (type(e).__name__, e)]
        if what:
            wrong.append("%d (after %.1f s): %s" % (i, after, ", ".join(what)))
        print("      %d: reset after %.1f of %.1f s: %s%s" % (i + 1, after, whole, "the new one runs" if is_new else "the old one runs", " WRONG " + wrong[-1] if what else ""))
    report(not wrong, "ota: %d resets during an update: it always started, %d times with the new firmware; page back within %.1f s%s" % (o.args.count, new, longest, "; " + "; ".join(wrong) if wrong else ""))


def broken(o, path, name, timeout):
    if not path:
        return print("      %s: left out, no file for it" % name)
    before = o.kept()
    o.upload(open(path, "rb").read())
    time.sleep(3)
    took, now = o.back(timeout)
    now = o.kept()
    report(now["running"] == before["running"] and now["last"]["result"] == "rolledBack", "ota: firmware that %s: back by itself after %.0f s, and the page says: %s" % (name, took + 3, now["last"]))
    report(not now.get("previous"), "ota: that firmware is not offered as the previous one")
    report(o.all_settings() == o.settings and not o.d.get("/api/info")["device"]["safeMode"], "ota: with the same settings, and not in safe mode")


def case_crash(o):
    broken(o, o.args.crash, "crashes at the start", 90)


def case_dead(o):
    broken(o, o.args.dead, "starts without a web page", 150)


CASES = {"refused": case_refused, "broken_off": case_broken_off, "good": case_good, "previous": case_previous, "trial": case_trial, "resets": case_resets, "crash": case_crash, "dead": case_dead}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cases", nargs="*", help=", ".join(CASES))
    p.add_argument("--good", required=True)
    p.add_argument("--crash")
    p.add_argument("--dead")
    p.add_argument("--other", action="append", default=[])
    p.add_argument("--count", type=int, default=18)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--dash")
    p.add_argument("--host")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    o = Ota(Bench(args), args)
    for name in args.cases or CASES:
        CASES[name](o)
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
