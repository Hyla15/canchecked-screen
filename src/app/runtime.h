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
    bool profileFromSeed = false;  // stored profile unusable, its built-in copy in use
    std::string profileProblem;    // why, or why there is none: a whole sentence
    std::string notice;            // for the screen, on every page: short; "" when all is well
    std::vector<std::string> screenWarnings;
    bool screenUnread = false;     // display.json is there but cannot be used: only what the user saves goes over it
    // Changes only when the value slots get a new meaning (profile or value list reloaded).
    // A screen change that keeps the slots (page, labels, colours) keeps this number, so
    // the CAN task does not clear the values.
    uint32_t profileGeneration = 0;
    uint32_t pageChoice = 0;  // counts the times that someone chose a page, also the same one (showPage)

    // Without a profile nothing is decoded: no values, and never those of another ECU.
    bool hasProfile() const { return !profile.meta.id.empty(); }
};

std::shared_ptr<const Runtime> runtime();
uint32_t runtimeGeneration();

// Loads profile and screen config from LittleFS and publishes them. Takes a while (file
// reads, JSON): call it from the console/web side, never from the CAN or display task. False, with
// why in `err`, when there is no profile that can be used: what is published then has no values
// (Runtime::hasProfile), and the tasks still run.
bool reloadRuntime(std::string& err);

// Runs `change` (a change to the profiles on LittleFS) while no reload reads them, then
// reloads the profile and screen config when `reload` is true. Not from the CAN or display
// task. Returns false with `err` when the change fails; what the reload found is in runtime().
bool changeProfiles(const std::function<bool(std::string& err)>& change, bool reload, std::string& err);

// The stored /config/display.json as text. In safe mode the screen shows the standard pages
// and the web page edits this one.
bool readStoredScreen(std::string& text);

// Saves the screen config to /config/display.json and publishes it. The profile is only
// reloaded when the values to decode changed. Not from the CAN or display task.
bool saveScreen(const dash::ScreenConfig& cfg, std::string& err, std::vector<std::string>* warnings = nullptr);

// Shows page `index` at once, because someone chose it (any task): it wins from the rules that apply
// now. The choice is written to LittleFS a moment later by flushPendingSaves(), so a knob that
// turns through the pages does not wear the flash.
bool showPage(uint8_t index, uint32_t waitMs = 100);

// The page on the screen: the chosen one (screen.activePage), or that of the rule that applies
// (screen.pageRules). Only the display task says which rule that is, -1: none. That is written nowhere, so
// after a restart the chosen page is there again.
void ruleShows(int rule);
int showingRule(const Runtime& rt);
uint8_t shownPage(const Runtime& rt);

// Writes changes that were kept back (page, device settings) once they have been quiet
// for a moment. Call regularly from a background task.
void flushPendingSaves(uint32_t nowMs);

}  // namespace app
