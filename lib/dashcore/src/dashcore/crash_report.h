#pragma once

// The report of a crash, as a text anyone can read and send on. The chip leaves a copy of part of
// its memory behind, in which a password can be. The firmware takes these facts out of it and
// erases it; nothing else goes into the report, so it cannot hold a password or a network name.

#include <cstdint>
#include <string>
#include <vector>

namespace dash {

enum class CrashKind : uint8_t {
    Unknown,            // the power went off before this start
    Crash,
    TaskWatchdog,       // a task did not come round any more
    InterruptWatchdog,  // the chip itself did not
    Watchdog,
};

// Addresses that lie in the program.
struct CodeRange {
    uint32_t from = 0;
    uint32_t to = 0;  // not included
};

struct CrashFacts {
    std::string crashedVersion;  // the firmware that crashed, "" when it is not known
    std::string runningVersion;
    CrashKind kind = CrashKind::Unknown;
    uint32_t inARow = 0;         // 0: not known
    std::string task;
    std::string reason;          // what the code said when it stopped by itself, "" when it did not
    bool hasCause = false;
    uint32_t cause = 0;          // otherwise: the number of the exception
    std::vector<uint32_t> places;  // the last one first
    bool placesBrokeOff = false;
};

// Everything is checked before it is written down, as the copy of the memory can be damaged: a
// version that does not look like one, a task the firmware does not have, a reason in unknown words
// and an address outside `code` are left out.
std::string crashReportText(const CrashFacts& facts, const std::vector<CodeRange>& code);

// `version` as it may be shown and used in a file name, "unknown" when it is not one.
std::string crashVersion(const std::string& version);

}  // namespace dash
