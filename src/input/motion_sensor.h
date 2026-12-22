#pragma once

#include <cstdint>

#include "dashcore/motion.h"

// The board's motion sensor: a QMI8658 (QST) on the board's I2C bus (GPIO47/48, shared with the touch
// controller and the RTC; see docs/hardware.md). Only its accelerometer is used, up to 4 g. The bus is
// started by wallclock::begin(); Arduino's Wire takes a lock for each transfer.
//
// The sensor is read, not waited for: its interrupt line (GPIO8) is left alone.
namespace motionsensor {

// How it sits on the board: out of the screen, and to the top of the panel's own picture (rotation 0).
constexpr dash::Vec3 kOut{0, 0, 1};
constexpr dash::Vec3 kPanelTop{0, 1, 0};

// Looks for the sensor and sets it up; takes about 40 ms. False when there is none, or it does not do
// what it is told.
bool begin();
uint8_t address();  // on the bus; 0: not found yet

// What it measures, in g and in its own directions. False when it did not answer.
bool read(dash::Vec3& g);

}  // namespace motionsensor
