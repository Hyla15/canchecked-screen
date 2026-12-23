#pragma once

#include <cstdint>

// How warm the dashboard itself is: the sensor in its chip, right behind the screen. It is for dimming the screen
// (dash::HotDimmer) and for the device's details on the web page, and never a value: on a page, in an alert or in a log
// people would take it for their engine's.
namespace app {

// Net task: a reading every second.
void ownHeatTick(uint32_t nowMs);
// °C; NaN without a (recent) reading.
float ownHeat();
// The console's `test heat <°C>`: as if it were so warm; NaN: the sensor again.
void testOwnHeat(float tempC);

}  // namespace app
