#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Checks a firmware file while it streams in, so an update can refuse it before it is
// ever allowed to boot:
//  - ESP image header: magic byte 0xE9 and the chip id (ESP32-S3 = 9);
//  - the first segment starts with the app description (magic 0xABCD5432), so it is an
//    application image and not a bootloader or a merged full-flash image;
//  - the dashboard's marker string, "<prefix>app=...;hw=...;ver=...;", with the expected
//    app and hardware names. Other firmware (for instance the display test) has none.
// The image checksum and hash are verified by esp_ota_end() after the last byte.

namespace dash {

constexpr uint16_t kChipIdEsp32S3 = 9;

// Size of the part of the image header that is checked.
constexpr size_t kFirmwareHeaderBytes = 36;

struct FirmwareId {
    std::string app;
    std::string hw;
    std::string version;
};

// Parses "app=...;hw=...;ver=...;" (the marker without its prefix). False if a field is
// missing.
bool parseFirmwareId(const std::string& text, FirmwareId& out);

// Chip name for an image header chip id, e.g. "ESP32-S3".
std::string chipName(uint16_t chipId);

// A new firmware from an update is on trial at its first start: it is kept once the web server
// has run for a while and the screen and the CAN task both work. One that does not get there goes
// back to the previous firmware by itself, as a screen that stays dark restarts nothing.
struct FirmwareTrial {
    static constexpr uint32_t kKeepAfterMs = 8000;     // of the web server
    static constexpr uint32_t kGiveUpAfterMs = 60000;  // since the start of the board

    // millis() when the web server started, 0: it has not. Kept rounded up to an odd number (0 is
    // taken), so it can lie 1 ms after "now": the difference is counted signed, or it would wrap
    // to 49 days and keep the firmware at once.
    uint32_t webStartedMs = 0;
    bool displayRuns = false;  // the loop of the display task came round in the last second
    bool canRuns = false;      // and that of the CAN task (it does without a car as well)

    enum class Verdict : uint8_t { Wait, Keep, GoBack };
    Verdict judge(uint32_t nowMs) const;

    // What did not work, for the user: "The screen did not start."
    const char* problem() const;
};

class FirmwareChecker {
public:
    // `prefix` starts the marker (pass it as a runtime string taken from the firmware's own
    // marker, so the binary does not hold the prefix a second time).
    FirmwareChecker(uint16_t chipId, std::string prefix, std::string app, std::string hw);

    // Feeds the next bytes. Returns false as soon as the file is known to be wrong; error()
    // says why, in words for the user.
    bool feed(const uint8_t* data, size_t len);

    // Call after the last byte. True if the header was right and the marker was found.
    bool finish();

    const FirmwareId& id() const { return id_; }
    const std::string& error() const { return error_; }
    size_t bytes() const { return bytes_; }

private:
    bool checkHeader();
    void scan(uint8_t b);
    bool fail(const std::string& msg);

    uint16_t chipId_;
    std::string prefix_;
    std::string app_;
    std::string hw_;
    std::vector<uint8_t> failure_;  // KMP failure table of the prefix

    uint8_t header_[kFirmwareHeaderBytes] = {};
    size_t bytes_ = 0;
    bool headerChecked_ = false;
    bool failed_ = false;

    size_t match_ = 0;        // prefix characters matched so far
    bool capturing_ = false;  // reading the marker fields after the prefix
    std::string capture_;
    bool markerFound_ = false;
    FirmwareId id_;
    std::string error_;
};

}  // namespace dash
