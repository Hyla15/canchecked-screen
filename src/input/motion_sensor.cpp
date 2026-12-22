#include "motion_sensor.h"

#include <Arduino.h>
#include <Wire.h>

namespace motionsensor {
namespace {

// Registers, from QST's QMI8658A datasheet (13-52-25, Rev A).
constexpr uint8_t kAddresses[] = {0x6B, 0x6A};  // by how its SA0 pin is wired
constexpr uint8_t kRegWhoAmI = 0x00;
constexpr uint8_t kRegCtrl1 = 0x02;  // the bus
constexpr uint8_t kRegCtrl2 = 0x03;  // accelerometer: range and rate
constexpr uint8_t kRegCtrl5 = 0x06;  // filters
constexpr uint8_t kRegCtrl7 = 0x08;  // what is on
constexpr uint8_t kRegAccel = 0x35;  // x, y and z, low byte first
constexpr uint8_t kRegReset = 0x60;

constexpr uint8_t kIsQmi8658 = 0x05;
constexpr uint8_t kResetNow = 0xB0;
constexpr uint8_t kNextByItself = 0x40;    // CTRL1: reading goes on to the next register, low byte first; no interrupts
constexpr uint8_t kUpTo4gAt500Hz = 0x14;   // CTRL2
constexpr uint8_t kFilterAccel = 0x01;     // CTRL5: a low-pass filter at 2.66 % of the rate, 13 Hz: before
                                           // it is read 100 times a second, so no vibration passes for a slow one
constexpr uint8_t kAccelOnly = 0x01;       // CTRL7
constexpr float kPerG = 8192;              // at this range

uint8_t found = 0;

bool readFrom(uint8_t at, uint8_t reg, uint8_t* out, uint8_t n) {
    Wire.beginTransmission(at);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(at, n) != n) return false;
    for (uint8_t i = 0; i < n; ++i) out[i] = uint8_t(Wire.read());
    return true;
}

bool write(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(found);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

bool set(uint8_t reg, uint8_t value) {
    uint8_t now = 0;
    return write(reg, value) && readFrom(found, reg, &now, 1) && now == value;
}

}  // namespace

uint8_t address() { return found; }

bool begin() {
    found = 0;
    for (const uint8_t at : kAddresses) {
        uint8_t who = 0;
        if (readFrom(at, kRegWhoAmI, &who, 1) && who == kIsQmi8658) {
            found = at;
            break;
        }
    }
    if (found == 0) return false;
    write(kRegReset, kResetNow);  // it may not acknowledge this
    delay(20);                    // it takes 15 ms at most
    if (!set(kRegCtrl1, kNextByItself) || !set(kRegCtrl2, kUpTo4gAt500Hz) || !set(kRegCtrl5, kFilterAccel) || !set(kRegCtrl7, kAccelOnly)) return false;
    delay(20);  // until its filter has settled
    return true;
}

bool read(dash::Vec3& g) {
    uint8_t b[6];
    if (!readFrom(found, kRegAccel, b, sizeof b)) return false;
    const auto axis = [&](int i) { return float(int16_t(uint16_t(b[i] | (b[i + 1] << 8)))) / kPerG; };
    g = {axis(0), axis(2), axis(4)};
    return true;
}

}  // namespace motionsensor
