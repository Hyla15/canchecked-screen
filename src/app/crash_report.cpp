#include "crash_report.h"

#include <ArduinoJson.h>
#include <esp_core_dump.h>
#include <esp_system.h>

#include <iterator>
#include <memory>

#include "app/app_state.h"
#include "app/firmware_info.h"
#include "app/lock.h"
#include "app/safe_mode.h"
#include "dashcore/crash_report.h"
#include "ota/ota.h"
#include "storage/fs_util.h"

// Where the program lies in memory (from the linker).
extern "C" {
extern const char _iram_text_start;
extern const char _iram_text_end;
extern const char _stext;
}

namespace app {
namespace {

constexpr const char* kPath = "/config/crash.json";
constexpr uint32_t kSlotBytes = 0x300000;  // no firmware is larger, also not the one that crashed

SemaphoreHandle_t mutex = nullptr;  // guards `last`
CrashReport last;

dash::CrashKind kindOf(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_PANIC: return dash::CrashKind::Crash;
        case ESP_RST_TASK_WDT: return dash::CrashKind::TaskWatchdog;
        case ESP_RST_INT_WDT: return dash::CrashKind::InterruptWatchdog;
        case ESP_RST_WDT: return dash::CrashKind::Watchdog;
        default: return dash::CrashKind::Unknown;
    }
}

uint32_t addressOf(const char& symbol) { return uint32_t(reinterpret_cast<uintptr_t>(&symbol)); }

// The facts in the copy of the memory. False when it cannot be read; nothing is filled in then.
bool readDump(dash::CrashFacts& f) {
    if (esp_core_dump_image_check() != ESP_OK) return false;
    const auto summary = std::make_unique<esp_core_dump_summary_t>();
    if (esp_core_dump_get_summary(summary.get()) != ESP_OK) return false;
    const auto text = [](const auto& field) {
        const char* s = reinterpret_cast<const char*>(field);
        return std::string(s, strnlen(s, sizeof field));
    };
    f.crashedVersion = ota::versionOf(text(summary->app_elf_sha256));
    f.task = text(summary->exc_task);
    f.hasCause = true;
    f.cause = summary->ex_info.exc_cause;
    const esp_core_dump_bt_info_t& bt = summary->exc_bt_info;
    const uint32_t depth = bt.depth < std::size(bt.bt) ? bt.depth : std::size(bt.bt);
    if (depth == 0) f.places.push_back(summary->exc_pc);
    f.places.insert(f.places.end(), bt.bt, bt.bt + depth);
    f.placesBrokeOff = bt.corrupted;
    char reason[256] = {};
    if (esp_core_dump_get_panic_reason(reason, sizeof reason) == ESP_OK) f.reason = text(reason);
    return true;
}

void readStored() {
    std::string json;
    if (!storage::readFile(kPath, json)) return;
    JsonDocument d;
    if (deserializeJson(d, json)) return;
    last.version = d["version"] | "";
    last.text = d["text"] | "";
}

void store() {
    JsonDocument d;
    d["version"] = last.version;
    d["text"] = last.text;
    std::string json;
    serializeJson(d, json);
    storage::writeFileAtomic(kPath, json);
}

}  // namespace

void beginCrashReport() {
    if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
    readStored();

    size_t address = 0;
    size_t size = 0;
    const esp_err_t found = esp_core_dump_image_get(&address, &size);
    const bool crashed = resetCause() == dash::ResetCause::Crash;
    if (found == ESP_ERR_NOT_FOUND && !crashed) return;

    dash::CrashFacts f;
    f.runningVersion = fwinfo::version();
    f.kind = kindOf(esp_reset_reason());
    f.inARow = crashed ? crashesInARow() : 0;
    const bool read = readDump(f);
    // Also when it cannot be read, or was not finished: what is in it must not stay.
    if (found != ESP_ERR_NOT_FOUND) {
        const esp_err_t err = esp_core_dump_image_erase();
        if (err != ESP_OK) logf("[crash] the copy of the memory could not be erased: %s", esp_err_to_name(err));
    }
    if (!read && !crashed) return;

    const Lock lock(mutex);
    last.version = dash::crashVersion(f.crashedVersion);
    last.text = dash::crashReportText(f, {{addressOf(_stext), (addressOf(_stext) & ~0xFFFFu) + kSlotBytes},
                                          {addressOf(_iram_text_start), addressOf(_iram_text_end)}});
    if (!safeMode()) store();
    logf("[crash] a report of the last crash is on the Update tab ('crash' shows it)");
}

CrashReport crashReport() {
    const Lock lock(mutex);
    return last;
}

void clearCrashReport() {
    storage::removeFile(kPath);
    const Lock lock(mutex);
    last = {};
}

}  // namespace app
