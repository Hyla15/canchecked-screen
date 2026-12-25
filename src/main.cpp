// CAN dashboard firmware: read-only display of live ECU data (ME442 first).
//
// All work happens in FreeRTOS tasks (see src/tasks/). setup() only loads the
// configuration, prints a boot report and starts the tasks.

#include <Arduino.h>
#include <esp_chip_info.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <hal/usb_serial_jtag_ll.h>

#include "app/app_state.h"
#include "app/crash_report.h"
#include "app/firmware_info.h"
#include "app/i2c_bus.h"
#include "app/logs.h"
#include "app/maps.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "app/short_starts.h"
#include "app/update_end.h"
#include "clock/wallclock.h"
#include "config/device_config.h"
#include "dashcore/ms_time.h"
#include "display/backdrop.h"
#include "input/nav_input.h"
#include "ota/online_update.h"
#include "ota/ota.h"
#include "storage/fs_start.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"
#include "tasks/tasks.h"
#include "tasks/watchdog.h"

// A new firmware from an update confirms itself only once it runs normally (the web server
// has been up for a while, see ota::confirmIfPending), not as soon as Arduino starts.
extern "C" bool verifyRollbackLater() { return true; }

namespace {

void printPartitions() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_partition_iterator_t it =
        esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    while (it != nullptr) {
        const esp_partition_t* p = esp_partition_get(it);
        Serial.printf("  %-9s 0x%06lx %6lu KB%s\n", p->label, (unsigned long)p->address,
                      (unsigned long)(p->size / 1024), p == running ? "  <- running" : "");
        it = esp_partition_next(it);
    }
    esp_partition_iterator_release(it);
}

const char* storageReport() {
    switch (storage::started()) {
        case dash::StorageStart::Ready: return "mounted";
        case dash::StorageStart::New: return "a new board, nothing of a dashboard was in it: formatted";
        case dash::StorageStart::Damaged: break;
    }
    return "CANNOT BE OPENED. Nothing was erased; starting with the standard settings (see 'storage')";
}

void printBootReport(const DeviceConfig& cfg) {
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    Serial.println();
    Serial.println("=== CAN dashboard ===");
    Serial.printf("Firmware: %s (built %s)\n", fwinfo::version(), fwinfo::buildDate());
    Serial.printf("Chip:     %s rev %u, %u cores, %lu MHz\n", ESP.getChipModel(),
                  unsigned(chip.revision), unsigned(chip.cores),
                  (unsigned long)ESP.getCpuFreqMHz());
    Serial.printf("Flash:    %lu MB, PSRAM: %lu KB\n",
                  (unsigned long)(ESP.getFlashChipSize() / (1024 * 1024)),
                  (unsigned long)(ESP.getPsramSize() / 1024));
    Serial.println("Partitions:");
    printPartitions();
    Serial.printf("LittleFS: %s\n", storageReport());
    config::print(cfg, Serial);
}

void loadProfile() {
    std::string log;
    if (app::safeMode()) {
        log = "safe mode: not checked or changed";
    } else if (storage::ready()) {
        profiles::ensureSeeded(log);
    }
    if (!log.empty()) Serial.printf("Profiles: %s\n", log.c_str());
    std::string err;
    const bool loaded = app::reloadRuntime(err);
    auto rt = app::runtime();
    const dash::ProfileRuntime& p = rt->profile;
    if (loaded) {
        Serial.printf("Profile:  %s%s, %u values, CAN %lu kbit/s %s\n", p.meta.name.c_str(),
                      rt->profileFromSeed ? " (built-in copy)" : "", unsigned(p.catalog.fromCan()),
                      (unsigned long)(p.meta.bitrate / 1000), p.meta.autoBitrate ? "auto" : "fixed");
    } else {
        Serial.printf("Profile:  NONE, no values: %s\n", err.c_str());
    }
    Serial.printf("Screen:   page %u of %u, layout '%s'\n", unsigned(rt->screen.activePage + 1),
                  unsigned(rt->screen.pages.size()), rt->screen.page().layout.c_str());
}

}  // namespace

// The serial console on the USB port. What a computer sent before begin() is still in the port, and begin() clears the
// interrupt that would fetch it: the port then takes nothing more, and the console hears nothing until the next restart.
void beginSerial() {
    Serial.begin(115200);
    uint8_t early[64];  // as much as the port holds
    usb_serial_jtag_ll_read_rxfifo(early, sizeof early);
}

void setup() {
    beginSerial();
    // What malloc() and new take beyond this many bytes comes from PSRAM, instead of beyond 4096. Everything that needs
    // internal RAM asks for it by name (stacks, Wi-Fi, the small sprites). Measured on the board: 56 KB of it left at the
    // least instead of 19. With 512 it is 60 KB, but the first page then comes 0.4 s later.
    heap_caps_malloc_extmem_enable(700);
    // Native USB: when a computer is on the USB port, give a serial monitor a moment to attach
    // so the boot report is visible. In the car there is no computer (or only a charger): no
    // USB frames arrive, isPlugged() is false and the dashboard starts at once.
    if (Serial.isPlugged()) {
        const uint32_t t0 = millis();
        while (!Serial && !dash::msElapsed(millis(), t0, 1500)) delay(10);
    }

    app::countCrashes();  // before anything is opened or read: that can be what crashes
    storage::begin(app::safeStage() == dash::SafeStage::NoStorage);
    DeviceConfig cfg;
    config::load(cfg);
    app::init(cfg);
    // Where uploads of up to 2 MB land; the profiles clean up after themselves. Nothing saves yet.
    if (storage::ready() && !app::safeMode()) {
        for (const char* dir : {"/config", backdrop::kDir, maps::kDir}) storage::removeTemporaryFiles(dir);
    }
    input::init();
    maps::init();
    logs::init();
    app::initUpdateEnd();
    printBootReport(cfg);
    app::beginSafeMode();
    app::beginCrashReport();
    app::beginShortStarts();
    if (!i2cbus::begin()) Serial.println("I2C:     the bus did not start; no touch, no RTC and no G-forces");
    wallclock::begin(cfg);
    loadProfile();
    ota::begin();
    online::begin();

    tasks::watchdog::begin();
    tasks::startSerialLog();
    logs::start();
    tasks::startCan();
    tasks::startDisplay();
    tasks::startMotion();
    tasks::startConsole();
    tasks::startNet();
    tasks::startTouch();
    Serial.println("Type 'help' for commands.");
}

void loop() {
    // Nothing to do here: the Arduino loop task is not needed.
    vTaskDelete(nullptr);
}
