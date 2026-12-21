#include "touch_panel.h"

#include <Wire.h>

namespace touchpanel {
namespace {

constexpr uint8_t kAddress = 0x38;
constexpr uint8_t kRegMode = 0x00;    // 0: normal operation
constexpr uint8_t kRegPoints = 0x02;  // number of fingers (low 4 bits), then XH XL YH YL of the first
constexpr uint8_t kMaxPoints = 10;    // more is not a reading

}  // namespace

bool begin() {
    Wire.beginTransmission(kAddress);
    Wire.write(kRegMode);
    Wire.write(uint8_t(0));
    return Wire.endTransmission() == 0;
}

bool read(uint8_t& fingers, int16_t& x, int16_t& y) {
    uint8_t buf[5];
    Wire.beginTransmission(kAddress);
    Wire.write(kRegPoints);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(kAddress, uint8_t(sizeof buf)) != sizeof buf) return false;
    for (uint8_t& b : buf) b = uint8_t(Wire.read());
    fingers = uint8_t(buf[0] & 0x0F);
    if (fingers > kMaxPoints) return false;
    x = int16_t(((buf[1] & 0x0F) << 8) | buf[2]);
    y = int16_t(((buf[3] & 0x0F) << 8) | buf[4]);
    return true;
}

}  // namespace touchpanel
