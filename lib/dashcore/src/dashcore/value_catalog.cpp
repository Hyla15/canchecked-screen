#include "value_catalog.h"

#include <algorithm>
#include <cstdlib>

#include "gauge.h"
#include "json_doc.h"
#include "text_util.h"
#include "units.h"

namespace dash {

std::string ValueSource::key() const {
    if (kind == Kind::Channel) return channelInfo(channel).id;
    if (kind == Kind::Motion) return motionInfo(motion).id;
    if (kind == Kind::Difference) return differenceKey(difference);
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
        Motion m;
        uint8_t id;
        if (channelFromId(key.c_str(), ch)) out = ofChannel(ch);
        else if (motionFromId(key.c_str(), m)) out = ofMotion(m);
        else if (differenceFromKey(key, id)) out = ofDifference(id);
        else return false;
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

size_t ValueCatalog::fromCan() const {
    size_t n = entries_.size();
    while (n > 0 && !entries_[n - 1].source.fromCan()) --n;
    return n;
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
        addWarning(out.warnings, "Too many values: " + std::to_string(entries.size()) +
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
            cutUtf8(e.label, kMaxLabelText);
        }

        if (def == nullptr) {
            // A channel this ECU does not provide is normal (the screen setup is shared
            // between profiles); a mapped signal that is missing is not.
            if (r != nullptr) {
                std::string what = e.source.kind == ValueSource::Kind::Channel
                                       ? std::string("Channel ") + channelInfo(e.source.channel).id
                                       : std::string("Value ") + e.source.key();
                addWarning(out.warnings, what + ": signal " + r->signal + " not found in message " +
                                       std::to_string(r->msg) + (r->ext ? " (extended)" : "") +
                                       ".");
            }
            continue;
        }

        SignalDef eff = *def;
        for (const SignalOverride& ov : mapping.overrides) {
            if (ov.ref == eff.ref) applyOverride(eff, ov);
            if (eff.muxed && ov.ref == SignalRef{eff.ref.msg, eff.ref.ext, eff.muxSignal}) {  // what the switch is has a correction
                SignalDef muxer;
                muxer.layout = eff.muxLayout;
                applyOverride(muxer, ov);
                eff.muxLayout = muxer.layout;
            }
        }
        if (requiredBits(eff.layout) == 0) {
            addWarning(out.warnings, "Value " + e.source.key() + ": signal " + eff.ref.signal +
                                   " does not fit in 8 bytes.");
            continue;
        }

        Conversion conv;
        if (e.source.kind == ValueSource::Kind::Channel) {
            conv = mapping[e.source.channel].convert;
        } else {
            e.unit = displayUnit(eff.unit);
            cutUtf8(e.unit, kMaxLabelText);
            e.decimals = decimalsForFactor(eff.layout.factor);
        }
        out.table.add(eff, conv, uint16_t(slot));
        e.available = true;
    }
    out.table.finalize();
    return true;
}

bool sameKind(const CatalogEntry& a, const CatalogEntry& b) {
    if (a.source == b.source) return false;
    const auto isChannel = [](const CatalogEntry& e) { return e.source.kind == ValueSource::Kind::Channel; };
    const auto quantity = [](const CatalogEntry& e) { return channelInfo(e.source.channel).quantity; };
    if (isChannel(a) && isChannel(b)) return quantity(a) == quantity(b) && quantity(a) != Quantity::Bitmask;
    // What a signal measures is only known from its unit. Two without one: a person knows.
    return a.unit == b.unit && (!a.unit.empty() || (!isChannel(a) && !isChannel(b)));
}

namespace {

void describeMotion(CatalogEntry& e, Motion m) {
    const MotionInfo& info = motionInfo(m);
    e.source = ValueSource::ofMotion(m);
    e.available = true;  // whether there is a sensor is seen from what comes in
    e.label = info.label;
    e.unit = "g";
    e.decimals = kMotionDecimals;
    e.hasRange = e.hasScale = true;
    e.rangeMin = info.twoWays ? -info.most : 0;
    e.rangeMax = info.most;
    e.scaleMin = info.twoWays ? -info.scale : 0;
    e.scaleMax = info.scale;
}

// As its A, around 0: what both can differ is half of what a gauge of A shows.
void describeDifference(CatalogEntry& e, const CatalogEntry& a, const CatalogEntry& b) {
    e.label = a.label + " - " + b.label;
    e.unit = a.unit;
    e.decimals = std::max(a.decimals, b.decimals);
    e.hasRange = a.hasRange;
    e.rangeMax = a.rangeMax - a.rangeMin;
    e.rangeMin = -e.rangeMax;
    const GaugeScale scale = defaultGaugeScale(a);
    e.hasScale = true;
    e.scaleMax = (scale.max - scale.min) / 2;
    e.scaleMin = -e.scaleMax;
}

}  // namespace

void addOwnValues(ValueCatalog& catalog, const std::vector<Difference>& differences, std::vector<std::string>& warnings) {
    std::vector<CatalogEntry>& entries = catalog.mutableEntries();
    for (size_t i = 0; i < kMotionCount; ++i) {
        CatalogEntry e;
        describeMotion(e, Motion(i));
        entries.push_back(e);
    }
    for (const Difference& d : differences) {
        CatalogEntry e;
        e.source = ValueSource::ofDifference(d.id);
        if (catalog.find(e.source) >= 0) continue;
        e.partA = catalog.findKey(d.a);
        e.partB = catalog.findKey(d.b);
        e.label = d.a + " - " + d.b;
        if (e.partA >= 0 && e.partB >= 0) {
            const CatalogEntry &a = catalog[size_t(e.partA)], &b = catalog[size_t(e.partB)];
            describeDifference(e, a, b);
            e.available = a.available && b.available;
            if (e.available && !sameKind(a, b)) {
                e.available = false;
                addWarning(warnings, "Value " + e.source.key() + ": " + d.a + " and " + d.b +
                                   " are not the same kind of value, so there is no difference to show.");
            }
        }
        entries.push_back(e);
    }
}

}  // namespace dash
