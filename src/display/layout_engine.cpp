#include "layout_engine.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/maps.h"
#include "app/safe_mode.h"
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
constexpr int16_t kShiftRoom = 2;  // on each side of a custom page

// A large background is read on after an update until so long after its start: what is left of
// the period, but for the rest of the display task's loop and the CAN task, which can come first.
constexpr uint32_t readUntilUs(uint32_t periodMs) { return (periodMs - 4) * 1000; }

ValueWidget::Style styleFor(const dash::CustomItem& how, const Rect& r, const dash::Theme& theme) {
    ValueWidget::Style s;
    s.valueColor = dash::toRgb565(theme.value);
    s.labelColor = dash::toRgb565(theme.label);
    s.unitColor = dash::toRgb565(theme.unit);
    s.barColor = dash::toRgb565(theme.bar);
    s.labelAlign = how.labelAlign;
    if (how.big) {
        s.valueFont = &fonts::DejaVu72;
        s.labelFont = &fonts::DejaVu24;
        s.labelHeightFrac = 0.14f;
    } else {
        s.valueFont = CanvasWidget::digitsFont(r.h);
        s.labelFont = r.h >= 90 ? &fonts::DejaVu24 : &fonts::DejaVu18;
        s.labelHeightFrac = 0.26f;
    }
    return s;
}

// The strip while it says what somebody has just done (say()).
constexpr uint32_t kSaidColor = 0x3C4650;
constexpr uint32_t kNoteColor = 0xB4BEC8;  // the letters and the edge of a note on it

// The colours (0xRRGGBB) that texts, lines, alerts and the strip are drawn in.
std::vector<uint32_t> usedColors(const dash::ScreenConfig& screen, const dash::PageConfig& page) {
    const dash::Theme& t = screen.themeOf(page);
    std::vector<uint32_t> out = {0x000000, 0xFFFFFF, t.background, t.value, t.label, t.unit, t.bar, t.needle, RecordSign::kColor, kSaidColor, kNoteColor};
    for (const dash::ScreenValue& v : screen.values) {
        for (const dash::AlertRule& r : v.alerts) out.push_back(r.color);
        v.gradient.colors(out);
    }
    for (const dash::CustomItem& item : page.custom.items) {
        if (item.type == dash::CustomItemType::Line) out.push_back(item.color);
    }
    return out;
}

// `color` of a text that has no alert itself, as it can be read on `behind`.
uint16_t readable(uint16_t color, const dash::Behind& behind) {
    return dash::toRgb565(dash::valueColors(dash::AlertState{}, dash::toRgb888(color), behind).number);
}

}  // namespace

bool LayoutEngine::begin(DisplayDriver& display) {
    display_ = &display;
    help_.begin();
    compositor_.shareWith(&help_);
    update(millis(), dash::FramePace::kPeriods[0]);
    return built_;
}

LayoutEngine::Source LayoutEngine::sourceFor(const dash::AssignedValue& a, bool big, const dash::GaugePart* part) const {
    Source s;
    s.display = dash::displayFor(a, rt_->screen, rt_->profile.catalog, part);
    s.slot = size_t(a.slot);
    s.screenValue = a.screenValue;
    if (a.screenValue >= 0) s.gradient = rt_->screen.values[size_t(a.screenValue)].gradient.shown(s.display.shown);
    s.smoother.setInterval(big ? 0 : dash::refreshIntervalMs(rt_->screen.refresh));
    return s;
}

// The stretches of its scale that its alerts colour.
std::vector<dash::GaugeZone> LayoutEngine::zonesOf(const Source& s) const {
    if (s.screenValue < 0) return {};
    return dash::gaugeZones(rt_->screen.values[size_t(s.screenValue)].alerts, s.display.scale, s.display.shown);
}

const char* LayoutEngine::peakWordOf(const Source& s) const {
    return s.screenValue < 0 ? "" : dash::peakName(rt_->screen.values[size_t(s.screenValue)].peak);
}

void LayoutEngine::addItem(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how) {
    // Its own look, or the default look of the page or of display.json.
    const dash::GaugeLook& look = how.hasLook ? how.look : rt_->screen.lookOf(pageNow());
    if (dash::hasDial(how.style) && dash::designHasPlate(look.design) && addPlate(a, r, how, look)) return;
    auto item = std::make_unique<Item>();
    static_cast<Source&>(*item) = sourceFor(a, how.big);
    const dash::ValueDisplay& d = item->display;  // the widget keeps its texts
    const ValueWidget::Style style = styleFor(how, r, theme());
    item->baseValue = style.valueColor;
    item->widget.setup(display_, r, d.label.c_str(), d.unit.c_str(), d.decimals, d.sample.c_str(), style);
    item->widget.setBar(how.bar, d.number(how.barMin), d.number(how.barMax));
    item->widget.setPeak(peakWordOf(*item));
    if (dash::hasDial(how.style)) item->widget.setGauge(how.style, d.scale, zonesOf(*item), look, dash::lookColors(look, theme()));
    widgets_.push_back(&item->widget);
    items_.push_back(std::move(item));
}

// The same as a gauge on a plate. False when there is no room for one.
bool LayoutEngine::addPlate(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how, const dash::GaugeLook& look) {
    auto plate = std::make_unique<Plate>();
    const size_t places = dash::designValues(look.design);
    std::vector<dash::PlateValue> values(places);
    for (size_t i = 0; i < places; ++i) {
        const dash::GaugePart* part = i < how.parts.size() ? &how.parts[i] : nullptr;
        const dash::AssignedValue of = i == 0 ? a : dash::namedValue(part ? part->key : "", rt_->screen, rt_->profile.catalog);
        dash::PlateValue& v = values[i];
        v.gauge.used = of.slot >= 0;  // one that is off, or that the profile does not know, is left out
        if (!v.gauge.used) continue;
        PlateSource s;
        static_cast<Source&>(s) = sourceFor(of, how.big && i == 0, part);
        s.place = i;
        v.display = s.display;
        float middle = how.middle;
        if (std::isnan(middle)) dash::defaultGaugeMiddle(rt_->profile.catalog.entries()[s.slot].source, middle);
        v.gauge = dash::placeOnScale(s.display, zonesOf(s), how.zoneLow, how.zoneHigh, middle);
        v.gauge.fill = part && part->color != dash::kNoColor ? part->color : dash::designValueColor(look.design, i);
        v.peakWord = peakWordOf(s);
        v.gradient = s.gradient;
        if (look.design == dash::GaugeDesign::Middle) s.rest = v.gauge.middle;
        plate->sources.push_back(std::move(s));
    }
    const dash::WidgetStyle style = places > 1 ? dash::WidgetStyle::Both : how.style;
    if (!plate->widget.setup(display_, r, style, look, theme(), std::move(values))) return false;
    plate->now.resize(places);
    widgets_.push_back(&plate->widget);
    plates_.push_back(std::move(plate));
    return true;
}

// The G-meter. Its number is that of the value "G total", with what is set for that in the value list.
void LayoutEngine::addGMeter(const Rect& r, const dash::CustomItem& how) {
    const dash::ValueSource source = dash::ValueSource::ofMotion(dash::Motion::Total);
    dash::AssignedValue a = dash::namedValue(source.key(), rt_->screen, rt_->profile.catalog);
    a.slot = rt_->profile.catalog.findKey(source.key());  // also when it is off in that list
    if (a.slot < 0) return;
    auto meter = std::make_unique<Meter>();
    meter->total = sourceFor(a, false);
    if (!meter->widget.setup(display_, r, how.look, theme(), how.meter, meter->total.display)) return;
    widgets_.push_back(&meter->widget);
    meters_.push_back(std::move(meter));
}

void LayoutEngine::addGraph(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how) {
    const dash::GraphPlace at = dash::graphPlace(r.w, r.h, how.graph, how.look);
    auto graph = std::make_unique<GraphItem>();
    const auto memory = findGraph(graphMemory_, how, at.columns);
    if (memory == graphMemory_.end()) return;  // no room for it
    graph->memory = memory->get();
    graph->value = sourceFor(a, false);
    if (!how.graph.helpKey.empty()) graph->helpSlot = dash::namedValue(how.graph.helpKey, rt_->screen, rt_->profile.catalog).slot;
    if (!graph->widget.setup(display_, r, at, how.look, theme(), how.graph, graph->value.display, graph->value.gradient)) return;
    widgets_.push_back(&graph->widget);
    graphs_.push_back(std::move(graph));
}

// A correction map. A value that the profile does not have is no reason to leave it out: what was collected still
// shows, with the value's key for a name.
void LayoutEngine::addMap(const Rect& r, const dash::CustomItem& how) {
    const auto shown = [&](const std::string& key) {
        dash::AssignedValue a = dash::namedValue(key, rt_->screen, rt_->profile.catalog);
        a.slot = rt_->profile.catalog.findKey(key);  // also when it is off in the value list
        if (a.slot >= 0) return dash::displayFor(a, rt_->screen, rt_->profile.catalog);
        dash::ValueDisplay d;
        d.label = key;
        d.decimals = 1;
        return d;
    };
    const dash::MapMeasures& m = how.map->measures;
    auto map = std::make_unique<MapItem>();
    map->key = m.key();
    if (!map->widget.setup(display_, r, how.look, theme(), *how.map, shown(m.across.key), shown(m.up.key), shown(m.measured))) return;
    widgets_.push_back(&map->widget);
    maps_.push_back(std::move(map));
}

LayoutEngine::GraphMemories::iterator LayoutEngine::findGraph(GraphMemories& in, const dash::CustomItem& item, size_t columns) {
    return std::find_if(in.begin(), in.end(), [&](const std::unique_ptr<GraphMemory>& m) {
        return m->key == item.key && m->seconds == item.graph.seconds && m->log.columns() == columns;
    });
}

// Memory for the graphs of all pages. One that was there already goes on, unless its numbers are those of
// another profile.
void LayoutEngine::configureGraphs() {
    GraphMemories before = std::move(graphMemory_);
    graphMemory_.clear();
    if (graphSource_ != rt_->profileGeneration) before.clear();
    graphSource_ = rt_->profileGeneration;
    for (const dash::PageConfig& page : rt_->screen.pages) {
        if (!page.isCustom()) continue;
        const std::vector<Rect> placed = dash::arrangeCustom(page.custom, display_->viewport(), kShiftRoom);
        for (size_t i = 0; i < placed.size(); ++i) {
            const dash::CustomItem& it = page.custom.items[i];
            if (it.type != dash::CustomItemType::Graph || placed[i].empty()) continue;
            const size_t columns = dash::graphPlace(placed[i].w, placed[i].h, it.graph, it.look).columns;
            if (columns == 0 || findGraph(graphMemory_, it, columns) != graphMemory_.end()) continue;
            const auto known = findGraph(before, it, columns);
            std::unique_ptr<GraphMemory> m = known != before.end() ? std::move(*known) : std::make_unique<GraphMemory>();
            if (known != before.end()) {
                before.erase(known);
            } else {
                m->key = it.key;
                m->seconds = it.graph.seconds;
                m->columns = psram::alloc<dash::GraphColumn>(columns);
                if (!m->columns) {
                    app::logf("[display] not enough memory for a graph");
                    continue;
                }
                m->log.begin(m->columns.get(), columns, uint32_t(m->seconds) * 1000);
            }
            m->slot = rt_->profile.catalog.findKey(m->key);
            graphMemory_.push_back(std::move(m));
        }
    }
}

// The widgets of a custom page, at their places shifted by (dx, dy).
void LayoutEngine::buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy) {
    const dash::CustomLayout& custom = page.custom;
    const std::vector<Rect> placed = dash::arrangeCustom(custom, display_->viewport(), kShiftRoom);
    const std::vector<dash::AssignedValue> assigned = dash::assignCustom(custom, rt_->screen, rt_->profile.catalog);
    std::vector<uint8_t> files;
    for (const dash::CustomItem& it : custom.items) {
        if (it.type == dash::CustomItemType::Picture) files.push_back(it.file);
    }
    pictures_.show(files, backgrounds_, display_->rotation());

    // A value that is off, or that the profile does not know, is left out.
    for (size_t i = 0; i < placed.size(); ++i) {
        const dash::CustomItem& it = custom.items[i];
        if (placed[i].empty()) continue;
        const Rect r = dash::offsetRect(placed[i], dx, dy);
        if (it.type == dash::CustomItemType::Line) {  // the animal may walk behind it
            lines_.push_back(std::make_unique<LineWidget>());
            lines_.back()->setup(display_, r, dash::toRgb565(it.color));
            widgets_.push_back(lines_.back().get());
            continue;
        }
        occupied_.push_back(placed[i]);
        if (it.type == dash::CustomItemType::Status) {
            status_.setup(display_, r, &fonts::DejaVu24);
            widgets_.push_back(&status_);
        } else if (it.type == dash::CustomItemType::Clock) {
            clockSeconds_ = it.seconds;
            clockHour12_ = it.hour12;
            clock_.setup(display_, r, dash::clockSample(it.seconds, it.hour12));
            widgets_.push_back(&clock_);
        } else if (it.type == dash::CustomItemType::GMeter) {
            addGMeter(r, it);
        } else if (it.type == dash::CustomItemType::Map) {
            addMap(r, it);
        } else if (dash::isArt(it.type)) {
            art_.push_back(std::make_unique<ArtWidget>());
            art_.back()->setup(display_, r, it, it.type == dash::CustomItemType::Picture ? pictures_.find(it.file) : nullptr);
            widgets_.push_back(art_.back().get());
        } else {
            if (assigned[i].slot < 0) continue;
            if (it.type == dash::CustomItemType::Graph) addGraph(assigned[i], r, it);
            else addItem(assigned[i], r, it);
        }
    }
}

// The values and the status line of a page with a fixed layout, as buildCustom() does: the
// page's layout, or the first that fits this screen; nullptr when none does.
const dash::Layout* LayoutEngine::buildLayout(const dash::PageConfig& page, int16_t dx, int16_t dy) {
    const Viewport& vp = display_->viewport();
    bool fallback = false;
    const dash::Layout* layout = dash::LayoutRegistry::forScreen(page.layout, vp, fallback);
    if (fallback) {
        app::logf("[display] layout '%s' is unknown or does not fit this screen; using '%s'", page.layout.c_str(),
                  layout ? layout->meta().id : "none");
    }
    if (layout == nullptr) return nullptr;

    const dash::LayoutMeta& meta = layout->meta();
    const dash::PagePlan plan = dash::planPage(*layout, page, rt_->screen, rt_->profile.catalog, vp);
    const std::vector<dash::AssignedValue>& assigned = plan.assigned;
    const dash::LayoutPlacement& placement = plan.placement;
    for (size_t i = 0; i < assigned.size() && i < placement.slots.size(); ++i) {
        if (assigned[i].slot < 0 || placement.slots[i].empty()) continue;
        dash::CustomItem how;
        how.big = meta.slots[i].kind == dash::WidgetKind::BigValue;
        how.style = page.styleOf(i);
        how.labelAlign = page.labelAlignOf(i);
        how.bar = how.big && layout->setting(page.settings, "bigBar") != 0;
        how.barMin = float(layout->setting(page.settings, "barMin"));
        how.barMax = float(layout->setting(page.settings, "barMax"));
        addItem(assigned[i], dash::offsetRect(placement.slots[i], dx, dy), how);
        occupied_.push_back(placement.slots[i]);
    }
    if (!placement.status.empty()) {
        status_.setup(display_, dash::offsetRect(placement.status, dx, dy), &fonts::DejaVu24);
        widgets_.push_back(&status_);
        occupied_.push_back(placement.status);
    }
    return layout;
}

// The shift lights, when they are on and the profile has an RPM. Dots move with the pixel shift;
// a solid band stays against the edge of the screen.
void LayoutEngine::addShiftLights(int16_t dx, int16_t dy) {
    const dash::ScreenConfig& screen = rt_->screen;
    rpmSlot_ = -1;
    lampLights_.clear();
    if (!screen.shiftLight.enabled && !screen.coldEngine.on()) return;
    rpmSlot_ = rt_->profile.catalog.findChannel(dash::Channel::Rpm);
    if (rpmSlot_ < 0) {
        app::logf("[display] shift lights: the profile has no RPM");
        return;
    }
    const bool dots = screen.shiftLight.style == dash::ShiftStyle::Dots;
    const int count = dash::shiftLightCount(screen.shiftLight.shape);
    for (dash::ShiftLamp& lamp : dash::shiftLamps(screen.shiftLight, display_->viewport())) {
        if (dots) lamp.shape.box = dash::offsetRect(lamp.shape.box, dx, dy);
        const int step = dash::shiftLightStep(lamp.light, count);
        compositor_.addLight(lamp.shape, dash::toRgb565(dash::shiftStepColor(step, dash::shiftSteps(screen.shiftLight.shape))));
        lampLights_.push_back(lamp.light);
    }
}

// What says how warm the engine is. Also a value that is off in the value list: that is about the pages.
void LayoutEngine::configureCold() {
    const dash::ScreenConfig& screen = rt_->screen;
    coldEngine_.configure(screen.coldEngine, rt_->profileGeneration);
    dash::AssignedValue a = dash::namedValue(screen.coldEngine.key, screen, rt_->profile.catalog);
    a.slot = coldSlot_ = screen.coldEngine.on() ? rt_->profile.catalog.findKey(screen.coldEngine.key) : -1;
    coldValue_ = Source{};
    if (coldSlot_ >= 0) coldValue_ = sourceFor(a, false);
}

void LayoutEngine::rebuild() {
    const dash::ScreenConfig& screen = rt_->screen;
    const dash::PageConfig& page = pageNow();
    widgets_.clear();
    items_.clear();
    plates_.clear();
    meters_.clear();
    graphs_.clear();
    maps_.clear();
    lines_.clear();
    art_.clear();
    occupied_.clear();
    status_.setup(display_, Rect{}, &fonts::DejaVu24);  // a page that has them sets them up
    clock_.setup(display_, Rect{}, "00:00");
    moodRpmSlot_ = rt_->profile.catalog.findChannel(dash::Channel::Rpm);
    speedSlot_ = rt_->profile.catalog.findChannel(dash::Channel::Speed);
    backgrounds_ = app::requests.backgrounds.load();
    statusText_ = dash::toRgb565(theme().unit);
    clockColor_ = dash::toRgb565(theme().value);

    // Alerts cover every value with rules, also those on other pages: a flash shows on
    // whatever page is up.
    const dash::ValueCatalog& catalog = rt_->profile.catalog;
    signals_.configure(catalog.fromCan(), catalog.findChannel(dash::Channel::Rpm), rt_->profileGeneration);
    alerts_.configure(screen.values, catalog);
    peaks_.configure(screen.values, catalog, rt_->profileGeneration);
    for (size_t i = 0; i < dash::kMotionCount; ++i) motionSlots_[i] = catalog.findKey(dash::ValueSource::ofMotion(dash::Motion(i)).key());

    configureGraphs();
    configureCold();

    const int16_t dx = screen.pixelShift ? kShifts[shiftIndex_][0] : 0;
    const int16_t dy = screen.pixelShift ? kShifts[shiftIndex_][1] : 0;
    std::string name = "custom layout";
    if (!page.isCustom()) pictures_.show({}, backgrounds_, display_->rotation());
    if (page.isCustom()) {
        buildCustom(page, dx, dy);
    } else if (const dash::Layout* layout = buildLayout(page, dx, dy)) {
        name = std::string("layout '") + layout->meta().id + "'";
    } else {
        name = "no layout for this screen";  // only the background
    }
    std::vector<size_t> onPage;
    size_t values = 0;
    const auto isOnPage = [&](const Source& s) {
        ++values;
        if (s.screenValue >= 0) onPage.push_back(size_t(s.screenValue));
    };
    for (const auto& item : items_) isOnPage(*item);
    for (const auto& plate : plates_) std::for_each(plate->sources.begin(), plate->sources.end(), isOnPage);
    for (const auto& meter : meters_) isOnPage(meter->total);
    for (const auto& graph : graphs_) isOnPage(graph->value);
    alerts_.setPage(onPage);
    strip_.setup(display_);  // over the values
    stripValue_ = -1;
    widgets_.push_back(&strip_);
    recordSign_.setup(display_);
    widgets_.push_back(&recordSign_);

    // From the bottom up. The text's soft edges fade into the see-through colour: close to the
    // background's, but not a colour that something is drawn in, which would not show then.
    backdrop_.build(*display_, page.background, dash::toRgb565(theme().background), dx, dy, occupied_, backgrounds_);
    app::status.bgBytes.store(uint32_t(backdrop_.memoryBytes()));
    page_ = dash::Behind{};
    page_.color = dash::toRgb888(backdrop_.averageColor());
    seeThrough_ = dash::unusedNear(backdrop_.averageColor(), usedColors(screen, page));
    compositor_.begin(*display_, display_->panelShape(), display_->rotation(), backdrop_, seeThrough_);
    bool memoryOk = true;
    for (CanvasWidget* w : widgets_) w->setBackground(seeThrough_);
    const std::vector<uint32_t> used = usedColors(screen, page);
    for (const auto& item : items_) item->widget.setBehind(page_.color, used);
    for (const auto& plate : plates_) plate->widget.setBehind(page_.color, used);
    for (const auto& meter : meters_) meter->widget.setBehind(page_.color, used);
    for (const auto& graph : graphs_) graph->widget.setBehind(page_.color, used);
    for (const auto& map : maps_) map->widget.setBehind(page_.color, used);
    for (CanvasWidget* w : widgets_) {
        memoryOk = w->addTo(compositor_) && memoryOk;
    }
    if (!memoryOk) app::logf("[display] not enough memory for all widgets");
    addShiftLights(dx, dy);

    built_ = true;
    const int rule = switcher_.showing();
    const std::string why = rule < 0 ? "" : " (rule " + std::to_string(rule + 1) + ")";
    app::logf("[display] page %u%s: %s, %u values%s", unsigned(shownPage_ + 1), why.c_str(), name.c_str(),
              unsigned(values), rpmSlot_ >= 0 ? ", shift lights" : "");
}

// The rules for the pages that come by themselves, and whether someone chose a page since.
void LayoutEngine::configureRules(uint32_t nowMs) {
    const std::vector<dash::PageRule>& rules = rt_->screen.pageRules;
    std::vector<float> margins;
    ruleSlots_.clear();
    for (const dash::PageRule& r : rules) {
        const int slot = rt_->profile.catalog.findKey(r.key);
        ruleSlots_.push_back(slot);
        margins.push_back(slot < 0 ? 0.0f : dash::pageRuleMargin(r, dash::defaultGaugeScale(rt_->profile.catalog[size_t(slot)])));
    }
    ruleReadings_.assign(rules.size(), dash::ValueReading{});
    switcher_.configure(rules, margins, nowMs);
    if (std::exchange(pageChoice_, rt_->pageChoice) != rt_->pageChoice) switcher_.chosen(nowMs);
}

// Which page is on the screen now: the chosen one, or that of a rule. True when it is another one. It is
// not saved, and the values, the alerts and the graphs go on as they were.
bool LayoutEngine::followRules(uint32_t nowMs) {
    for (size_t i = 0; i < ruleSlots_.size(); ++i) {
        ruleReadings_[i] = ruleSlots_[i] < 0 ? dash::ValueReading{} : app::values.read(size_t(ruleSlots_[i]), nowMs, app::kStaleAfterMs);
    }
    const int rule = switcher_.update(ruleReadings_, nowMs);
    app::ruleShows(rule);
    const uint8_t page = rule < 0 ? rt_->screen.activePage : rt_->screen.pageRules[size_t(rule)].page;
    return std::exchange(shownPage_, page) != page;
}

// Takes over new settings. True when the page has to be built (again): for those, for another page or
// file behind it, and for the next pixel shift.
bool LayoutEngine::needsRebuild(uint32_t nowMs) {
    const uint32_t gen = app::runtimeGeneration();
    if (!built_ || gen != generation_) {
        generation_ = gen;
        rt_ = app::runtime();
        if (rt_ == nullptr) return false;
        maps::configure(*rt_);
        configureRules(nowMs);
        followRules(nowMs);
        ++pagesShown_;
        return true;
    }
    if (followRules(nowMs)) {
        ++pagesShown_;
        return true;
    }
    const uint32_t files = app::requests.backgrounds.load();
    if (files != backgrounds_) {
        backgrounds_ = files;
        if (pageNow().usesFiles()) return true;
    }
    if (!rt_->screen.pixelShift || !dash::msElapsed(nowMs, lastShiftMs_, kShiftIntervalMs)) return false;
    lastShiftMs_ = nowMs;
    shiftIndex_ = (shiftIndex_ + 1) % (sizeof kShifts / sizeof kShifts[0]);
    return true;
}

void LayoutEngine::update(uint32_t nowMs, uint32_t periodMs) {
    const uint32_t untilUs = micros() + readUntilUs(periodMs);
    const bool backdropIn = std::exchange(backdropIn_, false);
    if (needsRebuild(nowMs) || backdropIn) rebuild();
    if (!rt_) return;  // nothing loaded yet

    updateAlerts(nowMs);
    if (alerts_.any() || shownPage_ != sweepPage_) sweep_.stop();
    sweepShare_ = sweep_.share(nowMs);
    bool animationWaits = false;
    const dash::Behind behind = showAlertColor(nowMs, animationWaits);
    updateCold(nowMs);
    updateShiftLights(nowMs);
    updateBackground(nowMs, periodMs, animationWaits);
    updateValues(nowMs, behind);
    updateStatus(nowMs, behind);
    updateClock(behind);
    updateAlertStrip(nowMs, behind);
    updateRecordSign();
    changed_.clear();
    backdrop_.takeChanges(changed_);
    for (const Rect& r : changed_) compositor_.changed(r);
    compositor_.flush();
    // The small pictures of the items first, then what is behind them.
    if (pictures_.loadMore(untilUs)) {
        for (const auto& art : art_) art->show();
    } else {
        backdropIn_ = backdrop_.loadMore(untilUs);
    }
}

// Puts the colour of an alert over the whole screen in the place of the page's background: one
// that stays, and over that one that flashes. Returns what lies behind the values then.
dash::Behind LayoutEngine::showAlertColor(uint32_t nowMs, bool& animationWaits) {
    uint32_t rgb = 0;
    dash::Behind behind = page_;
    if (alerts_.wholeScreen(rgb)) behind = dash::coveredBy(rgb);
    const bool flash = alerts_.flash(rgb);
    if (flash && dash::flashOn(nowMs)) behind = dash::coveredBy(rgb);
    if (behind.covered) {
        compositor_.showColor(dash::toRgb565(behind.color));
    } else {
        compositor_.showBackground();
    }
    animationWaits = flash || behind.covered;
    return behind;
}

// The alerts, the signals that are gone, and the highest and lowest values, also of values that are
// not on the page. They look at the raw readings, not at the averaged ones.
void LayoutEngine::updateAlerts(uint32_t nowMs) {
    // The CAN task blanks the values of the demo, or the real ones before it, by the next update:
    // that is no signal that is lost, and the peaks do not stay behind.
    const bool demo = app::requests.demo.load();
    const bool switched = demo != demo_;
    demo_ = demo;
    if (switched) {
        signals_.reset();
        coldEngine_.reset();
        clearPeaks();
        for (const auto& m : graphMemory_) m->log.clear();
    }
    signals_.update(app::values, nowMs, app::kStaleAfterMs, demo ? dash::Excuse::None : dash::Excuse(app::status.canExcuse.load()));
    alerts_.update(app::values, nowMs, app::kStaleAfterMs, rt_->screen.signalLostAlert ? &signals_ : nullptr);
    if (switched) return;
    if (!demo) {
        maps::step(nowMs);
        markAlerts(nowMs);
    }
    peaks_.update(app::values, nowMs, app::kStaleAfterMs);
    for (const auto& m : graphMemory_) {
        m->log.add(m->slot < 0 ? dash::ValueReading{} : app::values.read(size_t(m->slot), nowMs, app::kStaleAfterMs), nowMs);
    }
    motionPeaks_.update(motionNow(dash::Motion::Lateral, nowMs), motionNow(dash::Motion::Longitudinal, nowMs));
}

void LayoutEngine::markAlerts(uint32_t nowMs) {
    if (alerts_.began().empty()) return;
    said_.clear();
    for (const dash::AlertEvaluator::Began& b : alerts_.began()) {
        std::string name = "No CAN data";
        if (b.signalLost) {
            name = b.rule->text;
        } else if (b.index >= 0) {
            dash::AssignedValue a;
            a.screenValue = b.index;
            a.slot = rt_->profile.catalog.findKey(rt_->screen.values[size_t(b.index)].key);
            if (a.slot >= 0) name = dash::alertName(*b.rule, dash::displayFor(a, rt_->screen, rt_->profile.catalog));
        }
        logs::mark(dash::LogMark::Kind::Alarm, name, nowMs);
    }
}

void LayoutEngine::say(const std::string& text, uint32_t nowMs) {
    said_ = text;
    saidMs_ = nowMs;
}

void LayoutEngine::updateRecordSign() {
    using Shows = RecordSign::Shows;
    recordSign_.show(!logs::recording() ? Shows::Nothing : (logs::running() ? Shows::Recording : Shows::Waiting));
}

// A G-force as it is now.
dash::ValueReading LayoutEngine::motionNow(dash::Motion m, uint32_t nowMs) const {
    const int slot = motionSlots_[size_t(m)];
    return slot < 0 ? dash::ValueReading{} : app::values.read(size_t(slot), nowMs, app::kStaleAfterMs);
}

void LayoutEngine::sweepNeedles() {
    if (!rt_) return;
    sweepPage_ = shownPage_;
    sweep_.arm();
}

// What a value is now, and its alerts; call it once per update.
dash::PlateReading LayoutEngine::readingOf(Source& s, uint32_t nowMs) {
    dash::PlateReading now;
    now.meter = s.display.reading(app::values.read(s.slot, nowMs, app::kStaleAfterMs));
    s.smoother.feed(now.meter, nowMs);
    now.number = s.smoother.shown();
    s.glide.feed(now.meter, nowMs);
    dash::sweepMeter(now.meter, s.display.scale, sweepShare_, s.rest);
    if (s.screenValue >= 0) {
        now.peak = s.display.reading(peaks_.peak(size_t(s.screenValue)));
        now.alert = alerts_.state(size_t(s.screenValue));
    }
    return now;
}

// The values, over `behind`. A gauge's needle follows the raw reading.
void LayoutEngine::updateValues(uint32_t nowMs, const dash::Behind& behind) {
    for (auto& item : items_) {
        const dash::PlateReading& now = item->now = readingOf(*item, nowMs);
        const dash::AlertState& a = now.alert;
        item->widget.setColors(dash::valueColors(a, dash::toRgb888(item->baseValue), behind, item->widget.onFace()),
                               seeThrough_);
        item->widget.setAlertText(a.active ? a.text : nullptr);
        const auto tint = [&](const dash::ValueReading& r, bool meter) {
            if (r.state != dash::ValueState::Fresh) return dash::kNoColor;
            return meter ? item->gradient.forMeter(r.value) : item->gradient.forNumber(r.value);
        };
        item->widget.setTints(tint(now.number, false), tint(item->widget.gauge() ? now.meter : now.number, true));
    }
    // Each draws in pixels of its own, so both cores can.
    dash::eachPiece(&help_, items_.size(), [this](size_t i, int) {
        Item& item = *items_[i];
        item.widget.update(item.now.number, item.widget.gauge() ? &item.now.meter : nullptr, item.now.peak);
    });
    for (auto& plate : plates_) {
        for (PlateSource& s : plate->sources) {
            dash::PlateReading& now = plate->now[s.place] = readingOf(s, nowMs);
            if (coldEngine_.cold() && int(s.slot) == moodRpmSlot_) now.cold = &coldNow_;
        }
        plate->widget.update(plate->now, behind);
    }
    for (auto& meter : meters_) {
        dash::GMeter::Reading now;
        now.lateral = motionNow(dash::Motion::Lateral, nowMs);
        now.longitudinal = motionNow(dash::Motion::Longitudinal, nowMs);
        now.total = readingOf(meter->total, nowMs);
        now.peaks = &motionPeaks_;
        meter->widget.update(now, behind, nowMs);
    }
    for (auto& graph : graphs_) {
        dash::Graph::Reading now;
        now.value = readingOf(graph->value, nowMs);
        if (graph->helpSlot >= 0) now.help = app::values.read(size_t(graph->helpSlot), nowMs, app::kStaleAfterMs);
        graph->widget.update(now, graph->memory->log, behind);
    }
    for (auto& map : maps_) {
        maps::view(map->key, [&](const dash::CorrectionMap& m, double x, double y) { map->widget.take(m, x, y, behind); });
        map->widget.redraw();
    }
}

void LayoutEngine::updateCold(uint32_t nowMs) {
    if (coldSlot_ < 0) return;
    coldEngine_.update(app::values.read(size_t(coldSlot_), nowMs, app::kStaleAfterMs), nowMs);
    const dash::PlateReading now = readingOf(coldValue_, nowMs);
    if (!coldEngine_.cold()) return;
    coldNow_.rpm = dash::coldShiftLight(rt_->screen.shiftLight, rt_->screen.coldEngine).rpm;
    coldNow_.line = dash::valueLine(coldValue_.display, now.number);
}

void LayoutEngine::updateShiftLights(uint32_t nowMs) {
    if (rpmSlot_ < 0) return;
    const dash::ScreenConfig& screen = rt_->screen;
    const bool cold = coldEngine_.cold();
    shiftLight_.configure(cold ? dash::coldShiftLight(screen.shiftLight, screen.coldEngine) : screen.shiftLight);
    shiftLight_.update(app::values.read(size_t(rpmSlot_), nowMs, app::kStaleAfterMs), nowMs);
    const int count = dash::shiftLightCount(screen.shiftLight.shape);
    for (size_t i = 0; i < lampLights_.size(); ++i) {
        const int step = dash::shiftLightStep(lampLights_[i], count);
        compositor_.setLightColor(i, dash::toRgb565(cold ? screen.coldEngine.color : dash::shiftStepColor(step, dash::shiftSteps(screen.shiftLight.shape))));
        compositor_.setLight(i, shiftLight_.lit(lampLights_[i]));
    }
}

// The background's animation: the GIF's next frame, which the other core unpacks while the values are drawn, and
// the animal's next step.
void LayoutEngine::updateBackground(uint32_t nowMs, uint32_t periodMs, bool waits) {
    if (!backdrop_.animated()) return;
    float rpm = 0, speed = 0;
    const bool haveRpm = app::readFresh(moodRpmSlot_, nowMs, rpm);
    const bool haveSpeed = app::readFresh(speedSlot_, nowMs, speed);
    const bool still = waits || dash::backgroundStill(rt_->screen.stillWhileDriving, haveSpeed, speed, haveRpm, rpm);
    const dash::CarMood mood = dash::carMood(haveRpm, rpm, haveSpeed, speed, rpmSlot_ >= 0 && shiftLight_.flashing());
    const bool car = moodRpmSlot_ >= 0 || speedSlot_ >= 0;
    backdrop_.step(nowMs, periodMs, car ? &mood : nullptr, still, help_);
}

void LayoutEngine::updateClock(const dash::Behind& behind) {
    if (!clock_.active()) return;
    char text[16];
    struct tm t;
    if (wallclock::localNow(t)) {
        dash::formatClock(t.tm_hour, t.tm_min, t.tm_sec, clockSeconds_, clockHour12_, text, sizeof text);
    } else {
        dash::clockUnknown(clockSeconds_, text, sizeof text);
    }
    clock_.update(text, readable(clockColor_, behind));
}

void LayoutEngine::updateAlertStrip(uint32_t nowMs, const dash::Behind& behind) {
    AlertStripWidget::Content c;
    const auto show = [&](uint32_t alert) {
        const dash::ValueColors colors = dash::stripColors(alert, behind);
        c.fill = dash::toRgb565(colors.fill);
        c.color = dash::toRgb565(colors.number);
        strip_.show(c);
    };
    if (!said_.empty()) {
        constexpr uint32_t kSaidMs = 1500;
        if (!dash::msElapsed(nowMs, saidMs_, kSaidMs)) {
            stripValue_ = -1;
            c.text = said_;
            return show(kSaidColor);
        }
        said_.clear();
    }
    if (alerts_.noData()) {
        stripValue_ = -1;
        c.text = "No CAN data";
        show(dash::kNoDataColor);
        return;
    }
    const int index = alerts_.offPage();
    if (index < 0) {
        stripValue_ = -1;
        if (!rt_->notice.empty()) {
            c.text = rt_->notice;
            return show(dash::kNoDataColor);
        }
        // No alarm: the dashboard sees to it. Why, and for how long, is on the web page.
        if (app::status.canHeldUp.load() && !app::requests.demo.load()) {
            c.text = "CAN trouble, trying again";
            c.note = true;
            c.fill = dash::toRgb565(kSaidColor);
            c.color = dash::toRgb565(kNoteColor);
            return strip_.show(c);
        }
        // About the display itself, so after everything about the car, and in the calm colour of what somebody did. An
        // alert on the page needs no strip, but all of the attention.
        if (alerts_.any() || !hotNotice_.shows(app::status.displayDimmed.load(), nowMs)) return strip_.hide();
        c.text = "Display hot, screen dimmed";
        return show(kSaidColor);
    }
    if (index != stripValue_) {
        const dash::ScreenConfig& screen = rt_->screen;
        stripValue_ = index;
        stripSlot_ = rt_->profile.catalog.findKey(screen.values[size_t(index)].key);
        dash::AssignedValue a;
        a.slot = stripSlot_;
        a.screenValue = index;
        stripDisplay_ = dash::displayFor(a, screen, rt_->profile.catalog);
        stripSmoother_.setInterval(dash::refreshIntervalMs(screen.refresh));
    }
    const dash::AlertState a = alerts_.state(size_t(index));
    c.text = a.text != nullptr ? a.text : stripDisplay_.label;
    if (a.signalLost) {
        // The text says it all.
    } else if (a.bit < 0) {
        stripSmoother_.feed(stripDisplay_.reading(app::values.read(size_t(stripSlot_), nowMs, app::kStaleAfterMs)), nowMs);
        c.value = dash::valueText(stripSmoother_.shown(), stripDisplay_.decimals);
        c.unit = stripDisplay_.unit;
        c.sample = stripDisplay_.sample;
    } else if (a.text == nullptr) {
        c.value = "bit " + std::to_string(a.bit);
    }
    show(a.color);
}

void LayoutEngine::updateStatus(uint32_t nowMs, const dash::Behind& behind) {
    char text[32];
    uint16_t dot = kRed;
    const auto state = app::CanState(app::status.canState.load());
    const unsigned kbps = unsigned(app::status.bitrate.load() / 1000);
    const bool frames = app::framesComeIn(nowMs);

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
            case app::CanState::Errors: {  // it only listens for a while: a short one is not worth a word (dash::HeldUp)
                const bool waits = app::status.canHeldUp.load();
                snprintf(text, sizeof text, "CAN %uk%s", kbps, waits ? " waiting" : frames ? "" : " no data");
                dot = frames && !waits ? kGreen : kAmber;
                break;
            }
            case app::CanState::BusOff:
                strlcpy(text, "CAN bus-off", sizeof text);
                dot = kRed;
                break;
            case app::CanState::Failed:
                strlcpy(text, "CAN fault", sizeof text);
                dot = kRed;
                break;
            case app::CanState::Stopped:
            default:
                strlcpy(text, "CAN off", sizeof text);
                dot = kRed;
                break;
        }
    }
    if (app::safeMode()) {  // the standard screen: say why
        char safe[sizeof text + 8];  // "SAFE " and the text; cut to `text` below
        snprintf(safe, sizeof safe, "SAFE %s", text);
        strlcpy(text, safe, sizeof text);
    }
    status_.update(text, dot, readable(statusText_, behind));
}
