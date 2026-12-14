#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "channels.h"
#include "decode_table.h"
#include "profile.h"

namespace dash {

// What a value-table slot holds: a logical channel, or a signal used directly.
struct ValueSource {
    enum class Kind : uint8_t { Channel, Signal };
    Kind kind = Kind::Channel;
    Channel channel = Channel::Rpm;
    SignalRef ref;  // only for Kind::Signal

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

    // Stable text key used in JSON: "rpm" for a channel, "768:RPM" for a signal and
    // "x419360254:Name" for a signal in an extended frame (identifier in decimal).
    std::string key() const;
    static bool fromKey(const std::string& key, ValueSource& out);

    bool operator==(const ValueSource& o) const {
        return kind == o.kind && (kind == Kind::Channel ? channel == o.channel : ref == o.ref);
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
};

// A channel's label, unit, decimals and plausible range (dashcore/channels.h) into `e`.
void describeChannel(CatalogEntry& e, Channel ch);

// Slot directory of the active profile. The index of an entry is its value-table slot.
class ValueCatalog {
public:
    const std::vector<CatalogEntry>& entries() const { return entries_; }
    size_t size() const { return entries_.size(); }
    const CatalogEntry& operator[](size_t slot) const { return entries_[slot]; }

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

}  // namespace dash
