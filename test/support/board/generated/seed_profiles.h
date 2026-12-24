// Two small built-in profiles, in the place of the ones that tools/embed_assets.py puts in the firmware.
#pragma once

#include "app/packed.h"

namespace seed {

struct File {
    const char* name;
    app::Packed file;
};
struct Profile {
    const char* id;
    const File* files;
    size_t fileCount;
};

#define SEED_TEXT(s) {reinterpret_cast<const uint8_t*>(s), sizeof(s) - 1, sizeof(s) - 1}
#define SEED_SIGNALS {"signals.json", SEED_TEXT(R"({"schema":1,"messages":[]})")}
#define SEED_MAPPING {"mapping.json", SEED_TEXT(R"({"schema":1,"channels":{}})")}
const File kFirst[] = {{"profile.json", SEED_TEXT(R"({"schema":1,"id":"me442","name":"ME442","can":{"bitrate":500000,"bitrateMode":"auto"}})")}, SEED_SIGNALS, SEED_MAPPING};
const File kSecond[] = {{"profile.json", SEED_TEXT(R"({"schema":1,"id":"emu_black","name":"EMU","can":{"bitrate":500000,"bitrateMode":"auto"}})")}, SEED_SIGNALS, SEED_MAPPING};
const Profile kProfiles[] = {{"me442", kFirst, 3}, {"emu_black", kSecond, 3}};
constexpr size_t kProfileCount = 2;

}  // namespace seed
