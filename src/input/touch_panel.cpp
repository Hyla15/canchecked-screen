#include "touch_panel.h"

#include <Arduino.h>

#include "app/i2c_bus.h"

namespace touchpanel {
namespace {

constexpr uint8_t kAddress = 0x38;
constexpr uint8_t kRegMode = 0x00;
constexpr uint8_t kNormal = 0x00;
constexpr uint8_t kRegPoints = 0x02;  // number of fingers (low 4 bits), then XH XL YH YL of the first
constexpr uint8_t kMaxPoints = 10;    // more is not a reading
// How long it goes without a finger before it falls asleep, in steps of 1.25 s (it starts with 10): 320 s at
// most. Asleep, it wakes when it is addressed, without an answer yet. But when it hears a transfer for another
// device first, as those of the motion sensor, it can be deaf for 4 to 30 s. So it is only let asleep while the
// bus is quiet: nap().
constexpr uint8_t kRegSleepAfter = 0x87;
constexpr uint8_t kLongest = 0xFF;
constexpr uint8_t kRegPower = 0xA5;
constexpr uint8_t kAsleep = 0x01;
constexpr uint32_t kWakeMs = 20;
// How often it is asked, a millisecond apart, until it sleeps and until it is awake: 17 and 1 was the most that
// was needed. No answer takes some 10 ms, and all that time the motion sensor waits.
constexpr int kAsksToSleep = 50, kAsksToWake = 5;

bool setUp() {
    return i2cbus::write(kAddress, kRegMode, kNormal) && i2cbus::write(kAddress, kRegSleepAfter, kLongest);
}

// Asks until it answers, or until it does not.
bool askUntil(bool answers, int most) {
    for (int i = 0; i < most; ++i) {
        uint8_t value;
        if (i2cbus::read(kAddress, kRegSleepAfter, &value, 1) == answers) return true;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return false;
}

}  // namespace

bool begin() {
    const i2cbus::Hold quiet;
    if (setUp()) return true;
    vTaskDelay(pdMS_TO_TICKS(kWakeMs));
    return setUp();
}

bool nap() {
    const i2cbus::Hold quiet;
    return i2cbus::write(kAddress, kRegPower, kAsleep) && askUntil(false, kAsksToSleep) &&
           askUntil(true, kAsksToWake) && setUp();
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
