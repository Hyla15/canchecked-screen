#pragma once

#include <string>
#include <vector>

#include "dashcore/profile.h"
#include "dashcore/profile_index.h"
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
//
// Uploads from the web page go to "<file>.new" next to the current file (stagedPath()).
// commit() checks the profile as it will be, then renames the staged files over the old
// ones. A journal (commit.json) lists the files being renamed, so a power loss halfway
// is finished at the next start; staged files without a journal are thrown away then.
namespace profiles {

using IndexEntry = dash::ProfileIndexEntry;
using Index = dash::ProfileIndex;

// Writes the seed profiles if there are none yet, makes an index that is gone or damaged again from
// the profiles that are there, migrates older formats and finishes or
// cleans up interrupted uploads. A seed the dashboard has never had is added to the list
// once (/profiles/builtins.json records them, see dash::planSeeds); a profile with its id is
// never overwritten, and the active profile stays. Returns false only when the file system
// is unusable.
bool ensureSeeded(std::string& log);

bool readIndex(Index& out, std::string& err);
bool setActive(const std::string& id, std::string& err);

struct LoadResult {
    bool fromSeed = false;   // the stored profile was unusable; the built-in copy is used
    std::string problem;     // why, if fromSeed
};

// Loads the active profile and builds its decode table and value catalog, with `extra`
// values (from the screen config) decoded as well, using at most `capacity` slots.
// `builtInOnly` (safe mode): the built-in copy of the active profile (or the default one),
// without reading the stored profile's files.
bool loadActive(const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, LoadResult& result, std::string& err, bool builtInOnly = false);

// Stores new CAN settings in the active profile.
bool setCanSettings(uint32_t bitrate, bool autoBitrate, std::string& err);

struct Summary {
    std::string id;
    bool active = false;
    dash::ProfileSummary info;
    std::string problem;  // profile.json unreadable
};

// Every profile in the index, with what its profile.json says.
bool list(Index& index, std::vector<Summary>& out, std::string& err);

std::string filePath(const std::string& id, const std::string& file);
std::string stagedPath(const std::string& id, const std::string& file);

// Creates the profile's directory so files can be staged in it.
bool prepareStaging(const std::string& id, std::string& err);

struct CommitResult {
    bool created = false;               // a new profile (not in the index before)
    std::vector<std::string> warnings;  // from building the profile, e.g. missing signals
};

// Makes the staged `files` of profile `id` current, all or nothing. The profile as it will
// be must load: profile.json with this id and a name, mapping.json and signals.json (each
// staged or already there). Staged files not in `files` are discarded. Adds the profile to
// the index or updates its name there. Call with the profile lock held (app::changeProfiles).
bool commit(const std::string& id, const std::vector<std::string>& files, CommitResult& result,
            std::string& err);

// Deletes a profile that is not the active one.
bool remove(const std::string& id, std::string& err);

struct Builtin {
    std::string id;
    std::string name;
    bool installed = false;  // a profile with this id is in the list
};

// The seed profiles built into the firmware, in firmware order.
bool builtins(std::vector<Builtin>& out, std::string& err);

// Puts the built-in profile `id` back in the list (staged and committed like an upload).
// Refused when a profile with that id is in the list. Call with the profile lock held.
bool addBuiltin(const std::string& id, CommitResult& result, std::string& err);

}  // namespace profiles
