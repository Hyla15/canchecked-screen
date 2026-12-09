#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dashcore/screen_config.h"
#include "dashcore/value_catalog.h"

// The active profile (decode table + value catalog) and screen configuration, published
// as one immutable snapshot. Tasks hold a shared_ptr to the snapshot they use and pick up
// a new one when the generation number changes, so a reload never pulls data out from
// under the CAN or display task.
namespace app {

struct Runtime {
    dash::ProfileRuntime profile;
    dash::ScreenConfig screen;
    bool profileFromSeed = false;  // stored profile unusable, built-in copy in use
    std::string profileProblem;
    std::vector<std::string> screenWarnings;
};

std::shared_ptr<const Runtime> runtime();
uint32_t runtimeGeneration();

// Loads profile and screen config from LittleFS and publishes them. Takes a while (file
// reads, JSON): call it from the console/web side, never from the CAN or display task.
bool reloadRuntime(std::string& err);

// Saves the screen config to /config/display.json and reloads.
bool saveScreen(const dash::ScreenConfig& cfg, std::string& err);

}  // namespace app
