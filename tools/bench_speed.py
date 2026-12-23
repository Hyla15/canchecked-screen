#!/usr/bin/env python3
"""How the screen keeps up on the bench, page by page. Needs a dashboard with tools/bench_hooks in it.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_speed.py [options] pages [name ...]
    C:\\pio\\penv\\Scripts\\python.exe tools/bench_speed.py [options] boot

`pages` shows each page of PAGES (or those that are named) from memory, so nothing of the user's changes, and
measures with the serial port closed: while a PC has it open, its interrupts take half of the display's core.
`boot` restarts the board and says when the first picture and the first values are there.
Each page takes about 40 s. One line of JSON per result goes to --out as well.
"""

import argparse
import json
import re
import sys
import time

from bench import DASH_VID, SIM_VID, Console, find_port, num

GRADIENTS = {
    "rpm": [(0, "#2080FF"), (3500, "#FFFFFF"), (7000, "#FF2020")],
    "clt": [(40, "#2080FF"), (90, "#FFFFFF"), (110, "#FF2020")],
}
KEYS = ["rpm", "clt", "afr", "oil_temp", "oil_press", "map", "tps", "iat", "batt", "speed"]


def value(key, x, y, w, h, **more):
    return dict({"type": "value", "key": key, "x": x, "y": y, "w": w, "h": h}, **more)


def gauge(key, x, y, w, h, design, **look):
    return value(key, x, y, w, h, style="gauge", look=dict({"design": design}, **look))


def screen(items, gif=None, shift=True, log=None, still=False, gradients=True):
    values = [dict({"key": k}, **({"gradient": {"points": [{"at": a, "color": c} for a, c in GRADIENTS[k]]}}
                                  if gradients and k in GRADIENTS else {})) for k in KEYS]
    page = {"layout": "custom", "assign": "auto", "settings": {},
            "custom": {"mode": "free", "w": 466, "h": 466, "items": items}}
    if gif:
        page["background"] = {"type": "gif", "file": gif}
    cfg = {"schema": 1, "activePage": 0, "pixelShift": False, "refresh": 5, "stillWhileDriving": {"enabled": still},
           "shiftLight": {"enabled": shift, "rpm": 6500}, "values": values, "pages": [page]}
    if log is not None:
        cfg["log"] = log
    return cfg


HEAVY = [gauge("rpm", 40, 40, 230, 230, "ring"), gauge("clt", 250, 60, 170, 170, "segments"),
         value("oil_press", 60, 260, 170, 170, style="both", look={"design": "zones"}),
         value("afr", 240, 250, 170, 90), value("map", 240, 340, 150, 80)]
QUIET = [value("rpm", 80, 80, 300, 120, big=True), value("clt", 90, 230, 140, 100), value("afr", 240, 230, 140, 100)]
MAP = {"type": "map", "x": 63, "y": 63, "w": 340, "h": 340,
       "across": {"key": "rpm", "points": list(range(500, 8001, 500))},
       "up": {"key": "tps", "points": [0, 7, 13, 20, 27, 33, 40, 47, 53, 60, 67, 73, 80, 87, 93, 100]},
       "measured": "afr", "target": "afr_target", "trimForm": "off", "stayMs": 500, "warm": False, "warmKey": "clt",
       "warmFrom": 70, "shows": "factor", "cells": 6, "numbers": "auto", "bigNumber": True, "span": 10}
OFF = {"auto": False}
MOST = {"auto": True, "rate": 20, "minutes": 30,
        "values": KEYS + ["afr_target", "ign_adv", "fuel_press", "egt1", "gear", "protection_flags"]}

# name: (settings, what is asked for over and over meanwhile). "logs/newest": the newest log.
PAGES = {
    "quiet": (screen(QUIET, shift=False, log=OFF, gradients=False), None),
    "heavy": (screen(HEAVY, gif="2", log=OFF), None),
    "heavy, logs": (screen(HEAVY, gif="2"), None),
    "heavy, most logs": (screen(HEAVY, gif="2", log=MOST), None),
    "heavy, logs, download": (screen(HEAVY, gif="2"), "logs/newest"),
    "map over GIF, logs": (screen([MAP, gauge("clt", 0, 160, 110, 110, "ring")], gif="2"), None),
    "rolling scale over GIF": (screen([gauge("rpm", 0, 0, 466, 466, "rolling")], gif="2", log=OFF), None),
}
WITHOUT_LOGS = ("quiet", "heavy", "rolling scale over GIF")  # what firmware from before the logs can show


class Board:
    def __init__(self, args):
        self.port = args.dash or find_port(DASH_VID)
        self.con = None

    def __enter__(self):
        self.con = Console(self.port, "dashboard")
        self.con.cmd("log off", quiet=0.1)
        return self

    def __exit__(self, *_):
        self.con.close()

    def cmd(self, line, until=None, timeout=6.0):
        """An answer that ends with a line that has `until` in it."""
        if until is None:
            return self.con.cmd(line, timeout=timeout)
        self.con.ser.reset_input_buffer()
        self.con.ser.write((line + "\n").encode())
        buf, end = b"", time.time() + timeout
        while time.time() < end:
            buf += self.con.ser.read(65536)
            at = buf.find(until.encode())
            if at >= 0 and b"\n" in buf[at:]:
                break
        return buf.decode("utf-8", "replace").replace("\r", "")

    def load(self, data):
        self.cmd("bclear", "ok 0")
        n = 0
        for i in range(0, len(data), 100):
            part = data[i:i + 100]
            n += len(part)
            if "ok %d\n" % n not in self.cmd("b+ " + part.hex(), "ok ", 2):
                raise IOError("the settings did not arrive (at %d)" % n)

    def trial(self, cfg):
        self.load(json.dumps(cfg, separators=(",", ":")).encode())
        text = self.cmd("btrial on", "\ntrial ", 8)
        if "trial 1" not in text:
            sys.exit("The dashboard has no bench hooks (tools/bench_hooks/README.md)")

    def rounds(self):
        """How long the updates took (`took ...`), and the time from the start of one to the next (`apart ...`), in ms."""
        text = self.cmd("brounds", "[rounds]")
        line = text[text.find("[rounds]"):].split("\n")[0]
        took, _, apart = line.partition(" apart ")
        pairs = lambda t: re.findall(r"(\w+) ([\d.]+)", t.replace("took ", ""))
        return dict([(k if k[:4] in ("rate", "n", "over") else "took_" + k, float(v)) for k, v in pairs(took)] +
                    [("apart_" + k, float(v)) for k, v in pairs(apart)])


def read_stats(text):
    return {"up": num(r"Uptime:\s+([\d.]+)", text, 0, float), "rx": num(r"Frames:\s+(\d+) received", text, 0),
            "drops": num(r"(\d+) dropped", text, 0), "free": num(r"internal (\d+) free", text, 0),
            "low": num(r"free \(min (\d+)\)", text, 0), "psram": num(r"PSRAM (\d+) free", text, 0),
            "gif": num(r"(\d+) GIF frames shown", text, 0), "skipped": num(r"shown and (\d+) skipped", text, 0),
            "logs": num(r"^Logs:\s+(.*)$", text, "", str), "stacks": num(r"^Stacks:\s+least free bytes: (.*)$", text, "", str)}


def measure(args, name):
    cfg, asked = PAGES[name]
    with Board(args) as b:
        b.trial(cfg)
    time.sleep(args.settle)  # the page is built, its GIF is read, the numbers of the rounds are of this page
    with Board(args) as b:
        if asked == "logs/newest":
            text = b.cmd("bget /api/logs", "[end ")
            m = re.search(r'"id":(\d+)', text)
            asked = "/api/logs/" + m.group(1) if m else None
        before = read_stats(b.cmd("stats", "Stacks:"))
        b.cmd("brounds", "[rounds]")
        b.con.ser.write((("bloop %s %d" % (asked, args.seconds - 2)) if asked else "bload %d" % (args.seconds - 2)).encode() + b"\n")
    time.sleep(args.seconds)
    with Board(args) as b:
        r = b.rounds()
        after = read_stats(b.cmd("stats", "Stacks:"))
        load = "" if asked else num(r"\[load\] (.*)", b.cmd("bload last", "[load]"), "", str)
    s = max(after["up"] - before["up"], 0.1)
    out = {"page": name, "rate": r.get("rate"), "rounds": r,
           "can": (after["rx"] - before["rx"]) / s, "drops": after["drops"] - before["drops"], "gif": (after["gif"] - before["gif"]) / s,
           "free": after["free"], "low": after["low"], "psram": after["psram"], "load": load, "logs": after["logs"], "stacks": after["stacks"]}
    return out


def show(o):
    r = o["rounds"]
    print("%-24s %5.1f/s  over 33 ms: %3d of %4d  took %4.1f (p95 %4.1f, most %5.1f)  apart p1 %4.1f p99 %4.1f most %5.1f  "
          "CAN %5.1f/s (%d dropped)  GIF %4.1f/s  free %d low %d" % (
              o["page"], o["rate"] or 0, r.get("over33", 0), r.get("n", 0), r.get("took_p50", 0), r.get("took_p95", 0),
              r.get("took_max", 0), r.get("apart_p1", 0), r.get("apart_p99", 0), r.get("apart_max", 0), o["can"], o["drops"],
              o["gif"], o["free"], o["low"]))
    if o["load"]:
        print("    " + o["load"])


def cmd_pages(args):
    names = args.names or [n for n in PAGES if not args.old or n in WITHOUT_LOGS]
    for name in names:
        o = measure(args, name)
        show(o)
        if args.out:
            with open(args.out, "a", encoding="utf-8") as f:
                f.write(json.dumps(dict(o, build=args.build)) + "\n")


def cmd_boot(args):
    for _ in range(args.count):
        with Board(args) as b:
            b.con.ser.write(b"bboot me442\n")
            time.sleep(0.3)
        time.sleep(args.wait)
        with Board(args) as b:
            text = b.cmd("btimes", "[times]")
            stats = read_stats(b.cmd("stats", "Stacks:"))
            wifi = b.cmd("wifi", "Radio:")
        line = text[text.find("[times]"):].split("\n")[0]
        print(line, "| free %d low %d |" % (stats["free"], stats["low"]), num(r"^Network:\s+(?:'[^']*' )?(\w+)", wifi, "?", str), flush=True)
        if args.out:
            with open(args.out, "a", encoding="utf-8") as f:
                f.write(json.dumps({"boot": line, "free": stats["free"], "low": stats["low"], "build": args.build}) + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash", help="the dashboard's serial port (default: found by USB VID 303A)")
    p.add_argument("--out", help="a file that gets each result as a line of JSON")
    p.add_argument("--build", default="", help="a name for the firmware, for --out")
    p.add_argument("--old", action="store_true", help="firmware from before the logs")
    p.add_argument("--seconds", type=int, default=25)
    p.add_argument("--settle", type=float, default=8)
    sub = p.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("pages")
    g.add_argument("names", nargs="*")
    b = sub.add_parser("boot")
    b.add_argument("--count", type=int, default=3)
    b.add_argument("--wait", type=float, default=14)
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    {"pages": cmd_pages, "boot": cmd_boot}[args.cmd](args)


if __name__ == "__main__":
    main()
