#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "channels.h"
#include "decode_table.h"
#include "own_value.h"
#include "profile.h"

namespace dash {

// Bytes of a value's label and of its unit, wherever they come from: far more than fits on the screen.
constexpr size_t kMaxLabelText = 96;

// What a value-table slot holds: a logical channel, a signal used directly, or a value that does
// not come from the CAN bus (own_value.h).
struct ValueSource {
    enum class Kind : uint8_t { Channel, Signal, Motion, Difference };
    Kind kind = Kind::Channel;
    Channel channel = Channel::Rpm;
    SignalRef ref;  // only for Kind::Signal
    Motion motion = Motion::Lateral;  // only for Kind::Motion
    uint8_t difference = 0;           // only for Kind::Difference: its number

    static ValueSource ofChannel(Channel ch) {
        ValueSource s;
        s.channel = ch;
        return s;
    }
    static ValueSource ofSignal(const SignalRef& r) {
        ValueSource s;
        s.kind = Kind::Signal;
        s.ref = r;
        return s;
    }
    static ValueSource ofMotion(Motion m) {
        ValueSource s;
        s.kind = Kind::Motion;
        s.motion = m;
        return s;
    }
    static ValueSource ofDifference(uint8_t id) {
        ValueSource s;
        s.kind = Kind::Difference;
        s.difference = id;
        return s;
    }

    bool fromCan() const { return kind == Kind::Channel || kind == Kind::Signal; }

    // Stable text key used in JSON: "rpm" for a channel, "768:RPM" for a signal,
    // "x419360254:Name" for a signal in an extended frame (identifier in decimal), "g_lat" for
    // a G-force and "diff1" for a difference.
    std::string key() const;
    static bool fromKey(const std::string& key, ValueSource& out);

    bool operator==(const ValueSource& o) const {
        if (kind != o.kind) return false;
        switch (kind) {
            case Kind::Channel: return channel == o.channel;
            case Kind::Signal: return ref == o.ref;
            case Kind::Motion: return motion == o.motion;
            case Kind::Difference: return difference == o.difference;
        }
        return false;
    }
};

struct CatalogEntry {
    ValueSource source;
    bool available = false;  // false: mapped to a signal that is not in the profile
    SignalRef signal;        // the CAN signal behind it (also for channels), empty if none
    std::string label;       // default label; the display config may override it
    std::string unit;        // display unit, UTF-8
    uint8_t decimals = 0;
    bool hasRange = false;   // plausible range (channels only)
    float rangeMin = 0;
    float rangeMax = 0;
    // Of a value that does not come from the CAN bus: what its gauges show by default, and the
    // slots of the two values that a difference is of (-1: not there).
    bool hasScale = false;
    float scaleMin = 0;
    float scaleMax = 0;
    int partA = -1;
    int partB = -1;
};

// A channel's label, unit, decimals and plausible range (dashcore/channels.h) into `e`.
void describeChannel(CatalogEntry& e, Channel ch);

// Slot directory of the active profile. The index of an entry is its value-table slot.
class ValueCatalog {
public:
    const std::vector<CatalogEntry>& entries() const { return entries_; }
    size_t size() const { return entries_.size(); }
    const CatalogEntry& operator[](size_t slot) const { return entries_[slot]; }

    // The first so many come from the CAN bus, the others do not (addOwnValues()).
    size_t fromCan() const;

    int find(const ValueSource& src) const;
    int findChannel(Channel ch) const { return find(ValueSource::ofChannel(ch)); }
    int findKey(const std::string& key) const;

    std::vector<CatalogEntry>& mutableEntries() { return entries_; }

private:
    std::vector<CatalogEntry> entries_;
};

struct ProfileRuntime {
    ProfileMeta meta;
    ValueCatalog catalog;
    DecodeTable table;
    std::vector<std::string> warnings;
};

// Builds the catalog and decode table of a profile.
//
// Slots: first every mapped channel (in channel order), then the `extra` sources (values
// the display config shows), skipping duplicates, up to `capacity`. A source whose signal
// is missing gets a slot with available = false, so it shows "--" instead of vanishing.
bool buildRuntime(const ProfileMapping& mapping, ByteSource& signalsJson,
                  const std::vector<ValueSource>& extra, size_t capacity, ProfileRuntime& out,
                  std::string& err);

// Adds the values that do not come from the CAN bus: the G-forces, and the differences that
// display.json has. They come last and on top of the capacity above, in any profile, and also
// without one. A difference of two kinds of values gets a slot that never has a number, and a warning.
void addOwnValues(ValueCatalog& catalog, const std::vector<Difference>& differences, std::vector<std::string>& warnings);

// Whether A minus B means something: both are the same kind of value, not one that is no number (a
// bit mask), and not the same one.
bool sameKind(const CatalogEntry& a, const CatalogEntry& b);

}  // namespace dash
