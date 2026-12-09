#include "firmware_info.h"

#if __has_include("generated/build_info.h")
#include "generated/build_info.h"
#endif
#ifndef FW_BUILD_TIME
#define FW_BUILD_TIME __DATE__ " " __TIME__
#endif

// Kept in the image even though nothing reads it directly: the update check looks for it.
extern "C" __attribute__((used)) const char kFirmwareMarker[] =
    "#CANDASH-FW#app=" FWINFO_APP ";hw=" FWINFO_HARDWARE ";ver=" FW_VERSION ";";

namespace fwinfo {

const char* version() { return FW_VERSION; }
const char* buildDate() { return FW_BUILD_TIME; }

}  // namespace fwinfo
