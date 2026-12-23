#include "own_heat.h"

#include <driver/temperature_sensor.h>

#include <atomic>
#include <cmath>

#include "app_state.h"
#include "dashcore/ms_time.h"

namespace app {
namespace {

constexpr uint32_t kEveryMs = 1000;

std::atomic<float> heat{NAN};
std::atomic<float> test{NAN};

// Between 20 and 100 °C it is right to 2 °C, says ESP-IDF. nullptr: it does not start, and there is no reading.
temperature_sensor_handle_t sensor() {
    static temperature_sensor_handle_t handle = nullptr;
    static bool tried = false;
    if (tried) return handle;
    tried = true;
    const temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&cfg, &handle) != ESP_OK || temperature_sensor_enable(handle) != ESP_OK) {
        if (handle != nullptr) temperature_sensor_uninstall(handle);
        handle = nullptr;
        logf("[system] the chip's temperature cannot be read");
    }
    return handle;
}

}  // namespace

void ownHeatTick(uint32_t nowMs) {
    static uint32_t lastMs = 0;
    static bool any = false;
    if (any && !dash::msElapsed(nowMs, lastMs, kEveryMs)) return;
    any = true;
    lastMs = nowMs;
    float c = test.load();
    if (std::isnan(c) && (sensor() == nullptr || temperature_sensor_get_celsius(sensor(), &c) != ESP_OK)) c = NAN;
    heat.store(c);
}

float ownHeat() { return heat.load(); }

void testOwnHeat(float tempC) { test.store(tempC); }

}  // namespace app
