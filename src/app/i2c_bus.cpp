#include "i2c_bus.h"

#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace i2cbus {
namespace {

constexpr int kSdaPin = 47;
constexpr int kSclPin = 48;
// At 400 kHz the touch controller often repeats a byte in a longer answer; at 300 kHz never (measured).
constexpr uint32_t kHz = 300000;

SemaphoreHandle_t mutex = nullptr;  // recursive: a transfer inside a Hold

}  // namespace

bool begin() {
    if (mutex == nullptr) mutex = xSemaphoreCreateRecursiveMutex();
    return Wire.begin(kSdaPin, kSclPin, kHz);
}

Hold::Hold() { xSemaphoreTakeRecursive(mutex, portMAX_DELAY); }
Hold::~Hold() { xSemaphoreGiveRecursive(mutex); }

bool read(uint8_t at, uint8_t reg, uint8_t* out, size_t n) {
    const Hold hold;
    Wire.beginTransmission(at);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(at, uint8_t(n)) != n) return false;
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t(Wire.read());
    return true;
}

bool write(uint8_t at, uint8_t reg, const uint8_t* data, size_t n) {
    const Hold hold;
    Wire.beginTransmission(at);
    Wire.write(reg);
    Wire.write(data, n);
    return Wire.endTransmission() == 0;
}

}  // namespace i2cbus
