#include "log_plan.h"

#include <algorithm>
#include <cmath>

#include "screen_config.h"
#include "value_catalog.h"

namespace dash {

LogPlan planLog(const ScreenConfig& screen, const ProfileRuntime& profile) {
    LogPlan out;
    out.head.everyMs = uint16_t(1000 / std::max<int>(1, screen.log.rate));
    out.head.profile = profile.meta.name;
    const auto listed = [&](const std::string& key) {
        const auto it = std::find_if(screen.values.begin(), screen.values.end(), [&](const ScreenValue& v) { return v.key == key; });
        return it != screen.values.end() ? &*it : nullptr;
    };
    const auto add = [&](const std::string& key) {
        const int slot = profile.catalog.findKey(key);
        if (slot < 0 || out.slots.size() >= kMaxLogValues || std::find(out.slots.begin(), out.slots.end(), slot) != out.slots.end()) return;
        const CatalogEntry& e = profile.catalog[size_t(slot)];
        if (!e.available) return;
        double step = 0;
        for (const DecodeEntry& d : profile.table.entries()) {
            if (d.slot == slot) step = std::fabs(d.layout.factor * d.convert.scale);
        }
        const ScreenValue* const v = listed(key);
        LogValue value;
        value.key = key;
        value.label = v != nullptr && !v->label.empty() ? v->label : e.label;
        value.unit = e.unit;
        value.decimals = logDecimals(e.decimals, step);
        out.slots.push_back(slot);
        out.head.values.push_back(std::move(value));
    };
    if (screen.log.values.empty()) {
        for (const ScreenValue& v : screen.values) {
            if (v.enabled) add(v.key);
        }
    } else {
        for (const std::string& key : screen.log.values) add(key);
    }
    return out;
}

}  // namespace dash
