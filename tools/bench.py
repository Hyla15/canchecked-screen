#!/usr/bin/env python3
"""Bench tests of the dashboard with the bench simulator (docs/simulator.md, "Bench test list").

Drives both serial consoles (found by their USB vendor id, opened without resetting the boards)
and reads the dashboard's web API and live WebSocket on the network. Run it with PlatformIO's
Python, which has pyserial:

    C:\\pio\\penv\\Scripts\\python.exe tools/bench.py <command> [options]

Commands (each prints PASS or FAIL lines and exits 1 when something failed):
    status                 both consoles' status
    errors                 bus errors on both sides while the simulator sends, per interval
    compare                the simulator's values against the dashboard's live values
    edges                  each channel at the ends of its signal's range, and beyond (clamped)
    flags                  every bit of the bit-mask channels
    skip                   each message left out: its values go stale, and come back
    noise                  IDs that are not in the DBC show up in the sniffer
    bitrate                a wrong fixed bitrate, and auto-detection (needs a bench_* profile)
    boot                   restart the dashboard while the simulator sends: what the bus sees
    soak                   a long run: counters, memory and restarts once a minute, as CSV;
                           with --load also the web page, pages, profiles and update checks at work
    stress                 CAN started again hundreds of times on both boards, with failed starts
    canlimit               CAN starts that keep failing: one restart after 30 s, the next after 10 min
    recover                the bus goes silent, is disturbed or gets another bitrate, or the dashboard restarts, over and
                           over: how soon frames come in again (needs a profile that finds its bitrate itself)
    full                   a bus that is as full as it can be, at every bitrate: does every message arrive, and as it was
                           sent, also while two browsers read (needs a profile that finds its bitrate itself)
    buffer                 the CAN interrupt comes late over and over on a full bus: is what comes in what was sent? (needs
                           firmware with tools/bench_hooks)
    repeats                an ECU that is alone with the dashboard, after trouble: it repeats one old frame while nobody
                           acknowledges, and that old value may not stay on the screen
    all                    compare, edges, flags, skip and noise for the ECU on the bus

The simulator must play the ECU of the dashboard's active profile, at its bitrate.
"""

import argparse
import base64
import csv
import gzip
import hashlib
import hmac
import itertools
import json
import math
import os
import random
import re
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

import serial
from serial.tools import list_ports

DASH_VID = 0x303A  # ESP32-S3 native USB
SIM_VID = 0x1A86   # CH9102 on the ESP32 Mini

FAILURES = []


def report(ok, text):
    print(("PASS  " if ok else "FAIL  ") + text)
    if not ok:
        FAILURES.append(text)
    return ok


# --- serial consoles -------------------------------------------------------------------------

def find_port(vid):
    for p in list_ports.comports():
        if p.vid == vid:
            return p.device
    return None


class Console:
    """A board's console. Opened with DTR and RTS low, so opening it does not reset the board."""

    def __init__(self, port, name):
        self.port = port
        self.name = name
        self.ser = None
        self.open()

    def open(self, attempts=1):
        for i in range(attempts):
            try:
                s = serial.Serial()
                s.port = self.port
                s.baudrate = 115200
                s.timeout = 0.05
                s.dtr = False
                s.rts = False
                s.open()
                self.ser = s
                return True
            except (serial.SerialException, OSError):
                if i + 1 == attempts:
                    raise
                time.sleep(0.5)
        return False

    def close(self):
        if self.ser:
            try:
                self.ser.close()
            except (serial.SerialException, OSError):
                pass
        self.ser = None

    def cmd(self, line, timeout=4.0, quiet=0.3):
        """Sends one command; returns its answer without the echo and without log lines."""
        self.ser.reset_input_buffer()
        self.ser.write((line + "\n").encode())
        buf = b""
        start = time.time()
        last = start
        while time.time() - start < timeout:
            chunk = self.ser.read(4096)
            if chunk:
                buf += chunk
                last = time.time()
            elif buf and time.time() - last > quiet:
                break
        text = buf.decode("utf-8", "replace").replace("\r", "")
        # ESP-IDF log lines ("E (7891141) esp_twai: ...") can land in the middle of a line.
        text = re.sub(r"[EWIDV] \(\d+\) [^\n]*\n", "", text)
        out = []
        echoed = False
        for ln in text.split("\n"):
            if not echoed:
                if ln.strip() == "> " + line:
                    echoed = True
                continue
            if ln.startswith("["):  # asynchronous log lines such as "[can] ..."
                continue
            out.append(ln)
        return "\n".join(out).strip("\n")


# --- dashboard web API -------------------------------------------------------------------------

def hmac_hex(key_hex, text):
    return hmac.new(bytes.fromhex(key_hex), text.encode(), hashlib.sha256).hexdigest()


class Dash:
    def __init__(self, host, key=None):
        self.host = host
        # The secret of a browser that has logged in, for another network than the dashboard's own Wi-Fi:
        # every request then needs a session and a code (docs/web-api.md, Security).
        self.key = key
        self.session = None  # (id, key, the numbers of its requests)
        self.catalog = None
        self.most = None  # seconds that any request may take, also when more is asked for

    def login(self, password):
        """Logs in with the page's password, as a browser does; gives the secret of this 'browser'."""
        c = json.loads(self.send("POST", "/api/login/challenge", b"", 20))
        hashed = hashlib.pbkdf2_hmac("sha256", password.encode(), c["salt"].encode(), c["rounds"]).hex()
        proof = {"challenge": c["challenge"], "proof": hmac_hex(hashed, "mx5dash login\n" + c["challenge"])}
        devices = json.loads(self.send("POST", "/api/login", json.dumps(proof).encode(), 20))["devices"]
        self.key = hmac_hex(hashed, "mx5dash device\n" + devices)
        return self.key

    def page_files(self):
        """What the address of the web page's files begins with: a fingerprint of the page, or nothing in older firmware."""
        page = self.raw("GET", "/")
        if page[:2] == b"\x1f\x8b":
            page = gzip.decompress(page)
        return re.search(r'src="([^"]*)/js/app\.js"', page.decode()).group(1)

    def raw(self, method, path, data=None, timeout=20):
        """The answer's bytes; `data` is sent as it is."""
        try:
            return self.send(method, path, data, timeout)
        except urllib.error.HTTPError as e:
            if e.code != 401 or not self.key:
                raise
            challenge = json.loads(e.read())["challenge"]
        # Nothing was done with it yet: once more, in a session.
        body = {"challenge": challenge, "proof": hmac_hex(self.key, "mx5dash session\n" + challenge)}
        self.session = None
        sid = json.loads(self.send("POST", "/api/session", json.dumps(body).encode(), timeout))["session"]
        self.session = (sid, hmac_hex(self.key, "mx5dash key\n%s\n%s" % (challenge, sid)), itertools.count(1))
        return self.send(method, path, data, timeout)

    def send(self, method, path, data, timeout):
        req = urllib.request.Request("http://%s%s" % (self.host, path), data=data, method=method)
        ctype = "" if method == "GET" else "application/json"  # the dashboard refuses others
        if ctype:
            req.add_header("Content-Type", ctype)
        if self.session:
            sid, key, numbers = self.session
            n = next(numbers)
            content = hashlib.sha256(data or b"").hexdigest()
            code = hmac_hex(key, "\n".join([method, path, ctype, str(n), content]))
            req.add_header("X-Dash-Code", "%s.%d.%s.%s" % (sid, n, content, code))
        with urllib.request.urlopen(req, timeout=min(timeout, self.most or timeout)) as r:
            return r.read()

    def call(self, method, path, body=None, timeout=20):
        raw = self.raw(method, path, None if body is None else json.dumps(body).encode(), timeout)
        return json.loads(raw) if raw else None

    def get(self, path):
        return self.call("GET", path)

    def load_catalog(self):
        self.catalog = self.get("/api/catalog")
        self.signals = self.get("/api/signals")
        pid = self.catalog["profile"]["id"]
        try:
            self.mapping = self.get("/api/profiles/file?id=%s&name=mapping.json" % pid)
        except Exception:
            self.mapping = {"channels": {}}
        return self.catalog

    def entry(self, key):
        for e in self.catalog["values"]:
            if e["key"] == key:
                return e
        return None

    def signal_of(self, key):
        """The signal behind a catalog value and its unit conversion: (message, signal, convert)."""
        e = self.entry(key)
        if not e or "msg" not in e:
            return None, None, None
        for m in self.signals.get("messages", []):
            if m["id"] == e["msg"] and bool(m.get("ext")) == bool(e.get("ext")):
                for s in m["signals"]:
                    if s["name"] == e["signal"]:
                        conv = (self.mapping.get("channels", {}).get(key) or {}).get("convert")
                        return m, s, conv
        return None, None, None

    def live(self, timeout=5.0):
        """One live message from the WebSocket (docs/web-api.md), with the values by key."""
        msg = self.ws_live(timeout)
        if self.catalog is None or msg.get("pg") != self.catalog.get("pg"):
            self.load_catalog()
        keys = [e["key"] for e in self.catalog["values"]]
        msg["values"] = dict(zip(keys, msg.get("v", [])))
        return msg

    def ws_live(self, timeout=5.0):
        """The first live message from /ws."""
        deadline = time.time() + timeout
        for msg in self.ws_messages(timeout):
            if msg.get("t") == "live":
                return msg
            if time.time() > deadline:
                break
        raise IOError("no live message in %.0f s" % timeout)

    def ws_messages(self, timeout=5.0):
        """The messages of /ws, after giving the live key that the dashboard wants first."""
        return ws_messages(self.host, timeout, self.get("/api/info").get("live"))


def ws_text(text):
    """A short text (below 126 bytes) as a frame from a client, which must be masked."""
    data = text.encode()
    mask = os.urandom(4)
    return bytes([0x81, 0x80 | len(data)]) + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(data))


def ws_messages(host, timeout=5.0, live_key=None):
    """A minimal WebSocket client: connects to /ws, sends the live key and yields the messages,
    until the caller stops; IOError when nothing comes for `timeout` seconds or the connection
    closes."""
    sock = socket.create_connection((host, 80), timeout=timeout)
    try:
        key = base64.b64encode(os.urandom(16)).decode()
        sock.sendall(("GET /ws HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % (host, key)).encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = sock.recv(4096)
            if not chunk:
                raise IOError("the WebSocket handshake failed")
            buf += chunk
        head, buf = buf.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise IOError("no WebSocket: " + head.split(b"\r\n")[0].decode())
        if live_key:
            sock.sendall(ws_text(json.dumps({"t": "key", "key": live_key})))

        def take(n):
            nonlocal buf
            while len(buf) < n:
                chunk = sock.recv(4096)
                if not chunk:
                    raise IOError("the WebSocket closed")
                buf += chunk
            out, buf = buf[:n], buf[n:]
            return out

        while True:
            b0, b1 = take(2)
            n = b1 & 0x7F
            if n == 126:
                n = struct.unpack(">H", take(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", take(8))[0]
            mask = take(4) if b1 & 0x80 else None
            payload = take(n)
            if mask:
                payload = bytes(c ^ mask[i % 4] for i, c in enumerate(payload))
            if b0 & 0x0F == 1:
                yield json.loads(payload)
            elif b0 & 0x0F == 8:
                raise IOError("the WebSocket closed")
    finally:
        sock.close()


# --- parsing the consoles ----------------------------------------------------------------------

KINDS = ["bit", "stuff", "form", "CRC", "ACK", "other"]


def num(pattern, text, default=None, cast=int):
    m = re.search(pattern, text, re.M)
    return cast(m.group(1)) if m else default


def kinds(text):
    return {k: num(r"\b%s (\d+)" % k, text, 0) for k in KINDS}


def parse_dash_stats(text):
    errors_line = re.search(r"^Errors:.*$", text, re.M)
    return {
        "uptime": num(r"^Uptime:\s+([\d.]+) s", text, 0.0, float),
        "state": num(r"^CAN:\s+(\w[\w-]*)", text, "?", str),
        "kbps": num(r"^CAN:\s+[\w-]+, (\d+) kbit/s", text, 0),
        "listen_only": bool(re.search(r"^CAN:.*listen-only", text, re.M)),
        "controller": num(r"controller ([\w-]+)", text, "?", str),
        "rx": num(r"^Frames:\s+(\d+) received", text, 0),
        "drops": num(r"(\d+) dropped \(RX queue full\)", text, 0),
        "errors": num(r"^Errors:\s+(\d+)", text, 0),
        "kinds": kinds(errors_line.group(0)) if errors_line else {k: 0 for k in KINDS},
        "tec": num(r"TEC (\d+)", text, 0),
        "rec": num(r"REC (\d+)", text, 0),
        "timing": num(r"^Bus:.*?; (.*)$", text, "", str),
        "heap": num(r"internal (\d+) free", text, 0),
        "heap_min": num(r"internal \d+ free \(min (\d+)\)", text, 0),
        "start_failures": num(r"(\d+) failed starts of the controller", text, 0),
        "pause_can": num(r"^Tasks:\s+longest pause can (\d+) ms", text, 0),
        "pause_display": num(r"^Tasks:.*?, display (\d+) ms", text, 0),
    }


def parse_sim_status(text):
    bus_line = re.search(r"^Bus:.*$", text, re.M)
    return {
        "sending": bool(re.search(r"^Sending:\s+\d+ frames/s", text, re.M)),
        "fps": num(r"^Sending:\s+(\d+) frames/s", text, 0),
        "load": num(r"bus load up to (\d+) %", text, 0),
        "kbps": num(r"^CAN:\s+(\d+) kbit/s", text, 0),
        "sent": num(r"^Frames:\s+(\d+) sent", text, 0),
        "failed": num(r"(\d+) failed, \d+ not queued", text, 0),
        "queue_full": num(r"(\d+) not queued", text, 0),
        "state": num(r"^Bus:\s+([\w-]+)", text, "?", str),
        "tec": num(r"TEC (\d+)", text, 0),
        "rec": num(r"REC (\d+)", text, 0),
        "errors": num(r"; errors (\d+)", text, 0),
        "kinds": kinds(bus_line.group(0)) if bus_line else {k: 0 for k in KINDS},
        "bus_offs": num(r"bus-off (\d+) times", text, 0),
        "ecu": num(r"^ECU:\s+(\S+)", text, "?", str),
        "scenario": num(r"^Scenario:\s+(\w+)", text, "?", str),
        "timing": num(r"^Timing:\s+(.*)$", text, "", str),
    }


def parse_codes(text):
    """The `errors` list of either console: {code: (count, description)}."""
    return {int(m.group(2), 16): (int(m.group(1)), "0x" + m.group(2) + m.group(3))
            for m in re.finditer(r"^\s+(\d+)\s+0x([0-9A-F]{2})(.*)$", text, re.M)}


def codes_delta(before, after):
    """The codes counted between two `errors` lists, most frequent first: [(count, description)]."""
    out = [(n - before.get(c, (0, ""))[0], text) for c, (n, text) in after.items()]
    return sorted([x for x in out if x[0] > 0], key=lambda x: -x[0])


def parse_sim_values(text):
    out = {}
    for m in re.finditer(r"^  (\S+)\s+(--|0x[0-9A-Fa-f]+|-?\d+(?:\.\d+)?)", text, re.M):
        v = m.group(2)
        out[m.group(1)] = None if v == "--" else int(v, 16) if v.startswith("0x") else float(v)
    return out


# --- the bench --------------------------------------------------------------------------------

CONSOLES_ONLY = ("recover",)  # commands that need no web API, and so no key


class Bench:
    def __init__(self, args):
        dash_port = args.dash or find_port(DASH_VID)
        sim_port = args.sim or find_port(SIM_VID)
        if not dash_port or not sim_port:
            sys.exit("Boards not found (dashboard VID 303A: %s, simulator VID 1A86: %s)" % (dash_port, sim_port))
        self.dash_con = Console(dash_port, "dashboard")
        self.sim_con = Console(sim_port, "simulator")
        self.dash_con.cmd("log off")  # the per-second summary would mix with the answers
        if args.cmd in CONSOLES_ONLY:
            return
        host = args.host
        deadline = time.time() + 20  # just after a restart the dashboard is still connecting
        while not host and time.time() < deadline:
            host = num(r"^Network:.* connected (\d+\.\d+\.\d+\.\d+)", self.dash_con.cmd("wifi"), None, str)
            if not host:
                time.sleep(2)
        if not host:
            sys.exit("The dashboard is not on a network ('wifi' shows no address); give --host")
        self.dash = Dash(host, args.key)
        password = os.environ.get("DASH_PASSWORD")
        if password and not args.key:
            self.dash.login(password)

    def close(self):
        try:
            self.dash_con.cmd("log summary")
        except Exception:
            pass
        self.dash_con.close()
        self.sim_con.close()

    def sim(self, line, **kw):
        return self.sim_con.cmd(line, **kw)

    def dcmd(self, line, **kw):
        return self.dash_con.cmd(line, **kw)

    def sim_status(self):
        return parse_sim_status(self.sim("status"))

    def dash_stats(self):
        return parse_dash_stats(self.dcmd("stats"))

    def ensure_sending(self):
        if not self.sim_status()["sending"]:
            self.sim("start")
            time.sleep(1.0)

    def expect_profile_matches_sim(self):
        cat = self.dash.load_catalog()
        st = self.sim_status()
        kbps = cat["profile"]["bitrate"] // 1000
        print("Dashboard profile %s (%s, %d kbit/s %s); simulator ECU %s at %d kbit/s, scenario %s" % (
            cat["profile"]["id"], cat["profile"]["name"], kbps, "auto" if cat["profile"]["autoBitrate"] else "fixed",
            st["ecu"], st["kbps"], st["scenario"]))
        if st["kbps"] != kbps:
            print("NOTE  the bitrates differ")


# --- tolerances --------------------------------------------------------------------------------

def resolution(sig, conv):
    """The smallest step of a signal in the dashboard's unit."""
    if sig is None or sig.get("type", "int") != "int":
        return 0.0
    return abs(sig["factor"] * (conv["scale"] if conv else 1.0))


def tolerance(bench, key, extra=0.0):
    e = bench.dash.entry(key)
    _, sig, conv = bench.dash.signal_of(key)
    printed = 10 ** -(e["decimals"] + 1) if e else 0.01  # both sides print decimals + 1
    return resolution(sig, conv) / 2 + printed + 1e-6 + extra


def raw_range(sig):
    """The lowest and highest number that fits in the bits of a signal."""
    n = sig["len"]
    return (-(1 << (n - 1)), (1 << (n - 1)) - 1) if sig.get("signed") else (0, (1 << n) - 1)


def physical_range(sig, conv):
    """The lowest and highest value a signal can carry, in the dashboard's unit."""
    lo, hi = raw_range(sig)
    a, b = lo * sig["factor"] + sig["offset"], hi * sig["factor"] + sig["offset"]
    if conv:
        a, b = a * conv["scale"] + conv["offset"], b * conv["scale"] + conv["offset"]
    return min(a, b), max(a, b)


def quantize(sig, conv, value):
    """What the simulator's encoder sends for `value` (dashboard unit), as the dashboard decodes it."""
    if sig is None or sig.get("type", "int") != "int":
        return value
    scale, off = (conv["scale"], conv["offset"]) if conv else (1.0, 0.0)
    dbc = (value - off) / scale
    raw = math.floor((dbc - sig["offset"]) / sig["factor"] + 0.5)  # rounded, halves up
    lo, hi = raw_range(sig)
    raw = min(max(raw, lo), hi)
    return (raw * sig["factor"] + sig["offset"]) * scale + off


def channel_keys(bench):
    """Catalog values that are channels with a signal behind them."""
    return [e["key"] for e in bench.dash.catalog["values"] if e.get("channel") and e.get("available") and "msg" in e]


# --- commands -------------------------------------------------------------------------------------

def cmd_status(bench, args):
    print("--- simulator\n" + bench.sim("status"))
    print("--- dashboard\n" + bench.dcmd("stats"))


def cmd_errors(bench, args):
    """Counts the bus errors on both sides while the simulator sends, per interval."""
    bench.expect_profile_matches_sim()
    sim_codes0 = parse_codes(bench.sim("errors"))
    dash_codes0 = parse_codes(bench.dcmd("errors"))
    writer = None
    if args.csv:
        f = open(args.csv, "w", newline="")
        writer = csv.writer(f)
        writer.writerow(["t", "phase", "sim_sent", "sim_failed", "sim_errors"] + ["sim_" + k for k in KINDS] +
                        ["sim_tec", "sim_state", "dash_rx", "dash_drops", "dash_errors"] + ["dash_" + k for k in KINDS] +
                        ["dash_tec", "dash_rec"])
    started = False
    s_first, d_first = bench.sim_status(), bench.dash_stats()
    if not s_first["sending"] and not args.no_start:
        bench.sim("start")
        started = True
    t0 = time.time()
    s_prev, d_prev = bench.sim_status(), bench.dash_stats()
    steady = {"sent": 0, "failed": 0, "sim_err": 0, "rx": 0, "dash_err": 0, "secs": 0.0}
    phase = "start" if started else "steady"
    print("     t  phase   sim: sent failed errors (kinds)            dashboard: rx errors (kinds)         sim TEC/REC state")
    while time.time() - t0 < args.seconds:
        time.sleep(args.interval)
        t = time.time() - t0
        s, d = bench.sim_status(), bench.dash_stats()
        if d["rx"] < d_prev["rx"] or d["uptime"] < d_prev["uptime"]:
            print("NOTE  the dashboard's counters started again (CAN restart or reboot)")
            d_prev = {**d, "rx": 0, "errors": 0, "drops": 0, "kinds": {k: 0 for k in KINDS}}
        ds = {k: s[k] - s_prev[k] for k in ("sent", "failed", "errors")}
        dk = {k: s["kinds"][k] - s_prev["kinds"][k] for k in KINDS}
        dd = {k: d[k] - d_prev[k] for k in ("rx", "errors", "drops")}
        ddk = {k: d["kinds"][k] - d_prev["kinds"][k] for k in KINDS}
        print("%6.1f  %-6s  %5d %4d %4d (%s)  %6d %4d (%s)  %d/%d %s" % (
            t, phase, ds["sent"], ds["failed"], ds["errors"], " ".join("%s%d" % (k[0], v) for k, v in dk.items() if v),
            dd["rx"], dd["errors"], " ".join("%s%d" % (k[0:2], v) for k, v in ddk.items() if v),
            s["tec"], s["rec"], s["state"]))
        if writer:
            writer.writerow([round(t, 1), phase, ds["sent"], ds["failed"], ds["errors"]] + [dk[k] for k in KINDS] +
                            [s["tec"], s["state"], dd["rx"], dd["drops"], dd["errors"]] + [ddk[k] for k in KINDS] +
                            [d["tec"], d["rec"]])
        if phase == "steady":
            steady["sent"] += ds["sent"]
            steady["failed"] += ds["failed"]
            steady["sim_err"] += ds["errors"]
            steady["rx"] += dd["rx"]
            steady["dash_err"] += dd["errors"]
            steady["secs"] += args.interval
        phase = "steady"
        s_prev, d_prev = s, d
    if started and not args.keep:
        bench.sim("stop")
        time.sleep(1.0)
        s, d = bench.sim_status(), bench.dash_stats()
        print("after stop: sim %+d errors, %+d failed; dashboard %+d errors" % (
            s["errors"] - s_prev["errors"], s["failed"] - s_prev["failed"], d["errors"] - d_prev["errors"]))
        # With the simulator stopped both counters stand still: every frame it sent must be there.
        # One more is fine: the frame on the wire when `stop` deleted the simulator's node, which
        # it did not count as sent.
        if d["rx"] >= d_first["rx"]:
            sent, rx = s["sent"] - s_first["sent"], d["rx"] - d_first["rx"]
            report(sent <= rx <= sent + 1, "the dashboard received every frame the simulator sent (%d of %d)" % (rx, sent))
    for name, before, after in (("simulator", sim_codes0, parse_codes(bench.sim("errors"))),
                                ("dashboard", dash_codes0, parse_codes(bench.dcmd("errors")))):
        delta = codes_delta(before, after)
        print("%s error codes in this run:%s" % (name, "".join("\n  %6d  %s" % x for x in delta) or " none"))
    attempts = steady["sent"] + steady["failed"]
    pct = 100.0 * steady["failed"] / attempts if attempts else 0.0
    per_min = 60.0 / steady["secs"] if steady["secs"] else 0.0
    print("steady %.0f s: %d sent, %d failed (%.3f %%), sim errors %d; dashboard rx %d, errors %d (%.1f per minute)" % (
        steady["secs"], steady["sent"], steady["failed"], pct, steady["sim_err"], steady["rx"], steady["dash_err"],
        steady["dash_err"] * per_min))
    report(steady["failed"] == 0 and steady["dash_err"] == 0 and steady["sim_err"] == 0,
           "no bus errors while sending (sim %d, dashboard %d)" % (steady["sim_err"], steady["dash_err"]))


def sim_values(bench):
    return parse_sim_values(bench.sim("values"))


def twin(bench, key):
    """The simulator sends one value a signal. When two channels read the same signal (AFR and lambda of the Haltech) it may know
    only the other one: (its key, what a value of `key` is in it, and back). Otherwise the key itself."""
    msg, sig, conv = bench.dash.signal_of(key)
    if sig is None or sim_values(bench).get(key) is not None:
        return key, lambda v: v, lambda v: v
    for other in channel_keys(bench):
        m2, s2, c2 = bench.dash.signal_of(other)
        if other != key and s2 is not None and (m2["id"], s2["name"]) == (msg["id"], sig["name"]) and sim_values(bench).get(other) is not None:
            one, two = conv or {"scale": 1, "offset": 0}, c2 or {"scale": 1, "offset": 0}
            return (other, lambda v: (v - one["offset"]) / one["scale"] * two["scale"] + two["offset"],
                    lambda v: (v - two["offset"]) / two["scale"] * one["scale"] + one["offset"])
    return key, lambda v: v, lambda v: v


def cmd_compare(bench, args):
    """The simulator's value of every channel against the dashboard's live value."""
    bench.ensure_sending()
    bench.expect_profile_matches_sim()
    if args.set:
        bench.sim("set off")
        for pair in args.set.split(","):
            k, v = pair.split("=")
            bench.sim("set %s %s" % (k, v))
    elif args.scenario:
        bench.sim("scenario " + args.scenario)
    time.sleep(1.0)
    twins = {key: twin(bench, key) for key in channel_keys(bench)}
    left = set(twins)
    for _ in range(3):  # noise that goes up and down is not always between the two readings; a wrong value is wrong every time
        left -= compare_once(bench, twins)
        if not left:
            break
    report(not left, "compare (%s): every channel the same on both sides%s" % (args.set or args.scenario or "as it is", "".join(" - not " + k for k in sorted(left))))
    return not left


def compare_once(bench, twins):
    """The channels that are the same on both sides."""
    # The simulator's values just before and just after the dashboard's: a value that moves
    # (every scenario moves, idle a little, and the channels `--set` leaves alone) may be
    # anywhere between the two. A fixed value is the same in both, so it must match exactly.
    sv = sim_values(bench)
    live = bench.dash.live()
    frames = frames_decoded(bench)
    sv2 = sim_values(bench)
    same = set()
    print("  %-16s %12s %12s %12s %10s" % ("channel", "simulator", "dashboard", "web decoder", "tolerance"))
    for key in channel_keys(bench):
        dv = live["values"].get(key)
        fv = frames.get(key)
        other, _, back = twins[key]
        s1, s2 = (None if v.get(other) is None else back(v[other]) for v in (sv, sv2))
        if s1 is None and dv is None:
            same.add(key)
            print("  %-16s %12s %12s %12s  (neither)" % (key, "--", "--", fv))
            continue
        tol = tolerance(bench, key)
        if s1 is not None and s2 is not None:
            tol += abs(s2 - s1)  # the value moved between the two readings
        def near(v):
            return v is not None and ((s1 is not None and abs(v - s1) <= tol) or (s2 is not None and abs(v - s2) <= tol))
        ok = near(dv) and near(fv)
        if ok:
            same.add(key)
        print("  %-16s %12s %12s %12s %10.4g  %s" % (key, s1, dv, None if fv is None else round(fv, 4), tol,
                                                      "" if ok else "<-- differs"))
    return same


def frames_decoded(bench):
    """The active profile's channels, decoded by the web page's decoder from /api/frames."""
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "bench_profile.mjs")
    for attempt in range(3):
        env = dict(os.environ, DASH_KEY=bench.dash.key or "")  # not on the command line, where others can see it
        out = subprocess.run(["node", tool, "--host", bench.dash.host, "decode"], capture_output=True, text=True, timeout=60, env=env)
        if out.returncode == 0:
            return json.loads(out.stdout)["values"]
        time.sleep(1.0)
    sys.exit("bench_profile.mjs decode: " + out.stderr.strip())


def wait_value(bench, key, want, tol, timeout=2.0):
    end = time.time() + timeout
    v = None
    while time.time() < end:
        v = bench.dash.live()["values"].get(key)
        if v is not None and abs(v - want) <= tol:
            return True, v
        time.sleep(0.15)
    return False, v


def cmd_edges(bench, args):
    """Every channel at the ends of its signal's range, in the middle, and beyond (clamped)."""
    bench.ensure_sending()
    bench.expect_profile_matches_sim()
    bench.sim("set off")
    keys = [k for k in channel_keys(bench) if k != "protection_flags"]
    for key in keys:
        _, sig, conv = bench.dash.signal_of(key)
        if sig is None:
            report(False, "%s: no signal in the profile" % key)
            continue
        tol = tolerance(bench, key)
        sent, value, _ = twin(bench, key)
        if sig.get("type", "int") != "int":
            tests = [0.0, 1.5, -1.5, 12345.25]
        else:
            lo, hi = physical_range(sig, conv)
            step = resolution(sig, conv)
            tests = [lo, hi, (lo + hi) / 2, lo + step, hi - step, lo - 10 * step - 1, hi + 10 * step + 1]
        bad = []
        for v in tests:
            want = quantize(sig, conv, v)
            bench.sim("set %s %r" % (sent, value(v)))
            ok, got = wait_value(bench, key, want, tol)
            if not ok:
                bad.append("set %r: want %r, dashboard %r" % (v, want, got))
        report(not bad, "edges %s (%s, %d bits%s): %s" % (key, sig["name"], sig["len"], " signed" if sig.get("signed") else "",
                                                          "; ".join(bad) if bad else "%d values" % len(tests)))
    bench.sim("set off")


def cmd_flags(bench, args):
    """Every bit of the bit-mask channel, one at a time and all together."""
    bench.ensure_sending()
    bench.dash.load_catalog()
    key = "protection_flags"
    _, sig, conv = bench.dash.signal_of(key)
    if sig is None:
        print("SKIP  flags: the profile has no %s" % key)
        return
    named = sorted(int(b) for b in (sig.get("bits") or {}).keys())
    bits = named or list(range(min(sig["len"], 16)))
    bench.sim("set off")
    bad = []
    for b in bits:
        bench.sim("set %s %d" % (key, 1 << b))
        ok, got = wait_value(bench, key, float(1 << b), 0.01)
        if not ok:
            bad.append("bit %d: dashboard %r" % (b, got))
    every = sum(1 << b for b in bits)
    bench.sim("set %s %d" % (key, every))
    ok, got = wait_value(bench, key, float(every), 0.01)
    if not ok:
        bad.append("all bits 0x%X: dashboard %r" % (every, got))
    bench.sim("set off")
    report(not bad, "flags %s (%s, bits %s): %s" % (key, sig["name"], bits, "; ".join(bad) if bad else "all bits arrive"))
    # The scenario that walks through the named bits: the simulator and the dashboard agree.
    bench.sim("scenario flags")
    agree = 0
    for _ in range(6):
        time.sleep(0.7)
        sv = sim_values(bench).get(key)
        dv = bench.dash.live()["values"].get(key)
        agree += sv is not None and dv is not None and int(round(dv)) == sv
    report(agree >= 4, "scenario flags: the dashboard shows the simulator's pattern (%d of 6 readings)" % agree)
    bench.sim("set off")


def cmd_skip(bench, args):
    """Each message left out in turn: its channels go stale (--), the others stay, and come back."""
    bench.ensure_sending()
    bench.expect_profile_matches_sim()
    bench.sim("set off")
    by_msg = {}
    for key in channel_keys(bench):
        e = bench.dash.entry(key)
        by_msg.setdefault((e["msg"], bool(e.get("ext"))), []).append(key)
    for (mid, ext), keys in sorted(by_msg.items()):
        idt = "0x%X" % mid
        bench.sim("skip " + idt)
        time.sleep(1.0)  # values are stale after 500 ms (5 messages a second: 700 ms)
        live = bench.dash.live()["values"]
        gone = [k for k in keys if live.get(k) is None]
        others = [k for k in channel_keys(bench) if k not in keys and live.get(k) is None]
        bench.sim("skip none")
        time.sleep(0.6)
        back = bench.dash.live()["values"]
        returned = [k for k in keys if back.get(k) is not None]
        report(len(gone) == len(keys) and len(returned) == len(keys) and not others,
               "skip %s (%s): stale %s; back %s%s" % (idt, ", ".join(keys), len(gone) == len(keys), len(returned) == len(keys),
                                                    "; also stale: " + ", ".join(others) if others else ""))


def cmd_noise(bench, args):
    """IDs that are not in the DBC show up in the sniffer, and go away again."""
    bench.ensure_sending()
    known = {(m["id"], bool(m.get("ext"))) for m in bench.dash.get("/api/signals").get("messages", [])}
    bench.dash.call("POST", "/api/frames/reset")
    bench.sim("noise on")
    time.sleep(3.0)
    frames = bench.dash.get("/api/frames")["frames"]
    unknown = [f for f in frames if (f["id"], bool(f["ext"])) not in known and f["age"] < 1000]
    bench.sim("noise off")
    rates = ", ".join("0x%X%s %.0f Hz" % (f["id"], " ext" if f["ext"] else "", f["hz"]) for f in unknown)
    report(len(unknown) >= 3 and all(3 <= f["hz"] <= 7 for f in unknown), "noise: unknown IDs in the sniffer: " + rates)
    time.sleep(2.0)
    frames = bench.dash.get("/api/frames")["frames"]
    stale = [f for f in frames if (f["id"], bool(f["ext"])) not in known and f["age"] > 1500]
    report(len(stale) == len(unknown), "noise off: the unknown IDs stop (%d of %d)" % (len(stale), len(unknown)))


def wait_dash(bench, pred, timeout):
    end = time.time() + timeout
    st = bench.dash_stats()
    while time.time() < end and not pred(st):
        time.sleep(0.5)
        st = bench.dash_stats()
    return pred(st), st


def cmd_bitrate(bench, args):
    """A wrong fixed bitrate (the dashboard goes listen-only), and auto-detection with `ack off`."""
    cat = bench.dash.load_catalog()
    pid = cat["profile"]["id"]
    if not pid.startswith("bench"):
        sys.exit("bitrate changes the active profile's CAN speed: switch to a bench_* profile first (now %s)" % pid)
    keep_rate, keep_auto = cat["profile"]["bitrate"] // 1000, cat["profile"]["autoBitrate"]
    sim_rate = bench.sim_status()["kbps"]
    bench.sim("ack on")
    bench.ensure_sending()
    try:
        # 1. Wrong fixed bitrate: the dashboard stops disturbing the bus and says why.
        wrong = 500 if sim_rate != 500 else 250
        bench.dcmd("bitrate %d" % wrong)
        ok, st = wait_dash(bench, lambda s: s["listen_only"], 8)
        report(ok, "profile %d fixed, bus at %d: dashboard goes listen-only (state %s)" % (wrong, sim_rate, st["state"]))
        # While it listens at the wrong bitrate, does it still disturb the bus (ESP32-S3 errata:
        # listen-only can send dominant bits on errors)? The simulator needs no ACK now.
        bench.sim("ack off")
        time.sleep(1.0)
        s0 = bench.sim_status()
        time.sleep(5.0)
        s1 = bench.sim_status()
        sent = s1["sent"] - s0["sent"]
        report(sent > 0 and s1["errors"] == s0["errors"],
               "listen-only at the wrong bitrate does not disturb the bus (%d sim errors in 5 s, %d frames sent)" %
               (s1["errors"] - s0["errors"], sent))
        # 2. Auto-detection at each bitrate (nobody else ACKs, so the simulator needs no ACK).
        bench.dcmd("bitrate auto")
        for rate in args.rates:
            bench.sim("bitrate %d" % rate)
            bench.sim("ack off")
            time.sleep(0.5)
            bench.dcmd("bitrate auto")  # starts the detection again
            ok, st = wait_dash(bench, lambda s: s["kbps"] == rate and not s["listen_only"] and s["state"] == "running", 12)
            report(ok, "auto-detection finds %d kbit/s (dashboard: %d kbit/s, %s%s)" % (
                rate, st["kbps"], st["state"], ", listen-only" if st["listen_only"] else ""))
    finally:
        bench.sim("bitrate %d" % sim_rate)
        bench.sim("ack on")
        bench.dcmd("bitrate %d" % keep_rate)
        if keep_auto:
            bench.dcmd("bitrate auto")


def cmd_boot(bench, args):
    """Restarts the dashboard while the simulator sends, and measures what the bus sees."""
    bench.ensure_sending()
    rows = []
    for i in range(args.count):
        s0 = bench.sim_status()
        if args.how == "api":
            bench.dash.call("POST", "/api/restart")
        else:
            bench.dash_con.ser.write(b"reboot\n")
        bench.dash_con.close()
        t0 = time.time()
        peak_tec, states, worst = 0, set(), s0
        while time.time() - t0 < args.watch:
            s = bench.sim_status()
            peak_tec = max(peak_tec, s["tec"])
            states.add(s["state"])
            worst = s
            time.sleep(0.25)
        bench.dash_con.open(attempts=20)
        bench.dcmd("log off")
        d1 = bench.dash.get("/api/info")
        st = bench.dash_stats()
        row = {
            "sim_errors": worst["errors"] - s0["errors"], "sim_failed": worst["failed"] - s0["failed"],
            "bus_offs": worst["bus_offs"] - s0["bus_offs"], "peak_tec": peak_tec, "states": "/".join(sorted(states)),
            "dash_up": d1["device"]["uptimeS"], "reset": d1["device"]["reset"],
            "dash_errors_after": st["errors"], "dash_rx_after": st["rx"],
        }
        rows.append(row)
        print("restart %d (%s): simulator %d bus errors, %d failed frames, TEC up to %d, bus-off %d, states %s; "
              "dashboard up %d s (reset %s), %d frames and %d errors since its CAN start" % (
                  i + 1, args.how, row["sim_errors"], row["sim_failed"], row["peak_tec"], row["bus_offs"], row["states"],
                  row["dash_up"], row["reset"], row["dash_rx_after"], row["dash_errors_after"]))
        time.sleep(2.0)
    print("error codes on the simulator so far:\n" + bench.sim("errors"))
    return rows


class Load:
    """The dashboard's other work while the simulator sends, each kind in a thread of its own:
    two browsers that keep reading, two live WebSockets, another page every few seconds, a
    profile stored and deleted again (flash writes) and the online update check (TLS). Nothing
    of the user's is changed: the profile is a copy called bench_load, the page goes back."""

    COPY = "bench_load"
    READS = ["/", "/js/app.js", "/js/ui.js", "/api/info", "/api/frames", "/api/catalog", "/api/signals",
             "/api/screen", "/api/profiles", "/api/layouts", "/api/update", "/api/wifi"]

    def __init__(self, bench):
        self.dash = bench.dash
        self.files = self.dash.page_files()
        self.halt = threading.Event()
        self.lock = threading.Lock()
        self.count = {"reads": 0, "live": 0, "pages": 0, "profiles": 0, "checks": 0}
        self.failed = {k: [] for k in self.count}
        self.slowest = {k: 0.0 for k in self.count}  # seconds; `live`: the longest wait for a message
        self.missed = []  # update checks that did not reach GitHub: the messages
        self.gone = {}  # value key -> live messages in which it was stale
        cfg = self.dash.get("/api/screen")["config"]
        self.page, self.pages = cfg.get("activePage", 0), len(cfg["pages"])
        self.keys = [e["key"] for e in self.dash.load_catalog()["values"]]
        self.pg = self.dash.catalog["pg"]
        first = self.dash.live()["values"]
        self.present = [i for i, k in enumerate(self.keys) if first.get(k) is not None]
        self.threads = [threading.Thread(target=self.run, args=a, daemon=True) for a in (
            ("reads", self.read, 0.05), ("reads", self.read, 0.05), ("live", self.listen, 1), ("live", self.listen, 1),
            ("pages", self.next_page, 4), ("profiles", self.profile, 60), ("checks", self.update_check, 150))]

    def start(self):
        for th in self.threads:
            th.start()

    def stop(self):
        self.halt.set()
        for th in self.threads:
            th.join(timeout=120)
        self.dash.call("POST", "/api/page", {"index": self.page})
        if any(p["id"] == self.COPY for p in self.dash.get("/api/profiles")["profiles"]):
            self.dash.call("DELETE", "/api/profiles?id=" + self.COPY)

    def run(self, kind, work, pause):
        step = 0
        while not self.halt.is_set():
            t0 = time.time()
            try:
                work(step)
                if kind != "live":
                    self.done(kind, time.time() - t0)
            except Exception as e:  # noqa: BLE001 - counted and reported; the load goes on
                with self.lock:
                    self.failed[kind].append("%s %s" % (time.strftime("%H:%M:%S"), e))
            step += 1
            self.halt.wait(pause)

    def done(self, kind, seconds):
        with self.lock:
            self.count[kind] += 1
            self.slowest[kind] = max(self.slowest[kind], seconds)

    def read(self, step):
        path = self.READS[step % len(self.READS)]
        self.dash.raw("GET", (self.files if path.startswith("/js/") else "") + path)

    def listen(self, _):
        last = time.time()
        for msg in self.dash.ws_messages(10.0):
            if msg.get("t") == "live":
                now = time.time()
                self.done("live", now - last)
                last = now
                if msg.get("pg") == self.pg:
                    v = msg.get("v", [])
                    for i in self.present:
                        if i >= len(v) or v[i] is None:
                            with self.lock:
                                self.gone[self.keys[i]] = self.gone.get(self.keys[i], 0) + 1
            if self.halt.is_set():
                return

    def next_page(self, step):
        self.dash.call("POST", "/api/page", {"index": step % self.pages})

    def profile(self, _):
        """A copy of the largest built-in profile, stored as the Profiles tab does, then deleted."""
        files = {}
        for name in ("profile.json", "signals.json", "mapping.json", "source.dbc"):
            files[name] = self.dash.raw("GET", "/api/profiles/file?id=haltech&name=" + name)
        head = json.loads(files["profile.json"])
        files["profile.json"] = json.dumps({**head, "id": self.COPY, "name": "Bench load"}).encode()
        for name, data in files.items():
            self.dash.raw("PUT", "/api/profiles/file?id=%s&name=%s" % (self.COPY, name), data, timeout=60)
        self.dash.call("POST", "/api/profiles/commit", {"id": self.COPY, "files": list(files)}, timeout=60)
        back = self.dash.raw("GET", "/api/profiles/file?id=%s&name=signals.json" % self.COPY)
        self.dash.call("DELETE", "/api/profiles?id=" + self.COPY, timeout=60)
        if back != files["signals.json"]:
            raise IOError("signals.json came back different")

    def update_check(self, _):
        self.dash.call("POST", "/api/update/check")
        for _ in range(60):
            time.sleep(1)
            online = self.dash.get("/api/update")["online"]
            if online["state"] != "checking":
                break
        if online["state"] == "failed":  # too slow for GitHub next to this load: the dashboard tries again later
            with self.lock:
                self.missed.append(online.get("message", ""))
        elif online["state"] not in ("upToDate", "available"):
            raise IOError("the update check ended as '%s'" % online["state"])

    def report(self):
        names = {"reads": "web requests", "live": "live messages", "pages": "page switches",
                 "profiles": "profiles stored and deleted", "checks": "update checks"}
        for kind, name in names.items():
            bad = self.failed[kind]
            report(self.count[kind] > 0 and not bad, "load: %d %s, slowest %.1f s, %d failed%s" % (
                self.count[kind], name, self.slowest[kind], len(bad), ": " + "; ".join(bad[:5]) if bad else ""))
        if self.missed:
            report(len(self.missed) < self.count["checks"], "load: an update check got through (%d did not: %s)" % (
                len(self.missed), "; ".join(sorted(set(self.missed)))))
        report(not self.gone, "load: no value went stale on the live page (%s)" % (self.gone or "%d values" % len(self.present)))


def cmd_soak(bench, args):
    """A long run: once a minute the counters of both sides, memory and restarts, as CSV. With
    --load the dashboard works hard in between (class Load); the first and the last five
    minutes stay calm, to see that the memory comes back."""
    calm = 5
    if args.load and args.minutes < 2 * calm + 1:
        sys.exit("soak --load needs at least %d minutes" % (2 * calm + 1))
    bench.ensure_sending()
    bench.expect_profile_matches_sim()
    f = open(args.csv, "w", newline="")
    w = csv.writer(f)
    w.writerow(["minute", "load", "sim_sent", "sim_failed", "sim_errors", "sim_state", "dash_rx", "dash_drops", "dash_errors",
                "pause_can_ms", "pause_display_ms", "dash_uptime", "heap", "heap_min", "reset"])
    s_prev, d_prev = bench.sim_status(), bench.dash_stats()
    start = time.time()
    restarts = total_sent = total_rx = errs = drops = pause = 0
    heaps = []
    load = None
    try:
        for minute in range(1, args.minutes + 1):
            if args.load and minute == calm + 1:
                load = Load(bench)
                load.start()
            if load and minute == args.minutes - calm + 1:
                load.stop()
            loaded = bool(load) and not load.halt.is_set()
            while time.time() < start + minute * 60:
                time.sleep(1.0)
            s, d = bench.sim_status(), bench.dash_stats()
            try:
                reset = bench.dash.get("/api/info")["device"]["reset"]
            except Exception as e:  # noqa: BLE001 - keep the run going over a network hiccup
                reset = "api: %s" % e
            if d["uptime"] < d_prev["uptime"]:
                restarts += 1
                d_prev = {**d_prev, "rx": 0, "errors": 0, "drops": 0}
            sent = s["sent"] - s_prev["sent"]
            rx = d["rx"] - d_prev["rx"]
            total_sent += sent
            total_rx += rx
            errs += d["errors"] - d_prev["errors"]
            drops += d["drops"] - d_prev["drops"]
            pause = max(pause, d["pause_can"], d["pause_display"])
            heaps.append(d["heap"])
            w.writerow([minute, int(loaded), sent, s["failed"] - s_prev["failed"], s["errors"] - s_prev["errors"], s["state"], rx,
                        d["drops"] - d_prev["drops"], d["errors"] - d_prev["errors"], d["pause_can"], d["pause_display"],
                        d["uptime"], d["heap"], d["heap_min"], reset])
            f.flush()
            print("minute %3d%s: sent %d, rx %d, failed %d, dash errors %d, drops %d, pause %d/%d ms, heap %d (min %d), up %.0f s" % (
                minute, " (load)" if loaded else "", sent, rx, s["failed"] - s_prev["failed"], d["errors"] - d_prev["errors"],
                d["drops"] - d_prev["drops"], d["pause_can"], d["pause_display"], d["heap"], d["heap_min"], d["uptime"]))
            s_prev, d_prev = s, d
    finally:
        if load and not load.halt.is_set():
            load.stop()
        f.close()
    report(restarts == 0, "soak %d min: no restarts" % args.minutes)
    # The two boards are read one after the other, so each minute's counts are a little apart;
    # over the whole run that cancels out, up to about one second of frames.
    lost = total_sent - total_rx
    counted = "%d sent, %d received, %d queue drops" % (total_sent, total_rx, drops)
    if load:
        # Writing flash stops the CAN interrupt for a moment (docs/simulator.md, "Open points"):
        # frames are lost then, also without the test. What counts: no value goes stale.
        print("NOTE  soak: %.2f %% of the frames lost (%s)" % (100.0 * max(lost, 0) / max(total_sent, 1), counted))
        load.report()
    else:
        report(lost <= (s_prev["fps"] or 1000) and drops == 0, "soak: no frames lost (%s)" % counted)
    report(errs == 0, "soak: no bus errors on the dashboard (%d)" % errs)
    report(pause < 5000, "soak: the longest pause of a task is far from the watchdog's 10 s (%d ms)" % pause)
    if len(heaps) >= 2 * calm:
        first, last = sum(heaps[:calm]) / calm, sum(heaps[-calm:]) / calm
        report(last >= first - 4096, "soak: free memory level (%.0f -> %.0f bytes)" % (first, last))


def wait_receiving(bench, want_state, timeout):
    """Until the dashboard's CAN is in `want_state` and frames come in: (ok, seconds)."""
    t0 = time.time()
    st = bench.dash_stats()
    while time.time() - t0 < timeout:
        if st["state"] == want_state and st["rx"] > 0:
            return True, time.time() - t0
        time.sleep(0.2)
        st = bench.dash_stats()
    return False, time.time() - t0


def listen_setting(bench):
    return bool(re.search(r"^CAN:.*mode=listen-only", bench.dcmd("config"), re.M))


def cmd_stress(bench, args):
    """CAN started again many times on both boards; every one must receive again."""
    bench.ensure_sending()
    bench.expect_profile_matches_sim()
    rate = bench.sim_status()["kbps"]
    keep_listen = listen_setting(bench)
    before = bench.dash_stats()
    slow, worst, hooked = [], 0.0, 0
    try:
        for i in range(1, args.count + 1):
            if i % 10 == 0:
                kind = "failed starts"
                bench.dcmd("test canfail 2")
                hooked += 2
                want = "running"
            elif i % 25 == 1 and i > 1:
                kind = "listen on"  # nobody ACKs then: the simulator must not need it
                bench.sim("ack off")
                bench.dcmd("listen on")
                want = "listen-only"
            elif i % 25 == 2 and i > 2:
                kind = "listen off"
                bench.dcmd("listen off")
                bench.sim("ack on")
                want = "running"
            elif i % 2 == 0:
                kind = "simulator node"
                bench.sim("bitrate %d" % rate)
                want = None
            else:
                kind = "dashboard CAN"
                bench.dcmd("timing default")
                want = "running"
            time.sleep(0.3)
            if want is None:
                rx0 = bench.dash_stats()["rx"]
                t0 = time.time()
                ok = False
                while time.time() - t0 < 10 and not ok:
                    time.sleep(0.3)
                    s = bench.sim_status()
                    ok = s["state"] == "active" and s["sending"] and bench.dash_stats()["rx"] > rx0
                took = time.time() - t0
            else:
                ok, took = wait_receiving(bench, want, 12)
            worst = max(worst, took)
            if not ok:
                slow.append("%d (%s)" % (i, kind))
            if i % 25 == 0:
                print("  %d cycles, slowest %.1f s, not recovered: %s" % (i, worst, ", ".join(slow) or "none"))
    finally:
        bench.dcmd("listen %s" % ("on" if keep_listen else "off"))
        bench.sim("ack on")
    st = bench.dash_stats()
    report(not slow, "stress: CAN received again after each of %d restarts (slowest %.1f s; not: %s)"
           % (args.count, worst, ", ".join(slow) or "none"))
    report(st["uptime"] > before["uptime"], "stress: the dashboard did not restart")
    failures = st["start_failures"] - before["start_failures"]
    report(failures == hooked, "stress: only the test's starts failed (%d failed, %d on purpose)" % (failures, hooked))


def cmd_canlimit(bench, args):
    """Starts that keep failing: a restart after 30 s, the next one only after 10 minutes, then CAN works."""
    bench.ensure_sending()
    bench.dcmd("test canfail %d" % args.fails)
    t0 = time.time()
    restarts, last_up = [], None
    end = t0 + args.minutes * 60
    while time.time() < end:
        try:
            st = bench.dash_stats()
        except Exception:  # noqa: BLE001 - the port goes away while the board restarts
            bench.dash_con.close()
            time.sleep(2)
            bench.dash_con.open(attempts=20)
            bench.dcmd("log off")
            continue
        if last_up is not None and st["uptime"] < last_up:
            restarts.append(time.time() - t0)
            print("  restart %d at %.0f s" % (len(restarts), restarts[-1]))
        last_up = st["uptime"]
        if st["state"] == "running" and st["rx"] > 0 and time.time() - t0 > 5:
            print("  CAN works again at %.0f s (state %s)" % (time.time() - t0, st["state"]))
            break
        time.sleep(5)
    report(len(restarts) >= 1 and 25 <= restarts[0] <= 60,
           "canlimit: the first restart for CAN after about 30 s (%s)" % ", ".join("%.0f s" % r for r in restarts))
    gaps = [b - a for a, b in zip(restarts, restarts[1:])]
    report(all(g >= 590 for g in gaps), "canlimit: later restarts at least 10 minutes apart (gaps %s)"
           % ", ".join("%.0f s" % g for g in gaps))
    st = bench.dash_stats()
    report(st["state"] == "running" and st["rx"] > 0, "canlimit: CAN works at the end (%s, %d frames)" % (st["state"], st["rx"]))


def frames_now(bench):
    """(uptime, frames received, bitrate, dropped) of the dashboard, asked in some 30 ms; None: no answer."""
    ser = bench.dash_con.ser
    try:
        ser.reset_input_buffer()
        ser.write(b"stats\n")
        buf, end = b"", time.time() + 1.0
        while time.time() < end and b"dropped (RX" not in buf:
            buf += ser.read(ser.in_waiting or 1)
    except (serial.SerialException, OSError):
        return None
    st = parse_dash_stats(buf.decode("utf-8", "replace").replace("\r", ""))
    return (st["uptime"], st["rx"], st["kbps"], st["drops"]) if b"dropped (RX" in buf else None


def until_frames(bench, timeout, kbps):
    """Seconds until frames come in at `kbps`: two answers in a row with more of them. None: not in time."""
    t0, before = time.time(), None
    while time.time() - t0 < timeout:
        now = frames_now(bench)
        if now and before and now[2] == kbps and 0 < before[1] < now[1] and now[0] > before[0]:
            return time.time() - t0
        before = now
        time.sleep(0.05)
    return None


def trouble_silence(bench, rate):
    bench.sim("stop")
    time.sleep(random.uniform(0.5, 4))
    bench.sim("start", quiet=0.05)
    return rate


def trouble_jam(bench, rate):
    bench.sim("jam %d" % random.randint(50, 1500), quiet=2)
    return rate


def trouble_bitrate(bench, rate):
    rate = random.choice([r for r in (125, 250, 500, 1000) if r != rate])
    bench.sim("bitrate %d" % rate, quiet=0.05)
    return rate


def trouble_restart(bench, rate):
    bench.dash_con.ser.write(b"reboot\n")
    bench.dash_con.close()
    time.sleep(1.2)
    bench.dash_con.open(attempts=20)
    return rate


# What goes wrong, and how soon the values have to be back after it (seconds; a restart counts from its command).
TROUBLES = {"silence": (trouble_silence, 2.0), "jam": (trouble_jam, 2.0), "bitrate": (trouble_bitrate, 2.0), "restart": (trouble_restart, 5.0)}
# How the simulator sends: with others on the bus that acknowledge, as an ECU that is alone with the dashboard, and
# the same without sending a failed frame again.
BUSES = {"others": ("ack off", "resend off"), "alone": ("ack on", "resend on"), "once": ("ack on", "resend off")}


def needs_auto(bench):
    if "auto-detect at start" not in bench.dcmd("config") + bench.dcmd("profile"):
        sys.exit("The active profile has a fixed bitrate: choose one that finds it by itself (console: bitrate auto).")


def cmd_recover(bench, args):
    """Trouble on the bus over and over: how soon frames come in again."""
    if "bitrate" in args.kinds:
        needs_auto(bench)
    before = bench.sim_status()
    rate = before["kbps"]
    random.seed(args.seed)
    started = bench.dash_stats()
    try:
        for bus in args.buses:
            for line in BUSES[bus]:
                bench.sim(line)
            if until_frames(bench, 15, rate) is None:
                report(False, "recover: no frames at all with the bus '%s'" % bus)
                continue
            for kind in args.kinds:
                trouble, limit = TROUBLES[kind]
                took, silent = [], 0
                for _ in range(args.count):
                    offs = bench.sim_status()["bus_offs"]
                    rate = trouble(bench, rate)
                    t = until_frames(bench, 30, rate)
                    if t is not None and t > limit and bench.sim_status()["bus_offs"] > offs:
                        silent += 1  # nothing was sent for a part of that time: it says nothing about the dashboard
                    else:
                        took.append(t)
                    time.sleep(random.uniform(0.2, 1.5))
                    if kind == "restart":
                        time.sleep(3)  # the start is over
                late = [t for t in took if t is None or t > limit]
                known = sorted(t for t in took if t is not None)
                report(not late, "recover: %-8s bus '%s', %d times: half within %.2f s, slowest %s; over %.0f s: %d (%s); left out, as the "
                       "simulator itself went off the bus: %d" % (
                    kind, bus, len(took), known[len(known) // 2] if known else 99,
                    "never" if None in took else "%.2f s" % known[-1], limit, len(late),
                    ", ".join("never" if t is None else "%.1f" % t for t in late[:12]) or "-", silent))
    finally:
        bench.sim("bitrate %d" % before["kbps"])
        for line in ("ack on", "resend off", "start"):
            bench.sim(line)
    after = bench.dash_stats()
    if "restart" not in args.kinds:
        report(after["uptime"] > started["uptime"], "recover: the dashboard did not restart")
    print("frames dropped in the dashboard: %d" % after["drops"])


def wrong_frames(bench, ids):
    """What the dashboard's list of IDs has that the simulator did not send, while `crowd <ids>` is on the bus. Its frames count on
    in the first four bytes, and the rest of them and the ID follow from that count (Engine::setCrowd and sendCrowdLocked)."""
    own = {int(x, 16) for x in re.findall(r"^\s+0x([0-9A-Fa-f]+)", bench.sim("rate"), re.M)}
    crowd, k = [], 0
    while len(crowd) < ids:
        one = 0x18DA0000 + k * 0x101 if k % 3 == 2 else (0x011 + k * 3) & 0x7FF
        if one not in crowd and one not in own:
            crowd.append(one)
        k += 1
    wrong = []
    for f in bench.dash.get("/api/frames")["frames"]:
        if f["id"] in own:
            continue
        data = bytes.fromhex(f["data"])
        n = int.from_bytes(data[:4], "little")
        rest = bytes((n * (b * 37) & 0xFFFFFFFF) >> 3 & 0xFF for b in range(4, 8))
        if f["id"] not in crowd or len(data) != 8 or f["ext"] != (f["id"] > 0x7FF) or data[4:] != rest or crowd[n % ids] != f["id"]:
            wrong.append("0x%X %s" % (f["id"], f["data"]))
    return wrong


def cmd_full(bench, args):
    """What the simulator sent and what the dashboard received, counted while the bus stands still. For a profile with an
    automatic bitrate: it gets a fixed one meanwhile."""
    needs_auto(bench)
    before = bench.sim_status()
    screen = bench.dash.get("/api/screen")["config"]
    reads = ["/api/frames", "/api/info", "/api/screen", "/", "/api/catalog", "/api/logs"]
    halt = threading.Event()

    def read(k):
        while not halt.is_set():
            try:
                bench.dash.raw("GET", reads[k % len(reads)])
            except OSError:
                pass
            k += 1

    def logs(on):
        now = json.loads(json.dumps(screen))
        now["log"] = {**(now.get("log") or {}), "auto": on}
        bench.dash.call("PUT", "/api/screen", now)
        time.sleep(6)  # the last piece of the log, and the settings themselves

    def counted(seconds):
        """(sent, received, dropped, the seconds it took) of a stretch that begins and ends with a silent bus."""
        bench.sim("stop")
        time.sleep(0.3)
        bench.dash.call("POST", "/api/frames/reset")
        s0, d0, t0 = bench.sim_status(), bench.dash_stats(), time.time()
        bench.sim("start", quiet=0.05)
        time.sleep(seconds)
        bench.sim("stop", quiet=0.05)
        took = time.time() - t0
        time.sleep(0.3)
        s1, d1 = bench.sim_status(), bench.dash_stats()
        bench.sim("start")
        return s1["sent"] - s0["sent"], d1["rx"] - d0["rx"], d1["drops"] - d0["drops"], took

    try:
        for rate in args.rates:
            bench.sim("bitrate %d" % rate)
            bench.sim("start")
            found = until_frames(bench, 20, rate)
            report(found is not None and found < 5, "full: %d kbit/s found within %s" % (rate, "never" if found is None else "%.1f s" % found))
            if found is None:
                continue
            # With an automatic bitrate it looks for another one while the bus is silent, and does not count the messages of the
            # 50 ms in which it finds that it is the same. That is not what is measured here.
            bench.dcmd("bitrate %d" % rate)
            until_frames(bench, 20, rate)
            time.sleep(3)  # it acknowledges by now
            bench.sim("crowd %d" % args.ids)
            for what in ("alone", "two browsers reading", "with a log of the drive"):
                threads = [threading.Thread(target=read, args=(k,), daemon=True) for k in (0, 3)] if "reading" in what else []
                logs(what.startswith("with"))
                halt.clear()
                for t in threads:
                    t.start()
                sent, got, dropped, took = counted(args.seconds)
                halt.set()
                for t in threads:
                    t.join(20)
                # Erasing a block of the flash for a log stops both cores for some 30 ms: that is known (docs/roadmap.md).
                most = sent // 100 if what.startswith("with") else 0
                report(sent > 0 and -2 <= sent - got <= most, "full: %d kbit/s, %d IDs, %s: %d messages a second; %d sent, %d arrived (%d missing, %d dropped by the driver)" % (
                    rate, args.ids, what, sent / took, sent, got, sent - got, dropped))
                wrong = wrong_frames(bench, args.ids)
                report(not wrong, "full: %d kbit/s, %s: every ID and its content as the simulator sent it%s" % (rate, what, ": %d wrong: %s" % (len(wrong), "; ".join(wrong[:4])) if wrong else ""))
            bench.sim("crowd off")
            bench.dcmd("bitrate auto")
    finally:
        halt.set()
        bench.dcmd("bitrate auto")
        bench.dash.call("PUT", "/api/screen", screen)
        for line in ("crowd off", "bitrate %d" % before["kbps"], "start"):
            bench.sim(line)


def cmd_buffer(bench, args):
    """The CAN interrupt comes late, thousands of times on a full bus, so the controller's buffer runs over each time. Frames get
    lost, but none may come in as something that nobody sent (docs/hardening.md, finding 125)."""
    before = bench.sim_status()
    try:
        bench.sim("start")
        bench.sim("crowd %d" % args.ids)
        time.sleep(2)
        bench.dash.call("POST", "/api/frames/reset")
        wrong, t0, rounds = [], time.time(), 0
        while time.time() - t0 < args.seconds and not wrong:
            bench.dash_con.ser.write(b"bblock %d 300\n" % args.most)
            said, end = b"", time.time() + 30
            while b"[block]" not in said and b"Unknown" not in said and time.time() < end:
                said += bench.dash_con.ser.read(bench.dash_con.ser.in_waiting or 1)
            if b"[block]" not in said:
                sys.exit("buffer: the dashboard needs firmware with tools/bench_hooks")
            rounds += 1
            wrong = wrong_frames(bench, args.ids)
        report(not wrong, "buffer: %d kbit/s, the interrupt held up for at most %d ms, %d times: every ID and its content as the simulator sent it%s" % (
            before["kbps"], args.most // 1000, rounds * 300, ": %d wrong: %s" % (len(wrong), "; ".join(wrong[:4])) if wrong else ""))
    finally:
        bench.sim("crowd off")


def cmd_repeats(bench, args):
    """The value changes while the ECU can only repeat an old frame: nothing, or the new value, but never the old one. The dashboard
    listens for 2, 5 and then 10 s; with somebody else who acknowledges (--others) the values just come in."""
    old, limit = 1000, 1.0  # a second is what the display gives a value before it is of the past
    wrong, late, took, listened = [], [], [], 0
    try:
        for line in ("ack %s" % ("off" if args.others else "on"), "resend on", "set rpm %d" % old):
            bench.sim(line)
        for i in range(args.count):
            bench.sim("set rpm %d" % old)
            if not wait_value(bench, "rpm", old, 30, 60)[0]:
                sys.exit("repeats: the dashboard does not show the simulator's RPM (the profile has to be that of its ECU)")
            bench.sim("jam %d" % args.jam, quiet=args.jam / 1000 + 0.3, timeout=args.jam / 1000 + 4)
            new = 3000 + 20 * i
            bench.sim("set rpm %d" % new)
            t0, back = time.time(), None
            while time.time() - t0 < 90 and back is None:
                v = bench.dash.live()["values"].get("rpm")
                at = time.time() - t0
                if v is not None and abs(v - new) <= 30:
                    back = at
                elif v is not None and abs(v - old) <= 30 and at > limit:
                    wrong.append("%.1f s" % at)
                time.sleep(0.1)
            listened += back is None or back > 2
            most = 1.5 if args.others else (2, 5, 10)[min(i, 2)] + 3
            late += ["%s s" % ("never" if back is None else "%.1f" % back)] if back is None or back > most else []
            took.append(back)
            print("  %d: the new value after %s" % (i + 1, "never" if back is None else "%.1f s" % back))
    finally:
        for line in ("resend off", "ack on", "scenario drive"):
            bench.sim(line)
    report(not wrong, "repeats: %d times trouble of %.1f s, %d of them with the dashboard only listening for a while; the old value was shown %d times%s" % (
        args.count, args.jam / 1000, listened, len(wrong), ": after " + ", ".join(wrong[:8]) if wrong else ""))
    report(not late, "repeats: the new value came in time every time" + (": not after " + ", ".join(late) if late else ""))


class Watch:
    """The live messages while something else goes on: when, the bus, and the RPM."""

    def __init__(self, bench):
        self.seen, self.halt, self.bench = [], threading.Event(), bench
        bench.dash.load_catalog()
        keys = [e["key"] for e in bench.dash.catalog["values"]]
        self.slot = keys.index("rpm") if "rpm" in keys else None
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()

    def read(self):
        while not self.halt.is_set():
            try:
                for m in self.bench.dash.ws_messages(5):
                    if m.get("t") == "live":
                        self.seen.append((time.time(), m["can"], None if self.slot is None else m["v"][self.slot]))
                    if self.halt.is_set():
                        return
            except (IOError, OSError, ValueError):
                time.sleep(0.2)

    def since(self, t):
        return [s for s in list(self.seen) if s[0] >= t]

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.halt.set()
        self.thread.join(8)


def waits(bench, watch, began, timeout=70):
    """After trouble that `began` then: (the longest wait it said once it knew who is there, whether it said that nobody else is, s until the
    values were back)."""
    t0 = time.time()
    said, alone = None, False
    while time.time() - t0 < timeout:
        now = watch.since(t0)
        for _, can, _ in watch.since(began):
            alone = alone or bool(can.get("alone"))
        told = [can["wait"] for _, can, _ in watch.since(began) if can["state"] == "errors" and can.get("alone")]
        said = max(told) if told else said
        fresh = [t for t, can, v in now if v is not None and can["state"] != "errors"]
        if fresh and now[-1][1]["state"] == "running":
            return said, alone, fresh[0] - t0
        if not alone and now and now[-1][0] - t0 > 6 and all(v is not None for t, _, v in now if t - t0 > 1.5):
            return said, alone, 0.0  # somebody else acknowledges: the values never went away
        time.sleep(0.1)
    return said, alone, None


def own_bitrate(bench):
    """The console command that puts the bitrate of the active profile back."""
    p = bench.dash.load_catalog()["profile"]
    return "bitrate auto" if p["autoBitrate"] else "bitrate %d" % (p["bitrate"] // 1000)


def cmd_who(bench, args):
    """Whether the dashboard sees that nobody else acknowledges the ECU's frames, at every bitrate, and how long it then listens.
    A third device is played by the simulator's self-test mode: its frames then need no ACK, as when somebody else gives it."""
    before, own = bench.sim_status(), own_bitrate(bench)
    try:
        for rate in args.rates:
            for alone in (True, False):
                for line in ("bitrate %d" % rate, "ack %s" % ("on" if alone else "off"), "resend on", "start"):
                    bench.sim(line)
                bench.dcmd("bitrate %d" % rate)  # who was there is forgotten too
                time.sleep(4)
                with Watch(bench) as watch:
                    got = []
                    for _ in range(args.count):
                        began = time.time()
                        bench.sim("jam %d" % args.jam, quiet=args.jam / 1000 + 0.3, timeout=args.jam / 1000 + 4)
                        got.append(waits(bench, watch, began))
                    text = "; ".join("%s s" % ("never" if back is None else "%.1f" % back) for _, _, back in got)
                    if alone:
                        most = [2, 5] + [10] * args.count
                        ok = all(a and b is not None and b < most[i] + 3 for i, (_, a, b) in enumerate(got))
                        report(ok, "who: %d kbit/s, only the two boards: seen %d of %d times; values back after %s" % (rate, sum(a for _, a, _ in got), len(got), text))
                    else:
                        report(not any(a for _, a, _ in got) and all(b is not None and b < 2 for _, _, b in got),
                               "who: %d kbit/s, somebody else acknowledges: taken for nobody %d times; values away for %s" % (rate, sum(a for _, a, _ in got), text))
    finally:
        bench.dcmd(own)
        for line in ("resend off", "ack on", "bitrate %d" % before["kbps"], "start"):
            bench.sim(line)


def cmd_contact(bench, args):
    """The dashboard's own contact is bad for five seconds, in several ways. Its error frames must not drive the ECU off the bus."""
    own = own_bitrate(bench)
    for line in ("ack on" if args.alone else "ack off", "resend on", "start"):
        bench.sim(line)
    try:
        for open_us, closed_us in args.ways:
            bench.dcmd("bitrate %d" % bench.sim_status()["kbps"])
            time.sleep(4)
            offs, most, t0 = bench.sim_status()["bus_offs"], 0, time.time()
            with Watch(bench) as watch:
                said = bench.dcmd("bcontact %d %d" % (open_us, closed_us))
                if "Unknown" in said:
                    sys.exit("contact: the dashboard needs firmware with tools/bench_hooks")
                while time.time() - t0 < 5.2:
                    most = max(most, bench.sim_status().get("tec") or 0)
                back = waits(bench, watch, t0, 30)[2]
            offs = bench.sim_status()["bus_offs"] - offs
            report(offs == 0 and back is not None and back < 13, "contact: open for %s, closed for %s: the ECU went bus-off %d times (TEC up to %d seen); values back %s" % (
                "%g ms" % (open_us / 1000), "%g ms" % (closed_us / 1000), offs, most, "never" if back is None else "%.1f s after it was over" % back))
    finally:
        bench.dcmd(own)
        for line in ("resend off", "ack on", "start"):
            bench.sim(line)


def cmd_all(bench, args):
    a = argparse.Namespace(**vars(args))
    for scenario in ("idle", "drive"):
        a.scenario, a.set = scenario, None
        cmd_compare(bench, a)
    cmd_edges(bench, args)
    cmd_flags(bench, args)
    cmd_skip(bench, args)
    cmd_noise(bench, args)
    bench.sim("scenario drive")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--dash", help="the dashboard's serial port (default: found by USB VID 303A)")
    p.add_argument("--sim", help="the simulator's serial port (default: found by USB VID 1A86)")
    p.add_argument("--host", help="the dashboard's address (default: from its 'wifi' command)")
    p.add_argument("--key", default=os.environ.get("DASH_KEY"),
                   help="the secret of a browser that has logged in to the page (docs/simulator.md), needed on another "
                        "network than the dashboard's own Wi-Fi; better in the environment variable DASH_KEY than here. "
                        "Or the page's password itself, in DASH_PASSWORD")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    e = sub.add_parser("errors")
    e.add_argument("--seconds", type=float, default=60)
    e.add_argument("--interval", type=float, default=2.0)
    e.add_argument("--csv")
    e.add_argument("--keep", action="store_true", help="keep sending afterwards")
    e.add_argument("--no-start", action="store_true", help="measure as it is; do not start the simulator")
    c = sub.add_parser("compare")
    c.add_argument("--scenario", default="idle")
    c.add_argument("--set", help="fixed values, such as rpm=3000,clt=91.5")
    sub.add_parser("edges")
    sub.add_parser("flags")
    sub.add_parser("skip")
    sub.add_parser("noise")
    b = sub.add_parser("bitrate")
    b.add_argument("--rates", type=lambda t: [int(x) for x in t.split(",")], default=[125, 250, 500, 1000])
    bt = sub.add_parser("boot")
    bt.add_argument("--count", type=int, default=5)
    bt.add_argument("--how", choices=["console", "api"], default="console")
    bt.add_argument("--watch", type=float, default=12.0, help="seconds to watch the simulator after each restart")
    s = sub.add_parser("soak")
    s.add_argument("--minutes", type=int, default=90)
    s.add_argument("--csv", default="soak.csv")
    s.add_argument("--load", action="store_true", help="web requests, page switches, profile writes and update checks meanwhile")
    st = sub.add_parser("stress")
    st.add_argument("--count", type=int, default=300)
    cl = sub.add_parser("canlimit")
    cl.add_argument("--fails", type=int, default=80, help="starts that fail on purpose (at most 100)")
    cl.add_argument("--minutes", type=float, default=16)
    rc = sub.add_parser("recover")
    names = lambda of: lambda t: [x for x in t.split(",") if x in of] or sys.exit("choose from " + ", ".join(of))
    rc.add_argument("--count", type=int, default=20, help="times for each kind of trouble on each bus")
    rc.add_argument("--kinds", type=names(TROUBLES), default=list(TROUBLES))
    rc.add_argument("--buses", type=names(BUSES), default=list(BUSES))
    rc.add_argument("--seed", type=int, default=1)
    fu = sub.add_parser("full")
    fu.add_argument("--rates", type=lambda t: [int(x) for x in t.split(",")], default=[125, 250, 500, 1000])
    fu.add_argument("--ids", type=int, default=300)
    fu.add_argument("--seconds", type=float, default=12.0)
    bu = sub.add_parser("buffer")
    bu.add_argument("--ids", type=int, default=300)
    bu.add_argument("--most", type=int, default=30000, help="us that the interrupt is held up at most")
    bu.add_argument("--seconds", type=float, default=120.0)
    rp = sub.add_parser("repeats")
    rp.add_argument("--count", type=int, default=5)
    rp.add_argument("--others", action="store_true", help="with somebody else on the bus who acknowledges")
    rp.add_argument("--jam", type=int, default=3000, help="ms of trouble each time (at most 5000)")
    wh = sub.add_parser("who")
    wh.add_argument("--rates", type=lambda t: [int(x) for x in t.split(",")], default=[125, 250, 500, 1000])
    wh.add_argument("--count", type=int, default=2)
    wh.add_argument("--jam", type=int, default=1500)
    ct = sub.add_parser("contact")
    ct.add_argument("--ways", type=lambda t: [tuple(int(x) for x in w.split("/")) for w in t.split(",")],
                    default=[(100, 20000), (100, 3000), (300, 1000), (1000, 1000), (5000, 5000), (30000, 30000), (200000, 200000)], help="us open/us closed, ...")
    ct.add_argument("--others", dest="alone", action="store_false", help="with somebody else on the bus who acknowledges")
    a = sub.add_parser("all")
    a.add_argument("--scenario", default="idle")
    a.add_argument("--set")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)

    bench = Bench(args)
    try:
        {"status": cmd_status, "errors": cmd_errors, "compare": cmd_compare, "edges": cmd_edges, "flags": cmd_flags,
         "skip": cmd_skip, "noise": cmd_noise, "bitrate": cmd_bitrate, "boot": cmd_boot, "soak": cmd_soak,
         "stress": cmd_stress, "canlimit": cmd_canlimit, "recover": cmd_recover, "full": cmd_full, "buffer": cmd_buffer, "repeats": cmd_repeats,
         "who": cmd_who, "contact": cmd_contact, "all": cmd_all}[args.cmd](bench, args)
    finally:
        bench.close()
    if FAILURES:
        print("\n%d failed:" % len(FAILURES))
        for f in FAILURES:
            print("  " + f)
        sys.exit(1)


if __name__ == "__main__":
    main()
