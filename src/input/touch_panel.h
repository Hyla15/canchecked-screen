#pragma once

#include <cstdint>

// The board's touch controller: an FT3168 (FocalTech) at address 0x38 on the board's I2C bus
// (app/i2c_bus.h).
//
// The controller is read, not waited for: its interrupt line (GPIO7) is left alone.
namespace touchpanel {

// Wakes the controller when it is asleep, and puts it in its normal mode, as the vendor demo does. Keeps the
// bus for itself for up to 20 ms. False when it does not answer. At the start, after a reading without an answer,
// and every kSetUpEveryMs: it can start again by itself, and then it falls asleep after 13.75 s.
bool begin();
constexpr uint32_t kSetUpEveryMs = 5000;
// Puts it to sleep and wakes it at once, with the bus for itself: up to 60 ms. Then it starts counting again to
// when it falls asleep of its own accord, which has to be prevented (see touch_panel.cpp). Every kNapEveryMs,
// without a finger on the screen. False when it did not go as planned.
bool nap();
constexpr uint32_t kNapEveryMs = 60000;

// One reading: how many fingers are on the screen and where the first one is, in the panel's own
// pixels (as with rotation 0). False when the controller did not answer or answered nonsense.
bool read(uint8_t& fingers, int16_t& x, int16_t& y);

}  // namespace touchpanel
