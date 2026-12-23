#pragma once

// Safe mode: after three crashes in a row the dashboard starts with the standard screen, and
// writes no file, so a setting that makes the firmware crash cannot keep it in a restart loop. The
// profile stays the one that was chosen, and the alerts go on: values of another ECU, or an alarm
// that is silently off, are worse than a crash. It can be the profile or an alert that crashes: after
// three more the dashboard reads neither, and shows no values at all, never those of another profile.
// And when it is opening the storage that crashes, that stays closed after another three.
// The firmware keeps the count in RTC memory (dash::RtcCount, lost at power-off); these rules say
// what a start does with it.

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

enum class SafeStage : uint8_t {
    Off,
    Standard,  // the standard screen, with the chosen profile and the alerts
    NoValues,  // still crashing: the profile and the settings are not read
    NoStorage, // and then: the storage is not opened either
};

struct CrashGuard {
    static constexpr uint32_t kSafeModeAfter = 3;
    static constexpr uint32_t kNoValuesAfter = 6;
    static constexpr uint32_t kNoStorageAfter = 9;
    // Then the count starts again at 0. Long enough that a setting which crashes the board a
    // minute or two after the start (a page, a gauge, the first data) still adds up.
    static constexpr uint32_t kStableAfterMs = 5 * 60 * 1000;

    // The crashes in a row, counting the reset that started this run. `stored` is the count
    // kept in RTC memory, `storedValid` whether that record survived the reset. A crash counts
    // one more; a brownout counts nothing and clears nothing; a restart, the reset pin or a
    // power-on start again from 0.
    static uint32_t countAfterReset(ResetCause cause, bool storedValid, uint32_t stored);

    static SafeStage stage(uint32_t count) {
        if (count >= kNoStorageAfter) return SafeStage::NoStorage;
        if (count >= kNoValuesAfter) return SafeStage::NoValues;
        return count >= kSafeModeAfter ? SafeStage::Standard : SafeStage::Off;
    }
};

}  // namespace dash
