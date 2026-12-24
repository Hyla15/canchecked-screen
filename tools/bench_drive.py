#!/usr/bin/env python3
"""A real drive on the bench, over and over: ignition on, starting, driving, switching off, starting again at once.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_drive.py [--count 24] [--seed 1] [--out drives.jsonl]

The simulator plays an ME442 on 250 kbit/s, as in the car. Each drive takes one of these at random, so that every mix comes by:

    who is first     the dashboard is on already, the ECU is first, or both at once
    the starter      nothing happens, all messages fall away for 0.1 to 1.5 s, noise on the bus for 0.05 to 1 s, or the dashboard
                     restarts (the voltage drops)
    switching off    the ECU says that the engine stands still, or everything is gone at once
    until the next   1 to 6 s

What it asks of the dashboard: no alarm that is not true (only "No CAN data" may come: when everything is gone at once while the
engine ran, as the dashboard cannot tell that from a broken wire, and after noise, when it only listens for a moment), values back within 2 s after the messages are, or 5 s after a
restart, and logs that can be read, without the restart having damaged one.

Needs firmware with tools/bench_hooks (`bopen <address of this PC>`), and what tools/bench_power.py needs. The user's settings
and active profile are put back at the end. Make a backup of the whole flash first.
"""

import argparse
import json
import random
import re
import sys
import threading
import time
import urllib.error

import serial

from bench import SIM_VID, Console, find_port, report
from bench_power import Bench, Damaged, read_log

BACK_S, BACK_AFTER_RESTART_S = 2.0, 5.0
# Alarms as somebody would set them: oil pressure and voltage only mean something while the engine runs.
ALERTS = {
    "oil_press": [{"when": "below", "limit": 100, "style": "flash", "color": "#FF0000", "text": "OIL PRESSURE", "if": {"key": "rpm", "when": "above", "limit": 500}, "forMs": 1000}],
    "batt": [{"when": "below", "limit": 11.5, "style": "background", "color": "#FF8800", "text": "BATTERY", "if": {"key": "rpm", "when": "above", "limit": 500}, "forMs": 1000}],
    "clt": [{"when": "above", "limit": 110, "style": "flash", "color": "#FF0000", "text": "COOLANT"}],
}


class Listener(threading.Thread):
    """What the dashboard says on its console, with the time it came, also over restarts."""

    def __init__(self, port):
        super().__init__(daemon=True)
        self.port, self.said, self.ser, self.stop = port, [], None, False
        self.lock = threading.Lock()

    def open(self):
        s = serial.Serial()
        s.port, s.baudrate, s.timeout, s.dtr, s.rts = self.port, 115200, 0.02, False, False
        s.open()
        self.ser = s

    def run(self):
        buf = b""
        while not self.stop:
            try:
                if self.ser is None:
                    self.open()
                buf += self.ser.read(self.ser.in_waiting or 1)
            except (serial.SerialException, OSError):
                self.ser = None
                time.sleep(0.1)
                continue
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("utf-8", "replace").strip()
                with self.lock:
                    self.said.append((time.time(), text))

    def write(self, line):
        for _ in range(200):  # the port can be busy for a moment, or away during a restart
            if self.ser is not None:
                break
            time.sleep(0.1)
        self.ser.write((line + "\n").encode())

    def reset(self):
        for on in (True, False):
            self.ser.rts = on
            self.ser.dtr = False  # Windows only tells the board about RTS together with DTR
            time.sleep(0.05)

    def since(self, t, pattern):
        with self.lock:
            return [(at, m) for at, text in self.said if at >= t for m in [re.search(pattern, text)] if m]

    def wait(self, t, pattern, timeout):
        end = time.time() + timeout
        while time.time() < end:
            found = self.since(t, pattern)
            if found:
                return found[0][0]
            time.sleep(0.02)
        return None


class Drive:
    def __init__(self, sim, dash):
        self.sim, self.dash, self.late, self.true_until = sim, dash, [], 0

    def set(self, **values):
        for key, value in values.items():
            self.sim.cmd("set %s %s" % (key, value), quiet=0.02, timeout=0.5)

    def messages(self, on):
        t = time.time()  # the dashboard can be quicker than the simulator's answer
        self.sim.cmd("start" if on else "stop", quiet=0.02, timeout=0.5)
        return t

    def back(self, since, what, limit):
        """The values have to be there `limit` s after `since`."""
        at = self.dash.wait(since, r"\[say\] values there", limit + 10)
        took = None if at is None else at - since
        if took is None or took > limit:
            self.late.append("%s: %s" % (what, "never" if took is None else "%.1f s" % took))
        return took

    def go(self, first, starter, off, rnd):
        self.set(rpm=0, oil_press=0, batt=12.3, speed=0, clt=20, tps=0)
        took = {}
        if first == "dashboard":
            took["ignition"] = self.back(self.messages(True), "ignition on", BACK_S)
        else:
            if first == "ecu":
                self.messages(True)
                time.sleep(rnd.uniform(0.3, 3))
            t = time.time()
            self.dash.reset()
            if first == "both":
                self.messages(True)
            took["ignition"] = self.back(t, "ignition on, both", BACK_AFTER_RESTART_S)
        time.sleep(rnd.uniform(1, 3))
        for i in range(rnd.randint(2, 5)):  # the starter turns it
            self.set(rpm=rnd.randint(160, 260), batt=round(rnd.uniform(9.3, 10.6), 1))
            if i == 1 and starter == "gap":
                self.messages(False)
                gap = rnd.uniform(0.1, 1.5)
                time.sleep(gap)
                t = self.messages(True)
                if gap > 0.7:  # otherwise the values were never gone
                    took["starter"] = self.back(t, "messages away for %.1f s" % gap, BACK_S)
            elif i == 1 and starter == "noise":
                ms = rnd.randint(50, 1000)
                self.sim.cmd("jam %d" % ms, quiet=0.02, timeout=0.5)
                time.sleep(ms / 1000)
            elif i == 1 and starter == "restart":
                t = time.time()
                self.dash.reset()
                took["starter"] = self.back(t, "restart while starting", BACK_AFTER_RESTART_S)
        self.set(rpm=1350, oil_press=420, batt=14.1)
        end = time.time() + rnd.uniform(12, 20)
        rpm = 1350
        while time.time() < end:
            rpm = min(6800, max(850, rpm + rnd.randint(-900, 1000)))
            self.set(rpm=rpm, oil_press=min(500, 150 + rpm // 16), speed=rpm // 45, tps=rnd.randint(0, 100), clt=min(92, 20 + int(end - time.time())))
            time.sleep(0.25)
        self.set(rpm=850, oil_press=180, speed=0)
        time.sleep(0.5)
        if off == "says so":
            self.set(rpm=0, oil_press=0)
            time.sleep(rnd.uniform(0.2, 1.5))
        gone = self.messages(False)
        if off == "at once":
            self.true_until = gone + 40
        time.sleep(rnd.uniform(1, 6))
        return took, gone


def logs_of(d, known):
    """Reads every log that is not in `known` (id: size); what is wrong with them."""
    wrong = []
    for g in d.get("/api/logs")["logs"]:
        if known.get(g["id"]) == g["bytes"]:
            continue
        try:
            log = read_log(d.raw("GET", "/api/logs/%d" % g["id"], None, 60))
            if log["rows"] == 0:
                wrong.append("log %d is empty" % g["id"])
        except Damaged as e:
            wrong.append("log %d: %s" % (g["id"], e))
        except urllib.error.HTTPError as e:
            if e.code != 404:  # it made way meanwhile
                wrong.append("log %d: %s" % (g["id"], e))
        known[g["id"]] = g["bytes"]
    return wrong


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash")
    p.add_argument("--host")
    p.add_argument("--count", type=int, default=24)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--out")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    b = Bench(args)
    sim = Console(find_port(SIM_VID), "simulator")
    was = sim.cmd("status")
    for line in ("ecu me442", "bitrate 250", "ack on", "resend on"):  # alone on the bus with the ECU
        sim.cmd(line)
    listener = Listener(b.port)
    wrong = drives = 0
    try:
        b.dash.call("POST", "/api/profiles/active", {"id": "me442"})
        screen = json.loads(json.dumps(b.screen))
        for v in screen["values"]:
            v.pop("alerts", None)
            if v["key"] in ALERTS:
                v["alerts"] = ALERTS[v["key"]]
        # A startup animation plays before the values, for as long as somebody chose; after a dip of the voltage it is left out.
        screen["startup"] = {"animation": "off"}
        b.dash.call("PUT", "/api/screen", screen)
        listener.start()
        time.sleep(1)
        listener.write("bsay on")
        rnd = random.Random(args.seed)
        mixes = [(f, s, o) for f in ("dashboard", "ecu", "both") for s in ("nothing", "gap", "noise", "restart") for o in ("says so", "at once")]
        known, slowest, true_until = {}, {}, 0
        logs_of(b.dash, known)
        sim.cmd("stop")
        time.sleep(3)
        while drives < args.count:
            if drives % len(mixes) == 0:
                rnd.shuffle(mixes)
            first, starter, off = mixes[drives % len(mixes)]
            drive = Drive(sim, listener)
            t0 = time.time()
            took, gone = drive.go(first, starter, off, rnd)
            problems = list(drive.late)
            for at, m in listener.since(t0, r"\[say\] alarm (.*) at \d+"):
                true = m.group(1) == "No CAN data" and (off == "at once" and at >= gone or starter == "noise" and at < gone)
                if not true:
                    problems.append("alarm '%s' %.1f s after the drive began%s" % (m.group(1), at - t0, "" if at < gone else ", %.1f s after switching off" % (at - gone)))
            if listener.since(t0, r"Guru Meditation|abort\(\)|\[boot\].*(panic|watchdog)"):
                problems.append("it restarted by itself")
            for what, s in took.items():
                key = (what, "restart" if first != "dashboard" and what == "ignition" or starter == "restart" and what == "starter" else "messages")
                slowest[key] = max(slowest.get(key, 0), s or 99)
            drives += 1
            if drives % 3 == 0 or drives == args.count:  # it needs the network, which takes a moment after a restart
                for _ in range(60):
                    try:
                        problems += logs_of(b.dash, known)
                        break
                    except (OSError, ValueError):
                        time.sleep(0.5)
                else:
                    problems.append("the page does not answer")
            wrong += bool(problems)
            print("%s  drive %d: %s first, starter: %s, off: %s, values after %s%s" % (
                "FAIL" if problems else "ok  ", drives, first, starter, off, ", ".join("%.2f s" % s for s in took.values() if s), "".join("\n      " + x for x in problems)))
            if args.out:
                with open(args.out, "a", encoding="utf-8") as f:
                    f.write(json.dumps({"drive": drives, "mix": [first, starter, off], "took": took, "problems": problems}) + "\n")
        for (what, how), s in sorted(slowest.items()):
            print("      slowest at %s, %s: %.2f s" % (what, "after a restart" if how == "restart" else "messages back", s))
    finally:
        try:
            listener.write("bsay off")
            time.sleep(0.5)
        except (serial.SerialException, OSError, AttributeError):
            pass
        listener.stop = True
        listener.join(2)
        m = re.search(r"scenario (\w+)", was)
        for line in ("resend off", "start", "scenario " + (m.group(1) if m and m.group(1) != "fixed" else "drive")):
            sim.cmd(line)
        time.sleep(8)
        whole = b.put_back()
    report(not wrong and whole, "drive: %d drives, %d with something wrong" % (drives, wrong))
    sys.exit(1 if wrong or not whole else 0)


if __name__ == "__main__":
    main()
