#pragma once

#include <cstdint>
#include <functional>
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
    // Changes only when the value slots get a new meaning (profile or value list reloaded).
    // A screen change that keeps the slots (page, labels, colours) keeps this number, so
    // the CAN task does not clear the values.
    uint32_t profileGeneration = 0;
};

std::shared_ptr<const Runtime> runtime();
uint32_t runtimeGeneration();

// Loads profile and screen config from LittleFS and publishes them. Takes a while (file
// reads, JSON): call it from the console/web side, never from the CAN or display task.
bool reloadRuntime(std::string& err);

// Runs `change` (a change to the profiles on LittleFS) while no reload reads them, then
// reloads the profile and screen config when `reload` is true. Not from the CAN or display
// task. Returns false with `err` when the change or the reload fails.
bool changeProfiles(const std::function<bool(std::string& err)>& change, bool reload, std::string& err);

// The stored /config/display.json as text. In safe mode the screen shows the standard setup
// and the web page edits this one.
bool readStoredScreen(std::string& text);

// Saves the screen config to /config/display.json and publishes it. The profile is only
// reloaded when the values to decode changed. Not from the CAN or display task.
bool saveScreen(const dash::ScreenConfig& cfg, std::string& err, std::vector<std::string>* warnings = nullptr);

// Shows page `index` at once (any task). The choice is written to LittleFS a moment later
// by flushPendingSaves(), so a knob that turns through the pages does not wear the flash.
bool showPage(uint8_t index);

// Writes changes that were kept back (page, device settings) once they have been quiet
// for a moment. Call regularly from a background task.
void flushPendingSaves(uint32_t nowMs);

}  // namespace app
