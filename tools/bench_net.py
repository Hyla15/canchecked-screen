#!/usr/bin/env python3
"""Networks that come, go and change, on the real dashboard: the bench simulator's board plays the router, or a phone.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_net.py [case ...] [--count 5]

As router (the dashboard has two test networks on its list): join, gone (away and back), again (starts again at once), password (a wrong one, then the right one),
channel (another one), address (another range, and the one of the dashboard itself), two (the other network of the list), weak.
As a phone on the dashboard's own Wi-Fi: phone (join, open the page, walk away, come back), busy (requests one after the other while
the screen runs), off (the own Wi-Fi goes off by itself, but not while it is used; takes 25 minutes).

IT REPLACES THE DASHBOARD'S WI-FI SETTINGS, with test names and passwords. It cannot put a password back that it does not know: write the storage
of the backup back afterwards. The simulator's board has to have the program of tools/bench_net (`pio run -d tools/bench_net -t upload
--upload-port <its port>`); flash the simulator again at the end. The dashboard needs firmware with tools/bench_hooks. Everything goes
over the two serial ports, as this PC is on neither network.
"""

import argparse
import json
import re
import sys
import time

import bench
from bench import DASH_VID, SIM_VID, find_port, report
from bench_drive import Listener

A, B, KEY = "Bench router A", "Bench router B", "bench-test-key"
OWN, OWN_KEY = "Bench dashboard", "bench-own-key"
# The names go over the console of the other board as one word.
A, B, OWN = (x.replace(" ", "_") for x in (A, B, OWN))


class Net:
    def __init__(self, args):
        self.count = args.count
        self.dash = Listener(args.dash or find_port(DASH_VID))
        self.dash.start()
        self.other = bench.serial.Serial()
        self.other.port, self.other.baudrate, self.other.timeout, self.other.dtr, self.other.rts = args.sim or find_port(SIM_VID), 115200, 0.05, False, False
        self.other.open()
        time.sleep(1.5)

    def tell(self, line, timeout=30):
        """A command for the other board; its answer. Its last line is "ok" or "failed: ..."."""
        self.other.reset_input_buffer()
        self.other.write((line + "\n").encode())
        text, end = "", time.time() + timeout
        while time.time() < end:
            text += self.other.read(4096).decode("utf-8", "replace").replace("\r", "")
            if re.search(r"^(ok|failed.*)$", text, re.M):
                return text.strip()
        return text + "failed: no answer"

    def router(self, name=A, key=KEY, channel=6, n=50):
        """Starts a network, also when there was one. The time from which it can be joined."""
        t = time.time()
        text = self.tell("ap %s %s %d %d" % (name, key, channel, n))
        if not text.endswith("ok"):
            sys.exit("The other board does not start a network: " + text)
        return t

    def off(self):
        t = time.time()  # the dashboard can notice before the other board has answered
        self.tell("ap off")
        return t

    def cut(self):
        """The power of the router goes for a moment: no goodbye."""
        self.other.rts = True
        time.sleep(0.1)
        self.other.rts = False
        for _ in range(20):
            time.sleep(0.2)
            if self.tell("status", 0.3).endswith("ok"):
                return
        sys.exit("The other board does not come back after a reset")

    def put(self, path, cfg, method="bput"):
        """A request that the dashboard does to itself: this PC cannot reach it."""
        t = time.time()
        data = json.dumps(cfg, separators=(",", ":")).encode()
        self.dash.write("bclear")
        for i in range(0, len(data), 90):
            self.dash.write("b+ " + data[i:i + 90].hex())
            time.sleep(0.05)
        self.dash.write("%s %s" % (method, path))
        if self.dash.wait(t, r"\[end 200", 15) is None:
            sys.exit("The dashboard refused %s: %s" % (path, [m.string for _, m in self.dash.since(t, r".*")][-4:]))
        return time.time()

    def own(self, minutes=10, networks=()):
        return self.put("/api/wifi", {"ap": {"ssid": OWN, "password": OWN_KEY, "mode": "timeout", "minutes": minutes},
                               "sta": {"enabled": bool(networks), "networks": [{"ssid": x, "password": KEY} for x in networks]}})

    def alone(self, minutes=10):
        """No network but the dashboard's own, right after a start: it goes off so many minutes after that."""
        self.off()
        self.own(minutes=minutes)
        t = time.time()
        self.dash.write("reboot")
        if self.dash.wait(t, r"\[wifi\] access point '%s'" % OWN, 30) is None:
            sys.exit("The dashboard does not start its own Wi-Fi: %s" % self.said(t, r".*(wifi|boot).*")[-5:])
        time.sleep(4)

    def joined(self, since, timeout, name=A):
        """Seconds until the dashboard says that it joined; None: not in time."""
        at = self.dash.wait(since, r"\[wifi\] joined '%s' as ([\d.]+)" % name, timeout)
        return None if at is None else at - since

    def said(self, since, pattern):
        return [m.group(0) for _, m in self.dash.since(since, pattern)]


def secs(t):
    return "never" if t is None else "%.1f s" % t


def times(took, limit, what):
    known = sorted(t for t in took if t is not None)
    report(len(known) == len(took) and known[-1] <= limit, "net: %s, %d times: half within %s, slowest %s (limit %d s)" % (
        what, len(took), secs(known[len(known) // 2] if known else None), "never" if len(known) < len(took) else secs(known[-1]), limit))


def begin(n, networks=(A,), **router):
    """A router, and the dashboard that joins it: seconds that it took. It says nothing when it is on that network already, so
    first it gets a list with another one."""
    n.off()
    n.own(networks=[B + "_not_there"])
    time.sleep(1.5)
    n.router(**router)
    time.sleep(1)
    return n.joined(n.own(networks=list(networks)), 45)


def case_join(n):
    n.off()
    took = []
    for _ in range(n.count):
        n.router()
        time.sleep(1)
        n.own(networks=[B])  # off the list, so that it starts from nothing
        time.sleep(1.5)
        n.own(networks=[A])
        took.append(n.joined(time.time(), 45))
    times(took, 15, "a network that is added")


def case_gone(n):
    if begin(n) is None:
        return report(False, "net: gone: not joined at all")
    lost, back = [], []
    for i in range(n.count):
        t = n.off()
        at = n.dash.wait(t, r"\[wifi\] lost '", 30)
        lost.append(None if at is None else at - t)
        time.sleep((3, 12, 45)[i % 3])
        back.append(n.joined(n.router(), 60))
    times(lost, 15, "the router is switched off: it notices")
    times(back, 30, "the router is back after 3, 12 or 45 s: joined again")


def case_again(n):
    """The router starts again at once, on the same channel: its beacons hardly stop, so the radio does not always notice."""
    if begin(n) is None:
        return report(False, "net: again: not joined at all")
    for what, before in (("starts again at once", lambda: None), ("is without power for a second", n.cut)):
        took = []
        for i in range(n.count):
            time.sleep((0, 3, 8, 25, 61)[i % 5])  # after it joined
            t = time.time()
            before()
            n.router()
            took.append(n.joined(t, 100))
            print("      %s, %s s after it joined: %s" % (what, (0, 3, 8, 25, 61)[i % 5], secs(took[-1])))
        times(took, 75, "the router %s: joined again" % what)


def case_password(n):
    n.off()
    n.own(networks=[B + "_not_there"])
    time.sleep(1.5)
    n.router(key="another-password")
    t = time.time()
    n.own(networks=[A])
    at = n.dash.wait(t, r"refused the login \d+ times. Check the password", 60)
    report(at is not None, "net: a wrong password is said after %s" % secs(at and at - t))
    report(n.joined(n.router(), 45) is not None, "net: joined once the router has the password of the dashboard")


def case_channel(n):
    begin(n, channel=1)
    took = [n.joined(n.router(channel=c), 100) for c in (11, 1, 6, 11, 3)[:max(3, n.count)]]
    times(took, 90, "the router moves to another channel")


def case_address(n):
    begin(n)
    t = n.router(n=77)
    report(n.joined(t, 100) is not None and "192.168.77." in str(n.said(t, r"joined '.*")), "net: another range of addresses: %s" % n.said(t, r"joined '.*"))
    t = n.router(n=4)
    at = n.dash.wait(t, r"uses the same addresses as the dashboard's own Wi-Fi", 100)
    report(at is not None, "net: a router with the dashboard's own addresses is refused, and it says so (%s)" % secs(at and at - t))


def case_two(n):
    begin(n, networks=(A, B))
    took = []
    for name in (B, A, B, A):
        took.append(n.joined(n.router(name), 90, name))
    times(took, 60, "the router becomes the other network of the list")


def case_weak(n):
    n.off()
    n.own(networks=[B + "_not_there"])
    time.sleep(1.5)
    n.router()
    n.tell("power 2")
    t = n.own(networks=[A])
    took = n.joined(t, 60)
    time.sleep(20)
    report(took is not None and not n.said(t, r"\[wifi\] lost"), "net: a weak signal: joined after %s, still there 20 s later" % secs(took))
    n.tell("power 19")


def on_own(n):
    """The other board as a phone on the dashboard's own Wi-Fi: how long joining took."""
    text = n.tell("sta %s %s" % (OWN, OWN_KEY))
    m = re.search(r"joined in (\d+) ms", text)
    return int(m.group(1)) / 1000 if m else None


def case_phone(n):
    n.dash.write("bopen off")  # with that a measuring build answers to every name; do it again afterwards
    n.alone()
    took, wrong = [], []
    for _ in range(n.count):
        took.append(on_own(n))
        for path in ("/", "/api/info", "/api/screen", "/generate_204 connectivitycheck.gstatic.com"):  # the last: Android's own check
            text = n.tell("get " + path)
            if not re.search(r"answer 302" if "204" in path else r"answer 200", text):  # sent on to the page
                wrong.append("%s: %s" % (path, text[-120:]))
        n.tell("sta off")
        time.sleep(3)
    times(took, 12, "a phone joins the own Wi-Fi, walks away and comes back")
    report(not wrong, "net: the page opens every time %s" % wrong[:3])


def case_busy(n):
    n.alone()
    on_own(n)
    n.dash.write("brounds")
    for path, seconds in (("/api/info", 15), ("/", 15), ("/api/background/2", 25)):
        t = time.time()
        text = n.tell("loop %d %s" % (seconds, path), seconds + 30)
        n.dash.write("brounds")
        time.sleep(0.7)
        m = re.search(r"asked (\d+) times, (\d+) failed", text)
        report(bool(m) and int(m.group(1)) > 0 and m.group(2) == "0", "net: %s: %s" % (path, text.split("\n")[0]))
        print("      the screen meanwhile: %s" % (n.said(t, r"\[rounds\].*") or ["?"])[-1][:230])
    n.dash.write("stats")
    time.sleep(1)
    print("      " + "; ".join(n.said(time.time() - 1.5, r"Frames:.*|Heap:.*")))
    n.tell("sta off")


def case_off(n):
    n.alone(minutes=1)
    t = time.time()
    on_own(n)
    held = n.tell("loop 200 /api/background/2", 260)
    report(not n.said(t, r"access point off"), "net: the own Wi-Fi stays on while a phone downloads, long after its time: %s" % held.split("\n")[0])
    n.tell("sta off")
    t = time.time()
    at = n.dash.wait(t, r"access point off", 16 * 60)
    report(at is not None and at - t > 9 * 60, "net: it goes off %s after the phone left (ten minutes)" % secs(at and at - t))


CASES = {k[5:]: f for k, f in list(globals().items()) if k.startswith("case_")}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cases", nargs="*", help=", ".join(CASES))
    p.add_argument("--count", type=int, default=5)
    p.add_argument("--log", help="a file for all that the dashboard says")
    p.add_argument("--dash")
    p.add_argument("--sim")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    n = Net(args)
    try:
        for name in args.cases or [c for c in CASES if c != "off"]:
            CASES[name](n)
    finally:
        n.tell("ap off")
        n.tell("sta off")
        n.dash.stop = True
        if args.log:
            with open(args.log, "w", encoding="utf-8") as f:
                f.writelines("%s.%03d %s\n" % (time.strftime("%H:%M:%S", time.localtime(at)), at % 1 * 1000, text) for at, text in n.dash.said)
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
