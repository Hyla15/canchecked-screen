#!/usr/bin/env python3
"""The logs on the real dashboard: every way to start, stop, save and mark one, the limits, and whether a log says what the simulator sent.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_logs.py [case ...]

Cases: truth (values that step on known moments: each sample of the log has the value that was sent then, on time and without a
hole), ways (the automatic log, recording before and after the ECU sends, saving, marks, alarms, removing, a restart in the
middle, a drive of a few seconds), number (never more than 50 are kept, the oldest goes first), megabytes (records on, at most
1 MB is kept and the beginning goes; takes --minutes).

The simulator plays the ME442. The page has to be open for this PC, as for tools/bench_power.py. The user's settings and active
profile are put back at the end, and the logs that were recorded or saved here are removed. Automatic ones make way for those of the
test: make a backup of the whole flash first.
"""

import argparse
import json
import os
import subprocess
import sys
import time

import bench
from bench import SIM_VID, Console, find_port, report
from bench_power import ROOT, Bench
from bench_store import restart, until

KEYS = ["rpm", "tps", "clt", "oil_press", "batt"]
READER = ("import { readLog } from %s;let b=[];for await (const c of process.stdin) b.push(c);const l=readLog(new Uint8Array(Buffer.concat(b)));"
          "console.log(JSON.stringify({info:l.info,everyMs:l.everyMs,times:[...l.times],values:Object.fromEntries(l.values.map((v)=>[v.key,[...v.data].map((x)=>Number.isFinite(x)?x:null)])),"
          "marks:l.marks,gaps:l.gaps,damaged:l.damaged}))" % json.dumps("file:///" + os.path.join(ROOT, "web", "js", "model", "log_file.js").replace("\\", "/")))


class Bed:
    """The dashboard with a profile and a display.json for the test, and the simulator."""

    def __init__(self, b):
        self.b, self.d = b, b.dash
        self.sim = Console(find_port(SIM_VID), "simulator")
        self.before = {g["id"] for g in self.logs()}
        for line in ("ecu me442", "bitrate 250", "ack on", "resend off", "start", "scenario idle"):
            self.sim.cmd(line)
        self.d.call("POST", "/api/profiles/active", {"id": "me442"})
        self.configure(rate=20)

    def configure(self, alerts=None, **log):
        screen = json.loads(json.dumps(self.b.screen))
        for v in screen["values"]:
            v.pop("alerts", None)
            if v["key"] in (alerts or {}):
                v["alerts"] = alerts[v["key"]]
        screen["log"] = {"auto": True, "minutes": 5, "rate": 20, "maxMB": 4, "values": KEYS, **log}
        self.d.call("PUT", "/api/screen", screen)
        time.sleep(1)

    def logs(self):
        return self.d.get("/api/logs")["logs"]

    def new(self, kind, known):
        return [g for g in self.logs() if g["id"] not in known and g["kind"] == kind]

    def ids(self):
        return {g["id"] for g in self.logs()}

    def set(self, **values):
        for key, value in values.items():
            self.sim.cmd("set %s %s" % (key, value), quiet=0.01, timeout=0.3)

    def now(self):
        """ms since the dashboard started, for a moment of this PC: (ms, time)."""
        best = None
        for _ in range(8):
            t0 = time.time()
            ms = self.d.get("/api/logs")["now"]
            t1 = time.time()
            if best is None or t1 - t0 < best[2]:
                best = (ms, (t0 + t1) / 2, t1 - t0)
        return best

    def read(self, log_id):
        raw = self.d.raw("GET", "/api/logs/%d" % log_id, None, 120)
        r = subprocess.run(["node", "--input-type=module", "-e", READER], input=raw, capture_output=True)
        if r.returncode:
            return None
        return json.loads(r.stdout)

    def act(self, path):
        return self.d.call("POST", path)

    def close(self):
        self.sim.cmd("scenario drive")
        self.sim.cmd("start")
        self.sim.close()
        for g in self.logs():
            if g["id"] not in self.before and g["kind"] != "automatic":
                self.d.call("DELETE", "/api/logs/%d" % g["id"])


def case_truth(bed, args):
    known = bed.ids()
    bed.set(rpm=1000, tps=0, clt=60, oil_press=200, batt=13)
    time.sleep(1.5)
    bed.act("/api/logs/start")
    ms, at, spread = bed.now()
    steps = []
    for k in range(40):
        want = {"rpm": 1000 + 150 * k, "tps": (7 * k) % 100, "clt": 60 + k % 50, "oil_press": 200 + 5 * k, "batt": round(11 + (k % 40) / 10, 1)}
        t0 = time.time()
        bed.set(**want)
        steps.append((t0, time.time(), want))
        time.sleep(max(0, t0 + 1.0 - time.time()))
    end = time.time()
    bed.act("/api/logs/stop")
    time.sleep(6)
    log = bed.read(bed.new("recorded", known)[0]["id"])
    times = log["times"]
    of = lambda t: ms + (t - at) * 1000
    wrong, late = [], []
    tolerance = {"rpm": 1, "tps": 1, "clt": 1, "oil_press": 2, "batt": 0.1}
    for i, (t0, t1, want) in enumerate(steps):
        upto = steps[i + 1][0] if i + 1 < len(steps) else end
        for key, value in want.items():
            column = log["values"][key]
            good = [t for t, v in zip(times, column) if of(t0) <= t < of(upto) and v is not None and abs(v - value) <= tolerance[key]]
            if not good:
                wrong.append("%s never became %s" % (key, value))
                continue
            late.append(good[0] - of(t1))
            wrong += ["%s was %s, not %s" % (key, v, value) for t, v in zip(times, column) if good[0] < t < of(upto) - 60 and (v is None or abs(v - value) > tolerance[key])]
    apart = sorted(b - a for a, b in zip(times, times[1:]))
    should = (times[-1] - times[0]) / log["everyMs"] + 1
    report(not wrong and max(late) < 250, "logs: 40 steps of 5 values: %d samples wrong%s; a new value is in the log %.0f ms after it was set at most" % (len(wrong), " (%s)" % "; ".join(wrong[:3]) if wrong else "", max(late)))
    report(len(times) >= should * 0.995 and not log["gaps"] and not log["damaged"], "logs: %d samples in %.1f s, %d ms apart as was asked, %d at most; %d holes" % (
        len(times), (times[-1] - times[0]) / 1000, log["everyMs"], apart[-1], len(log["gaps"])))


def case_ways(bed, args):
    d = bed.d
    bed.configure(alerts={"clt": [{"when": "above", "limit": 110, "style": "flash", "color": "#FF0000", "text": "COOLANT"}]})
    bed.set(rpm=2000, clt=80)
    # Started before the ECU sends: it begins when that does.
    bed.sim.cmd("stop")
    time.sleep(3)
    known = bed.ids()
    bed.act("/api/logs/start")
    began = bed.now()
    time.sleep(4)
    bed.sim.cmd("start", quiet=0.01, timeout=0.3)
    sent = bed.now()
    time.sleep(6)
    bed.act("/api/logs/mark")
    bed.set(clt=120)
    time.sleep(3)
    bed.set(clt=80)
    time.sleep(3)
    bed.act("/api/logs/stop")
    stopped = bed.now()
    time.sleep(6)
    new = bed.new("recorded", known)
    log = bed.read(new[0]["id"]) if len(new) == 1 else None
    ok = log and not log["damaged"] and abs(log["times"][0] - sent[0]) < 700 and abs(log["times"][-1] - stopped[0]) < 700
    report(bool(ok), "logs: recording started before the ECU sent anything begins with the first message (%.1f s later) and ends when it was stopped" % ((log["times"][0] - began[0]) / 1000 if log else -1))
    marks = [(m.get("kind"), m.get("text")) for m in log["marks"]] if log else []
    report(len(marks) == 2 and any("COOLANT" in (t or "") for _, t in marks), "logs: a mark by hand and one of the alarm are in it: %s" % marks)
    # Started and stopped while the ECU sends nothing: there is no log of nothing.
    known = bed.ids()
    bed.sim.cmd("stop")
    time.sleep(3)
    bed.act("/api/logs/start")
    time.sleep(2)
    bed.act("/api/logs/stop")
    time.sleep(2)
    bed.sim.cmd("start")
    time.sleep(6)
    report(not bed.new("recorded", known), "logs: recording without anything of the ECU leaves no log behind")
    # Twice right after each other, and one that is removed while it is recorded.
    known = bed.ids()
    for _ in range(2):
        bed.act("/api/logs/start")
        time.sleep(3)
        bed.act("/api/logs/stop")
        time.sleep(0.4)
    time.sleep(6)
    two = bed.new("recorded", known)
    lengths = [(g["to"] - g["from"]) / 1000 for g in two]
    report(len(two) == 2 and all(2.5 < s < 3.6 for s in lengths), "logs: two recordings right after each other: %s s" % lengths)
    known = bed.ids()
    bed.act("/api/logs/start")
    time.sleep(6)
    for g in bed.new("recorded", known):
        d.call("DELETE", "/api/logs/%d" % g["id"])
    time.sleep(1)
    now = d.get("/api/logs")
    report(not now["recording"] and not bed.new("recorded", known), "logs: removing the log that is recorded stops it")
    # The automatic one, saved while it goes on; the drive goes on in the automatic one.
    auto = until(lambda: [g for g in bed.logs() if g["kind"] == "automatic" and g.get("running")], 20)[0]
    known = bed.ids()
    bed.act("/api/logs/%d/save" % auto["id"])
    time.sleep(6)
    saved, still = bed.new("saved", known), [g for g in bed.logs() if g["id"] == auto["id"]]
    log = bed.read(saved[0]["id"]) if saved else None
    report(bool(log) and not log["damaged"] and bool(still) and still[0]["kind"] == "automatic" and still[0]["to"] > saved[0]["to"], "logs: the automatic log saved: %.0f s of it, and it goes on itself" % (
        (saved[0]["to"] - saved[0]["from"]) / 1000 if saved else -1))
    # A restart while recording: the log has all until the restart.
    known = bed.ids()
    bed.act("/api/logs/start")
    time.sleep(8)
    at = bed.now()
    restart(bed.b)
    time.sleep(12)
    new = bed.new("recorded", known)
    log = bed.read(new[0]["id"]) if new else None
    report(bool(log) and not log["damaged"] and -500 < log["times"][-1] - at[0] < 2500 and not d.get("/api/logs")["recording"], "logs: a restart from the web page in the middle: the log goes on until %.1f s after the last question" % (
        (log["times"][-1] - at[0]) / 1000 if log else -1))
    # A drive of a few seconds costs no other one.
    old = {g["id"] for g in bed.logs() if g["kind"] == "automatic" and not g.get("running") and g["to"] - g["from"] >= 60000}
    for _ in range(4):
        restart(bed.b)
        time.sleep(9)
    left = bed.logs()
    report(old <= {g["id"] for g in left} and sum(g["kind"] == "automatic" for g in left) <= len(old) + 2, "logs: four short drives cost none of the %d longer ones, and are not kept themselves" % len(old))


def case_number(bed, args):
    d = bed.d
    until(lambda: d.get("/api/logs")["running"], 20)
    auto = [g for g in bed.logs() if g["kind"] == "automatic" and g.get("running")][0]
    mine = [g["id"] for g in bed.logs() if g["kind"] != "automatic"]
    t0 = time.time()
    for _ in range(60):
        bed.act("/api/logs/%d/save" % auto["id"])
    took = time.time() - t0
    time.sleep(8)
    now = d.get("/api/logs")
    kept = sorted(g["id"] for g in now["logs"] if g["kind"] != "automatic")
    bad = [i for i in (kept[0], kept[25], kept[-1]) if (bed.read(i) or {"damaged": True})["damaged"]]
    report(len(kept) == now["mostLogs"] == 50 and not bad, "logs: 60 saved in %.0f s: %d are kept, the last ones; %d were there before; the web page is told which went: %s" % (took, len(kept), len(mine), len(now["removed"]) >= 10))


def case_megabytes(bed, args):
    d = bed.d
    bed.sim.cmd("scenario drive")
    screen_keys = [v["key"] for v in d.get("/api/catalog")["values"]][:24]
    bed.configure(maxMB=1, values=screen_keys)
    known = bed.ids()
    bed.act("/api/logs/start")
    most, t0 = 0, time.time()
    while time.time() - t0 < args.minutes * 60:
        time.sleep(30)
        now = d.get("/api/logs")
        mine = [g for g in now["logs"] if g["id"] not in known and g["kind"] == "recorded"]
        most = max(most, now["kept"])
        if mine:
            print("      %4.1f min: %.2f MB kept, the recording is %.1f min long" % ((time.time() - t0) / 60, now["kept"] / 1048576, (mine[0]["to"] - mine[0]["from"]) / 60000), flush=True)
    bed.act("/api/logs/stop")
    time.sleep(6)
    log = bed.read(mine[0]["id"])
    report(most <= 1048576 + 70 * 1024 and log and not log["damaged"] and not log["gaps"], "logs: recorded for %.0f min with 1 MB as the limit: %.2f MB at most; what is left is the last %.1f min, whole" % (
        args.minutes, most / 1048576, (log["times"][-1] - log["times"][0]) / 60000))


CASES = {"truth": case_truth, "ways": case_ways, "number": case_number, "megabytes": case_megabytes}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cases", nargs="*", help=", ".join(CASES))
    p.add_argument("--minutes", type=float, default=40)
    p.add_argument("--dash")
    p.add_argument("--host")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    b = Bench(args)
    bed = None
    try:
        bed = Bed(b)
        for name in args.cases or ["truth", "ways", "number"]:
            CASES[name](bed, args)
    finally:
        if bed:
            bed.close()
        b.put_back()
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
