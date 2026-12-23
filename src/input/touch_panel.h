#pragma once

#include <cstdint>

// The board's touch controller: an FT3168 (FocalTech) at address 0x38 on the board's I2C bus
// (app/i2c_bus.h).
//
// The controller is read, not waited for: its interrupt line (GPIO7) is left alone.
namespace touchpanel {

// Wakes the controller when it is asleep, and puts it in its normal mode, as the vendor demo does. Keeps the
// bus for itself for up to 20 ms. False when it does not answer. At the start, and after a reading without an
// answer.
bool begin();
// Lets it start counting again to when it falls asleep: at least every kStayAwakeMs, without a finger on the
// screen. False when it does not answer.
bool stayAwake();
constexpr uint32_t kStayAwakeMs = 10000;

// One reading: how many fingers are on the screen and where the first one is, in the panel's own
// pixels (as with rotation 0). False when the controller did not answer or answered nonsense.
bool read(uint8_t& fingers, int16_t& x, int16_t& y);

}  // namespace touchpanel
