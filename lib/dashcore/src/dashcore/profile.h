#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "channels.h"
#include "decoder.h"
#include "json_scan.h"
#include "units.h"

// Profile model and its JSON form (see docs/profile-schema.md):
//   profile.json  meta + CAN settings
//   signals.json  signal definitions from the DBC (layer 2)
//   mapping.json  channels -> signals, overrides, manual signals (layer 3)

namespace dash {

constexpr int kProfileSchema = 1;

// Lookup key of a message: identifier plus bit 31 for extended frames, as in DBC files.
inline uint32_t messageKey(uint32_t id, bool ext) { return ext ? (id | 0x80000000u) : id; }

// A signal is always identified by message + extended flag + signal name, because signal
// names repeat across messages (ME1_4 has Vehicle_Speed twice).
struct SignalRef {
    uint32_t msg = 0;
    bool ext = false;
    std::string signal;

    uint32_t key() const { return messageKey(msg, ext); }
    bool operator==(const SignalRef& o) const {
        return msg == o.msg && ext == o.ext && signal == o.signal;
    }
};

struct SignalDef {
    SignalRef ref;
    uint8_t dlc = 8;
    SignalLayout layout;
    std::string unit;  // as in the DBC, e.g. "deg C"
    // Multiplexing: the signal is only present when the multiplexor has muxValue.
    bool muxed = false;
    uint32_t muxValue = 0;
    SignalLayout muxLayout;
    std::string muxSignal;  // its name, in the same message
    // An override can move the signal to another CAN message; `ref` stays its name.
    bool moved = false;
    uint32_t movedMsg = 0;
    bool movedExt = false;

    // Lookup key of the CAN message the signal is decoded from.
    uint32_t frameKey() const { return moved ? messageKey(movedMsg, movedExt) : ref.key(); }
};

struct ChannelMapping {
    bool mapped = false;
    SignalRef ref;
    Conversion convert;
};

// Field-by-field change of a signal definition; the original stays in signals.json.
struct SignalOverride {
    enum Field : uint16_t {
        kStart = 1 << 0,
        kLength = 1 << 1,
        kOrder = 1 << 2,
        kSigned = 1 << 3,
        kType = 1 << 4,
        kFactor = 1 << 5,
        kOffset = 1 << 6,
        kUnit = 1 << 7,
        kMessage = 1 << 8,  // msg + ext: decode the signal from another CAN message
    };
    SignalRef ref;
    uint16_t fields = 0;
    SignalLayout layout;  // only the fields in `fields` are used
    std::string unit;
    uint32_t msg = 0;
    bool ext = false;
};

struct ProfileMapping {
    std::array<ChannelMapping, kChannelCount> channels{};
    std::vector<SignalOverride> overrides;
    std::vector<SignalDef> manual;  // signals that are not in the DBC

    const ChannelMapping& operator[](Channel ch) const { return channels[size_t(ch)]; }
};

struct ProfileMeta {
    std::string id;
    std::string name;
    uint32_t bitrate = 500000;
    bool autoBitrate = true;
};

// The CAN bitrates a profile can have: 125, 250, 500 and 1000 kbit/s. The console and the
// Profiles tab (CAN_BITRATES in web/js/profile/build.js) offer only these.
constexpr uint32_t kCanBitrates[] = {125000, 250000, 500000, 1000000};
constexpr bool isCanBitrate(uint32_t bitrate) {
    for (uint32_t b : kCanBitrates) {
        if (b == bitrate) return true;
    }
    return false;
}

// Fails for a bitrate that is not one of kCanBitrates.
bool parseProfileMeta(const char* json, size_t len, ProfileMeta& out, std::string& err);

// What the profile list shows of a profile.json.
struct ProfileSummary {
    ProfileMeta meta;
    std::string createdAt;
    std::string updatedAt;
    bool hasSource = false;  // made from a DBC (false: only manual signals)
    std::string fileName;    // of the DBC
    std::string version;     // VERSION line of the DBC
    uint32_t size = 0;       // of the DBC, bytes
};

bool parseProfileSummary(const char* json, size_t len, ProfileSummary& out, std::string& err);

// Profile ids: a-z, 0-9, "_" and "-", 1 to 32 characters (they name a directory).
bool isValidProfileId(const std::string& id);
constexpr const char* kProfileIdRule = "A profile id uses a to z, 0 to 9, _ and -, at most 32 characters.";

// The files a profile directory holds; nothing else can be uploaded.
bool isProfileFileName(const std::string& name);

constexpr size_t kMaxProfileNameBytes = 64;

// Returns profile.json with new CAN settings and updatedAt; other fields are kept. Fails for
// a bitrate that is not one of kCanBitrates.
bool updateProfileCan(const std::string& profileJson, uint32_t bitrate, bool autoBitrate,
                      const char* updatedAtIso, std::string& out, std::string& err);

// Parses mapping.json. Unknown channel ids are ignored with a warning, so a profile from a
// newer firmware still loads.
bool parseMapping(const char* json, size_t len, ProfileMapping& out,
                  std::vector<std::string>& warnings, std::string& err);

void applyOverride(SignalDef& def, const SignalOverride& ov);

// Reads signals.json message by message and keeps only the signals in `wanted`. Memory use
// depends on the largest message, not on the size of the file. Missing signals are simply
// not returned.
bool loadSignals(ByteSource& signalsJson, const std::vector<SignalRef>& wanted,
                 std::vector<SignalDef>& found, std::string& err);

}  // namespace dash
