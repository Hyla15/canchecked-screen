#pragma once

#include <cstddef>
#include <cstdint>

#include "dashcore/sim_scenario.h"

namespace sim {

// A CAN ID in one number, as it is kept in NVS: bit 31 is set for an extended ID.
struct PackedId {
    static constexpr uint32_t kExtended = 0x80000000u;

    uint32_t bits = 0;

    static constexpr PackedId of(uint32_t id, bool ext) { return PackedId{id | (ext ? kExtended : 0)}; }
    constexpr uint32_t id() const { return bits & ~kExtended; }
    constexpr bool ext() const { return (bits & kExtended) != 0; }
    constexpr bool operator==(const PackedId& o) const { return bits == o.bits; }
};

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
    bool resend = false;       // a frame that fails goes out again until it arrives, as an ECU does
    bool running = true;       // false after `stop`
    bool noise = false;        // also send IDs that are not in the DBC
    uint8_t skipCount = 0;
    PackedId skip[kMaxSkip] = {};  // left-out message IDs
};

Settings loadSettings();
void saveSettings(const Settings& s);

}  // namespace sim
