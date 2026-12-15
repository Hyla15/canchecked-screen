#pragma once

// Which built-in (seed) profiles a dashboard has been given, so a firmware with a new seed
// adds it once, also to a dashboard that has profiles already, and a seed the user deleted
// does not come back by itself.
//
// The record is /profiles/builtins.json: {"offered": ["me442", "emu_black", "haltech"]}. It is
// a file of its own, not a field of index.json: older firmware rewrites index.json without
// fields it does not know, and skips files (not directories) in /profiles/, so the record
// survives a rollback to older firmware.

#include <string>
#include <vector>

namespace dash {

struct SeedStep {
    std::string id;
    bool write = false;  // write its files and add it to the profile list; else only record it
};

// What to do for each seed in `seeds` (firmware order) that is not in `offered` yet: write it
// when its id is free, or only record it when a profile with that id is in the list already
// (never overwrite). Seeds that were offered before are left out.
std::vector<SeedStep> planSeeds(const std::vector<std::string>& seeds, const std::vector<std::string>& listed,
                                const std::vector<std::string>& offered);

// Reads the record. Returns false for text that is not a record (the caller then treats it
// as empty); ids that are not valid profile ids are skipped.
bool parseSeedRecord(const std::string& text, std::vector<std::string>& offered);

// The record as text (one line plus a newline), without duplicates, in the order given.
std::string serializeSeedRecord(const std::vector<std::string>& offered);

}  // namespace dash
