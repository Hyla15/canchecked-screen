#include "touch_panel.h"

#include <Arduino.h>

#include "app/i2c_bus.h"

namespace touchpanel {
namespace {

constexpr uint8_t kAddress = 0x38;
constexpr uint8_t kRegMode = 0x00;
constexpr uint8_t kNormal = 0x00, kTest = 0x40;  // its modes
constexpr uint8_t kRegPoints = 0x02;  // number of fingers (low 4 bits), then XH XL YH YL of the first
constexpr uint8_t kMaxPoints = 10;    // more is not a reading
// How long it goes without a finger before it falls asleep, in steps of 1.25 s (it starts with 10). It then
// wakes when it is addressed, without an answer yet; but with other traffic on the bus it can stay deaf for
// seconds. The time starts again when it comes back from its test mode, and at nothing else that was tried.
constexpr uint8_t kRegSleepAfter = 0x87;
constexpr uint8_t kLongest = 0xFF;
constexpr uint32_t kWakeMs = 20;

}  // namespace

bool stayAwake() {
    const i2cbus::Hold together;
    return i2cbus::write(kAddress, kRegMode, kTest) && i2cbus::write(kAddress, kRegMode, kNormal) &&
           i2cbus::write(kAddress, kRegSleepAfter, kLongest);
}

bool begin() {
    const i2cbus::Hold quiet;
    if (stayAwake()) return true;
    vTaskDelay(pdMS_TO_TICKS(kWakeMs));
    return stayAwake();
}

bool read(uint8_t& fingers, int16_t& x, int16_t& y) {
    uint8_t buf[5];
    if (!i2cbus::read(kAddress, kRegPoints, buf, sizeof buf)) return false;
    fingers = uint8_t(buf[0] & 0x0F);
    if (fingers > kMaxPoints) return false;
    x = int16_t(((buf[1] & 0x0F) << 8) | buf[2]);
    y = int16_t(((buf[3] & 0x0F) << 8) | buf[4]);
    return true;
}

}  // namespace touchpanel
