#!/usr/bin/env python3
"""The dashboard's web server under trouble: many requests at once, half of one, a slow phone, connections that stay open.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_web.py [case ...] [--seconds 10]

During each case an ordinary request is made four times a second, and its answers are timed; the console says before and after
what the screen and the CAN bus noticed. The cases with an upload or a file need the page open for this PC (firmware
with tools/bench_hooks: `bopen`), or its password in DASH_PASSWORD: they write place 32 of the pictures and remove it again.
"""

import argparse
import hashlib
import itertools
import json
import socket
import sys
import threading
import time
import urllib.error
import urllib.request

import bench
from bench_power import PLACE, animation

FILE = "/api/background/" + PLACE


class Load:
    def __init__(self, b, args):
        self.b, self.host, self.seconds = b, b.dash.host, args.seconds
        self.stop = threading.Event()
        self.open = []

    def connect(self, timeout=5):
        s = socket.create_connection((self.host, 80), timeout=timeout)
        self.open.append(s)
        return s

    def threads(self, n, work):
        out = [threading.Thread(target=self.quietly, args=(work,), daemon=True) for _ in range(n)]
        for t in out:
            t.start()

    def quietly(self, work):
        while not self.stop.is_set():
            try:
                work()
            except OSError:
                time.sleep(0.1)

    def coded(self, method, path, length, content):
        """The head of a request of a browser that has logged in (docs/web-api.md, Security)."""
        d = self.b.dash
        d.get("/api/device")  # there is a session, when it needs one
        if not d.session:
            ctype = "" if method == "GET" else "Content-Type: application/octet-stream\r\n"
            return ("%s %s HTTP/1.1\r\nHost: %s\r\n%sContent-Length: %d\r\n\r\n" % (method, path, self.host, ctype, length)).encode()
        sid, key, numbers = d.session
        n = next(numbers)
        ctype = "" if method == "GET" else "application/octet-stream"
        code = bench.hmac_hex(key, "\n".join([method, path, ctype, str(n), content]))
        return ("%s %s HTTP/1.1\r\nHost: %s\r\n%sContent-Length: %d\r\nX-Dash-Code: %s.%d.%s.%s\r\n\r\n" % (
            method, path, self.host, "Content-Type: %s\r\n" % ctype if ctype else "", length, sid, n, content, code)).encode()

    def done(self):
        self.stop.set()
        for s in self.open:
            try:
                s.close()
            except OSError:
                pass


# --- the cases: each starts its trouble and returns ------------------------------------------------------------

def many(l):
    page = l.b.dash.page_files()
    files = itertools.cycle(["/", page + "/js/app.js", page + "/css/app.css", page + "/js/ui.js", "/api/info", page + "/js/api.js"])
    l.threads(12, lambda: urllib.request.urlopen("http://%s%s" % (l.host, next(files)), timeout=10).read())


def reconnect(l):
    l.threads(6, lambda: socket.create_connection((l.host, 80), timeout=3).close())


def half_head(l):
    for _ in range(4):
        l.connect().sendall(b"GET / HTTP/1.1\r\nHost: dash")


def slow_head(l):
    s = l.connect()
    s.sendall(b"GET / HTTP/1.1\r\nX-Slow: ")
    drip(l, s)


def drip(l, s):
    def work():
        s.sendall(b"a")
        time.sleep(1)
    l.threads(1, work)


def slow_content(l):
    """What anybody may ask on a network where the page is open: logging in, a byte a second."""
    s = l.connect()
    s.sendall(("POST /api/login HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\nContent-Length: 500\r\n\r\n" % l.host).encode())
    drip(l, s)


def slow_frame(l):
    """A message over the WebSocket, a byte a second."""
    s = l.connect()
    s.sendall(("GET /ws HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: MDEyMzQ1Njc4OWFiY2RlZg==\r\nSec-WebSocket-Version: 13\r\n\r\n" % l.host).encode())
    s.recv(500)
    s.sendall(bytes((0x81, 0x80 | 126, 0, 200, 0, 0, 0, 0)))
    drip(l, s)


def nothing_said(l):
    for _ in range(14):
        l.connect()


def half_upload(l):
    data = animation(1, 200, 10)
    s = l.connect()
    s.sendall(l.coded("PUT", FILE, len(data), hashlib.sha256(data).hexdigest()) + data[:len(data) // 3])


def slow_reader(l):
    head = l.coded("GET", FILE, 0, hashlib.sha256(b"").hexdigest())
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    s.settimeout(5)
    s.connect((l.host, 80))
    l.open.append(s)
    s.sendall(head)

    def work():
        if not s.recv(2048):
            time.sleep(1)
        time.sleep(0.5)
    l.threads(1, work)


def deaf_live(l):
    """Four live connections, of which two do not read."""
    key = l.b.dash.get("/api/info").get("live")

    def listen(reads):
        for _ in bench.ws_messages(l.host, 5, key):
            if l.stop.is_set():
                return
            if not reads:
                l.stop.wait(l.seconds)
    for reads in (True, True, False, False):
        l.threads(1, lambda reads=reads: listen(reads))


CASES = {"many": many, "reconnect": reconnect, "nothing-said": nothing_said, "half-head": half_head, "slow-head": slow_head,
         "slow-content": slow_content, "slow-frame": slow_frame,
         "deaf-live": deaf_live, "half-upload": half_upload, "slow-reader": slow_reader}
WITH_LOGIN = ("half-upload", "slow-reader")


def timed(host, timeout=40):
    t0 = time.time()
    urllib.request.urlopen("http://%s/api/info" % host, timeout=timeout).read()
    return time.time() - t0


def run(b, name, args):
    load = Load(b, args)
    before = b.dash_stats()
    took, failed = [], 0
    try:
        CASES[name](load)
        end = time.time() + args.seconds
        while time.time() < end:
            try:
                took.append(timed(load.host))
            except OSError:
                failed += 1
            time.sleep(0.25)
    finally:
        load.done()
    time.sleep(1)
    after_it = None
    for _ in range(40):
        try:
            after_it = timed(load.host, 5)
            break
        except OSError:
            time.sleep(0.5)
    after = b.dash_stats()
    took.sort()
    bench.report(after["uptime"] > before["uptime"] and after["drops"] == before["drops"] and after_it is not None and
                 took and took[-1] <= args.limit and not failed,
                 "web: %-13s %3d ordinary answers, half within %.2f s, slowest %.1f s, %d failed; after it %s; CAN dropped %d, "
                 "display pause %d ms, memory low %d" % (
                     name, len(took), took[len(took) // 2] if took else 99, took[-1] if took else 99, failed,
                     "%.2f s" % after_it if after_it is not None else "no answer", after["drops"] - before["drops"],
                     after["pause_display"], after["heap_min"]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cases", nargs="*", help=", ".join(CASES))
    p.add_argument("--dash")
    p.add_argument("--sim")
    p.add_argument("--host")
    p.add_argument("--seconds", type=int, default=10)
    p.add_argument("--limit", type=float, default=15, help="the longest that an ordinary answer may take (s)")
    args = p.parse_args()
    args.cmd = args.key = None  # what bench.py's own commands have
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    b = bench.Bench(args)
    try:
        b.dash.get("/api/device")
        opened = True
    except urllib.error.HTTPError:
        opened = False
    names = args.cases or [c for c in CASES if opened or c not in WITH_LOGIN]
    if opened:
        b.dash.raw("PUT", FILE, animation(1, 200, 10), 60)
    try:
        for name in names:
            run(b, name, args)
    finally:
        if opened:
            b.dash.call("DELETE", FILE)
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
