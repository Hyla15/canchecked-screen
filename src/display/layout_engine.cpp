#include "layout_engine.h"

#include "app/app_state.h"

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

void LayoutEngine::rebuild() {
    DisplayDriver* gfx = display_;
    const Viewport& vp = display_->viewport();
    items_.clear();  // pushes are synchronous, so no sprite is still being sent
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

    const bool shift = screen.pixelShift;
    const int16_t dx = shift ? kShifts[shiftIndex_][0] : 0;
    const int16_t dy = shift ? kShifts[shiftIndex_][1] : 0;

    bool memoryOk = true;
    for (size_t i = 0; i < assigned.size() && i < placement.slots.size(); ++i) {
        if (!used[i] || placement.slots[i].empty()) continue;
        const dash::ValueDisplay d = dash::displayFor(assigned[i], screen, rt_->profile.catalog);
        auto item = std::make_unique<Item>();
        item->slot = size_t(assigned[i].slot);
        item->screenValue = assigned[i].screenValue;
        item->label = d.label;
        item->unit = d.unit;
        item->sample = d.sample;
        const Rect r = dash::offsetRect(placement.slots[i], dx, dy);
        const ValueWidget::Style style = styleFor(meta.slots[i].kind, r, screen.theme);
        item->baseValue = style.valueColor;
        item->widget.setup(gfx, r, item->label.c_str(), item->unit.c_str(), d.decimals,
                           item->sample.c_str(), style);
        const bool big = meta.slots[i].kind == dash::WidgetKind::BigValue;
        item->smoother.setInterval(big ? 0 : dash::refreshIntervalMs(screen.refresh));
        if (big) {
            item->widget.setBar(layout_->setting(page.settings, "bigBar") != 0,
                                float(layout_->setting(page.settings, "barMin")),
                                float(layout_->setting(page.settings, "barMax")));
        }
        memoryOk = item->widget.allocate() && memoryOk;
        items_.push_back(std::move(item));
    }
    status_.setup(gfx, dash::offsetRect(placement.status, dx, dy), &fonts::DejaVu24);
    status_.setBackground(background);
    statusText_ = dash::toRgb565(screen.theme.unit);
    memoryOk = status_.allocate() && memoryOk;
    if (!memoryOk) app::logf("[display] not enough memory for all widgets");

    app::logf("[display] page %u: layout '%s', %u values", unsigned(screen.activePage + 1),
              meta.id, unsigned(items_.size()));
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
    if (rt_->screen.pixelShift && nowMs - lastShiftMs_ >= kShiftIntervalMs) {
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
        const bool due = item->smoother.feed(app::values.read(item->slot, nowMs, app::kStaleAfterMs), nowMs);
        if (due || force || recolor) item->widget.update(item->smoother.shown(), force || recolor);
    }
    updateStatus(nowMs, force);
}

void LayoutEngine::updateStatus(uint32_t nowMs, bool force) {
    char text[32];
    uint16_t dot = kRed;
    const auto state = app::CanState(app::status.canState.load());
    const unsigned kbps = unsigned(app::status.bitrate.load() / 1000);
    const bool frames = app::status.anyFrame.load() &&
                        nowMs - app::status.lastFrameMs.load() <= app::kStaleAfterMs;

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
    status_.update(text, dot, statusText_, force);
}
