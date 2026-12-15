#include "watchdog.h"

#include <Arduino.h>

#include <atomic>

#include "app/app_state.h"

namespace tasks::watchdog {
namespace {
std::atomic<uint8_t> hang{uint8_t(Task::None)};
}  // namespace

void begin() {
    esp_task_wdt_config_t cfg = {};
    cfg.timeout_ms = kTimeoutMs;
    cfg.idle_core_mask = 1u << 0;  // CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    cfg.trigger_panic = true;
    esp_err_t err = esp_task_wdt_reconfigure(&cfg);
    if (err == ESP_ERR_INVALID_STATE) err = esp_task_wdt_init(&cfg);  // not started by the IDF
    if (err != ESP_OK) app::logf("[watchdog] not set up: %s", esp_err_to_name(err));
}

void watchThisTask(const char* name) {
    const esp_err_t err = esp_task_wdt_add(nullptr);
    if (err != ESP_OK) app::logf("[watchdog] the %s task is not watched: %s", name, esp_err_to_name(err));
}

void requestHang(Task t) { hang.store(uint8_t(t)); }

void hangIfAsked(Task self) {
    uint8_t want = uint8_t(self);
    if (!hang.compare_exchange_strong(want, uint8_t(Task::None))) return;
    app::logf("[watchdog] test: the %s task stops for 30 s", self == Task::Can ? "CAN" : "display");
    vTaskDelay(pdMS_TO_TICKS(30000));
    app::logf("[watchdog] test: the task goes on (the watchdog did not restart the board)");
}

}  // namespace tasks::watchdog
