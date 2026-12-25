#!/usr/bin/env python3
"""A day in the car, without a stop: the dashboard has to be the same after it as it was before.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_long.py --hours 12 --out long.jsonl [--seed 1]

Every ten minutes: driving with other values all the time and another page every 40 s, one thing with a file (a picture, a profile,
the settings, a log that is downloaded or recorded), one trouble on the bus, and then a look at everything:

    values      set on the simulator, and there on the live page within 2 s; also right after the trouble
    alarms      the marks in the logs: none, as no value ever reaches its limit ("No CAN data" is true while everything is silent)
    restarts    the time since the start, and why it started
    memory      what is free, and the least so far
    the screen  updates that were late, and the longest

Fails on a restart, a value that stays, a false alarm, a log that cannot be read, or memory or late updates that get worse from the
first hours to the last. Open the web page in a browser next to it (tools/page_smooth.mjs --open=<minutes> --cpu=1 --url=...).

Needs firmware with tools/bench_hooks (`bopen <address of this PC>`). display.json, the active profile and the rest are put back at the
end; automatic logs make way for newer ones. Make a backup of the whole flash first. The brightness stays as it is: keep it low.
"""

import argparse
import json
import random
import sys
import time
import urllib.error

from bench import parse_sim_status, report
from bench_drive import ALERTS
from bench_logs import Bed
from bench_power import PLACE, PROFILE, Bench, Profile, animation
from bench_speed import HEAVY, KEYS, MAP, QUIET, Board, gauge, read_stats, screen

ROUND_S = 600
TROUBLES = ["silence", "jam", "ignition", "bitrate", "contact"]
BACK_S = 2.0
GUARD_S = 13.0  # after errors on the bus the dashboard only listens for 2, 5 or 10 s, alone with the ECU (dash::BusGuard)
LEAST_FREE = 30 * 1024  # of the internal memory
NEAR = {"rpm": 2, "tps": 1, "clt": 1, "oil_press": 3, "batt": 0.1}


def pages():
    """One of each kind of page, so nothing stands still on the screen for long."""
    of = lambda items, gif=None: screen(items, gif=gif)["pages"][0]
    return [of(QUIET), of(HEAVY, "2"), of([MAP, gauge("clt", 0, 160, 110, 110, "ring")], "2"),
            of([gauge("rpm", 0, 0, 466, 466, "rolling")], "2"), of(HEAVY),
            {"layout": "big1small4", "assign": "auto", "settings": {}}]


class Day:
    def __init__(self, bed, rnd, args):
        self.args = args
        self.bed, self.d, self.rnd = bed, bed.d, rnd
        self.wrong, self.page, self.driving = [], 0, {}
        self.profile = Profile(bed.b)

    def configure(self):
        cfg = screen(QUIET)
        cfg["pages"] = pages()
        cfg["pixelShift"] = True
        for v in cfg["values"]:
            if v["key"] in ALERTS:
                v["alerts"] = ALERTS[v["key"]]
        self.d.call("PUT", "/api/screen", cfg)
        self.cfg = cfg

    def set(self):
        r = self.rnd
        rpm = r.randint(900, 7400)
        self.driving = {"rpm": rpm, "tps": r.randint(2, 98), "clt": r.randint(72, 101), "oil_press": 160 + rpm // 18, "batt": round(r.uniform(13.2, 14.4), 1)}
        self.bed.set(**self.driving)

    def shown(self, since, limit, what):
        """The values that were set have to be on the live page `limit` s after `since`."""
        got = {}
        while True:
            asked = time.time()
            got = self.d.live()["values"]
            if all(got.get(k) is not None and abs(got[k] - v) <= NEAR[k] for k, v in self.driving.items()):
                return asked - since
            if asked - since > limit + 15:
                self.wrong.append("%s: %s was set, %s is shown" % (what, self.driving, {k: got.get(k) for k in self.driving}))
                return None
            time.sleep(0.05)

    def drive(self, until):
        """Other values two times a second, looked at every 20 s, another page every 40 s."""
        looked = switched = time.time()
        while time.time() < until:
            self.set()
            now = time.time()
            if now - looked > 20:
                looked = now
                took = self.shown(now, BACK_S, "driving")
                if took is not None and took > BACK_S:
                    self.wrong.append("driving: a value came %.1f s late" % took)
            if now - switched > 40:
                switched = now
                self.page = (self.page + 1) % len(self.cfg["pages"])
                self.d.call("POST", "/api/page", {"index": self.page})
            time.sleep(0.3)

    # ---- things with files --------------------------------------------------------------

    def file_picture(self, n):
        big = n % 12 == 0
        data = animation(n, 300 if big else 150, 14 if big else 6)
        self.d.raw("PUT", "/api/background/" + PLACE, data, 120)
        if self.d.raw("GET", "/api/background/" + PLACE, None, 60) != data:
            self.wrong.append("the picture is not what was sent")
        self.d.call("DELETE", "/api/background/" + PLACE)

    def file_profile(self, n):
        self.profile.write(n)
        if self.profile.read() != n:
            self.wrong.append("the profile is not what was sent")
        self.d.call("DELETE", "/api/profiles?id=" + PROFILE, timeout=60)

    def file_settings(self, n):
        self.cfg["shiftLight"]["rpm"] = 6000 + n % 1000
        self.d.call("PUT", "/api/screen", self.cfg)
        if self.d.get("/api/screen")["config"]["shiftLight"]["rpm"] != 6000 + n % 1000:
            self.wrong.append("the settings are not what was sent")

    def file_record(self, n):
        known = self.bed.ids()
        self.d.call("POST", "/api/logs/start")
        self.drive(time.time() + 25)
        self.d.call("POST", "/api/logs/stop")
        time.sleep(6)
        for g in self.bed.new("recorded", known):
            log = self.bed.read(g["id"])
            if not log or log["damaged"] or not 20 < (log["times"][-1] - log["times"][0]) / 1000 < 32:
                self.wrong.append("the recorded log is not right")
            self.d.call("DELETE", "/api/logs/%d" % g["id"])
            return
        self.wrong.append("no log was recorded")

    # ---- trouble ------------------------------------------------------------------------

    def trouble(self, kind):
        """True when "No CAN data" may come."""
        sim = self.bed.sim
        fast = dict(quiet=0.02, timeout=0.5)
        if kind == "silence":
            sim.cmd("stop", **fast)
            time.sleep(self.rnd.uniform(1, 20))
        elif kind == "ignition":
            self.bed.set(rpm=0, oil_press=0)
            time.sleep(1)
            sim.cmd("stop", **fast)
            time.sleep(self.rnd.uniform(5, 60))
        elif kind == "jam":
            ms = self.rnd.randint(50, 1500)
            sim.cmd("jam %d" % ms, **fast)
            time.sleep(ms / 1000)
        elif kind == "bitrate":
            sim.cmd("bitrate 500", **fast)
            time.sleep(3)
            sim.cmd("bitrate 250", **fast)
        elif kind == "contact":  # of the dashboard itself, for five seconds
            offs = parse_sim_status(sim.cmd("status"))["bus_offs"]
            with Board(self.args) as c:
                c.cmd("bcontact %d %d" % (self.rnd.choice([(100, 3000), (300, 1000), (1000, 1000), (5000, 5000), (30000, 30000)])))
            time.sleep(4.8)
            offs = parse_sim_status(sim.cmd("status"))["bus_offs"] - offs
            if offs:
                self.wrong.append("a bad contact put the ECU off the bus %d times" % offs)
        self.bed.set(**self.driving)
        back = time.time()
        sim.cmd("start", **fast)
        limit = GUARD_S if kind in ("bitrate", "jam", "contact") else BACK_S
        took = self.shown(back, limit, "after " + kind)
        if took is not None and took > limit:
            self.wrong.append("after %s the values were back after %.1f s" % (kind, took))
        return took

    # ---- the look at everything -----------------------------------------------------------

    def alarms(self, since, silent):
        """The alarms in the automatic log of now from `since` (ms) on, that nothing gave a reason for."""
        logs = [g for g in self.bed.logs() if g["kind"] == "automatic"]
        if not logs:
            return self.wrong.append("there is no automatic log")
        log = self.bed.read(max(logs, key=lambda g: g["id"])["id"])
        if not log or log["damaged"] or not log["times"]:
            return self.wrong.append("the automatic log cannot be read")
        for m in log["marks"]:
            if m["kind"] == "alarm" and m["ms"] >= since and not (silent and "No CAN data" in m["text"]):
                self.wrong.append("alarm '%s' at %.0f s" % (m["text"], m["ms"] / 1000))


def only(b, day, kind, times):
    """One trouble, so many times, each time after a restart: so the dashboard waits no longer than the first time."""
    wrong, took = [], []
    for _ in range(times):
        b.reset()
        b.back()
        day.wrong = []
        day.drive(time.time() + 12)
        took.append(day.trouble(kind))
        day.drive(time.time() + 15)
        day.alarms(0, silent=True)
        print("      back after %s s%s" % ("-" if took[-1] is None else round(took[-1], 1), "".join("; " + w for w in day.wrong)))
        wrong += day.wrong
    report(not wrong, "long: %s, %d times: %d things wrong" % (kind, times, len(wrong)))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash")
    p.add_argument("--host")
    p.add_argument("--hours", type=float, default=12)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--out")
    p.add_argument("--round", type=float, default=ROUND_S, help="seconds")
    p.add_argument("--only", choices=TROUBLES, help="only this trouble, --times times, with a restart before each")
    p.add_argument("--times", type=int, default=5)
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    rnd = random.Random(args.seed)
    b = Bench(args)
    bed = Bed(b)
    bed.sim.cmd("resend on")  # alone with the dashboard on the bus, as in the car
    day = Day(bed, rnd, args)
    rows, wrong, whole = [], 0, False
    files = [day.file_picture, day.file_record, day.file_profile, day.file_settings]
    end = time.time() + args.hours * 3600
    try:
        day.configure()
        if args.only:
            return only(b, day, args.only, args.times)
        with Board(args) as c:
            c.rounds()
            up = read_stats(c.cmd("stats", "Stacks:"))["up"]
        n, since = 0, bed.now()[0]
        while time.time() < end:
            n += 1
            began, day.wrong = time.time(), []
            file, trouble = files[n % len(files)], TROUBLES[n // 2 % len(TROUBLES)] if n % 2 else "silence"
            row = {"round": n, "file": file.__name__[5:], "trouble": trouble}
            try:
                day.drive(began + args.round * 0.45)
                file(n)
                day.drive(began + args.round * 0.85)
                row["back"] = day.trouble(trouble)
                day.drive(began + args.round * 0.95)
                day.alarms(since, silent=True)
                since = bed.now()[0]
                day.d.call("POST", "/api/page", {"index": 0})  # each page has its own use of the memory
                day.page = 0
                time.sleep(4)
            except (OSError, ValueError, KeyError, urllib.error.HTTPError) as e:
                day.wrong.append("%s: %s" % (type(e).__name__, e))
                time.sleep(5)
            with Board(args) as c:
                r, s = c.rounds(), read_stats(c.cmd("stats", "Stacks:"))
            row.update(up=s["up"], free=s["free"], low=s["low"], psram=s["psram"], drops=s["drops"], stacks=s["stacks"],
                       updates=r.get("n"), late=r.get("over33"), longest=r.get("apart_max"))
            if s["up"] < up:
                day.wrong.append("it restarted")
            up = s["up"]
            row["wrong"] = day.wrong
            wrong += bool(day.wrong)
            rows.append(row)
            print("%s %s  round %d: %s, %s (back after %s)  free %d low %d PSRAM %d  late %s of %s, longest %s ms%s" % (
                "FAIL" if day.wrong else "ok  ", time.strftime("%H:%M"), n, row["file"], trouble, "%.1f s" % row["back"] if row.get("back") is not None else "-",
                s["free"], s["low"], s["psram"], row["late"], row["updates"], row["longest"], "".join("\n      " + w for w in day.wrong)))
            if args.out:
                with open(args.out, "a", encoding="utf-8") as f:
                    f.write(json.dumps(row) + "\n")
            time.sleep(max(0, began + args.round - time.time()))
    finally:
        bed.sim.cmd("resend off")
        bed.close()
        whole = b.put_back()
    report(not wrong and whole, "long: %d rounds in %.1f h, %d with something wrong" % (len(rows), args.hours, wrong))
    part = max(1, len(rows) // 6)
    first, last = rows[part:2 * part] or rows[:1], rows[-part:]  # not the very first: it still settles
    mean = lambda rs, get: sum(get(r) for r in rs) / len(rs)
    late = [mean(rs, lambda r: 100.0 * (r["late"] or 0) / max(r["updates"] or 1, 1)) for rs in (first, last)]
    for key in ("free", "psram"):
        a, z = (mean(rs, lambda r: r[key]) for rs in (first, last))
        report(z >= a - (4096 if key == "free" else 65536), "long: %s memory %.0f at the beginning, %.0f at the end" % ({"free": "internal", "psram": "external"}[key], a, z))
    report(rows[-1]["low"] >= LEAST_FREE, "long: least free internal memory %d" % rows[-1]["low"])
    report(late[1] <= late[0] * 1.25 + 0.5, "long: late updates %.2f %% at the beginning, %.2f %% at the end" % tuple(late))


if __name__ == "__main__":
    main()
