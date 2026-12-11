#include "layout_engine.h"

#include "app/app_state.h"
#include "clock/wallclock.h"
#include "dashcore/channels.h"
#include "dashcore/clock_util.h"
#include "dashcore/custom_layout.h"
#include "dashcore/ms_time.h"

namespace {

constexpr uint16_t kGreen = 0x07E0;
constexpr uint16_t kAmber = 0xFD20;
constexpr uint16_t kRed = 0xF800;
constexpr uint16_t kBlue = 0x3D9F;

// Burn-in protection: every few minutes the picture moves to the next offset (2 px steps,
// even for the AMOLED window alignment). Layouts leave room for this.
constexpr uint32_t kShiftIntervalMs = 3 * 60 * 1000;
constexpr int8_t kShifts[][2] = {{0, 0},  {2, 0},   {2, 2},   {0, 2}, {-2, 2},
                                 {-2, 0}, {-2, -2}, {0, -2}, {2, -2}};

ValueWidget::Style styleFor(dash::WidgetKind kind, const Rect& r, const dash::Theme& theme) {
    ValueWidget::Style s;
    s.valueColor = dash::toRgb565(theme.value);
    s.labelColor = dash::toRgb565(theme.label);
    s.unitColor = dash::toRgb565(theme.unit);
    s.background = dash::toRgb565(theme.background);
    s.barColor = dash::toRgb565(theme.bar);
    if (kind == dash::WidgetKind::BigValue) {
        s.valueFont = &fonts::DejaVu72;
        s.labelFont = &fonts::DejaVu24;
        s.labelHeightFrac = 0.14f;
    } else {
        // Pick the source font closest to the final size: less scaling, crisper digits.
        s.valueFont = r.h >= 110 ? &fonts::DejaVu72 : (r.h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
        s.labelFont = r.h >= 90 ? &fonts::DejaVu24 : &fonts::DejaVu18;
        s.labelHeightFrac = 0.26f;
    }
    return s;
}

}  // namespace

bool LayoutEngine::begin(DisplayDriver& display) {
    display_ = &display;
    update(millis());
    return built_;
}

LayoutEngine::Item* LayoutEngine::addItem(const dash::AssignedValue& a, const Rect& r,
                                          dash::WidgetKind kind, bool bar, float barMin, float barMax,
                                          dash::WidgetStyle drawAs) {
    const dash::ScreenConfig& screen = rt_->screen;
    const dash::ValueDisplay d = dash::displayFor(a, screen, rt_->profile.catalog);
    auto item = std::make_unique<Item>();
    item->slot = size_t(a.slot);
    item->screenValue = a.screenValue;
    item->label = d.label;
    item->unit = d.unit;
    item->sample = d.sample;
    const ValueWidget::Style style = styleFor(kind, r, screen.theme);
    item->baseValue = style.valueColor;
    item->widget.setup(display_, r, item->label.c_str(), item->unit.c_str(), d.decimals,
                       item->sample.c_str(), style);
    const bool big = kind == dash::WidgetKind::BigValue;
    item->smoother.setInterval(big ? 0 : dash::refreshIntervalMs(screen.refresh));
    item->widget.setBar(bar, barMin, barMax);
    if (dash::hasDial(drawAs)) {
        std::vector<ValueWidget::Zone> zones;
        if (a.screenValue >= 0 && size_t(a.screenValue) < screen.values.size()) {
            for (const dash::GaugeZone& z : dash::gaugeZones(screen.values[size_t(a.screenValue)].alerts, d.scale)) {
                zones.push_back({z.from, z.to, dash::toRgb565(z.color)});
            }
        }
        item->widget.setGauge(drawAs, d.scale, zones, dash::toRgb565(screen.theme.needle));
    }
    items_.push_back(std::move(item));
    return items_.back().get();
}

// The items of a custom page, at their places shifted by (dx, dy): sets the widgets up and
// adds what goes where to `rects` and `members` (see compose()).
void LayoutEngine::buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy, std::vector<Rect>& rects,
                               std::vector<int>& members) {
    const dash::CustomLayout& custom = page.custom;
    // Two pixels of room on each side for the pixel shift.
    const std::vector<Rect> placed = dash::arrangeCustom(custom, display_->viewport(), 2);
    const std::vector<dash::AssignedValue> assigned = dash::assignCustom(custom, rt_->screen, rt_->profile.catalog);

    // What is drawn where; a value the profile cannot decode is left out.
    bool status = false;
    for (size_t i = 0; i < placed.size(); ++i) {
        const dash::CustomItem& it = custom.items[i];
        if (placed[i].empty()) continue;
        const Rect r = dash::offsetRect(placed[i], dx, dy);
        if (it.type == dash::CustomItemType::Status) {
            status_.setup(display_, r, &fonts::DejaVu24);
            status = true;
            members.push_back(kStatusMember);
        } else if (it.type == dash::CustomItemType::Clock) {
            clockSeconds_ = it.seconds;
            clockHour12_ = it.hour12;
            clock_.setup(display_, r, dash::clockSample(it.seconds, it.hour12));
            members.push_back(kClockMember);
        } else {
            if (assigned[i].slot < 0) continue;
            addItem(assigned[i], r, it.big ? dash::WidgetKind::BigValue : dash::WidgetKind::Value, it.bar,
                    it.barMin, it.barMax, it.style);
            members.push_back(int(items_.size() - 1));
        }
        rects.push_back(r);
    }
    if (!status) status_.setup(display_, Rect{}, &fonts::DejaVu24);
}

// The shift-light dots, when they are on and the profile has an RPM, after the widgets (so
// they are drawn on top of them).
void LayoutEngine::addShiftLights(int16_t dx, int16_t dy, std::vector<Rect>& rects, std::vector<int>& members) {
    dots_.clear();
    const dash::ScreenConfig& screen = rt_->screen;
    shiftLight_.configure(screen.shiftLight);
    rpmSlot_ = screen.shiftLight.enabled ? rt_->profile.catalog.findChannel(dash::Channel::Rpm) : -1;
    if (!screen.shiftLight.enabled) return;
    if (rpmSlot_ < 0) {
        app::logf("[display] shift lights: the profile has no RPM");
        return;
    }
    const std::vector<dash::ShiftDot> placed = dash::shiftLightDots(display_->viewport());
    for (size_t i = 0; i < placed.size(); ++i) {
        const Rect base = dash::shiftDotRect(placed[i]);
        Dot d;
        d.area = dash::offsetRect(base, dx, dy);
        d.cx = int16_t(placed[i].x - base.x);
        d.cy = int16_t(placed[i].y - base.y);
        d.r = placed[i].r;
        d.color = dash::toRgb565(dash::shiftDotColor(int(i)));
        dots_.push_back(d);
        rects.push_back(d.area);
        members.push_back(kFirstDotMember - int(i));
    }
}

// Gives every widget its place to draw: what overlaps nothing draws on its own, what
// overlaps shares a canvas (see Group). rects[i] is where members[i] goes: an index in
// items_ or a member constant. Returns false when memory ran out for some of them.
bool LayoutEngine::compose(const std::vector<Rect>& rects, const std::vector<int>& members) {
    bool memoryOk = true;
    bool loneDots = false;
    for (const std::vector<size_t>& overlap : dash::overlapGroups(rects)) {
        std::unique_ptr<Group> g;
        if (overlap.size() > 1) {
            g = std::make_unique<Group>();
            for (size_t i : overlap) g->area = dash::unite(g->area, rects[i]);
            if (!display_->createSprite(g->canvas, g->area.w, g->area.h, true)) {
                app::logf("[display] no memory for overlapping items; drawing them one by one");
                g.reset();
            }
        }
        for (size_t i : overlap) {
            const int m = members[i];
            if (g) {
                const int16_t ox = int16_t(rects[i].x - g->area.x);
                const int16_t oy = int16_t(rects[i].y - g->area.y);
                if (m == kStatusMember) {
                    status_.attach(&g->canvas, ox, oy);
                    statusGroup_ = g.get();
                } else if (m == kClockMember) {
                    clock_.attach(&g->canvas, ox, oy);
                    clockGroup_ = g.get();
                } else if (isDot(m)) {
                    dots_[dotIndex(m)].group = g.get();
                } else {
                    items_[size_t(m)]->widget.attach(&g->canvas, ox, oy);
                    items_[size_t(m)]->group = g.get();
                }
                g->members.push_back(m);
            } else if (m == kStatusMember) {
                memoryOk = status_.allocate() && memoryOk;
            } else if (m == kClockMember) {
                memoryOk = clock_.allocate() && memoryOk;
            } else if (isDot(m)) {
                loneDots = true;
            } else {
                memoryOk = items_[size_t(m)]->widget.allocate() && memoryOk;
            }
        }
        if (g) groups_.push_back(std::move(g));
    }
    dotSpriteOk_ = false;
    if (loneDots) {
        dotSpriteOk_ = display_->createSprite(dotSprite_, dots_[0].area.w, dots_[0].area.h, false);
        memoryOk = dotSpriteOk_ && memoryOk;
    } else {
        dotSprite_.deleteSprite();
    }
    return memoryOk;
}

void LayoutEngine::drawGroups() {
    for (auto& g : groups_) {
        if (!g->dirty) continue;
        g->canvas.fillSprite(shownBg_);
        for (int m : g->members) {
            if (m == kStatusMember) {
                status_.draw(shownBg_);
            } else if (m == kClockMember) {
                clock_.draw(shownBg_);
            } else if (isDot(m)) {
                const Dot& d = dots_[dotIndex(m)];
                if (d.lit) {
                    g->canvas.fillCircle(d.area.x - g->area.x + d.cx, d.area.y - g->area.y + d.cy, d.r, d.color);
                }
            } else {
                items_[size_t(m)]->widget.draw(shownBg_);
            }
        }
        display_->push(g->canvas, g->area);
        g->dirty = false;
    }
}

void LayoutEngine::rebuild() {
    DisplayDriver* gfx = display_;
    const Viewport& vp = display_->viewport();
    items_.clear();  // pushes are synchronous, so no sprite is still being sent
    groups_.clear();
    dots_.clear();
    statusGroup_ = nullptr;
    clockGroup_ = nullptr;
    clock_.setup(display_, Rect{}, "00:00");  // a custom page with a clock sets it up
    const dash::ScreenConfig& screen = rt_->screen;
    const uint16_t background = dash::toRgb565(screen.theme.background);
    display_->fill(background);
    themeBg_ = background;
    shownBg_ = background;

    // Alerts cover every value with rules, also those on other pages: a flash shows on
    // whatever page is up.
    alerts_.configure(screen.values);
    alertSlots_.assign(screen.values.size(), -1);
    for (size_t i = 0; i < screen.values.size(); ++i) {
        if (alerts_.hasRules(i)) alertSlots_[i] = rt_->profile.catalog.findKey(screen.values[i].key);
    }

    const dash::PageConfig& page = screen.page();
    const bool shift = screen.pixelShift;
    const int16_t dx = shift ? kShifts[shiftIndex_][0] : 0;
    const int16_t dy = shift ? kShifts[shiftIndex_][1] : 0;
    status_.setBackground(background);
    statusText_ = dash::toRgb565(screen.theme.unit);
    clock_.setBackground(background);
    clockColor_ = dash::toRgb565(screen.theme.value);

    std::vector<Rect> rects;   // what goes where, for compose()
    std::vector<int> members;
    if (page.isCustom()) {
        layout_ = nullptr;
        buildCustom(page, dx, dy, rects, members);
        addShiftLights(dx, dy, rects, members);
        if (!compose(rects, members)) app::logf("[display] not enough memory for all widgets");
        app::logf("[display] page %u: custom layout, %u values%s%s", unsigned(screen.activePage + 1),
                  unsigned(items_.size()), groups_.empty() ? "" : " (some overlap)",
                  dots_.empty() ? "" : ", shift lights");
        built_ = true;
        return;
    }

    layout_ = dash::LayoutRegistry::find(page.layout);
    if (layout_ == nullptr || !layout_->supports(vp)) {
        const auto ok = dash::LayoutRegistry::compatible(vp);
        app::logf("[display] layout '%s' %s; using '%s'", page.layout.c_str(),
                  layout_ ? "does not fit this screen" : "unknown",
                  ok.empty() ? "none" : ok.front()->meta().id);
        layout_ = ok.empty() ? nullptr : ok.front();
    }
    if (layout_ == nullptr) {
        built_ = true;
        return;
    }

    const dash::LayoutMeta& meta = layout_->meta();
    const std::vector<dash::AssignedValue> assigned =
        dash::assignValues(meta, page, screen, rt_->profile.catalog);
    std::vector<bool> used(assigned.size());
    for (size_t i = 0; i < assigned.size(); ++i) used[i] = assigned[i].slot >= 0;
    const dash::LayoutPlacement placement = layout_->arrange(vp, page.settings, used);

    for (size_t i = 0; i < assigned.size() && i < placement.slots.size(); ++i) {
        if (!used[i] || placement.slots[i].empty()) continue;
        const Rect r = dash::offsetRect(placement.slots[i], dx, dy);
        const bool big = meta.slots[i].kind == dash::WidgetKind::BigValue;
        addItem(assigned[i], r, meta.slots[i].kind, big && layout_->setting(page.settings, "bigBar") != 0,
                float(layout_->setting(page.settings, "barMin")), float(layout_->setting(page.settings, "barMax")),
                page.styleOf(i));
        rects.push_back(r);
        members.push_back(int(items_.size() - 1));
    }
    const Rect status = dash::offsetRect(placement.status, dx, dy);
    status_.setup(gfx, status, &fonts::DejaVu24);
    if (!placement.status.empty()) {
        rects.push_back(status);
        members.push_back(kStatusMember);
    }
    addShiftLights(dx, dy, rects, members);
    if (!compose(rects, members)) app::logf("[display] not enough memory for all widgets");

    app::logf("[display] page %u: layout '%s', %u values%s", unsigned(screen.activePage + 1), meta.id,
              unsigned(items_.size()), dots_.empty() ? "" : ", shift lights");
    built_ = true;
}

void LayoutEngine::update(uint32_t nowMs) {
    bool force = false;
    const uint32_t gen = app::runtimeGeneration();
    if (!built_ || gen != generation_) {
        generation_ = gen;
        rt_ = app::runtime();
        if (!rt_) return;  // nothing loaded yet
        rebuild();
        force = true;
    }
    if (rt_->screen.pixelShift && dash::msElapsed(nowMs, lastShiftMs_, kShiftIntervalMs)) {
        lastShiftMs_ = nowMs;
        shiftIndex_ = (shiftIndex_ + 1) % (sizeof kShifts / sizeof kShifts[0]);
        rebuild();
        force = true;
    }

    // Alerts react to the raw readings, not to the averaged ones.
    for (size_t i = 0; i < alertSlots_.size(); ++i) {
        if (alertSlots_[i] < 0) continue;
        alerts_.update(i, app::values.read(size_t(alertSlots_[i]), nowMs, app::kStaleAfterMs), nowMs);
    }
    uint32_t flashRgb = 0;
    const bool flashing = alerts_.flash(flashRgb) && dash::flashOn(nowMs);
    const uint16_t pageBg = flashing ? dash::toRgb565(flashRgb) : themeBg_;
    if (pageBg != shownBg_) {
        shownBg_ = pageBg;
        display_->fill(pageBg);
        status_.setBackground(pageBg);
        clock_.setBackground(pageBg);
        force = true;
    }

    for (auto& item : items_) {
        const dash::AlertState a =
            item->screenValue >= 0 ? alerts_.state(size_t(item->screenValue)) : dash::AlertState{};
        uint16_t value = item->baseValue;
        uint16_t bg = pageBg;
        if (a.active) {
            const uint16_t c = dash::toRgb565(a.color);
            if (a.style == dash::AlertStyle::Background) {
                bg = c;
            } else if (a.style == dash::AlertStyle::Number || !flashing) {
                value = c;  // a flashing value also shows its number in colour between flashes
            }
        }
        if (value == bg) value = bg == item->baseValue ? uint16_t(~bg) : item->baseValue;  // stay readable
        const bool recolor = item->widget.setColors(value, bg) | item->widget.setAlertText(a.active ? a.text : nullptr);
        const dash::ValueReading raw = app::values.read(item->slot, nowMs, app::kStaleAfterMs);
        const bool due = item->smoother.feed(raw, nowMs);
        // A gauge's needle follows the raw reading every frame; it redraws when it moves.
        const bool gauge = item->widget.gauge();
        if (!(due || force || recolor || gauge)) continue;
        const dash::ValueReading* needle = gauge ? &raw : nullptr;
        if (item->group == nullptr) {
            item->widget.update(item->smoother.shown(), force || recolor, needle);
        } else if (item->widget.refresh(item->smoother.shown(), force || recolor, needle)) {
            item->group->dirty = true;
        }
    }
    updateStatus(nowMs, force);
    updateClock(force);
    updateShiftLights(nowMs, force);
    drawGroups();
}

void LayoutEngine::updateShiftLights(uint32_t nowMs, bool force) {
    if (dots_.empty()) return;
    shiftLight_.update(app::values.read(size_t(rpmSlot_), nowMs, app::kStaleAfterMs));
    const int level = shiftLight_.level();
    const bool flashOn = dash::shiftFlashOn(nowMs);
    for (size_t i = 0; i < dots_.size(); ++i) {
        Dot& d = dots_[i];
        const bool lit = dash::shiftDotLit(int(i), level, flashOn);
        if (lit == d.lit && !force) continue;
        d.lit = lit;
        if (d.group != nullptr) {
            d.group->dirty = true;
        } else if (dotSpriteOk_) {
            dotSprite_.fillSprite(shownBg_);
            if (lit) dotSprite_.fillCircle(d.cx, d.cy, d.r, d.color);
            display_->push(dotSprite_, d.area);
        }
    }
}

void LayoutEngine::updateClock(bool force) {
    if (!clock_.active()) return;
    char text[16];
    struct tm t;
    if (wallclock::localNow(t)) {
        dash::formatClock(t.tm_hour, t.tm_min, t.tm_sec, clockSeconds_, clockHour12_, text, sizeof text);
    } else {
        dash::clockUnknown(clockSeconds_, text, sizeof text);
    }
    const uint16_t color = clockColor_ == shownBg_ ? uint16_t(~shownBg_) : clockColor_;  // stay readable
    if (clockGroup_ == nullptr) {
        clock_.update(text, color, force);
    } else if (clock_.refresh(text, color, force)) {
        clockGroup_->dirty = true;
    }
}

void LayoutEngine::updateStatus(uint32_t nowMs, bool force) {
    char text[32];
    uint16_t dot = kRed;
    const auto state = app::CanState(app::status.canState.load());
    const unsigned kbps = unsigned(app::status.bitrate.load() / 1000);
    const bool frames = app::status.anyFrame.load() &&
                        dash::msSince(nowMs, app::status.lastFrameMs.load()) <= int32_t(app::kStaleAfterMs);

    if (app::requests.demo.load()) {
        strlcpy(text, "DEMO", sizeof text);
        dot = kBlue;
    } else {
        switch (state) {
            case app::CanState::Detecting:
                strlcpy(text, "CAN detecting", sizeof text);
                dot = kAmber;
                break;
            case app::CanState::Running:
            case app::CanState::ListenOnly:
                snprintf(text, sizeof text, "CAN %uk%s%s", kbps,
                         state == app::CanState::ListenOnly ? " LO" : "", frames ? "" : " no data");
                dot = frames ? kGreen : kAmber;
                break;
            case app::CanState::Errors:
                snprintf(text, sizeof text, "CAN %uk errors", kbps);
                dot = kRed;
                break;
            case app::CanState::BusOff:
                strlcpy(text, "CAN bus-off", sizeof text);
                dot = kRed;
                break;
            case app::CanState::Stopped:
            default:
                strlcpy(text, "CAN off", sizeof text);
                dot = kRed;
                break;
        }
    }
    if (statusGroup_ == nullptr) {
        status_.update(text, dot, statusText_, force);
    } else if (status_.refresh(text, dot, statusText_, force)) {
        statusGroup_->dirty = true;
    }
}
