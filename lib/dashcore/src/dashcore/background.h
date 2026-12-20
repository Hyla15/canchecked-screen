#pragma once

#include <cstdint>

// A page's background (display.json page "background"): the theme's background colour (the
// default), a picture or a GIF (a file uploaded with PUT /api/background/<id>), with or without
// an animal walking over it (critters.h). Stored only when it differs from the default;
// firmware that does not know it skips it. The web page has the same rules in
// web/js/model/background.js.

namespace dash {

enum class BackgroundType : uint8_t { Theme, Picture, Gif };
const char* backgroundTypeName(BackgroundType t);
bool backgroundTypeFromName(const char* name, BackgroundType& out);

enum class Animal : uint8_t { None, Raccoon, Cat, Monkey };
const char* animalName(Animal a);  // "" for None
bool animalFromName(const char* name, Animal& out);

// Places for pictures and GIFs: ids "1" .. "32", each kMaxUploadedAnimBytes at most. More than the
// pages can show, to keep some to choose from; the room on LittleFS is what limits them (an upload
// must leave storage::kSpareBytes free). Firmware before 2026-12-21 had 4 and drops a higher id.
constexpr uint8_t kBackgroundFiles = 32;
constexpr uint8_t kMaxDarken = 90;               // percent
constexpr uint8_t kCritterSizes = 5;             // animal sizes 1 .. 5 (critters.h critterScale)
constexpr uint8_t kCritterDefaultSize = 3;

struct PageBackground {
    BackgroundType type = BackgroundType::Theme;
    uint8_t file = 0;           // Picture, Gif: 1..kBackgroundFiles; 0: none chosen
    uint8_t darken = 0;         // Picture, Gif: 0..kMaxDarken percent
    Animal animal = Animal::None;
    uint8_t animalSize = kCritterDefaultSize;  // 1..kCritterSizes, with an animal

    bool hasPicture() const { return type == BackgroundType::Picture || type == BackgroundType::Gif; }
    bool usesFile() const { return hasPicture() && file > 0; }
    bool isDefault() const { return *this == PageBackground{}; }
    bool operator==(const PageBackground& o) const;
    bool operator!=(const PageBackground& o) const { return !(*this == o); }
};

// The background stops moving while driving (display.json "stillWhileDriving"): above
// `speed` km/h, or above `rpm` when the profile has no road speed. On unless it was turned off:
// a file without "stillWhileDriving" has it on, and one turned off is stored as such (firmware
// before 2026-12-21 had it off by default).
struct StillWhileDriving {
    bool enabled = true;
    uint16_t speed = 10;
    uint16_t rpm = 2500;

    bool operator==(const StillWhileDriving& o) const {
        return enabled == o.enabled && speed == o.speed && rpm == o.rpm;
    }
};
constexpr uint16_t kStillSpeedMax = 300;
constexpr uint16_t kStillRpmMax = 20000;

// True when the animation must stand still: `speed`/`rpm` are the current readings (NaN or
// negative: not available).
bool backgroundStill(const StillWhileDriving& s, bool haveSpeed, float speed, bool haveRpm, float rpm);

}  // namespace dash
