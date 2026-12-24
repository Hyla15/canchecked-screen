#pragma once

// What the ESP-IDF 5.5 TWAI node driver does not report, read from the controller's registers
// (classic ESP32 and ESP32-S3, one controller each): the error code capture (ECC) of each bus
// error and the bit timing. Used by the dashboard (src/can) and the simulator (src/sim).
//
// The ECC needs a hook into the driver: its interrupt handler reads the register through the
// HAL, which clears it, keeps four flags and drops the rest. twai_diag.cpp wraps that HAL call
// (linked with -Wl,--wrap=twai_hal_get_events, see platformio.ini) to keep the code. In the same
// way it stands before the call that takes a frame, to begin the ESP32-S3's receive buffer again
// after it ran over: without that, frames come in that nobody sent.

#include <Arduino.h>
#include <esp_twai.h>
#include <sdkconfig.h>
#include <soc/twai_struct.h>

#include "dashcore/bus_errors.h"

namespace twai_diag {

// The ECC byte of the last bus error, or dash::kNoErrorCode. Read it in the driver's
// `on_error` callback, which follows the interrupt that captured it.
uint8_t lastErrorCode();

// How often the controller had no room for a frame since the start, because the program did not come to its interrupt: an erase
// of the flash stops it for some 20 ms. On the ESP32-S3 each is one time, whatever the number of frames.
uint32_t bufferOverruns();

// Call this often, from the task that owns a node that runs: from then on only so many bus errors interrupt the
// program between two calls (dash::ErrorBudget).
void allowErrors();

// Sets the bit timing of a node that is not enabled yet: `timing`, or else
// dash::standardBitTiming() for `bitrate` (the driver's own when that has none).
esp_err_t setBitTiming(twai_node_handle_t node, uint32_t bitrate, const dash::BitTiming* timing = nullptr);

// Stops and deletes `node`, and first a node that could not be deleted before. Returns true
// when no node is left: a node that is not deleted keeps the controller (each chip has one),
// and every new node fails with ESP_ERR_NOT_FOUND until it is gone, so it is kept here and
// deleted again by the next call (also with `node` nullptr). Call from the task that owns the
// node. In ESP-IDF 5.5 the driver's state is the same for "disabled" and "bus-off": disable
// refuses a node in bus-off (ESP_ERR_INVALID_STATE) and delete then works.
bool releaseNode(twai_node_handle_t node);

// The bit timing the controller uses (BTR0/BTR1; the classic ESP32 can halve the clock first).
inline dash::BitTiming bitTiming() {
    dash::BitTiming t;
    t.clockHz = getApbFrequency();  // TWAI_CLK_SRC_DEFAULT is the APB clock on both chips
    t.brp = (uint32_t(TWAI.bus_timing_0_reg.brp) + 1u) * 2u;
#if CONFIG_IDF_TARGET_ESP32
    if (TWAI.interrupt_enable_reg.brp_div) t.brp *= 2u;
#endif
    t.sjw = uint8_t(TWAI.bus_timing_0_reg.sjw + 1u);
    t.tseg1 = uint8_t(TWAI.bus_timing_1_reg.tseg1 + 1u);
    t.tseg2 = uint8_t(TWAI.bus_timing_1_reg.tseg2 + 1u);
    t.tripleSampling = TWAI.bus_timing_1_reg.sam != 0;
    return t;
}

}  // namespace twai_diag
