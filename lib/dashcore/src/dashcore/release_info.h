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

// Why the dashboard does not install this release from GitHub, in words for the user; "" when it
// may. Without a SHA-256 it could not tell whether the download is the file that was published.
std::string installProblem(const ReleaseInfo& release);

// Resuming a download that broke off (an online update over a weak Wi-Fi). The next request
// asks for the rest of the file ("Range: bytes=<offset>-").

// Parses a Content-Range header such as "bytes 1000-1999/2000". False if it is not one, or
// if it gives no total size ("bytes 0-99/*").
bool parseContentRange(const std::string& header, uint64_t& first, uint64_t& last, uint64_t& total);

// How many bytes of the answer to skip before the rest of the file, the part from `offset`
// of `total` bytes, begins: 0 for a "206 Partial Content" from `offset` to the end, `offset`
// for a "200 OK" with the whole file (a server that does not resume; also the first request,
// with `offset` 0). -1 when the answer is not that: another status, size or part.
// `length`: the answer's Content-Length, <= 0 if unknown. `contentRange`: "" if none.
int64_t resumeSkip(int status, int64_t length, const std::string& contentRange, uint64_t offset,
                   uint64_t total);

}  // namespace dash
