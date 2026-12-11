#pragma once

#include <cstdint>

namespace sim {

// What the simulator keeps in NVS, so after a reset or power loss it carries on as before.
struct Settings {
    uint8_t ecu = 0;           // index into sim_ecus::kEcus
    uint32_t bitrate = 500000;
    int8_t txPin = 21;
    int8_t rxPin = 22;
    bool running = true;       // false after `stop`
};

Settings loadSettings();
void saveSettings(const Settings& s);

}  // namespace sim
