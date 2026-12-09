#pragma once

#include <cstdint>

namespace dash {

// One received classic CAN frame (CAN FD is not supported by the TWAI peripheral).
struct CanFrame {
    uint32_t id = 0;           // 11-bit or 29-bit identifier
    bool extended = false;     // true for 29-bit identifiers
    bool rtr = false;          // remote transmission request (no data)
    uint8_t dlc = 0;           // data length code, 0..8
    uint8_t data[8] = {};
    uint32_t timestampMs = 0;  // receive time (millis), wraps after ~49 days
};

}  // namespace dash
