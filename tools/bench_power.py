#!/usr/bin/env python3
"""The power goes at any moment, over and over: resets the dashboard while it writes, and looks at what is left.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_power.py [--count 200] [--kinds screen,device,...] [--out power.jsonl]

Each round starts to write one kind of file, resets the board (over USB) at a random moment of that, waits until its web
page answers again and looks at everything: the file is the one from before or the new one, as a whole; all others
are as they were; the board started normally. Every version of a file is another one, so an old one is never taken for a
newer one.

It tests with the profile of --profile, as without values nothing is logged. At the end, also when it stops halfway, it puts
display.json, the motion sensor's setting, the startup animation and the active profile back, and removes its picture (place 32)
and its profile (`bench_power`). Automatic logs make way for newer ones. Make a backup of the whole flash first all the same. A
reset is not quite the same as the power going: the flash chip still finishes the 256 bytes that it was writing.

The page has to be open for this PC: firmware with tools/bench_hooks and `bopen <address of this PC>` on its console, or the page's
password in DASH_PASSWORD. The simulator has to send (`scenario drive`), for the logs and the map.
"""

import argparse
import hashlib
import json
import os
import random
import struct
import subprocess
import sys
import threading
import time
import urllib.error

from bench import DASH_VID, Console, Dash, find_port, num

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLACE = "32"
PROFILE = "bench_power"


def animation(n, side, frames):
    """A picture file (DBA1, dashcore/boot_anim.h) that is another one for every `n`."""
    rnd = random.Random(n)
    colours = 64
    out = [b"DBA1", struct.pack("<6H", side, side, frames, 60, colours, 0),
           b"".join(struct.pack("<H", rnd.randrange(65536)) for _ in range(colours))]
    body, starts = [], []
    at = 16 + 2 * colours + 4 * (frames + 1)
    for _ in range(frames):
        starts.append(at)
        left, runs = side * side, bytearray()
        while left > 0:
            k = min(left, rnd.randint(1, 9))
            runs += bytes((k, rnd.randrange(colours)))
            left -= k
        body.append(bytes(runs))
        at += len(runs)
    starts.append(at)
    return b"".join(out) + struct.pack("<%dI" % len(starts), *starts) + b"".join(body)


class Kind:
    """One kind of file. `write(n)`: the whole change, version n. `read()`: which version is there; raises Damaged."""
    small = True
    at_once = True  # it is stored when the answer comes

    def __init__(self, bench):
        self.b = bench
        self.d = bench.dash
        self.seen = None  # the version that is there
        self.takes = 0.5  # s that a write takes, measured at the start


class Damaged(Exception):
    pass


class Screen(Kind):
    name = "screen"

    def config(self, n):
        cfg = json.loads(json.dumps(self.b.screen))
        cfg.setdefault("shiftLight", {})["rpm"] = 3000 + n
        return cfg

    def write(self, n):
        self.d.call("PUT", "/api/screen", self.config(n))

    def read(self):
        a = self.d.get("/api/screen")
        n = a["config"]["shiftLight"]["rpm"] - 3000
        if len(a["config"]["pages"]) != len(self.b.screen["pages"]) or a["warnings"] != self.b.warnings:
            raise Damaged("the pages or the warnings are others")
        return n


class Device(Kind):
    name = "device"

    def write(self, n):
        self.d.call("PUT", "/api/device", {"motion": {"turn": n % 361 - 180}})

    def read(self):
        return self.d.get("/api/device")["motion"]["turn"]

    def key(self, n):
        return n % 361 - 180


class Page(Kind):
    """The page that was chosen: saved 2 s after the choice."""
    name = "page"
    at_once = False

    def write(self, n):
        self.d.call("POST", "/api/page", {"index": n % 3})
        time.sleep(2.3)

    def read(self):
        return self.d.get("/api/screen")["config"]["activePage"]

    def key(self, n):
        return n % 3


class Picture(Kind):
    name = "picture"
    small = False
    path = "/api/background/" + PLACE

    def data(self, n):
        return animation(n, 200, 10)

    def write(self, n):
        self.b.hashes[hashlib.sha256(self.data(n)).hexdigest()] = n
        self.d.raw("PUT", self.path, self.data(n), 60)

    def read(self):
        data = self.d.raw("GET", self.path, None, 60)
        n = self.b.hashes.get(hashlib.sha256(data).hexdigest())
        if n is None:
            raise Damaged("%d bytes that were never sent" % len(data))
        return n


class Startup(Picture):
    name = "startup"
    path = "/api/startup/custom"

    def data(self, n):
        return animation(n, 160, 8)


class Profile(Kind):
    name = "profile"
    files = ("source.dbc", "signals.json", "mapping.json", "profile.json")

    def contents(self, n):
        out = {}
        for f in self.files:
            with open(os.path.join(ROOT, "profiles", "me442", f), "rb") as h:
                out[f] = h.read()
        out["source.dbc"] += b"\nCM_ \"bench %d\";\n" % n
        out["signals.json"] = json.dumps(dict(json.loads(out["signals.json"]), bench=n)).encode()
        out["mapping.json"] = json.dumps(dict(json.loads(out["mapping.json"]), bench=n)).encode()
        p = json.loads(out["profile.json"])
        p.update(id=PROFILE, name="Bench %d" % n)
        p["source"].update(size=len(out["source.dbc"]), sha256=hashlib.sha256(out["source.dbc"]).hexdigest())
        out["profile.json"] = json.dumps(p).encode()
        return out

    def write(self, n):
        for f, data in self.contents(n).items():
            self.d.raw("PUT", "/api/profiles/file?id=%s&name=%s" % (PROFILE, f), data)
        self.d.call("POST", "/api/profiles/commit", {"id": PROFILE, "files": list(self.files), "activate": False})

    def read(self):
        got = {f: self.d.raw("GET", "/api/profiles/file?id=%s&name=%s" % (PROFILE, f)) for f in self.files}
        n = int(json.loads(got["profile.json"])["name"].split()[1])
        if got != self.contents(n):
            raise Damaged("the files are not all of version %d" % n)
        return n


class Logs(Kind):
    """Recording, stopping, keeping and marking a log while values are logged. Read: every log can be read."""
    name = "logs"

    def __init__(self, bench):
        super().__init__(bench)
        self.whole = {}  # id: (size, hash) of logs that are finished
        self.takes = 6

    def write(self, n):
        if n % 3 == 0:
            self.d.call("POST", "/api/logs/start")
            time.sleep(random.uniform(0.5, 4))
            self.d.call("POST", "/api/logs/mark")
            time.sleep(random.uniform(0.5, 3))
            self.d.call("POST", "/api/logs/stop")
        elif n % 3 == 1:
            newest = max((g["id"] for g in self.d.get("/api/logs")["logs"]), default=None)
            if newest is not None:
                self.d.call("POST", "/api/logs/%d/save" % newest)
            time.sleep(3)
        else:
            time.sleep(6)

    def read(self):
        for _ in range(20):
            a = self.d.get("/api/logs")
            if a["ready"]:
                break
            time.sleep(0.3)
        ids = {g["id"]: g for g in a["logs"]}
        gone = [i for i in self.whole if i not in ids]
        current = set()
        for i, g in ids.items():
            if a.get("drive") is not None and g.get("drive") == a["drive"]:
                current.add(i)
        for i in sorted(ids, reverse=True):
            if i in current:
                continue
            known = self.whole.get(i)
            if known is not None and random.random() > 0.1:
                continue
            try:
                data = self.d.raw("GET", "/api/logs/%d" % i, None, 60)
            except urllib.error.HTTPError as e:
                if e.code != 404 or i in {g["id"] for g in self.d.get("/api/logs")["logs"]}:
                    raise
                if known is not None:
                    gone.append(i)  # a new drive began just now
                continue
            state = (len(data), hashlib.sha256(data).hexdigest())
            if known is not None and known != state:
                raise Damaged("log %d is another one than before" % i)
            if known is None:
                self.b.last_log = read_log(data)
                self.whole[i] = state
        for i in gone:
            del self.whole[i]
        if len(gone) > 1:  # a new drive takes the place of the oldest automatic one
            raise Damaged("logs %s are gone" % gone)
        return 0

    def key(self, n):
        return 0


def read_log(data):
    """What the page's own reader says of a log: rows and seconds; raises Damaged."""
    script = ("import { readLog } from %s;let b=[];for await (const c of process.stdin) b.push(c);"
              "const l=readLog(new Uint8Array(Buffer.concat(b)));console.log(JSON.stringify({rows:l.times.length,damaged:l.damaged,"
              "seconds:l.times.length?(l.times[l.times.length-1]-l.times[0])/1000:0}));"
              % json.dumps("file:///" + os.path.join(ROOT, "web", "js", "model", "log_file.js").replace("\\", "/")))
    r = subprocess.run(["node", "--input-type=module", "-e", script], input=data, capture_output=True)
    if r.returncode != 0:
        raise Damaged("a log cannot be read: " + r.stderr.decode("utf-8", "replace")[:300])
    log = json.loads(r.stdout)
    if log["damaged"]:
        raise Damaged("a part of a log cannot be read (%d rows, %.1f s)" % (log["rows"], log["seconds"]))
    return log


KINDS = [Screen, Device, Page, Picture, Startup, Profile, Logs]


class Bench:
    def __init__(self, args):
        self.port = args.dash or find_port(DASH_VID)
        self.hashes = {}
        self.last_log = None
        con = Console(self.port, "dashboard")
        host = args.host
        for _ in range(20):
            if host:
                break
            host = num(r"^Network:.* connected (\d+\.\d+\.\d+\.\d+)", con.cmd("wifi"), None, str)
            time.sleep(1)
        con.close()
        if not host:
            sys.exit("The dashboard is not on the home network.")
        self.dash = Dash(host)
        password = os.environ.get("DASH_PASSWORD")
        if password:
            self.dash.login(password)
        a = self.dash.get("/api/screen")
        self.screen, self.warnings = a["config"], a["warnings"]
        self.info = self.dash.get("/api/info")["device"]
        self.turn = self.dash.get("/api/device")["motion"]["turn"]
        self.active = self.dash.get("/api/profiles")["active"]
        try:
            self.startup = self.dash.raw("GET", "/api/startup/custom", None, 60)
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise
            self.startup = None

    def put_back(self):
        """Everything as it was found; says what did not work."""
        def startup():
            if self.startup is None:
                self.dash.raw("DELETE", "/api/startup/custom")
            else:
                self.dash.raw("PUT", "/api/startup/custom", self.startup, 90)

        whole = True
        for what, do in (
                ("display.json", lambda: self.dash.call("PUT", "/api/screen", self.screen)),
                ("the motion sensor", lambda: self.dash.call("PUT", "/api/device", {"motion": {"turn": self.turn}})),
                ("the startup animation", startup),
                ("the picture", lambda: self.dash.call("DELETE", "/api/background/" + PLACE)),
                ("the profile", lambda: self.dash.call("DELETE", "/api/profiles?id=" + PROFILE)),
                ("the active profile", lambda: self.dash.call("POST", "/api/profiles/active", {"id": self.active}))):
            try:
                do()
            except Exception as e:
                if not (isinstance(e, urllib.error.HTTPError) and (e.code == 404 or what == "the profile" and e.code == 400)):  # never written
                    print("Not put back: %s (%s)" % (what, e))
                    whole = False
        return whole

    def reset(self):
        con = Console(self.port, "dashboard")
        for on in (True, False):
            con.ser.rts = on
            con.ser.dtr = False  # Windows only tells the board about RTS together with DTR
            time.sleep(0.05)
        con.close()

    def back(self, timeout=60):
        """Waits until the page answers again; how long that took and what it says."""
        t0 = time.time()
        self.dash.session = None
        while time.time() - t0 < timeout:
            try:
                info = json.loads(self.dash.raw("GET", "/api/info", None, 2))
                if info["device"]["uptimeS"] < time.time() - t0 + 2:
                    return time.time() - t0, info
            except (OSError, ValueError, KeyError):
                pass
            time.sleep(0.25)
        raise Damaged("the page does not answer within %d s" % timeout)


def key_of(kind, n):
    return kind.key(n) if hasattr(kind, "key") else n


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash", help="the dashboard's serial port (default: found by USB VID 303A)")
    p.add_argument("--host", help="its address (default: asked over the console)")
    p.add_argument("--count", type=int, default=200)
    p.add_argument("--kinds", default=",".join(k.name for k in KINDS))
    p.add_argument("--seed", type=int, default=None)
    p.add_argument("--out", help="a file that gets each round as a line of JSON")
    p.add_argument("--profile", default="me442", help="the profile to test with: that of the ECU that the simulator plays, as without values nothing is logged")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    random.seed(seed)
    b = Bench(args)
    try:
        bad = run(b, args, seed)
    finally:
        whole = b.put_back()
    sys.exit(1 if bad or not whole else 0)


def run(b, args, seed):
    b.dash.call("POST", "/api/profiles/active", {"id": args.profile})
    for _ in range(40):  # until something is logged
        if b.dash.get("/api/logs")["running"]:
            break
        time.sleep(0.5)
    else:
        sys.exit("Nothing is logged with the profile %s: let the simulator play its ECU and drive." % args.profile)
    kinds = [k(b) for k in KINDS if k.name in args.kinds.split(",")]
    print("seed %d, %s, %d resets" % (seed, ", ".join(k.name for k in kinds), args.count))
    n = 1
    for k in kinds:
        for _ in range(2):  # the second time it replaces one, as from now on
            n += 1
            t0 = time.time()
            k.write(n)
            took = time.time() - t0
        k.takes = max(k.takes if k.name == "logs" else 0, took)
        k.seen = k.read()
        if k.seen != key_of(k, n):
            sys.exit("%s: version %s is there, not %s" % (k.name, k.seen, key_of(k, n)))
        print("  %-8s writing takes %.2f s" % (k.name, k.takes))
    bad = done = new = 0
    longest = 0.0
    for i in range(args.count):
        k = kinds[i % len(kinds)]
        n += 1
        ended = []

        def work():
            try:
                k.write(n)
                ended.append("done")
            except Exception as e:  # the reset cuts it off
                ended.append(type(e).__name__)

        b.dash.most = k.takes + 6  # nobody answers a request that the reset cut off
        t = threading.Thread(target=work, daemon=True)
        t.start()
        after = random.uniform(0, k.takes * 1.1)
        time.sleep(after)
        answered = bool(ended and ended[0] == "done")
        b.reset()
        problems = []
        info, wait = {}, None
        try:
            wait, info = b.back()
            # A request that began just before the reset arrives after it, once the board is back on the network.
            t.join(40)
            b.dash.most = None
            answered = answered or bool(ended and ended[0] == "done" and k.at_once)
            longest = max(longest, wait)
            dev = info["device"]
            if dev["reset"] != "resetPin" or dev["safeMode"] or dev["crashReport"] != b.info["crashReport"] or dev["storage"] != "ok":
                problems.append("started with %s" % {x: dev[x] for x in ("reset", "safeMode", "crashReport", "storage", "crashesInARow")})
            for other in kinds:
                if other is not k and not other.small and i % 10:
                    continue
                try:
                    got = other.read()
                except (Damaged, urllib.error.HTTPError, ValueError, KeyError) as e:
                    problems.append("%s: %s" % (other.name, e))
                    continue
                allowed = {key_of(k, n)} if answered else {k.seen, key_of(k, n)}
                if other is not k:
                    allowed = {other.seen}
                if k.name == "screen" and other.name == "page":  # display.json has the page that was chosen as well
                    allowed.add(b.screen.get("activePage", 0))
                if got not in allowed:
                    problems.append("%s: version %s, not %s" % (other.name, got, sorted(allowed)))
                if other is k:
                    new += got == key_of(k, n)
                other.seen = got
        except (Damaged, OSError) as e:
            problems.append(str(e))
        t.join(40)
        b.dash.most = None
        done += 1
        bad += bool(problems)
        row = {"round": i, "kind": k.name, "after": round(after, 3), "answered": answered, "back": wait and round(wait, 1), "problems": problems}
        if args.out:
            with open(args.out, "a", encoding="utf-8") as f:
                f.write(json.dumps(row) + "\n")
        if problems:
            print("FAIL  round %d, %s, reset after %.2f s of %.2f: %s" % (i, k.name, after, k.takes, "; ".join(problems)))
        elif i % 20 == 19:
            print("      %d resets, %d wrong; the new version was there %d times; the page is back after %.1f s at most" % (done, bad, new, longest))
    print(("PASS  " if not bad else "FAIL  ") + "%d resets while writing, %d with something wrong (new version %d times, back within %.1f s)" % (done, bad, new, longest))
    return bad


if __name__ == "__main__":
    main()
