#pragma once

#include <cstdint>

// The board's touch controller: an FT3168 (FocalTech) at I2C address 0x38 on the board's I2C
// bus (GPIO47/48, shared with the RTC and the IMU; see docs/hardware.md). The bus is started by
// wallclock::begin(); Arduino's Wire takes a lock for each transfer, so the net task (RTC) and
// the touch task can both use it.
//
// The controller is read, not waited for: its interrupt line (GPIO7) is left alone.
namespace touchpanel {

// Puts the controller in its normal mode, as the vendor demo does. False when it does not answer.
bool begin();

// One reading: how many fingers are on the screen and where the first one is, in the panel's own
// pixels (as with rotation 0). False when the controller did not answer or answered nonsense.
bool read(uint8_t& fingers, int16_t& x, int16_t& y);

}  // namespace touchpanel
