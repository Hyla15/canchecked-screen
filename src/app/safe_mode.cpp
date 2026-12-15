#include "safe_mode.h"

#include <esp_attr.h>
#include <esp_system.h>

#include <atomic>

#include "app/app_state.h"
#include "dashcore/crash_guard.h"
#include "dashcore/ms_time.h"
#include "dashcore/rtc_count.h"

namespace app {
namespace {

RTC_NOINIT_ATTR dash::RtcCount rtcCrashes;
std::atomic<bool> safe{false};
uint32_t crashes = 0;
esp_reset_reason_t reason = ESP_RST_UNKNOWN;
bool countCleared = false;

dash::ResetCause causeOf(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON: return dash::ResetCause::PowerOn;
        case ESP_RST_SW: return dash::ResetCause::Software;
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return dash::ResetCause::Crash;
        case ESP_RST_BROWNOUT: return dash::ResetCause::Brownout;
        case ESP_RST_EXT:
        case ESP_RST_USB:
        case ESP_RST_JTAG: return dash::ResetCause::External;
        default: return dash::ResetCause::Other;
    }
}

const char* crashName(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_PANIC: return "a crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "the watchdog";
        default: return "a reset";
    }
}

}  // namespace

void beginSafeMode() {
    reason = esp_reset_reason();
    crashes = dash::CrashGuard::countAfterReset(causeOf(reason), rtcCrashes.valid(), rtcCrashes.count);
    rtcCrashes.set(crashes);
    safe.store(dash::CrashGuard::safeMode(crashes));
    if (safe.load()) {
        logf("[safe mode] %lu crashes in a row (the last: %s): built-in profile, standard screen; neither "
             "is written. Save a change on the web page or restart to leave it.",
             (unsigned long)crashes, crashName(reason));
    } else if (crashes > 0) {
        logf("[safe mode] %lu crash%s in a row; safe mode after %lu", (unsigned long)crashes, crashes == 1 ? "" : "es",
             (unsigned long)dash::CrashGuard::kSafeModeAfter);
    }
}

bool safeMode() { return safe.load(); }

uint32_t crashesInARow() { return crashes; }

std::string safeModeReason() {
    if (!safe.load()) return std::string();
    return std::to_string(crashes) + " crashes in a row (the last: " + crashName(reason) + ")";
}

void leaveSafeMode() {
    if (safe.exchange(false)) logf("[safe mode] left: a change was saved; the stored files are used again");
}

void crashGuardTick(uint32_t nowMs) {
    if (countCleared || !dash::msElapsed(nowMs, 0, dash::CrashGuard::kStableAfterMs)) return;
    countCleared = true;
    rtcCrashes.set(0);
    if (!safe.load()) crashes = 0;  // as the next start will count; in safe mode the reason stays
}

}  // namespace app
