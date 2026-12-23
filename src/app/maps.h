#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/correction_map.h"

// The correction maps of all pages (dash::CorrectionMap), whatever page is up. The display task feeds them, as it
// does the graphs; the net task reads what was saved and saves what is new, at most once a minute, in
// /maps/<id>.map. Two items that measure the same are one map (dash::MapMeasures::key).
namespace maps {

constexpr const char* kDir = "/maps";

void init();  // before the tasks start

// Display task. The maps that the pages have now: one that was there goes on.
void configure(const app::Runtime& rt);
// What the values are now, for all of them. Not with the values of the demo.
void step(uint32_t nowMs);
// `use` with the map of `key` and where the engine is in it (dash::mapPlace(); NAN: not known). Not when there is
// none. Nobody else can use the maps meanwhile.
void view(const std::string& key, const std::function<void(const dash::CorrectionMap&, double x, double y)>& use);

// Net task: reads and saves.
void loop(uint32_t nowMs);
// Before a restart: saves what is new.
void saveAll();

// What the web page shows.
struct Info {
    std::string id, key;
    bool live = false;     // on a page now; otherwise only a file
    bool loaded = false;   // what was saved has been read
    std::string problem;   // why that could not be used
    std::string measuredUnit, targetUnit;  // "afr", "lambda" or ""
    bool odd = false;      // the last correction could not be one
    std::vector<dash::CorrectionMap::Cell> cells;
};
std::vector<Info> list();
// Starts the map again, also one that is only a file. False when its file could not be removed.
bool clear(const std::string& id);
bool exists(const std::string& id);

}  // namespace maps
