#pragma once

#include <cstdint>
#include <string>

#include "dashcore/crash_guard.h"

// Safe mode (dash::CrashGuard): after three crashes in a row the dashboard starts with its
// built-in profile and the standard screen, and writes no file of yours, so a setting or a
// profile that makes the firmware crash cannot keep it in a restart loop. A save on the web
// page (the screen, a profile) or a restart leaves it.
namespace app {

// Why the dashboard last started.
dash::ResetCause resetCause();

// setup(), before the profile is loaded: counts this start from the reset reason and the
// record in RTC memory.
void beginSafeMode();

bool safeMode();
uint32_t crashesInARow();
std::string safeModeReason();  // "" when not in safe mode

// A save: the stored files are used again (the caller reloads).
void leaveSafeMode();

// Net task: after dash::CrashGuard::kStableAfterMs without a crash the count goes back to 0.
void crashGuardTick(uint32_t nowMs);

}  // namespace app
