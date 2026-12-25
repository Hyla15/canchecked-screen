#!/usr/bin/env python3
"""Hooks the bench's measuring and trial code into a worktree (tools/bench_hooks/README.md).

    git worktree add --detach C:/repo/canchecked-bench HEAD
    python tools/bench_hooks/apply.py C:/repo/canchecked-bench [--broken=crash|dead]

--broken: firmware for tools/bench_ota.py that crashes at the start, or that never starts its web page.

It changes sources there, so the worktree has to be a clean checkout and may not be this repository.
"""

import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def main():
    broken = sys.argv[2][9:] if len(sys.argv) == 3 and sys.argv[2].startswith("--broken=") else ""
    if len(sys.argv) != (3 if broken else 2) or broken not in ("", "crash", "dead"):
        sys.exit(__doc__)
    tree = os.path.abspath(sys.argv[1])
    if os.path.normcase(tree) == os.path.normcase(ROOT):
        sys.exit("Not in the repository itself: make a worktree for it.")

    def sub(path, *pairs, include=True):
        p = os.path.join(tree, path)
        with open(p, encoding="utf-8", newline="") as f:
            s = f.read().replace("\r\n", "\n")
        for old, new in pairs:
            if s.count(old) != 1:
                sys.exit("%s: found %d times, not once: %s" % (path, s.count(old), old))
            s = s.replace(old, new)
        if include:
            s = '#include "hooks.h"\n' + s
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(s)

    for name in ("hooks.h", "hooks.cpp"):
        shutil.copy(os.path.join(HERE, name), os.path.join(tree, "src", name))

    sub("src/main.cpp", ("void setup() {\n", "void setup() {\n    bench::started();\n"))
    with open(os.path.join(tree, "src/main.cpp"), encoding="utf-8") as f:
        if "heap_caps_malloc_extmem_enable(700)" in f.read():  # not in the firmware of before
            sub("src/main.cpp", ("heap_caps_malloc_extmem_enable(700)", "heap_caps_malloc_extmem_enable(bench::extmem(700))"), include=False)
    with open(os.path.join(tree, "src/app/runtime.cpp"), encoding="utf-8") as f:
        now = "storage::readOwnFile(kScreenPath, text);\n" in f.read()  # or the firmware of before
    sub("src/app/runtime.cpp",
        ("    const storage::Found found = storage::readOwnFile(kScreenPath, text);\n",
         "    const storage::Found found = bench::trialOn.load() ? (text = bench::trial, storage::Found::Yes) : storage::readOwnFile(kScreenPath, text);\n") if now else
        ("    if (!storage::readFile(kScreenPath, text)) return dash::defaultScreenConfig();\n",
         "    if (bench::trialOn.load()) text = bench::trial;\n"
         "    else if (!storage::readFile(kScreenPath, text)) return dash::defaultScreenConfig();\n"),
        ("bool writeScreen(const dash::ScreenConfig& cfg) {\n",
         "bool writeScreen(const dash::ScreenConfig& cfg) {\n    if (bench::trialOn.load()) return true;\n"))
    sub("src/storage/profile_store.cpp",
        ("        if (!validId(idx.active)) {\n",
         "        if (bench::simProfile()) idx.active = \"me442\";\n        if (!validId(idx.active)) {\n"))
    sub("src/display/display_driver.cpp",
        ("void DisplayDriver::sendStrip(const Rect& area) {\n",
         "void DisplayDriver::sendStrip(const Rect& area) {\n    bench::strip(strip(), area.x, area.y, area.w, area.h);\n"))
    sub("src/display/layout_engine.cpp", ("    compositor_.flush();\n", "    compositor_.flush();\n    bench::flushed();\n"),
        ("if (needsRebuild(nowMs) || backdropIn) rebuild();", "if (needsRebuild(nowMs) || backdropIn || bench::drawAgain()) rebuild();"))
    sub("src/display/wifi_screen.cpp", ("if (now.shows != Shows::Nothing && !(now == drawn_) && !draw(display, now)) {",
                                        "if (now.shows != Shows::Nothing && (bench::drawAgain() || !(now == drawn_)) && !draw(display, now)) {"))
    with open(os.path.join(tree, "src/display/layout_engine.cpp"), encoding="utf-8") as f:
        if "logs::mark(dash::LogMark::Kind::Alarm, name, nowMs);" in f.read():  # not in the firmware of before the logs
            sub("src/display/layout_engine.cpp", ("        logs::mark(dash::LogMark::Kind::Alarm, name, nowMs);\n",
                                                  "        logs::mark(dash::LogMark::Kind::Alarm, name, nowMs);\n        bench::alarm(name, nowMs);\n"), include=False)
    logs = os.path.join(tree, "src/app/logs.cpp")
    if os.path.exists(logs):
        sub("src/app/logs.cpp", ("        at += n;\n        const app::Lock lock(stateMutex);\n", "        at += n;\n        bench::writes.fetch_add(1);\n        const app::Lock lock(stateMutex);\n"))
    sub("src/tasks/display_task.cpp",
        ("        const uint32_t took = micros() - t0;\n",
         "        const uint32_t took = micros() - t0;\n        bench::updated(t0, took);\n"),
        ("            wifiShown = true;\n", "            wifiShown = true;\n            bench::flushed();\n"))
    sub("src/tasks/console_task.cpp",
        ("constexpr size_t kLineMax = 96;", "constexpr size_t kLineMax = 400;"),
        ("    for (const auto& command : kCommands) {\n",
         "    if (bench::command(name, a1, a2)) return;\n    for (const auto& command : kCommands) {\n"))
    # The board's own requests (bget and so on), and those of the PC that `bopen` names.
    sub("src/web/server.cpp",
        ("    return dash::onOwnWifi(ipv4Of(local), ipv4Of(peer));",
         "    if (ipv4Of(peer) == 0x7F000001 || bench::openFor(ipv4Of(peer))) return true;\n    return dash::onOwnWifi(ipv4Of(local), ipv4Of(peer));"),
        # That PC reaches it at its address on the home network, which is no name of the own Wi-Fi.
        ("    return onOwnWifi(req) && !dash::isOwnHost(", "    return onOwnWifi(req) && !bench::openFor(0) && !dash::isOwnHost("),
        ("    r.host = header(req, \"Host\");\n", "    r.host = bench::openFor(0) ? \"192.168.4.1\" : header(req, \"Host\");\n"))
    sub("src/storage/fs_util.cpp",
        ("    return total > used ? total - used : 0;",
         "    const size_t free = total > used ? total - used : 0, less = bench::taken.load();\n"
         "    return free > less ? free - less : 0;"))
    if broken == "crash":
        sub("src/main.cpp", ("    Serial.println(\"Type 'help' for commands.\");\n", "    delay(1500);\n    abort();\n"), include=False)
    if broken == "dead":
        sub("src/tasks/net_task.cpp", ("        if (web::start()) return webRetry.started();\n", ""), include=False)
    print("hooks applied to " + tree)


if __name__ == "__main__":
    main()
