#include "layout_engine.h"

#include <algorithm>

#include "app/app_state.h"
#include "clock/wallclock.h"
#include "dashcore/channels.h"
#include "dashcore/clock_util.h"
#include "dashcore/custom_layout.h"
#include "dashcore/gauge_design.h"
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

// The backdrop's changes go out in bands of this many rows, for at most this long per frame
// (the values have been drawn by then; what is left waits for the next frame).
constexpr int16_t kTileRows = 48;
constexpr int16_t kLayerRows = 16;  // a band with values over it: they are drawn again there too
constexpr int32_t kAnimBudgetUs = 8000;
// A band is begun only if it should end within this much of the update (a frame is 33 ms),
// unless the background has waited this many updates.
constexpr int32_t kFrameBudgetUs = 30000;
constexpr uint8_t kMaxBandless = 2;

Rect overlap(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.right(), b.right()), y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return Rect{};
    return Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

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
                                          dash::WidgetStyle drawAs, const dash::GaugeLook* look) {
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
        std::vector<dash::GaugeZone> zones;
        if (a.screenValue >= 0 && size_t(a.screenValue) < screen.values.size()) {
            zones = dash::gaugeZones(screen.values[size_t(a.screenValue)].alerts, d.scale);
        }
        // Its own look, or the default look of display.json.
        const dash::GaugeLook& l = look != nullptr ? *look : screen.gaugeLook;
        item->widget.setGauge(drawAs, d.scale, zones, l, dash::lookColors(l, screen.theme));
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
        occupied_.push_back(placed[i]);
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
                    it.barMin, it.barMax, it.style, it.hasLook ? &it.look : nullptr);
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
                    status_.attach(&g->canvas, ox, oy, g->area);
                    statusGroup_ = g.get();
                } else if (m == kClockMember) {
                    clock_.attach(&g->canvas, ox, oy, g->area);
                    clockGroup_ = g.get();
                } else if (isDot(m)) {
                    dots_[dotIndex(m)].group = g.get();
                } else {
                    items_[size_t(m)]->widget.attach(&g->canvas, ox, oy, g->area);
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
        if (g) {
            keepDials(*g);
            groups_.push_back(std::move(g));
        }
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

// A member of `g` changed in `changed` (screen coordinates; empty: everywhere).
void LayoutEngine::markDirty(Group& g, const Rect& changed) {
    const bool all = (g.dirty && g.dirtyArea.empty()) || changed.empty();
    g.dirtyArea = all ? Rect{} : dash::unite(g.dirtyArea, changed);
    g.dirty = true;
}

// Overlapping items are drawn together, in their order, but only where something changed: a
// needle that moved, new digits, a piece of the background. Everything there is drawn again
// (clipped), so what lies on top stays on top.
void LayoutEngine::drawGroup(Group& g, bool push, const Rect& part, const Rect& newBackground) {
    if (g.base.getBuffer() != nullptr) {
        bool stale = !g.baseOk;
        for (int m : g.members) {
            if (m >= 0 && items_[size_t(m)]->widget.dialStale()) stale = true;
        }
        if (stale) {
            // The background with every dial, in the members' order.
            shownFill_.paint(g.base, g.area, g.area);
            for (int m : g.members) {
                if (m >= 0) items_[size_t(m)]->widget.drawDialInto(g.base, shownFill_);
            }
            g.baseOk = true;
            drawGroup(g, push);  // all of it
            return;
        }
        const Rect nb = overlap(newBackground, g.area);
        if (!nb.empty()) {
            // The new background there, and the dials over it again.
            g.base.setClipRect(nb.x - g.area.x, nb.y - g.area.y, nb.w, nb.h);
            shownFill_.paint(g.base, g.area, nb);
            for (int m : g.members) {
                if (m >= 0) items_[size_t(m)]->widget.drawDialInto(g.base, shownFill_);
            }
            g.base.clearClipRect();
        }
    }
    Rect p = part.empty() ? g.area : overlap(part, g.area);
    if (p.empty()) {
        g.dirty = false;
        g.dirtyArea = Rect{};
        return;
    }
    // Even-aligned outwards (AMOLED windows), inside the group.
    const int16_t x0 = int16_t(g.area.x + ((p.x - g.area.x) & ~1));
    const int16_t y0 = int16_t(g.area.y + ((p.y - g.area.y) & ~1));
    const int16_t x1 = int16_t(std::min<int>(g.area.right(), g.area.x + ((p.right() - g.area.x + 1) & ~1)));
    const int16_t y1 = int16_t(std::min<int>(g.area.bottom(), g.area.y + ((p.bottom() - g.area.y + 1) & ~1)));
    p = Rect{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)};
    const bool whole = p.x == g.area.x && p.y == g.area.y && p.w == g.area.w && p.h == g.area.h;
    const Rect rel{int16_t(p.x - g.area.x), int16_t(p.y - g.area.y), p.w, p.h};
    if (!whole) g.canvas.setClipRect(rel.x, rel.y, rel.w, rel.h);
    if (g.base.getBuffer() != nullptr) {
        backdrop::copy(g.canvas, g.area, g.base, g.area, p, display_->rotation());  // with the dials
    } else {
        shownFill_.paint(g.canvas, g.area, p);
    }
    for (int m : g.members) {
        if (m == kStatusMember) {
            status_.draw(shownFill_);
        } else if (m == kClockMember) {
            clock_.draw(shownFill_);
        } else if (isDot(m)) {
            const Dot& d = dots_[dotIndex(m)];
            if (d.lit) g.canvas.fillCircle(d.area.x - g.area.x + d.cx, d.area.y - g.area.y + d.cy, d.r, d.color);
        } else {
            items_[size_t(m)]->widget.draw(shownFill_);
        }
    }
    if (!whole) g.canvas.clearClipRect();
    if (push) {
        if (whole) display_->push(g.canvas, g.area);
        else display_->push(g.canvas, g.area, rel);
    }
    g.dirty = false;
    g.dirtyArea = Rect{};
}

// A group whose gauges have nothing under them (no earlier member overlaps one) keeps their
// dials in `base`: what moves is then all that is drawn again. Otherwise (overlapping gauges)
// everything is drawn again where something changed.
void LayoutEngine::keepDials(Group& g) {
    bool gauges = false;
    bool clear = true;
    std::vector<Rect> earlier;
    for (int m : g.members) {
        Rect r;
        if (m == kStatusMember) {
            r = status_.area();
        } else if (m == kClockMember) {
            r = clock_.area();
        } else if (isDot(m)) {
            r = dots_[dotIndex(m)].area;
        } else {
            const ValueWidget& w = items_[size_t(m)]->widget;
            r = w.area();
            if (w.gauge()) {
                gauges = true;
                for (const Rect& e : earlier) {
                    if (!overlap(e, r).empty()) clear = false;
                }
            }
        }
        earlier.push_back(r);
    }
    if (!gauges || !clear || !display_->createSprite(g.base, g.area.w, g.area.h, true)) {
        g.base.deleteSprite();
        return;
    }
    g.baseOk = false;
    for (int m : g.members) {
        if (m >= 0) items_[size_t(m)]->widget.keepDial(true);
    }
}

void LayoutEngine::drawGroups() {
    for (auto& g : groups_) {
        if (g->dirty) drawGroup(*g, true, g->dirtyArea);
    }
}

// What draws into a sprite of its own (or a group's canvas): the backdrop's changes are
// sent with these on top.
void LayoutEngine::buildLayers() {
    layers_.clear();
    for (auto& g : groups_) layers_.push_back(Layer{g->area, 0, g.get()});
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i]->group == nullptr && items_[i]->widget.ownSprite() != nullptr) {
            layers_.push_back(Layer{items_[i]->widget.area(), int(i), nullptr});
        }
    }
    if (statusGroup_ == nullptr && status_.ownSprite() != nullptr) layers_.push_back(Layer{status_.area(), kStatusMember, nullptr});
    if (clockGroup_ == nullptr && clock_.ownSprite() != nullptr) layers_.push_back(Layer{clock_.area(), kClockMember, nullptr});
    for (size_t i = 0; i < dots_.size(); ++i) {
        if (dots_[i].group == nullptr && dotSpriteOk_) layers_.push_back(Layer{dots_[i].area, kFirstDotMember - int(i), nullptr});
    }
}

lgfx::LGFX_Sprite* LayoutEngine::layerSprite(const Layer& l) {
    if (l.group != nullptr) return &l.group->canvas;
    if (l.member >= 0) return items_[size_t(l.member)]->widget.ownSprite();
    if (l.member == kStatusMember) return status_.ownSprite();
    if (l.member == kClockMember) return clock_.ownSprite();
    if (isDot(l.member) && dotSpriteOk_) {
        // The dots share one sprite: this one drawn into it now.
        const Dot& d = dots_[dotIndex(l.member)];
        shownFill_.paint(dotSprite_, d.area, d.area);
        if (d.lit) dotSprite_.fillCircle(d.cx, d.cy, d.r, d.color);
        return &dotSprite_;
    }
    return nullptr;
}

// Sends `band` (at most kTileRows rows) of the backdrop with whatever lies on top of it
// (`layers`: false: the backdrop alone, before the widgets are drawn).
void LayoutEngine::sendBand(const Rect& band, bool layers) {
    const Viewport& vp = display_->viewport();
    const int16_t y0 = int16_t(std::max(0, std::min<int>(band.y, vp.height() - tileRows_)) & ~1);
    const Rect tileArea{0, y0, vp.width(), tileRows_};
    shownFill_.paint(tile_, tileArea, band);
    if (layers) {
        for (const Layer& l : layers_) {
            if (overlap(l.area, band).empty()) continue;
            lgfx::LGFX_Sprite* src = layerSprite(l);
            if (src != nullptr) backdrop::copy(tile_, tileArea, *src, l.area, band, display_->rotation());
        }
    }
    display_->push(tile_, tileArea, Rect{band.x, int16_t(band.y - y0), band.w, band.h});
}

void LayoutEngine::paintWholeBackdrop() {
    const Viewport& vp = display_->viewport();
    if (tile_.getBuffer() == nullptr) {
        display_->fill(backdrop_.color());
        return;
    }
    for (int16_t y = 0; y < vp.height(); y = int16_t(y + tileRows_)) {
        sendBand(Rect{0, y, vp.width(), int16_t(std::min<int>(tileRows_, vp.height() - y))}, false);
    }
}

// The backdrop's animation, after the values: a step when the last one has been sent, then
// its changed areas band by band, as long as this frame's time allows.
void LayoutEngine::animate(uint32_t nowMs, bool flash) {
    if (shownFill_.backdrop == nullptr || !backdrop_.animated() || tile_.getBuffer() == nullptr) {
        pending_.clear();
        return;
    }
    const uint32_t start = micros();
    if (pending_.empty()) {
        bool haveRpm = false, haveSpeed = false;
        float rpm = 0, speed = 0;
        if (moodRpmSlot_ >= 0) {
            const dash::ValueReading r = app::values.read(size_t(moodRpmSlot_), nowMs, app::kStaleAfterMs);
            haveRpm = r.state == dash::ValueState::Fresh;
            rpm = r.value;
        }
        if (speedSlot_ >= 0) {
            const dash::ValueReading r = app::values.read(size_t(speedSlot_), nowMs, app::kStaleAfterMs);
            haveSpeed = r.state == dash::ValueState::Fresh;
            speed = r.value;
        }
        const bool still = flash || dash::backgroundStill(rt_->screen.stillWhileDriving, haveSpeed, speed, haveRpm, rpm);
        const bool shifting = !dots_.empty() && shiftLight_.level() > dash::kShiftSteps;
        const dash::CarMood mood = dash::carMood(haveRpm, rpm, haveSpeed, speed, shifting);
        const bool car = moodRpmSlot_ >= 0 || speedSlot_ >= 0;
        backdrop_.step(nowMs, car ? &mood : nullptr, still, pending_);
        if (!pending_.empty()) app::status.bgSteps.fetch_add(1, std::memory_order_relaxed);
    }
    bool sent = false;
    while (!pending_.empty()) {
        Rect& r = pending_.front();
        int16_t rows = int16_t(std::min<int>(r.h, tileRows_));
        bool under = false;  // values over the band: drawn again there too
        for (const Layer& l : layers_) {
            if (!overlap(l.area, Rect{r.x, r.y, r.w, rows}).empty()) under = true;
        }
        if (under) rows = std::min(rows, kLayerRows);
        // The values first: a band only if it fits in what is left of this frame (by what a
        // band has taken lately), but at least one every few updates.
        if (int32_t(micros() - frameStartUs_) + int32_t(bandUs_[under]) > kFrameBudgetUs &&
            (sent || bandless_ < kMaxBandless)) {
            app::status.bgBehind.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        const uint32_t bandStart = micros();
        const Rect band{r.x, r.y, r.w, rows};
        // What lies over this band, drawn again there over the new background (not sent: it
        // goes out with the band). Band by band, so a large change (a GIF's frame) is spread
        // over the updates like the band's pixels.
        for (const Layer& l : layers_) {
            if (overlap(l.area, band).empty()) continue;
            if (l.group != nullptr) {
                // Only the band (all of it if a value is still waiting to be drawn).
                drawGroup(*l.group, false, l.group->dirty ? Rect{} : band, band);
            } else if (l.member >= 0) {
                items_[size_t(l.member)]->widget.redrawBackground(band);
            } else if (l.member == kStatusMember) {
                status_.draw(shownFill_, false);
            } else if (l.member == kClockMember) {
                clock_.draw(shownFill_, false);
            }
        }
        sendBand(band, true);
        const uint32_t took = micros() - bandStart;
        bandUs_[under] = bandUs_[under] == 0 ? took : (bandUs_[under] * 3 + took) / 4;
        sent = true;
        r.y = int16_t(r.y + rows);
        r.h = int16_t(r.h - rows);
        if (r.h <= 0) pending_.erase(pending_.begin());
        if (!pending_.empty() && int32_t(micros() - start) > kAnimBudgetUs) {
            app::status.bgBehind.fetch_add(1, std::memory_order_relaxed);
            break;
        }
    }
    if (sent) {
        bandless_ = 0;
    } else if (!pending_.empty() && bandless_ < 255) {
        ++bandless_;
    }
}

// The page's background (after the widgets have their places): the backdrop when it has a
// picture or an animal, otherwise its colour; then the whole screen in it.
void LayoutEngine::setupBackground(const dash::PageBackground& b, int16_t dx, int16_t dy) {
    const dash::ScreenConfig& screen = rt_->screen;
    backdrop_.build(*display_, b, dash::toRgb565(screen.theme.background), dx, dy, occupied_, backgrounds_);
    tileRows_ = kTileRows;
    tile_.deleteSprite();  // made again: the rotation may have changed
    if (backdrop_.active()) {
        if (!display_->createSprite(tile_, display_->viewport().width(), tileRows_, true)) {
            app::logf("[display] no memory to send the background; showing its colour");
            backdrop_.clear();
        }
    }
    shownFill_ = backdrop_.active() ? Fill{&backdrop_, backdrop_.color()} : Fill{nullptr, themeBg_};
    app::status.bgBytes.store(backdrop_.active()
                                  ? uint32_t(backdrop_.memoryBytes() + size_t(display_->viewport().width()) * tileRows_ * 2)
                                  : 0);
    status_.setBackground(shownFill_);
    clock_.setBackground(shownFill_);
    if (shownFill_.backdrop != nullptr) {
        paintWholeBackdrop();
    } else {
        display_->fill(themeBg_);
    }
    buildLayers();
}

void LayoutEngine::rebuild() {
    DisplayDriver* gfx = display_;
    const Viewport& vp = display_->viewport();
    items_.clear();  // pushes are synchronous, so no sprite is still being sent
    groups_.clear();
    dots_.clear();
    statusGroup_ = nullptr;
    clockGroup_ = nullptr;
    layers_.clear();
    pending_.clear();
    occupied_.clear();
    clock_.setup(display_, Rect{}, "00:00");  // a custom page with a clock sets it up
    const dash::ScreenConfig& screen = rt_->screen;
    const uint16_t background = dash::toRgb565(screen.theme.background);
    themeBg_ = background;
    shownFill_ = Fill{nullptr, background};
    moodRpmSlot_ = rt_->profile.catalog.findChannel(dash::Channel::Rpm);
    speedSlot_ = rt_->profile.catalog.findChannel(dash::Channel::Speed);
    backgrounds_ = app::requests.backgrounds.load();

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
    statusText_ = dash::toRgb565(screen.theme.unit);
    clockColor_ = dash::toRgb565(screen.theme.value);

    std::vector<Rect> rects;   // what goes where, for compose()
    std::vector<int> members;
    if (page.isCustom()) {
        layout_ = nullptr;
        buildCustom(page, dx, dy, rects, members);
        addShiftLights(dx, dy, rects, members);
        if (!compose(rects, members)) app::logf("[display] not enough memory for all widgets");
        setupBackground(page.background, dx, dy);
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
        setupBackground(page.background, dx, dy);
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
        occupied_.push_back(placement.slots[i]);
    }
    const Rect status = dash::offsetRect(placement.status, dx, dy);
    status_.setup(gfx, status, &fonts::DejaVu24);
    if (!placement.status.empty()) {
        rects.push_back(status);
        members.push_back(kStatusMember);
        occupied_.push_back(placement.status);
    }
    addShiftLights(dx, dy, rects, members);
    if (!compose(rects, members)) app::logf("[display] not enough memory for all widgets");
    setupBackground(page.background, dx, dy);

    app::logf("[display] page %u: layout '%s', %u values%s", unsigned(screen.activePage + 1), meta.id,
              unsigned(items_.size()), dots_.empty() ? "" : ", shift lights");
    built_ = true;
}

void LayoutEngine::update(uint32_t nowMs) {
    frameStartUs_ = micros();
    bool force = false;
    const uint32_t gen = app::runtimeGeneration();
    if (!built_ || gen != generation_) {
        generation_ = gen;
        rt_ = app::runtime();
        if (!rt_) return;  // nothing loaded yet
        rebuild();
        force = true;
    }
    // A background file was uploaded or removed: the page loads it again if it shows one.
    const uint32_t files = app::requests.backgrounds.load();
    if (files != backgrounds_) {
        backgrounds_ = files;
        if (rt_->screen.page().background.usesFile()) {
            rebuild();
            force = true;
        }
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
    // A flash fills the whole screen with its colour; between flashes (and after) the page's
    // background comes back.
    uint32_t flashRgb = 0;
    const bool flashAlert = alerts_.flash(flashRgb);
    const bool flashing = flashAlert && dash::flashOn(nowMs);
    const Fill pageFill = flashing ? Fill{nullptr, dash::toRgb565(flashRgb)}
                                   : (backdrop_.active() ? Fill{&backdrop_, backdrop_.color()} : Fill{nullptr, themeBg_});
    if (pageFill != shownFill_) {
        shownFill_ = pageFill;
        pending_.clear();
        if (pageFill.backdrop != nullptr) {
            paintWholeBackdrop();
        } else {
            display_->fill(pageFill.color);
        }
        status_.setBackground(pageFill);
        clock_.setBackground(pageFill);
        force = true;
    }
    const uint16_t pageBg = pageFill.backdrop != nullptr ? backdrop_.color() : pageFill.color;

    for (auto& item : items_) {
        const dash::AlertState a =
            item->screenValue >= 0 ? alerts_.state(size_t(item->screenValue)) : dash::AlertState{};
        uint16_t value = item->baseValue;
        uint16_t bg = pageBg;
        Fill fill = pageFill;
        if (a.active) {
            const uint16_t c = dash::toRgb565(a.color);
            if (a.style == dash::AlertStyle::Background) {
                bg = c;
                fill = Fill{nullptr, c};  // over the picture too
            } else if (a.style == dash::AlertStyle::Number || !flashing) {
                value = c;  // a flashing value also shows its number in colour between flashes
            }
        }
        if (value == bg) value = bg == item->baseValue ? uint16_t(~bg) : item->baseValue;  // stay readable
        const bool recolor = item->widget.setColors(value, fill) | item->widget.setAlertText(a.active ? a.text : nullptr);
        const dash::ValueReading raw = app::values.read(item->slot, nowMs, app::kStaleAfterMs);
        const bool due = item->smoother.feed(raw, nowMs);
        // A gauge's needle follows the raw reading every frame; it redraws when it moves.
        const bool gauge = item->widget.gauge();
        if (!(due || force || recolor || gauge)) continue;
        const dash::ValueReading* needle = gauge ? &raw : nullptr;
        if (item->group == nullptr) {
            item->widget.update(item->smoother.shown(), force || recolor, needle);
        } else if (item->widget.refresh(item->smoother.shown(), force || recolor, needle)) {
            markDirty(*item->group, item->widget.changedArea());
        }
    }
    updateStatus(nowMs, force);
    updateClock(force);
    updateShiftLights(nowMs, force);
    drawGroups();
    animate(nowMs, flashAlert);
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
            markDirty(*d.group, d.area);
        } else if (dotSpriteOk_) {
            shownFill_.paint(dotSprite_, d.area, d.area);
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
    const uint16_t bg = shownFill_.backdrop != nullptr ? backdrop_.color() : shownFill_.color;
    const uint16_t color = clockColor_ == bg ? uint16_t(~bg) : clockColor_;  // stay readable
    if (clockGroup_ == nullptr) {
        clock_.update(text, color, force);
    } else if (clock_.refresh(text, color, force)) {
        markDirty(*clockGroup_, clock_.area());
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
        markDirty(*statusGroup_, status_.area());
    }
}
