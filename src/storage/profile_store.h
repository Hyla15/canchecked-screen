#pragma once

#include <string>
#include <vector>

#include "dashcore/value_catalog.h"

// Profiles on LittleFS:
//   /profiles/index.json          {"schema":1,"active":"me442","profiles":[{"id","name"}]}
//   /profiles/<id>/profile.json   meta + CAN settings
//   /profiles/<id>/source.dbc     original DBC, byte for byte
//   /profiles/<id>/signals.json   signal definitions from the DBC
//   /profiles/<id>/mapping.json   channels, overrides, manual signals
//
// The seed profiles (profiles/ in the repository) are built into the firmware. They are
// written on first start and used as a fallback when the stored profile cannot be read.
namespace profiles {

struct IndexEntry {
    std::string id;
    std::string name;
};

struct Index {
    std::string active;
    std::vector<IndexEntry> profiles;
};

// Writes the seed profiles if there is no index yet, and migrates older formats. Returns
// false only when the file system is unusable.
bool ensureSeeded(std::string& log);

bool readIndex(Index& out, std::string& err);
bool setActive(const std::string& id, std::string& err);

struct LoadResult {
    bool fromSeed = false;   // the stored profile was unusable; the built-in copy is used
    std::string problem;     // why, if fromSeed
};

// Loads the active profile and builds its decode table and value catalog, with `extra`
// values (from the screen config) decoded as well, using at most `capacity` slots.
bool loadActive(const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, LoadResult& result, std::string& err);

// Stores new CAN settings in the active profile.
bool setCanSettings(uint32_t bitrate, bool autoBitrate, std::string& err);

}  // namespace profiles
