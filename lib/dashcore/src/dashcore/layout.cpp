#include "layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "layouts/layout_util.h"

namespace dash {
namespace {

std::vector<const Layout*>& registry() {
    static std::vector<const Layout*> layouts;  // constructed on first use: no init-order issue
    return layouts;
}

// The value `key` in display.json's list, -1 if it is not there.
int screenValueOf(const ScreenConfig& screen, const std::string& key) {
    for (size_t i = 0; i < screen.values.size(); ++i) {
        if (screen.values[i].key == key) return int(i);
    }
    return -1;
}

}  // namespace

AssignedValue namedValue(const std::string& key, const ScreenConfig& screen, const ValueCatalog& catalog) {
    AssignedValue out;
    const int listed = screenValueOf(screen, key);
    if (listed >= 0 && !screen.values[size_t(listed)].enabled) return out;
    out.slot = catalog.findKey(key);
    out.screenValue = listed;
    return out;
}

bool Layout::supports(const Viewport& vp) const {
    const LayoutMeta& m = meta();
    if (vp.round() ? !m.supportsRound : !m.supportsRect) return false;
    return vp.width() >= m.minWidth && vp.height() >= m.minHeight;
}

double Layout::setting(const LayoutSettings& settings, const char* key) const {
    for (const SettingSpec& s : meta().settings) {
        if (std::strcmp(s.key, key) != 0) continue;
        double v = settings.get(key, s.defaultValue);
        if (v < s.min) v = s.min;
        if (v > s.max) v = s.max;
        if (s.type != SettingType::Float) v = std::round(v);
        return v;
    }
    return settings.get(key, 0.0);
}

bool LayoutRegistry::add(const Layout* layout) {
    if (layout == nullptr || find(layout->meta().id) != nullptr) return false;
    registry().push_back(layout);
    return true;
}

const Layout* LayoutRegistry::find(const std::string& id) {
    for (const Layout* l : registry()) {
        if (id == l->meta().id) return l;
    }
    return nullptr;
}

std::vector<const Layout*> LayoutRegistry::all() {
    std::vector<const Layout*> out = registry();
    std::sort(out.begin(), out.end(), [](const Layout* a, const Layout* b) {
        if (a->meta().order != b->meta().order) return a->meta().order < b->meta().order;
        return std::strcmp(a->meta().id, b->meta().id) < 0;
    });
    return out;
}

std::vector<const Layout*> LayoutRegistry::compatible(const Viewport& vp) {
    std::vector<const Layout*> out;
    for (const Layout* l : all()) {
        if (l->supports(vp)) out.push_back(l);
    }
    return out;
}

const Layout* LayoutRegistry::forScreen(const std::string& id, const Viewport& vp, bool& fallback) {
    const Layout* l = find(id);
    fallback = l == nullptr || !l->supports(vp);
    if (!fallback) return l;
    const std::vector<const Layout*> ok = compatible(vp);
    return ok.empty() ? nullptr : ok.front();
}

PagePlan planPage(const Layout& layout, const PageConfig& page, const ScreenConfig& screen,
                  const ValueCatalog& catalog, const Viewport& vp) {
    PagePlan plan;
    plan.assigned = assignValues(layout.meta(), page, screen, catalog);
    std::vector<bool> used(plan.assigned.size());
    for (size_t i = 0; i < used.size(); ++i) used[i] = plan.assigned[i].slot >= 0;
    plan.placement = layout.arrange(vp, page.settings, used);
    return plan;
}

std::vector<AssignedValue> assignValues(const LayoutMeta& meta, const PageConfig& page,
                                        const ScreenConfig& screen, const ValueCatalog& catalog) {
    std::vector<AssignedValue> out(meta.slots.size());

    if (!page.autoAssign) {
        for (size_t i = 0; i < out.size() && i < page.assign.size(); ++i) {
            if (!page.assign[i].empty()) out[i] = namedValue(page.assign[i], screen, catalog);
        }
        return out;
    }

    // Candidates: enabled values the profile can decode, in list order.
    struct Candidate {
        int screenValue;
        int slot;
        bool taken;
    };
    std::vector<Candidate> candidates;
    for (size_t i = 0; i < screen.values.size(); ++i) {
        const ScreenValue& v = screen.values[i];
        if (!v.enabled || !v.autoPlace) continue;
        int slot = catalog.findKey(v.key);
        if (slot < 0 || !catalog[size_t(slot)].available) continue;
        bool dup = false;
        for (const Candidate& c : candidates) dup = dup || c.slot == slot;
        if (!dup) candidates.push_back({int(i), slot, false});
    }

    auto take = [&](size_t slotIndex, Candidate& c) {
        out[slotIndex].slot = c.slot;
        out[slotIndex].screenValue = c.screenValue;
        c.taken = true;
    };

    // Pass 1: preferred channels.
    for (size_t i = 0; i < meta.slots.size(); ++i) {
        for (Channel ch : meta.slots[i].preferred) {
            const int slot = catalog.findChannel(ch);
            bool placed = false;
            for (Candidate& c : candidates) {
                if (!c.taken && c.slot == slot) {
                    take(i, c);
                    placed = true;
                    break;
                }
            }
            if (placed) break;
        }
    }
    // Pass 2: everything else in list order.
    for (size_t i = 0; i < meta.slots.size(); ++i) {
        if (out[i].slot >= 0) continue;
        for (Candidate& c : candidates) {
            if (!c.taken) {
                take(i, c);
                break;
            }
        }
    }
    return out;
}

std::vector<AssignedValue> assignCustom(const CustomLayout& layout, const ScreenConfig& screen,
                                        const ValueCatalog& catalog) {
    std::vector<AssignedValue> out(layout.items.size());
    for (size_t i = 0; i < layout.items.size(); ++i) {
        const CustomItem& item = layout.items[i];
        if (hasValue(item.type)) out[i] = namedValue(item.key, screen, catalog);
    }
    return out;
}

namespace {

std::string makeSample(const CatalogEntry& e, uint8_t decimals, const Conversion& shown) {
    int digits = 4;
    bool negative = false;
    if (e.hasRange) {
        const double big = std::fmax(std::fabs(shown.apply(e.rangeMin)), std::fabs(shown.apply(e.rangeMax)));
        digits = 1;
        for (double limit = 10; big >= limit && digits < 4; limit *= 10) ++digits;
        negative = shown.apply(e.rangeMin) < 0;
    }
    std::string s = negative ? "-" : "";
    s.append(size_t(digits), '8');
    if (decimals > 0) {
        s.push_back('.');
        s.append(decimals, '8');
    }
    return s;
}

// The channel whose unit a value has: its own, or that of the A of a difference. False: none.
bool unitChannel(const CatalogEntry& e, const ValueCatalog& catalog, Channel& out) {
    const bool difference = e.source.kind == ValueSource::Kind::Difference;
    if (difference && e.partA < 0) return false;
    const ValueSource& source = difference ? catalog[size_t(e.partA)].source : e.source;
    if (source.kind != ValueSource::Kind::Channel) return false;
    out = source.channel;
    return true;
}

// The unit a person chose for a value. False: none, so it is not converted.
bool chosenUnit(const CatalogEntry& e, const ScreenConfig& screen, const ValueCatalog& catalog, const ScreenValue* v,
                ShownUnitInfo& out, uint8_t& decimals) {
    Channel ch;
    if ((v != nullptr && !v->unit.empty()) || !unitChannel(e, catalog, ch)) return false;
    const ShownUnit forAll = screen.units.of(channelInfo(ch).quantity);
    const ShownUnitInfo* info = shownUnitInfo(v != nullptr && v->showIn != ShownUnit::Own ? v->showIn : forAll);
    if (info == nullptr) return false;
    out = e.source.kind == ValueSource::Kind::Difference ? forDifference(*info) : *info;
    decimals = shownDecimals(ch, *info);
    return true;
}

}  // namespace

ValueDisplay displayFor(const AssignedValue& a, const ScreenConfig& screen,
                        const ValueCatalog& catalog, const GaugePart* part) {
    ValueDisplay d;
    if (a.slot < 0 || size_t(a.slot) >= catalog.size()) return d;
    const CatalogEntry& e = catalog[size_t(a.slot)];
    d.label = e.label;
    d.unit = e.unit;
    d.decimals = e.decimals;
    const bool listed = a.screenValue >= 0 && size_t(a.screenValue) < screen.values.size();
    const ScreenValue* v = listed ? &screen.values[size_t(a.screenValue)] : nullptr;
    ShownUnitInfo unit;
    const ShownUnitInfo* const chosen = chosenUnit(e, screen, catalog, v, unit, d.decimals) ? &unit : nullptr;
    if (chosen != nullptr) {
        d.unit = chosen->text;
        d.shown = chosen->shown;
    }
    if (v != nullptr) {
        if (!v->label.empty()) d.label = v->label;
        if (!v->unit.empty()) d.unit = v->unit;
        if (v->decimals >= 0) d.decimals = uint8_t(v->decimals);
    }
    d.sample = makeSample(e, d.decimals, d.shown);
    if (part == nullptr) {
        d.scale = gaugeScaleFor(e, v, chosen);
        return d;
    }
    if (!part->label.empty()) d.label = part->label;
    ScreenValue own;  // only its scale
    const auto end = [](float mine, bool listed, float theirs, bool& has, float& out) {
        has = !std::isnan(mine) || listed;
        out = std::isnan(mine) ? theirs : mine;
    };
    end(part->gaugeMin, v != nullptr && v->hasGaugeMin, v != nullptr ? v->gaugeMin : 0, own.hasGaugeMin, own.gaugeMin);
    end(part->gaugeMax, v != nullptr && v->hasGaugeMax, v != nullptr ? v->gaugeMax : 0, own.hasGaugeMax, own.gaugeMax);
    d.scale = gaugeScaleFor(e, &own, chosen);
    return d;
}

std::string valueText(const ValueReading& reading, uint8_t decimals) {
    if (reading.state != ValueState::Fresh) return "--";
    double v = double(reading.value);
    // Avoid "-0" / "-0.0" for values that round to zero.
    if (std::fabs(v) < 0.5 * std::pow(10.0, -int(decimals))) v = 0.0;
    char text[kMaxValueText + 1];
    if (snprintf(text, sizeof text, "%.*f", int(decimals), v) >= int(sizeof text)) {
        snprintf(text, sizeof text, "%.3g", v);  // half a number would read as another one
    }
    return text;
}

std::string alertName(const AlertRule& rule, const ValueDisplay& d) {
    if (!rule.text.empty()) return d.label + ": " + rule.text;
    if (rule.when == AlertWhen::Bit) return d.label + " bit " + std::to_string(rule.bit);
    ValueReading limit;
    limit.state = ValueState::Fresh;
    limit.value = d.number(rule.limit);
    return d.label + (rule.when == AlertWhen::Below ? " < " : " > ") + valueText(limit, d.decimals) + (d.unit.empty() ? "" : " " + d.unit);
}

Rect alertStripRect(const Viewport& vp) {
    const int16_t h = layout_util::even(std::max(24, int(vp.height() * 0.135f)));
    const int16_t bottom = int16_t(layout_util::statusRect(vp).y - 2);  // the pixel shift moves the line
    return alignEvenInward(Rect{0, int16_t(bottom - h), vp.width(), h});
}

Rect recordSignRect(const Viewport& vp) {
    const Rect status = layout_util::statusRect(vp);
    const int16_t size = layout_util::even(std::max(12, int(vp.height() * 0.043f)));
    // On a square screen there is no room below it: at its end then.
    const int16_t x = vp.round() ? int16_t((vp.width() - size) / 2) : int16_t(vp.width() - size - 4);
    const int16_t y = vp.round() ? int16_t(status.y + status.h + 2) : status.y;
    return alignEvenInward(Rect{x, y, int16_t(size + 1), int16_t(size + 1)});
}

}  // namespace dash
