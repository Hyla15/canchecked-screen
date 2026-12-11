#pragma once

#include <cstddef>
#include <cstdint>

#include "dashcore/sim_scenario.h"

namespace sim {

// What the simulator keeps in NVS, so after a reset or power loss it carries on as before.
struct Settings {
    static constexpr size_t kMaxSkip = 16;

    uint8_t ecu = 0;           // index into sim_ecus::kEcus
    uint8_t scenario = uint8_t(dash::sim::Scenario::Drive);
    uint32_t bitrate = 500000;
    int8_t txPin = 21;
    int8_t rxPin = 22;
    int8_t ledPin = 2;         // -1: no LED
    bool needAck = true;       // false: self-test mode, frames need no ACK
    bool running = true;       // false after `stop`
    bool noise = false;        // also send IDs that are not in the DBC
    uint8_t skipCount = 0;
    uint32_t skip[kMaxSkip] = {};  // left-out message IDs; bit 31 set for an extended one
};

constexpr uint32_t kSkipExtended = 0x80000000u;

Settings loadSettings();
void saveSettings(const Settings& s);

}  // namespace sim
