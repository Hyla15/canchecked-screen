#pragma once

#include <cstddef>

#ifndef FW_VERSION
#define FW_VERSION "0.0.0-unknown"
#endif

#define FWINFO_APP "canchecked-screen"
// Changes when an image could not run on boards with the previous value (other chip,
// flash size or partition table).
#define FWINFO_HARDWARE "esp32s3-16mb"

// "#CANDASH-FW#app=...;hw=...;ver=...;" is in every dashboard image, so an update can
// check that an uploaded file really is dashboard firmware for this hardware
// (dash::FirmwareChecker) before it is allowed to boot.
extern "C" const char kFirmwareMarker[];

namespace fwinfo {

constexpr const char* kApp = FWINFO_APP;
constexpr const char* kHardware = FWINFO_HARDWARE;
constexpr size_t kMarkerPrefixLength = 12;  // "#CANDASH-FW#"

const char* version();
const char* buildDate();  // build time, "2026-12-09 21:04"

}  // namespace fwinfo
