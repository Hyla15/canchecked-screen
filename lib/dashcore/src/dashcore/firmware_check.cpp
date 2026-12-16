#include "firmware_check.h"

#include "ms_time.h"

namespace dash {
namespace {

constexpr uint8_t kImageMagic = 0xE9;
constexpr uint32_t kAppDescMagic = 0xABCD5432;
constexpr size_t kChipIdOffset = 12;   // esp_image_header_t::chip_id
constexpr size_t kAppDescOffset = 32;  // image header (24) + first segment header (8)
constexpr size_t kMaxMarkerFields = 120;

}  // namespace

bool parseFirmwareId(const std::string& text, FirmwareId& out) {
    FirmwareId id;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(';', pos);
        if (end == std::string::npos) end = text.size();
        const std::string field = text.substr(pos, end - pos);
        const size_t eq = field.find('=');
        if (eq != std::string::npos) {
            const std::string key = field.substr(0, eq);
            const std::string value = field.substr(eq + 1);
            if (key == "app") id.app = value;
            else if (key == "hw") id.hw = value;
            else if (key == "ver") id.version = value;
        }
        pos = end + 1;
    }
    if (id.app.empty() || id.hw.empty() || id.version.empty()) return false;
    out = id;
    return true;
}

FirmwareTrial::Verdict FirmwareTrial::judge(uint32_t nowMs) const {
    const bool web = webStartedMs != 0 && msElapsed(nowMs, webStartedMs, kKeepAfterMs);
    if (web && displayRuns && canRuns) return Verdict::Keep;
    return nowMs >= kGiveUpAfterMs ? Verdict::GoBack : Verdict::Wait;
}

const char* FirmwareTrial::problem() const {
    if (!displayRuns) return "The screen did not start.";
    if (!canRuns) return "The CAN part did not start.";
    return "The web page did not start.";
}

std::string chipName(uint16_t chipId) {
    switch (chipId) {
        case 0: return "ESP32";
        case 2: return "ESP32-S2";
        case 5: return "ESP32-C3";
        case 9: return "ESP32-S3";
        case 12: return "ESP32-C2";
        case 13: return "ESP32-C6";
        case 16: return "ESP32-H2";
        case 18: return "ESP32-P4";
        default: return "chip id " + std::to_string(chipId);
    }
}

FirmwareChecker::FirmwareChecker(uint16_t chipId, std::string prefix, std::string app,
                                 std::string hw)
    : chipId_(chipId), prefix_(std::move(prefix)), app_(std::move(app)), hw_(std::move(hw)) {
    // KMP failure table, so overlapping partial matches are never missed.
    failure_.assign(prefix_.size(), 0);
    size_t k = 0;
    for (size_t i = 1; i < prefix_.size(); ++i) {
        while (k > 0 && prefix_[i] != prefix_[k]) k = failure_[k - 1];
        if (prefix_[i] == prefix_[k]) ++k;
        failure_[i] = uint8_t(k);
    }
}

bool FirmwareChecker::fail(const std::string& msg) {
    if (!failed_) error_ = msg;
    failed_ = true;
    return false;
}

bool FirmwareChecker::checkHeader() {
    headerChecked_ = true;
    if (header_[0] != kImageMagic) {
        return fail("This is not a firmware file (no ESP32 image header).");
    }
    const uint16_t chip = uint16_t(header_[kChipIdOffset] | (header_[kChipIdOffset + 1] << 8));
    if (chip != chipId_) {
        return fail("This firmware is for an " + chipName(chip) + "; the dashboard is an " +
                    chipName(chipId_) + ".");
    }
    const uint32_t magic = uint32_t(header_[kAppDescOffset]) |
                           (uint32_t(header_[kAppDescOffset + 1]) << 8) |
                           (uint32_t(header_[kAppDescOffset + 2]) << 16) |
                           (uint32_t(header_[kAppDescOffset + 3]) << 24);
    if (magic != kAppDescMagic) {
        return fail("This is a bootloader or a full flash image, not an app update. "
                    "Use firmware.bin.");
    }
    return true;
}

void FirmwareChecker::scan(uint8_t b) {
    if (prefix_.empty() || markerFound_) return;
    if (capturing_) {
        if (b == 0) {
            FirmwareId id;
            if (parseFirmwareId(capture_, id)) {
                markerFound_ = true;
                id_ = id;
            }
            capturing_ = false;
            capture_.clear();
        } else if (capture_.size() >= kMaxMarkerFields || b < 0x20 || b > 0x7E) {
            capturing_ = false;  // not a marker after all, keep looking
            capture_.clear();
        } else {
            capture_.push_back(char(b));
        }
        if (capturing_ || markerFound_) return;
    }
    while (match_ > 0 && char(b) != prefix_[match_]) match_ = failure_[match_ - 1];
    if (char(b) == prefix_[match_]) ++match_;
    if (match_ == prefix_.size()) {
        capturing_ = true;
        capture_.clear();
        match_ = 0;
    }
}

bool FirmwareChecker::feed(const uint8_t* data, size_t len) {
    if (failed_) return false;
    for (size_t i = 0; i < len; ++i) {
        if (bytes_ < kFirmwareHeaderBytes) {
            header_[bytes_] = data[i];
            if (bytes_ + 1 == kFirmwareHeaderBytes && !checkHeader()) {
                ++bytes_;
                return false;
            }
        }
        ++bytes_;
        scan(data[i]);
    }
    return true;
}

bool FirmwareChecker::finish() {
    if (failed_) return false;
    if (!headerChecked_) return fail("The file is too small to be firmware.");
    if (!markerFound_) {
        return fail("This is not CAN dashboard firmware (for example the display test). "
                    "It would leave the dashboard without its web page.");
    }
    if (id_.app != app_) return fail("This is firmware for '" + id_.app + "', not this dashboard.");
    if (id_.hw != hw_) {
        return fail("This dashboard firmware is built for other hardware ('" + id_.hw +
                    "'; this one is '" + hw_ + "').");
    }
    return true;
}

}  // namespace dash
