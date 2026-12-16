#include "decode_table.h"

#include <algorithm>
#include <cmath>

namespace dash {

void DecodeTable::add(const SignalDef& def, const Conversion& convert, uint16_t slot) {
    DecodeEntry e;
    e.layout = def.layout;
    e.convert = convert;
    e.slot = slot;
    e.muxed = def.muxed;
    e.muxValue = def.muxValue;
    e.muxLayout = def.muxLayout;
    pending_.push_back({def.frameKey(), e});
}

void DecodeTable::finalize() {
    std::stable_sort(pending_.begin(), pending_.end(),
                     [](const Pending& a, const Pending& b) { return a.key < b.key; });
    messages_.clear();
    entries_.clear();
    entries_.reserve(pending_.size());
    for (const Pending& p : pending_) {
        if (messages_.empty() || messages_.back().key != p.key) {
            MessageDecode m;
            m.key = p.key;
            m.first = uint16_t(entries_.size());
            messages_.push_back(m);
        }
        entries_.push_back(p.entry);
        messages_.back().count++;
    }
    pending_.clear();
    pending_.shrink_to_fit();
}

const MessageDecode* DecodeTable::find(uint32_t key) const {
    auto it = std::lower_bound(messages_.begin(), messages_.end(), key,
                               [](const MessageDecode& m, uint32_t k) { return m.key < k; });
    return (it != messages_.end() && it->key == key) ? &*it : nullptr;
}

size_t DecodeTable::decode(const CanFrame& f, ValueTable& values, uint32_t nowMs) const {
    if (f.rtr) return 0;
    const MessageDecode* m = find(messageKey(f.id, f.extended));
    if (m == nullptr) return 0;
    size_t written = 0;
    for (uint16_t i = 0; i < m->count; ++i) {
        const DecodeEntry& e = entries_[m->first + i];
        if (e.muxed) {
            uint64_t sel = 0;
            if (!extractBits(f.data, f.dlc, e.muxLayout, sel) || sel != e.muxValue) continue;
        }
        double v = 0;
        if (!decodePhysical(f.data, f.dlc, e.layout, v)) continue;
        const float value = float(e.convert.apply(v));
        if (!std::isfinite(value)) continue;  // more than a float holds
        values.set(e.slot, value, nowMs);
        ++written;
    }
    return written;
}

}  // namespace dash
