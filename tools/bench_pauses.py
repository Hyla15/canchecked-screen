#!/usr/bin/env python3
"""Where the longest pauses of the screen come from: going to another page, storing something, and both at the same time.

Needs the simulator and firmware with the bench hooks (tools/bench_hooks/README.md). The console is only open in between, as it takes time of
the display's core. The settings and pictures that were on the dashboard are put back.

  python tools/bench_pauses.py [--count 12]
"""

import argparse
import random
import sys
import threading
import time
import urllib.error

from bench import report
from bench_long import Day
from bench_logs import Bed
from bench_power import Bench
from bench_speed import Board


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash")
    p.add_argument("--host")
    p.add_argument("--count", type=int, default=12, help="of each kind")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    b = Bench(args)
    bed = Bed(b)
    day = Day(bed, random.Random(3), args)

    def rounds():
        with Board(args) as c:
            return c.rounds()

    refused = [0]

    def turn():
        day.page = (day.page + 1) % len(day.cfg["pages"])
        try:
            day.d.call("POST", "/api/page", {"index": day.page})
        except urllib.error.HTTPError:
            refused[0] += 1

    def store(kind, n):
        {"picture": day.file_picture, "profile": day.file_profile, "settings": day.file_settings}[kind](n)

    def both(kind, n):
        other = threading.Thread(target=store, args=(kind, n))
        other.start()
        while other.is_alive():
            turn()
            time.sleep(0.8)
        other.join()

    kinds = {"nothing": lambda n: time.sleep(3), "another page": lambda n: turn()}
    for k in ("picture", "profile", "settings"):
        kinds["a " + k if k != "settings" else k] = lambda n, k=k: store(k, n)
        kinds[("a " + k if k != "settings" else k) + ", and other pages meanwhile"] = lambda n, k=k: both(k, n)
    try:
        day.configure()
        day.set()
        time.sleep(5)
        for name, what in kinds.items():
            got = []
            for n in range(1, args.count + 1):
                rounds()
                what(n)
                time.sleep(1.5)
                got.append(rounds().get("apart_max") or 0)
            got.sort()
            print("%-38s longest pause: half %4.0f ms, most %4.0f ms   (%s)%s" % (
                name, got[len(got) // 2], got[-1], " ".join("%.0f" % g for g in got), "".join("\n  " + w for w in day.wrong)))
            day.wrong = []
        report(not refused[0], "pauses: %d times another page was refused" % refused[0])
    finally:
        bed.close()
        b.put_back()


if __name__ == "__main__":
    main()
