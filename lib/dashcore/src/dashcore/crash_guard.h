#pragma once

// Safe mode: after three crashes in a row the dashboard starts with its built-in profile and
// the standard screen, and writes no file, so a setting or a profile that makes the firmware
// crash cannot keep it in a restart loop. The firmware keeps the count in RTC memory
// (dash::RtcCount, lost at power-off); these rules say what a start does with it.

#include <cstdint>

namespace dash {

enum class ResetCause : uint8_t {
    PowerOn,   // RTC memory is empty
    Software,  // a restart: the user, an update, CAN recovery
    Crash,     // panic, task or interrupt watchdog, other watchdogs
    Brownout,  // a voltage dip, such as starting the engine
    External,  // the reset pin, USB (flashing)
    Other,
};

struct CrashGuard {
    static constexpr uint32_t kSafeModeAfter = 3;
    // Then the count starts again at 0. Long enough that a setting which crashes the board a
    // minute or two after the start (a page, a gauge, the first data) still adds up.
    static constexpr uint32_t kStableAfterMs = 5 * 60 * 1000;

    // The crashes in a row, counting the reset that started this run. `stored` is the count
    // kept in RTC memory, `storedValid` whether that record survived the reset. A crash counts
    // one more; a brownout counts nothing and clears nothing; a restart, the reset pin or a
    // power-on start again from 0.
    static uint32_t countAfterReset(ResetCause cause, bool storedValid, uint32_t stored);

    static bool safeMode(uint32_t count) { return count >= kSafeModeAfter; }
};

}  // namespace dash
