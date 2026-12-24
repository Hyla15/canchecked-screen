#!/usr/bin/env python3
"""Everything that can be stored, on the real dashboard: stored, read back and compared byte for byte, up to a full storage.

    C:\\pio\\penv\\Scripts\\python.exe tools/bench_store.py [case ...]

Cases: builtin (each built-in profile that the user did not change: removed, put back, compared with profiles/), picture (small,
the largest one and broken ones), startup (the uploaded startup picture, put back at the end), profile (the largest one that
is allowed, and broken ones), screen (display.json with everything in it, and broken ones), count (the free room while the screen
reads the picture of its page and the web page asks for the list), full (pictures until nothing fits,
with what makes way for them, and what is said), tight (a storage so full that the logs cannot make enough room: they stay, and the
screen goes on), reserve (a large picture while a drive is logged: the logs know what is left), unread (a display.json of which half is gone: said on the screen, and never written over by itself), early (a
recording of a few seconds right after the start; a page chosen right before a restart). The last four need tools/bench_hooks and
the simulator with `scenario drive`.

What was there is there again at the end. The page has to be open for this PC: firmware with tools/bench_hooks and `bopen`,
or its password in DASH_PASSWORD. Make a backup of the whole flash first.
"""

import argparse
import hashlib
import json
import os
import re
import sys
import time
import urllib.error

import bench
from bench import num, report
from bench_power import PROFILE, ROOT, Bench, animation

FILES = ("profile.json", "signals.json", "mapping.json", "source.dbc")
MOST = 2 * 1024 * 1024


def refused(dash, method, path, data, timeout=60):
    """(status, message) of a request that has to be refused; (200, "") when it was not."""
    try:
        dash.raw(method, path, data, timeout)
        return 200, ""
    except urllib.error.HTTPError as e:
        said = e.read()
        try:
            return e.code, json.loads(said or b"{}").get("error", "")
        except ValueError:  # an answer of the web server itself
            return e.code, said.decode("utf-8", "replace")


def used(dash):
    return dash.get("/api/profiles")["fsUsed"]


def files_of(dash, pid):
    return {f: dash.raw("GET", "/api/profiles/file?id=%s&name=%s" % (pid, f)) for f in FILES}


def repo_files(pid):
    out = {}
    for f in FILES:
        with open(os.path.join(ROOT, "profiles", pid, f), "rb") as h:
            out[f] = h.read()
    return out


def largest_picture(n=1):
    """A picture file of just under 2 MB."""
    side, frames = 300, 12
    size = len(animation(n, side, 1)) - 144
    frames = min(int((MOST - 1024) / size), 240)
    data = animation(n, side, frames)
    while len(data) > MOST:
        frames -= 1
        data = animation(n, side, frames)
    return data


def case_builtin(b):
    d = b.dash
    profiles = {p["id"]: p for p in d.get("/api/profiles")["profiles"]}
    for seed in d.get("/api/profiles")["builtins"]:
        pid, want = seed["id"], repo_files(seed["id"])
        if pid not in profiles:
            print("      %s was removed by the user: left alone" % pid)
            continue
        if files_of(d, pid) != want:
            print("      %s was changed by the user: left alone" % pid)
            continue
        if profiles[pid]["active"]:
            continue
        d.call("DELETE", "/api/profiles?id=" + pid)
        gone = pid not in {p["id"] for p in d.get("/api/profiles")["profiles"]}
        d.call("POST", "/api/profiles/builtin", {"id": pid})
        report(gone and files_of(d, pid) == want, "store: built-in profile %s removed, put back and the same as in the repository" % pid)


def case_picture(b):
    d, path = b.dash, "/api/background/32"
    before = used(d)
    for name, data in (("small", animation(1, 40, 2)), ("the largest", largest_picture())):
        t0 = time.time()
        d.raw("PUT", path, data, 90)
        up = time.time() - t0
        t0 = time.time()
        same = d.raw("GET", path, None, 90) == data
        report(same, "store: %s picture, %d KB, up in %.1f s, down in %.1f s, the same" % (name, len(data) // 1024, up, time.time() - t0))
    good = d.raw("GET", path, None, 90)
    data = animation(2, 100, 4)
    broken = {"cut off": data[:-7], "another kind of file": b"GIF89a" + data[6:], "empty": b"",
              "impossible size": data[:4] + b"\xff\xff\xff\xff" + data[8:], "too large": bytes(MOST + 1)}
    for name, bad in broken.items():
        code, text = refused(d, "PUT", path, bad)
        report(400 <= code < 500 and text and d.raw("GET", path, None, 90) == good, "store: a picture that is %s: %d %s" % (name, code, text))
    d.call("DELETE", path)
    report(abs(used(d) - before) <= 16384, "store: the room is back after removing the picture (%+d bytes)" % (used(d) - before))


def case_startup(b):
    d, path = b.dash, "/api/startup/custom"
    try:
        own = d.raw("GET", path, None, 90)
    except urllib.error.HTTPError:
        own = None
    data = animation(5, 200, 20)
    d.raw("PUT", path, data, 90)
    report(d.raw("GET", path, None, 90) == data, "store: a startup picture of %d KB, the same" % (len(data) // 1024))
    if own is None:
        d.call("DELETE", path)
    else:
        d.raw("PUT", path, own, 90)
        report(d.raw("GET", path, None, 90) == own, "store: the user's own startup picture is back (%d KB)" % (len(own) // 1024))


def case_profile(b):
    d, before = b.dash, used(b.dash)
    want = repo_files("haltech")
    p = json.loads(want["profile.json"])
    p.update(id=PROFILE, name="Bench, with \"quotes\", <tags> and é 漢")
    sig = json.loads(want["signals.json"])
    grown = dict(sig, messages=[])
    n = 0
    while len(json.dumps(grown)) < 3 * 1024 * 1024:  # many more messages than any ECU has
        for m in sig["messages"]:
            grown["messages"].append(dict(m, id=(m["id"] + n) % 0x1FFFFFFF, ext=True) if n else m)
        n += 0x800
    big = dict(want, **{"profile.json": json.dumps(p).encode(), "signals.json": json.dumps(grown).encode()})
    t0 = time.time()
    for f, data in big.items():
        d.raw("PUT", "/api/profiles/file?id=%s&name=%s" % (PROFILE, f), data, 120)
    d.call("POST", "/api/profiles/commit", {"id": PROFILE, "files": list(FILES), "activate": False}, 120)
    took = time.time() - t0
    report(files_of(d, PROFILE) == big, "store: a profile with %d messages, %d KB, stored in %.1f s, the same" % (
        len(grown["messages"]), sum(map(len, big.values())) // 1024, took))
    for name, f, data in (("profile.json that is no JSON", "profile.json", b"{\"schema\":1,"), ("mapping.json of another version", "mapping.json", b"{\"schema\":99}"),
                          ("signals.json that is cut off", "signals.json", want["signals.json"][:5000])):
        d.raw("PUT", "/api/profiles/file?id=%s&name=%s" % (PROFILE, f), data)
        code, text = refused(d, "POST", "/api/profiles/commit", json.dumps({"id": PROFILE, "files": [f], "activate": False}).encode())
        report(400 <= code < 500 and text and files_of(d, PROFILE) == big, "store: a %s: %d %s" % (name, code, text))
    d.call("DELETE", "/api/profiles?id=" + PROFILE)
    report(abs(used(d) - before) <= 16384, "store: the room is back after removing the profile (%+d bytes)" % (used(d) - before))


def case_screen(b):
    d = b.dash
    try:
        with open(os.path.join(ROOT, "test", "fixtures", "display_full.json"), encoding="utf-8") as f:
            full = json.load(f)
    except OSError:
        full = json.loads(json.dumps(b.screen))
        full["pages"] = (full["pages"] * 10)[:10]
    d.call("PUT", "/api/screen", full)
    once = d.get("/api/screen")["config"]
    d.call("PUT", "/api/screen", once)
    report(d.get("/api/screen")["config"] == once, "store: display.json with %d pages, twice through the dashboard, the same" % len(once["pages"]))
    for name, bad in (("no JSON", b"{\"pages\": ["), ("a list", b"[1,2]"), ("another version", b"{\"schema\":99,\"pages\":[]}"), ("empty", b"")):
        code, text = refused(d, "PUT", "/api/screen", bad)
        report(400 <= code < 500 and text and d.get("/api/screen")["config"] == once, "store: a display.json that is %s: %d %s" % (name, code, text))
    d.call("PUT", "/api/screen", b.screen)
    report(d.get("/api/screen")["config"] == b.screen, "store: the user's own display.json is back")


def case_count(b):
    """LittleFS counts a file twice that is open while it is opened again: the room has to stay the same all the same."""
    d = b.dash
    sizes = {str(f["id"]): f["size"] for f in d.get("/api/background")["files"]}
    pages = {i: sizes.get(str(p.get("background", {}).get("file"))) for i, p in enumerate(b.screen["pages"])}
    pages = {i: n for i, n in pages.items() if n and b.screen["pages"][i]["background"].get("type") in ("gif", "picture")}
    if not pages or len(b.screen["pages"]) < 2:
        return print("      count: left out, as no page with a picture can be switched to")
    page = max(pages, key=pages.get)
    before, seen, dbc = None, [], repo_files("me442")["source.dbc"]
    try:
        for _ in range(3):
            d.call("POST", "/api/page", {"index": next(i for i in range(len(b.screen["pages"])) if i != page)})
            time.sleep(4)
            d.call("POST", "/api/page", {"index": page})
            for _ in range(8):  # while the screen reads it
                d.get("/api/background")
                d.raw("PUT", "/api/profiles/file?id=%s&name=source.dbc" % PROFILE, dbc)  # so that it is counted again
                now = d.get("/api/info")["device"]["fsUsed"]
                before = before or now
                seen.append((now - before) // 1024)
                time.sleep(0.1)
    finally:
        try:
            d.call("DELETE", "/api/profiles?id=" + PROFILE)
        except urllib.error.HTTPError:
            pass
        d.call("POST", "/api/page", {"index": b.screen.get("activePage", 0)})
    report(max(map(abs, seen)) <= 64, "store: what is in use stays the same while a picture of %d KB is read (%d to %d KB more, %d times)" % (
        pages[page] // 1024, min(seen), max(seen), len(seen)))


def case_full(b):
    d = b.dash
    logs = {g["id"] for g in d.get("/api/logs")["logs"]}
    taken = {str(f["id"]) for f in d.get("/api/background")["files"]}
    hashes = {i: hashlib.sha256(d.raw("GET", "/api/background/" + i, None, 90)).hexdigest() for i in taken}
    data, mine, said = largest_picture(9), [], None
    for place in (str(i) for i in range(32, 0, -1)):
        if place in taken:
            continue
        code, text = refused(d, "PUT", "/api/background/" + place, data, 120)
        if code != 200:
            said = "%d %s" % (code, text)
            break
        mine.append(place)
        print("      place %s: %d KB free after it, %d logs" % (place, (d.get("/api/background")["free"]) // 1024, len(d.get("/api/logs")["logs"])))
    left = {g["id"] for g in d.get("/api/logs")["logs"]}
    report(bool(said), "store: full after %d pictures of 2 MB; %d of %d logs made way; it says: %s" % (
        len(mine), len(logs - left), len(logs), said))
    m = re.search(r"\((\d+) KB free\)", said or "")
    time.sleep(6)  # the screen reads its picture again after each change
    free = d.get("/api/background")["free"] // 1024
    report(bool(m) and abs(int(m.group(1)) - free) <= 192, "store: the free room in the message is right (%s KB, and %d KB with what the logs can give)" % (m and m.group(1), free))
    intact = all(hashlib.sha256(d.raw("GET", "/api/background/" + i, None, 90)).hexdigest() == h for i, h in hashes.items())
    report(intact and all(d.raw("GET", "/api/background/" + i, None, 90) == data for i in mine), "store: every picture is whole")
    code, text = refused(d, "PUT", "/api/screen", json.dumps(b.screen).encode())
    report(code == 200, "store: the settings can still be saved when it is full (%d %s)" % (code, text))
    for i in mine:
        d.call("DELETE", "/api/background/" + i)
    report({str(f["id"]) for f in d.get("/api/background")["files"]} == taken, "store: only the pictures of before are left")


def console(b, *lines, timeout=20.0, quiet=0.3):
    """The answers with everything in them: Console.cmd leaves out lines that begin with "[", and those of the hooks do."""
    con = bench.Console(b.port, "dashboard")
    con.cmd("log off", quiet=0.1)  # on again after every restart
    try:
        text = b""
        for line in lines:
            con.ser.write((line + "\n").encode())
            end = last = time.time()
            while time.time() < end + timeout and time.time() - last < quiet + 0.3:
                more = con.ser.read(4096)
                if more:
                    text, last = text + more, time.time()
        return text.decode("utf-8", "replace").replace("\r", "")
    finally:
        con.close()


def restart(b):
    """Restarts as the web page does, and waits for the page."""
    b.dash.call("POST", "/api/restart")
    time.sleep(1.5)
    return b.back()[1]


def until(what, seconds, every=1.0):
    t0 = time.time()
    while time.time() - t0 < seconds:
        got = what()
        if got:
            return got
        time.sleep(every)
    return what()


def with_values(b):
    """The profile of the ECU that the simulator plays, as without values nothing is logged."""
    b.dash.call("POST", "/api/profiles/active", {"id": "me442"})
    if not until(lambda: b.dash.get("/api/logs")["running"], 30):
        sys.exit("Nothing is logged: let the simulator play the ME442 with `scenario drive`.")


def case_tight(b):
    """The storage says that hardly anything is free (`btake`): less than the logs could make by going."""
    d = b.dash
    try:
        with_values(b)
        time.sleep(20)
        auto = [g for g in d.get("/api/logs")["logs"] if g.get("running") and g["kind"] == "automatic"]
        for g in auto:  # one that counts, and one that somebody saved
            d.call("POST", "/api/logs/%d/save" % g["id"])
        time.sleep(6)
        before = d.get("/api/logs")
        console(b, "btake 100")
        d.raw("PUT", "/api/background/32", animation(1, 8, 1))  # something is stored: the logs count again
        full = until(lambda: d.get("/api/logs")["full"], 40)
        console(b, "brounds", quiet=2.0)
        time.sleep(30)
        rounds = re.search(r"\[rounds\].*", console(b, "brounds", quiet=2.0))
        after = d.get("/api/logs")
        report(bool(full) and len(before["logs"]) >= 2 and {g["id"] for g in before["logs"]} <= {g["id"] for g in after["logs"]},
               "store: no room for a log: it says so, and the %d there are (%d KB) stay" % (len(before["logs"]), before["all"] // 1024))
        print("      the screen meanwhile: %s" % (rounds.group(0) if rounds else "?"))
    finally:
        console(b, "btake -1")
    # Without another change it looks again after ten minutes.
    d.call("DELETE", "/api/background/32")
    for g in [g for g in d.get("/api/logs")["logs"] if g["kind"] == "saved"][:1]:
        d.call("DELETE", "/api/logs/%d" % g["id"])
    report(until(lambda: not d.get("/api/logs")["full"] and d.get("/api/logs")["running"], 40), "store: with room again, the logs go on by themselves")
    d.call("POST", "/api/profiles/active", {"id": b.active})


def case_reserve(b):
    """While a drive is logged a large picture comes: do the logs know afterwards what is left? They count when it begins, and the
    count can come when half of it is there."""
    d = b.dash
    try:
        with_values(b)
        time.sleep(8)
        taken = num(r"really (\d+)", console(b, "btake 2700")) - 2700
        picture = animation(2, 300, 18)
        d.raw("PUT", "/api/background/32", picture, 120)
        time.sleep(10)
        logs = d.get("/api/logs")
        free = d.get("/api/background")["free"] - logs["all"] - taken * 1024  # that answer counts the logs as room, and nothing of `btake`
        thinks = logs["most"] + 1024 * 1024 - logs["all"]  # that is what they keep free
        report(abs(thinks - free) < 150 * 1024, "store: after a picture of %d KB %d KB is free, and the logs count on %d KB" % (len(picture) // 1024, free // 1024, thinks // 1024))
    finally:
        console(b, "btake -1")
        d.call("DELETE", "/api/background/32")
        d.call("POST", "/api/profiles/active", {"id": b.active})


def case_unread(b):
    d, path = b.dash, "/config/display.json"
    d.call("PUT", "/api/screen", b.screen)
    pages = len(b.screen["pages"])
    said = console(b, "bspoil " + path, quiet=3.0)
    if "back as it was" in said:  # an earlier run broke off
        said = console(b, "bspoil " + path, quiet=3.0)
    half = num(r"(\d+) of \d+ bytes left", said)
    if not half:
        return report(False, "store: the file could not be spoiled (%s)" % said.strip())
    try:
        restart(b)
        now = d.get("/api/screen")
        report(any("WITHOUT your alerts" in w for w in now["warnings"]), "store: half a display.json is said on the web page: %s" % (now["warnings"] or "nothing"))
        d.call("POST", "/api/page", {"index": 1})
        time.sleep(4)
        restart(b)
        size = num(r"\[size\] (-?\d+)", console(b, "bsize " + path))
        report(size == half, "store: another page and two restarts do not write over it (%s bytes, it had %d)" % (size, half))
        console(b, "bspoil " + path, quiet=3.0)
        restart(b)
        now = d.get("/api/screen")
        report(now["config"] == b.screen and not any("WITHOUT" in w for w in now["warnings"]), "store: with the file back, all %d pages are there again" % pages)
    finally:
        d.call("PUT", "/api/screen", b.screen)


def case_early(b):
    d = b.dash
    try:
        with_values(b)
        other = (b.screen.get("activePage", 0) + 1) % len(b.screen["pages"])
        d.call("POST", "/api/page", {"index": other})
        restart(b)  # at once
        report(d.get("/api/screen")["config"].get("activePage", 0) == other, "store: a page chosen right before a restart is the page after it")
        before = {g["id"] for g in d.get("/api/logs")["logs"]}
        d.call("POST", "/api/restart")
        con = bench.Console(b.port, "dashboard")
        while num(r"Uptime:\s+([\d.]+) s", con.cmd("stats"), 99.0, float) > 5:  # it goes on for a moment before it restarts
            time.sleep(0.1)
        con.cmd("brecord on")
        time.sleep(3.8)
        con.cmd("brecord off")  # before anything was written: this log is easily forgotten
        up = num(r"Uptime:\s+([\d.]+) s", con.cmd("stats"), None, float)
        con.close()

        def answers():
            try:
                return d.get("/api/logs")
            except OSError:
                return None

        until(answers, 60)
        time.sleep(12)
        new = [g for g in d.get("/api/logs")["logs"] if g["id"] not in before and g["kind"] == "recorded"]
        length = (new[0]["to"] - new[0]["from"]) / 1000 if new else 0
        # It begins with the first message, which comes 2 to 3 s after the start: before it there is nothing to log.
        report(len(new) == 1 and 0.5 < length <= 4.5, "store: recorded for 3.8 s and stopped %s s after the start: a log of %.1f s" % (up, length))
        for g in new:
            d.call("DELETE", "/api/logs/%d" % g["id"])
    finally:
        d.call("POST", "/api/page", {"index": b.screen.get("activePage", 0)})
        d.call("POST", "/api/profiles/active", {"id": b.active})


CASES = {"builtin": case_builtin, "picture": case_picture, "startup": case_startup, "profile": case_profile, "screen": case_screen, "count": case_count, "full": case_full,
         "tight": case_tight, "reserve": case_reserve, "unread": case_unread, "early": case_early}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cases", nargs="*", help=", ".join(CASES))
    p.add_argument("--dash")
    p.add_argument("--host")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    b = Bench(args)
    for name in args.cases or [c for c in CASES if c not in ("tight", "reserve", "unread", "early")]:
        CASES[name](b)
    sys.exit(1 if bench.FAILURES else 0)


if __name__ == "__main__":
    main()
