#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "viewport.h"

// The startup screen: an animation the display plays while the dashboard starts
// (display.json "startup"), and the file format of the animation. The built-in animals
// (raccoon, cat, monkey) are made by tools/make_boot_animals.mjs; web/js/model/boot_anim.js
// reads and writes the same format.
//
// Format "DBA1", little-endian:
//   0  "DBA1"
//   4  u16 width, u16 height, u16 frame count, u16 ms per frame, u16 palette size (1..256), u16 flags
//   16 the palette: palette size x u16 RGB565
//   then frame count + 1 x u32: where each frame starts (from the start of the file); the
//   last one is the end of the last frame
//   with kBootAnimSeeThrough in the flags: palette size x u8, how much of each colour is seen (0: none
//   of it, 255: all)
//   then every frame: runs of (count 1..255, palette index), row after row; a run may go
//   on into the next row.
//
// The flags were 0 in every file before there were any, and firmware up to 0.9 does not look at them, nor at
// what lies between the frame table and the first frame: it shows a see-through picture in its colours.

namespace dash {

// Custom: your own picture or GIF, converted by the Display tab and stored on the dashboard.
enum class StartupAnimation : uint8_t { Off, Raccoon, Cat, Monkey, Custom };

const char* startupAnimationName(StartupAnimation a);
bool startupAnimationFromName(const char* name, StartupAnimation& out);

constexpr uint8_t kStartupSecondsMin = 1;
constexpr uint8_t kStartupSecondsMax = 5;
constexpr uint8_t kStartupSecondsDefault = 3;

struct StartupConfig {
    StartupAnimation animation = StartupAnimation::Raccoon;
    uint8_t seconds = kStartupSecondsDefault;  // kStartupSecondsMin..kStartupSecondsMax
    bool sweep = false;  // after it the needles swing to the end of their scale and back (needle_sweep.h)

    bool operator==(const StartupConfig& o) const { return animation == o.animation && seconds == o.seconds && sweep == o.sweep; }
    bool operator!=(const StartupConfig& o) const { return !(*this == o); }
};

constexpr size_t kBootAnimHeaderBytes = 16;
constexpr uint16_t kBootAnimMaxSide = 1024;
constexpr uint16_t kBootAnimMaxFrames = 255;
constexpr uint16_t kBootAnimMaxPalette = 256;
constexpr uint16_t kBootAnimSeeThrough = 1;  // flag: there is a table of how much of each colour is seen
// An uploaded animation (your own startup picture, a page background), as the web page's
// MAX_UPLOAD_BYTES (web/js/model/startup_upload.js). While one is replaced the old and the new
// one are both in PSRAM: 4 of the 7 MB that are free there; the rest is for the gauges' dials.
constexpr uint32_t kMaxUploadedAnimBytes = 2097152;  // 2 MB

struct BootAnim {
    const uint8_t* data = nullptr;  // the whole file; must outlive this
    size_t size = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t frameCount = 0;
    uint16_t frameMs = 0;
    uint16_t paletteCount = 0;
    uint16_t palette[kBootAnimMaxPalette] = {};
    const uint8_t* seen = nullptr;  // per colour, in `data`: how much of it is seen, 0..255; nullptr: all of all
};

// The most that the header, the palette and the tables take: what parseBootAnim() reads.
constexpr size_t kBootAnimMaxHeadBytes =
    kBootAnimHeaderBytes + size_t(kBootAnimMaxPalette) * 3 + (size_t(kBootAnimMaxFrames) + 1) * 4;

// Checks the header, the palette and the tables. False with `err` for a broken file.
// `size` is that of the whole file, but only its first kBootAnimMaxHeadBytes (or all of a
// smaller one) have to be there yet: a large file is shown while the rest is read.
bool parseBootAnim(const uint8_t* data, size_t size, BootAnim& out, std::string& err);

// Where frame `index` ends in the file. A frame uses its own bytes only, so it can be unpacked
// once that much of the file has been read. 0 for a frame that is not there.
size_t bootAnimFrameEnd(const BootAnim& anim, uint16_t index);

// The frame to show `steps` frames after `frame`, of `count` that go round, while only the first
// `ready` have been read: it waits at the last of those, and goes round once all are there.
uint16_t nextBootAnimFrame(uint16_t frame, uint32_t steps, uint16_t count, uint16_t ready);

// A file of the first frame only, for the web page's small previews (GET /api/background/<id>
// ?first=1): returns its head (the header with one frame, the palette, the tables with one frame);
// the bytes [from, to) of the file of `anim` follow it as they are. Only the head of that file
// has to be there. web/js/model/boot_anim.js firstFrameFile() is the same.
std::vector<uint8_t> bootAnimFirstFrameHead(const BootAnim& anim, size_t& from, size_t& to);

// One horizontal run of one colour within a row of the animation.
using BootAnimRun = void (*)(uint16_t x, uint16_t y, uint16_t len, uint16_t rgb565, void* ctx);

// Decodes frame `index` row after row, splitting runs at the end of a row. False when the
// frame data is broken; the runs before the fault have been delivered by then.
bool decodeBootAnimFrame(const BootAnim& anim, uint16_t index, BootAnimRun run, void* ctx);

// Unpacks frame `index` into `px`: width x height palette indices, turned as the panel is
// (rotateToPanel()). Writes only where it differs from what is there, and adds those areas of
// the picture (not turned) to `changed` (nullptr: not asked for). False when the frame is
// broken.
bool unpackBootAnimFrame(const BootAnim& anim, uint16_t index, uint8_t rotation, uint8_t* px,
                         std::vector<Rect>* changed);

// Decodes every frame (for an uploaded file, before it is stored). False with `err` when one
// is broken.
bool checkBootAnimFrames(const BootAnim& anim, std::string& err);

// Checks an uploaded animation completely before it is stored: its size, the format, every
// frame, and that it fits on a screen of `screenW` x `screenH` (logical, after rotation).
// False with `err` ("larger than the screen (466 x 466)") otherwise.
bool checkUploadedAnim(const uint8_t* data, size_t size, int screenW, int screenH, BootAnim& anim,
                       std::string& err);

}  // namespace dash
