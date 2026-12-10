#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "dashcore/boot_anim.h"
#include "display_driver.h"

// The startup screen (display.json "startup"): the display task plays it once, before the
// first page, while the other tasks start CAN, Wi-Fi and the web server. It never holds the
// dashboard back for long:
//  - at most StartupConfig::seconds (1..5 s);
//  - any knob action (or a button on the Live tab) ends it at once;
//  - after a crash, a watchdog or a brownout (the starter motor pulls the voltage down) it is
//    left out, so the dashboard comes back straight away. It plays after power-on and after
//    a deliberate restart (an update, a rotation change, the reboot command).
//
// The animals are built in. "custom" is your own picture or GIF: the Display tab converts it
// and uploads it (PUT /api/startup/custom), and it is kept in kCustomPath.
namespace bootscreen {

constexpr const char* kCustomPath = "/config/startup.anim";
constexpr size_t kCustomMaxBytes = 1024 * 1024;  // as web/js/model/startup_upload.js

// The built-in animation `a` (nullptr for Off and Custom), for the display and the web page.
const uint8_t* animationData(dash::StartupAnimation a, size_t& size);

// Checks an uploaded animation completely: the format, every frame, and that it fits on a
// screen of `screenW` x `screenH` (logical, after rotation). False with `err` otherwise.
bool checkCustom(const uint8_t* data, size_t size, int screenW, int screenH, dash::BootAnim& anim,
                 std::string& err);

// Whether the last reset allows the animation (see above).
bool resetAllowsAnimation();

// Plays the animation of `cfg` if there is one. Returns when it is over or skipped.
void play(DisplayDriver& display, const dash::StartupConfig& cfg);

}  // namespace bootscreen
