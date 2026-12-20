#include "crash_report.h"

#include <cstdio>
#include <cstring>

namespace dash {
namespace {

constexpr size_t kMaxReason = 200;
constexpr uint32_t kChipCauses = 64;  // from here on ESP-IDF's own numbers

// The tasks of this firmware and of what it is built on.
constexpr const char* kTasks[] = {
    "display", "can",  "net",   "console",  "serial_log", "update",         "loopTask",  "main",    "httpd",     "wifi",
    "tiT",     "mdns", "IDLE0", "IDLE1",    "ipc0",       "ipc1",           "esp_timer", "Tmr Svc", "async_udp", "sys_evt",
    "arduino_events",
};

// How a reason starts. What follows is a text from the code, with a task, a file or a line in it.
constexpr const char* kReasons[] = {
    "assert failed: ",
    "abort() was called at PC ",
    "***ERROR*** A stack overflow in task ",
    "Stack smashing protect failure!",
    "Task watchdog got triggered.",
};

struct Cause {
    uint32_t number;
    const char* words;
};

constexpr Cause kCauses[] = {
    {0, "an instruction that does not exist (IllegalInstruction)"},
    {2, "a jump to a place without code (InstructionFetchError)"},
    {3, "memory read or written in a way it does not allow (LoadStoreError)"},
    {6, "a division by zero (IntegerDivideByZero)"},
    {9, "memory read or written across a boundary (LoadStoreAlignment)"},
    {20, "a jump to a place without code (InstFetchProhibited)"},
    {28, "read from an address that does not exist (LoadProhibited)"},
    {29, "written to an address that does not exist (StoreProhibited)"},
    {kChipCauses + 1, "a watched address was touched, usually a stack that is full (debug exception)"},
    {kChipCauses + 2, "a second crash while handling the first (double exception)"},
    {kChipCauses + 5, "interrupts were off for too long on core 0 (interrupt watchdog)"},
    {kChipCauses + 6, "interrupts were off for too long on core 1 (interrupt watchdog)"},
    {kChipCauses + 7, "flash or PSRAM read while it could not be (cache error)"},
};

const char* kindWords(CrashKind k) {
    switch (k) {
        case CrashKind::Crash: return "a crash";
        case CrashKind::TaskWatchdog: return "the watchdog: a task hung";
        case CrashKind::InterruptWatchdog: return "the watchdog: the processor hung";
        case CrashKind::Watchdog: return "the watchdog";
        case CrashKind::Unknown: break;
    }
    return "not known, the power went off after it";
}

std::string taskName(const std::string& task) {
    for (const char* t : kTasks) {
        if (task == t) return task;
    }
    return "unknown";
}

std::string reasonWords(const CrashFacts& f) {
    for (const char* start : kReasons) {
        if (f.reason.compare(0, std::strlen(start), start) != 0) continue;
        std::string out;
        for (const char c : f.reason) {
            if (out.size() >= kMaxReason) break;
            const char p = c > 0x20 && c < 0x7F ? c : ' ';  // on one line
            if (p != ' ' || (!out.empty() && out.back() != ' ')) out += p;
        }
        return out;
    }
    if (!f.reason.empty()) return "the firmware stopped by itself, in words this one does not know";
    if (!f.hasCause) return "unknown";
    for (const Cause& c : kCauses) {
        if (c.number == f.cause) return c.words;
    }
    return f.cause < 2 * kChipCauses ? "exception " + std::to_string(f.cause) : "unknown";
}

bool isCode(uint32_t address, const std::vector<CodeRange>& code) {
    for (const CodeRange& r : code) {
        if (address >= r.from && address < r.to) return true;
    }
    return false;
}

}  // namespace

std::string crashVersion(const std::string& version) {
    if (version.empty() || version.size() > 32 || version[0] < '0' || version[0] > '9') return "unknown";
    for (const char c : version) {
        const bool fits = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
        if (!fits) return "unknown";
    }
    return version;
}

std::string crashReportText(const CrashFacts& f, const std::vector<CodeRange>& code) {
    std::string s = "MX5 Dash crash report\n";
    s += "Firmware that crashed:  " + crashVersion(f.crashedVersion) + "\n";
    s += "Firmware that runs now: " + crashVersion(f.runningVersion) + "\n";
    s += std::string("Restarted by: ") + kindWords(f.kind) + "\n";
    if (f.inARow > 0) s += "Crashes in a row: " + std::to_string(f.inARow) + "\n";
    // The watchdog names the task that hung in the reason; this is the one it broke off.
    s += (f.kind == CrashKind::TaskWatchdog ? "Task at that moment: " : "Task: ") + taskName(f.task) + "\n";
    s += "Reason: " + reasonWords(f) + "\n";
    s += "Places in the program, the last one first:\n";
    size_t written = 0;
    for (const uint32_t address : f.places) {
        if (!isCode(address, code)) continue;
        char line[16];
        std::snprintf(line, sizeof line, "  0x%08lx\n", (unsigned long)address);
        s += line;
        ++written;
    }
    if (written == 0) s += "  none\n";
    else if (f.placesBrokeOff) s += "  (the list broke off here)\n";
    return s;
}

}  // namespace dash
