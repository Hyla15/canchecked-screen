#include "value_catalog.h"

#include <cstdlib>

#include "units.h"

namespace dash {

std::string ValueSource::key() const {
    if (kind == Kind::Channel) return channelInfo(channel).id;
    std::string k = ref.ext ? "x" : "";
    k += std::to_string(ref.msg);
    k += ':';
    k += ref.signal;
    return k;
}

bool ValueSource::fromKey(const std::string& key, ValueSource& out) {
    size_t colon = key.find(':');
    if (colon == std::string::npos) {
        Channel ch;
        if (!channelFromId(key.c_str(), ch)) return false;
        out = ofChannel(ch);
        return true;
    }
    SignalRef r;
    size_t pos = 0;
    if (!key.empty() && key[0] == 'x') {
        r.ext = true;
        pos = 1;
    }
    if (colon == pos || colon + 1 >= key.size()) return false;
    std::string num = key.substr(pos, colon - pos);
    char* end = nullptr;
    unsigned long id = std::strtoul(num.c_str(), &end, 10);
    if (end == nullptr || *end != 0 || id > 0x1FFFFFFFul) return false;
    if (!r.ext && id > 0x7FFul) return false;
    r.msg = uint32_t(id);
    r.signal = key.substr(colon + 1);
    out = ofSignal(r);
    return true;
}

void describeChannel(CatalogEntry& e, Channel ch) {
    const ChannelInfo& info = channelInfo(ch);
    e.label = info.label;
    e.unit = info.unit;
    e.decimals = info.decimals;
    e.hasRange = true;
    e.rangeMin = info.plausibleMin;
    e.rangeMax = info.plausibleMax;
}

int ValueCatalog::find(const ValueSource& src) const {
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].source == src) return int(i);
    }
    return -1;
}

int ValueCatalog::findKey(const std::string& key) const {
    ValueSource src;
    return ValueSource::fromKey(key, src) ? find(src) : -1;
}

bool buildRuntime(const ProfileMapping& mapping, ByteSource& signalsJson,
                  const std::vector<ValueSource>& extra, size_t capacity, ProfileRuntime& out,
                  std::string& err) {
    out.catalog = ValueCatalog{};
    out.table = DecodeTable{};
    out.warnings.clear();
    std::vector<CatalogEntry>& entries = out.catalog.mutableEntries();

    // 1. Slots.
    for (size_t i = 0; i < kChannelCount; ++i) {
        if (!mapping.channels[i].mapped) continue;
        CatalogEntry e;
        e.source = ValueSource::ofChannel(Channel(i));
        e.signal = mapping.channels[i].ref;
        entries.push_back(e);
    }
    for (const ValueSource& src : extra) {
        if (out.catalog.find(src) >= 0) continue;
        CatalogEntry e;
        e.source = src;
        if (src.kind == ValueSource::Kind::Signal) e.signal = src.ref;
        entries.push_back(e);
    }
    if (entries.size() > capacity) {
        out.warnings.push_back("Too many values: " + std::to_string(entries.size()) +
                               ", only the first " + std::to_string(capacity) + " are decoded.");
        entries.resize(capacity);
    }

    // 2. Which signal each slot needs.
    auto refOf = [&](const CatalogEntry& e) -> const SignalRef* {
        if (e.source.kind == ValueSource::Kind::Signal) return &e.source.ref;
        const ChannelMapping& cm = mapping[e.source.channel];
        return cm.mapped ? &cm.ref : nullptr;
    };
    auto findManual = [&](const SignalRef& r) -> const SignalDef* {
        for (const SignalDef& d : mapping.manual) {
            if (d.ref == r) return &d;
        }
        return nullptr;
    };
    std::vector<SignalRef> wanted;
    for (const CatalogEntry& e : entries) {
        const SignalRef* r = refOf(e);
        if (r == nullptr || findManual(*r) != nullptr) continue;
        bool dup = false;
        for (const SignalRef& w : wanted) dup = dup || (w == *r);
        if (!dup) wanted.push_back(*r);
    }

    // 3. Definitions from signals.json (streamed), manual signals take precedence.
    std::vector<SignalDef> defs;
    if (!wanted.empty() && !loadSignals(signalsJson, wanted, defs, err)) return false;

    // 4. Fill in each slot.
    for (size_t slot = 0; slot < entries.size(); ++slot) {
        CatalogEntry& e = entries[slot];
        const SignalRef* r = refOf(e);
        const SignalDef* def = r ? findManual(*r) : nullptr;
        if (r != nullptr && def == nullptr) {
            for (const SignalDef& d : defs) {
                if (d.ref == *r) {
                    def = &d;
                    break;
                }
            }
        }

        if (e.source.kind == ValueSource::Kind::Channel) {
            describeChannel(e, e.source.channel);
        } else {
            e.label = e.source.ref.signal;
        }

        if (def == nullptr) {
            // A channel this ECU does not provide is normal (the screen setup is shared
            // between profiles); a mapped signal that is missing is not.
            if (r != nullptr) {
                std::string what = e.source.kind == ValueSource::Kind::Channel
                                       ? std::string("Channel ") + channelInfo(e.source.channel).id
                                       : std::string("Value ") + e.source.key();
                out.warnings.push_back(what + ": signal " + r->signal + " not found in message " +
                                       std::to_string(r->msg) + (r->ext ? " (extended)" : "") +
                                       ".");
            }
            continue;
        }

        SignalDef eff = *def;
        for (const SignalOverride& ov : mapping.overrides) {
            if (ov.ref == eff.ref) applyOverride(eff, ov);
        }
        if (requiredBits(eff.layout) == 0) {
            out.warnings.push_back("Value " + e.source.key() + ": signal " + eff.ref.signal +
                                   " does not fit in 8 bytes.");
            continue;
        }

        Conversion conv;
        if (e.source.kind == ValueSource::Kind::Channel) {
            conv = mapping[e.source.channel].convert;
        } else {
            e.unit = displayUnit(eff.unit);
            e.decimals = decimalsForFactor(eff.layout.factor);
        }
        out.table.add(eff, conv, uint16_t(slot));
        e.available = true;
    }
    out.table.finalize();
    return true;
}

}  // namespace dash
