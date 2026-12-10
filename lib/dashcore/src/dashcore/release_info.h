#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

// Release information from GitHub ("GET /repos/{owner}/{repo}/releases/latest") for the
// online update. Platform independent, so it is unit tested on the PC.
namespace dash {

// Compares versions such as "0.3.0", "v0.4.1" and "0.3.0-dev": numbers first, and a
// version with a suffix ("-dev", "-rc1") comes before the same version without one.
// Returns -1, 0 or 1. Matches compareVersions() in web/js/model/firmware.js.
int compareVersions(const std::string& a, const std::string& b);

constexpr size_t kMaxReleaseNotes = 1500;  // bytes kept of the release text

struct ReleaseInfo {
    std::string version;    // tag without a leading "v"
    std::string name;       // release title
    std::string notes;      // release text (markdown), cut to kMaxReleaseNotes
    std::string published;  // "2026-12-10T20:15:00Z"
    std::string assetName;
    std::string assetUrl;   // browser_download_url
    uint32_t assetSize = 0;
    bool hasDigest = false;  // GitHub's "sha256:..." of the asset
    std::array<uint8_t, 32> sha256{};
};

// Parses the JSON of a release. Picks the asset named "firmware.bin", or else the only
// .bin asset. Returns false with a message for the user if there is no usable firmware.
bool parseRelease(const char* json, size_t len, ReleaseInfo& out, std::string& error);

}  // namespace dash
