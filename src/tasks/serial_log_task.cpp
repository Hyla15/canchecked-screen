// Serial log task (low priority): prints queued log lines and CAN frames.
// Modes: "summary" prints one line per CAN ID every second; "raw" prints every frame.

#include <Arduino.h>

#include "app/app_state.h"
#include "dashcore/ms_time.h"
#include "tasks.h"

namespace tasks {
namespace {

constexpr uint32_t kSummaryPeriodMs = 1000;
constexpr uint32_t kIdleNoticeMs = 5000;
constexpr size_t kMaxSummaryIds = 48;

void printFrame(const dash::CanFrame& f) {
    char line[96];
    int n = snprintf(line, sizeof line, "%10.3f  %s%08lX  [%u] ", f.timestampMs / 1000.0,
                     f.extended ? "x" : " ", (unsigned long)f.id, unsigned(f.dlc));
    for (uint8_t i = 0; i < f.dlc && n < int(sizeof line) - 4; ++i) {
        n += snprintf(line + n, sizeof line - n, " %02X", f.data[i]);
    }
    Serial.println(line);
}

void printSummary(uint32_t now) {
    static dash::FrameStatsEntry entries[kMaxSummaryIds];
    size_t count = 0;
    if (xSemaphoreTake(app::statsMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        count = app::frameStats.snapshot(entries, kMaxSummaryIds);
        xSemaphoreGive(app::statsMutex);
    }

    static uint32_t lastIdleNotice = 0;
    const bool recent = app::status.anyFrame.load() &&
                        dash::msSince(now, app::status.lastFrameMs.load()) < int32_t(kSummaryPeriodMs * 2);
    if (!recent) {
        if (dash::msElapsed(now, lastIdleNotice, kIdleNoticeMs)) {
            lastIdleNotice = now;
            Serial.printf("[can] no frames (state %s, %lu kbit/s%s)\n",
                          app::canStateName(app::CanState(app::status.canState.load())),
                          (unsigned long)(app::status.bitrate.load() / 1000),
                          app::status.listenOnly.load() ? ", listen-only" : "");
        }
        return;
    }

    Serial.printf("--- %.1f s, %u IDs ---\n", now / 1000.0, unsigned(count));
    for (size_t i = 0; i < count; ++i) {
        const dash::FrameStatsEntry& e = entries[i];
        if (dash::msSince(now, e.lastMs) > 5000) continue;  // gone quiet
        char line[96];
        int n = snprintf(line, sizeof line, "%s%08lX %6.1f Hz [%u]", e.extended ? "x" : " ",
                         (unsigned long)e.id, double(e.rateHz), unsigned(e.dlc));
        for (uint8_t b = 0; b < e.dlc && n < int(sizeof line) - 4; ++b) {
            n += snprintf(line + n, sizeof line - n, " %02X", e.data[b]);
        }
        Serial.println(line);
    }
}

void serialLogTask(void*) {
    char line[app::kLogLineLen];
    uint32_t lastSummary = 0;
    for (;;) {
        while (app::popLogLine(line, sizeof line)) Serial.println(line);

        const auto mode = app::LogMode(app::requests.logMode.load());
        if (mode == app::LogMode::Raw) {
            dash::CanFrame f;
            for (int i = 0; i < 64 && xQueueReceive(app::rawLogQueue, &f, 0) == pdTRUE; ++i) {
                printFrame(f);
            }
        } else {
            xQueueReset(app::rawLogQueue);
            const uint32_t now = millis();
            if (mode == app::LogMode::Summary && dash::msElapsed(now, lastSummary, kSummaryPeriodMs)) {
                lastSummary = now;
                printSummary(now);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

}  // namespace

void startSerialLog() {
    xTaskCreatePinnedToCore(serialLogTask, "serial_log", 4096, nullptr, kSerialLogPriority,
                            nullptr, kSerialLogCore);
}

}  // namespace tasks
