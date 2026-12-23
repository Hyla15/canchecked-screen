// A broken display.json, and everything that is made of what is left of it: the values, the alerts, the rules, and
// every page drawn on a screen in memory, with numbers from the CAN bus that nobody expects.

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/cold_engine.h>
#include <dashcore/correction_map.h>
#include <dashcore/g_meter.h>
#include <dashcore/gauge_design.h>
#include <dashcore/graph.h>
#include <dashcore/item_art.h>
#include <dashcore/layout.h>
#include <dashcore/map_panel.h>
#include <dashcore/page_rules.h>
#include <dashcore/peaks.h>
#include <dashcore/plate_gauge.h>
#include <dashcore/screen_config.h>
#include <dashcore/shift_light.h>
#include <dashcore/signal_watch.h>
#include <dashcore/value_catalog.h>

#include "../support/fuzz.h"
#include "../support/picture.h"
#include "../support/sample_files.h"

using namespace dash;
using namespace testsupport;

namespace {

constexpr size_t kSlots = 96;
constexpr uint32_t kStaleMs = 1000;

// What is made of a display.json and a profile that has every channel (as LayoutEngine does it).
class Dashboard {
public:
    Dashboard(Fuzz& f, const ScreenConfig& cfg) : f_(f), cfg_(cfg), vp_(466, 466, true), values_(kSlots) {
        for (size_t i = 0; i < kChannelCount; ++i) add(ValueSource::ofChannel(Channel(i)));
        for (const ValueSource& s : cfg.sources()) {
            if (catalog_.find(s) < 0 && catalog_.size() < kSlots - kMaxDifferences - kMotionCount) add(s);
        }
        addOwnValues(catalog_, cfg.differences, warnings_);
    }

    void show(int updates) {
        SignalWatch watch;
        AlertEvaluator alerts;
        PeakKeeper peaks;
        ColdEngine cold;
        ShiftLight lights;
        PageSwitcher rules;
        watch.configure(catalog_.fromCan(), catalog_.findChannel(Channel::Rpm), 1);
        alerts.configure(cfg_.values, catalog_);
        peaks.configure(cfg_.values, catalog_, 1);
        cold.configure(cfg_.coldEngine, 1);
        lights.configure(coldShiftLight(cfg_.shiftLight, cfg_.coldEngine));
        shiftLamps(cfg_.shiftLight, vp_);
        std::vector<float> margins;
        for (const PageRule& r : cfg_.pageRules) {
            const int slot = catalog_.findKey(r.key);
            margins.push_back(slot < 0 ? 0 : pageRuleMargin(r, defaultGaugeScale(catalog_[size_t(slot)])));
        }
        rules.configure(cfg_.pageRules, margins, 0);
        uint32_t now = uint32_t(f_.random.next());
        for (int i = 0; i < updates; ++i, now += 33 + uint32_t(f_.random.oneIn(4) ? f_.random.below(5000) : 0)) {
            feed(now);
            watch.update(values_, now, kStaleMs);
            alerts.update(values_, now, kStaleMs, &watch);
            peaks.update(values_, now, kStaleMs);
            std::vector<ValueReading> readings;
            for (const PageRule& r : cfg_.pageRules) readings.push_back(read(catalog_.findKey(r.key), now));
            const int rule = rules.update(readings, now);
            f_.check(rule < int(cfg_.pageRules.size()), "a rule that is not there");
            if (rule >= 0) f_.check(cfg_.pageRules[size_t(rule)].page < cfg_.pages.size(), "a page that is not there");
            cold.update(read(catalog_.findKey(cfg_.coldEngine.key), now), now);
            lights.update(read(catalog_.findChannel(Channel::Rpm), now), now);
            const int off = alerts.offPage();
            f_.check(off < int(cfg_.values.size()), "an alert of a value that is not there");
        }
        // Each page twice: what changed is drawn over what there was.
        for (const PageConfig& page : cfg_.pages) showPage(page, alerts, peaks, now);
    }

private:
    void add(const ValueSource& s) {
        CatalogEntry e;
        e.source = s;
        e.available = !f_.random.oneIn(8);
        if (s.kind == ValueSource::Kind::Channel) describeChannel(e, s.channel);
        else e.label = s.ref.signal;
        catalog_.mutableEntries().push_back(e);
    }
    ValueReading read(int slot, uint32_t now) const { return slot < 0 ? ValueReading{} : values_.read(size_t(slot), now, kStaleMs); }
    float number() {
        static const std::vector<float> kOdd = {0, -1, 1e38f, -1e38f, 3.4e38f, -3.4e38f, 1e-40f, 1e9f, -1e9f, 65536, 0.1f};
        return f_.random.oneIn(3) ? f_.random.of(kOdd) : float(f_.random.between(-200, 9000)) / float(f_.random.oneIn(2) ? 1 : 10);
    }
    void feed(uint32_t now) {
        for (size_t i = 0; i < catalog_.size(); ++i) {
            if (!f_.random.oneIn(5)) values_.set(i, number(), now);
        }
    }

    ValueDisplay displayOf(const AssignedValue& a, const GaugePart* part = nullptr) const { return displayFor(a, cfg_, catalog_, part); }
    std::vector<GaugeZone> zonesOf(const AssignedValue& a, const ValueDisplay& d) const {
        return a.screenValue < 0 ? std::vector<GaugeZone>{} : gaugeZones(cfg_.values[size_t(a.screenValue)].alerts, d.scale, d.shown);
    }
    PlateReading readingOf(const AssignedValue& a, const ValueDisplay& d, const AlertEvaluator& alerts, const PeakKeeper& peaks, uint32_t now) const {
        PlateReading r;
        r.meter = r.number = d.reading(read(a.slot, now));
        if (a.screenValue >= 0) {
            r.peak = d.reading(peaks.peak(size_t(a.screenValue)));
            r.alert = alerts.state(size_t(a.screenValue));
        }
        return r;
    }

    void showPage(const PageConfig& page, const AlertEvaluator& alerts, const PeakKeeper& peaks, uint32_t now) {
        const Theme& theme = cfg_.themeOf(page);
        if (page.isCustom()) {
            const std::vector<Rect> places = arrangeCustom(page.custom, vp_, 2);
            const std::vector<AssignedValue> assigned = assignCustom(page.custom, cfg_, catalog_);
            f_.check(places.size() == page.custom.items.size(), "an item without a place");
            for (size_t i = 0; i < places.size(); ++i) {
                if (places[i].empty()) continue;
                inside(places[i]);
                showItem(page.custom.items[i], assigned[i], places[i], page, theme, alerts, peaks, now);
            }
            return;
        }
        bool fallback = false;
        const Layout* const layout = LayoutRegistry::forScreen(page.layout, vp_, fallback);
        f_.check(layout != nullptr, "no layout");
        const PagePlan plan = planPage(*layout, page, cfg_, catalog_, vp_);
        for (size_t i = 0; i < plan.placement.slots.size(); ++i) {
            if (plan.assigned[i].slot < 0 || plan.placement.slots[i].empty()) continue;
            inside(plan.placement.slots[i]);
            CustomItem how;
            how.style = page.styleOf(i);
            how.bar = layout->setting(page.settings, "bigBar") != 0;
            how.barMin = float(layout->setting(page.settings, "barMin"));
            how.barMax = float(layout->setting(page.settings, "barMax"));
            showItem(how, plan.assigned[i], plan.placement.slots[i], page, theme, alerts, peaks, now);
        }
    }
    void inside(const Rect& r) { f_.check(r.x >= 0 && r.y >= 0 && r.right() <= vp_.width() && r.bottom() <= vp_.height(), "a place outside the screen"); }

    void showItem(const CustomItem& item, const AssignedValue& a, const Rect& r, const PageConfig& page, const Theme& theme,
                  const AlertEvaluator& alerts, const PeakKeeper& peaks, uint32_t now) {
        Behind behind;
        behind.color = theme.background;
        behind.covered = f_.random.oneIn(4);
        switch (item.type) {
            case CustomItemType::GMeter: {
                AssignedValue total;
                total.slot = catalog_.findKey("g_total");
                const ValueDisplay d = displayOf(total);
                GMeter meter;
                if (!meter.configure(r.w, r.h, item.look, theme, item.meter, d)) return;
                MotionPeaks most;
                paint(meter, nullptr, r, theme, [&](uint32_t later) {
                    GMeter::Reading g;
                    g.lateral = read(catalog_.findKey("g_lat"), now);
                    g.longitudinal = read(catalog_.findKey("g_lon"), now);
                    most.update(g.lateral, g.longitudinal);
                    g.total = readingOf(total, d, alerts, peaks, now);
                    g.peaks = &most;
                    return meter.update(g, behind, now + later);
                });
                return;
            }
            case CustomItemType::Graph: {
                if (a.slot < 0) return;
                const GraphPlace at = graphPlace(r.w, r.h, item.graph, item.look);
                if (!at.valid()) return;
                const ValueDisplay d = displayOf(a);
                std::vector<GraphColumn> columns(at.columns);
                std::vector<GraphLine::Edge> edges(GraphLine::edges(at.plot));
                GraphLog log;
                log.begin(columns.data(), columns.size(), uint32_t(item.graph.seconds) * 1000);
                Graph graph;
                if (!graph.configure(at, item.look, theme, item.graph, d, gradientOf(a, d), edges.data())) return;
                const int help = catalog_.findKey(item.graph.helpKey);
                paint(graph, &graph.line(), r, theme, [&](uint32_t later) {
                    for (int i = 0; i < 40; ++i) {
                        ValueReading v;
                        v.state = f_.random.oneIn(9) ? ValueState::Stale : ValueState::Fresh;
                        v.value = number();
                        log.add(v, now + later + uint32_t(i) * 50);
                    }
                    Graph::Reading g;
                    g.value = readingOf(a, d, alerts, peaks, now);
                    g.help = read(help, now);
                    return graph.update(g, log, behind);
                });
                return;
            }
            case CustomItemType::Map: {
                CorrectionMap map;
                map.begin(item.map->measures);
                map.setUnits(MixtureUnit(f_.random.below(3)), MixtureUnit(f_.random.below(3)));
                const auto display = [&](const std::string& key) {
                    AssignedValue of = namedValue(key, cfg_, catalog_);
                    return displayOf(of);
                };
                const MapMeasures& m = item.map->measures;
                MapPanel panel;
                const bool room = panel.configure(r.w, r.h, item.look, theme, *item.map, display(m.across.key), display(m.up.key), display(m.measured));
                CorrectionMap::Now in;
                const auto drive = [&](uint32_t later) {
                    for (uint32_t i = 0; i < 60; ++i) {
                        in.across = number();
                        in.up = number();
                        in.measured = number();
                        in.target = number();
                        in.trim = number();
                        in.warm = number();
                        for (uint32_t k = 0; k < 6; ++k) map.step(in, item.map->rules, now + later + i * 600 + k * 100);
                    }
                };
                if (!room) return drive(0);
                paint(panel, &panel.grid(), r, theme, [&](uint32_t later) {
                    drive(later * 1000);
                    return panel.update(map, mapPlace(m.across.points, in.across), mapPlace(m.up.points, in.up), behind);
                });
                return;
            }
            case CustomItemType::Text: shownText(item.text); return;
            case CustomItemType::Value: break;
            default: return;
        }
        if (a.slot < 0) return;
        const GaugeLook& look = item.hasLook ? item.look : cfg_.lookOf(page);
        const ValueDisplay d = displayOf(a);
        valueText(d.reading(read(a.slot, now)), d.decimals);
        if (item.bar) {  // as ValueWidget::barPixels() does
            const float min = d.number(item.barMin), max = d.number(item.barMax);
            f_.check(!(max > min) || std::isfinite((0 - min) / (max - min)), "a bar without a length");
        }
        if (!hasDial(item.style)) return;
        if (!designHasPlate(look.design)) return showDial(look, item.style, a, d, r, theme, alerts, peaks, now);

        const size_t places = designValues(look.design);
        std::vector<PlateValue> all(places);
        std::vector<AssignedValue> of(places);
        for (size_t i = 0; i < places; ++i) {
            const GaugePart* const part = i < item.parts.size() ? &item.parts[i] : nullptr;
            of[i] = i == 0 ? a : namedValue(part ? part->key : "", cfg_, catalog_);
            all[i].gauge.used = of[i].slot >= 0;
            if (!all[i].gauge.used) continue;
            all[i].display = displayOf(of[i], part);
            float middle = item.middle;
            if (std::isnan(middle)) defaultGaugeMiddle(catalog_[size_t(of[i].slot)].source, middle);
            all[i].gauge = placeOnScale(all[i].display, zonesOf(of[i], all[i].display), item.zoneLow, item.zoneHigh, middle);
            all[i].gauge.fill = part && part->color != kNoColor ? part->color : designValueColor(look.design, i);
            all[i].peakWord = of[i].screenValue < 0 ? "" : peakName(cfg_.values[size_t(of[i].screenValue)].peak);
            all[i].gradient = gradientOf(of[i], all[i].display);
        }
        const std::vector<PlateValue> kept = all;
        PlateGauge gauge;
        if (!gauge.configure(r.w, r.h, places > 1 ? WidgetStyle::Both : item.style, look, theme, all)) return;
        paint(gauge, nullptr, r, theme, [&](uint32_t later) {
            if (later > 0) feed(now);
            std::vector<PlateReading> readings(places);
            for (size_t i = 0; i < places; ++i) {
                if (kept[i].gauge.used) readings[i] = readingOf(of[i], kept[i].display, alerts, peaks, now);
            }
            return gauge.update(readings, behind);
        });
    }

    ValueGradient gradientOf(const AssignedValue& a, const ValueDisplay& d) const {
        return a.screenValue < 0 ? ValueGradient{} : cfg_.values[size_t(a.screenValue)].gradient.shown(d.shown);
    }

    // The designs that LovyanGFX draws: their shapes.
    void showDial(const GaugeLook& look, WidgetStyle style, const AssignedValue& a, const ValueDisplay& d, const Rect& r, const Theme& theme,
                  const AlertEvaluator& alerts, const PeakKeeper& peaks, uint32_t now) {
        const GaugeGeometry geo = gaugeGeometry(r.w, r.h, style, look.design, look.arc);
        if (!geo.valid()) return;
        const LookColors colors = lookColors(look, theme);
        const std::vector<GaugeZone> zones = zonesOf(a, d);
        const PlateReading reading = readingOf(a, d, alerts, peaks, now);
        const GaugeTicks ticks = designTicks(look.design, d.scale, geo.r);
        f_.check(ticks.majors <= 100, "a scale with too many lines");
        for (int i = 0; i < ticks.majors; ++i) gaugeTickText(ticks, ticks.first + i * ticks.step);
        std::vector<GaugeShape> shapes;
        dialShapes(geo, look, colors, d.scale, zones, shapes);
        valueShapes(geo, look, colors, zones, reading.meter.state == ValueState::Fresh, gaugeFraction(reading.meter.value, d.scale), ValueShapeColors{}, shapes);
        peakShapes(geo, look, colors, gaugeFraction(reading.peak.value, d.scale), theme.background, shapes);
        finite(shapes);
    }

    void finite(const std::vector<GaugeShape>& shapes) {
        for (const GaugeShape& s : shapes) {
            for (const float v : {s.r0, s.r1, s.r2, s.a0, s.a1, s.x, s.y, s.r, s.y0, s.x1, s.y1, s.t0, s.t1, s.w, s.h, s.a, s.rIn, s.size}) {
                f_.check(std::isfinite(v), "a shape without a place");
            }
        }
    }

    // As SceneWidget does it, three times: the first is all of it.
    template <class Update>
    void paint(const PlateContent& content, PlateLayer* layer, const Rect& r, const Theme& theme, Update update) {
        Picture picture(r, uint8_t(f_.random.below(4)));
        Blocks letters;
        letters.to = &picture;
        PlateScene scene;
        std::vector<GaugeShape> shapes;
        std::vector<PlacedText> texts;
        std::vector<uint32_t> used;
        content.usedColors(used);
        for (uint32_t i = 0; i < 3; ++i) {
            const bool dial = update(i * 700);
            if (i == 0) scene.begin(picture.canvas, chooseInks(0x0001, content.face(), content.track(), theme.background, used), layer);
            if (i == 0 || dial) {
                content.dial(shapes);
                finite(shapes);
                scene.setDial(shapes);
            }
            content.moving(shapes);
            finite(shapes);
            content.texts(letters, texts);
            scene.draw(shapes, texts, letters);
        }
    }

    Fuzz& f_;
    const ScreenConfig& cfg_;
    const Viewport vp_;
    ValueCatalog catalog_;
    ValueTable values_;
    std::vector<std::string> warnings_;
};

bool parse(const std::string& text, ScreenConfig& out, std::vector<std::string>& warnings, std::string& err) {
    return parseScreenConfig(text.data(), text.size(), out, warnings, err);
}

}  // namespace

void test_display_json() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parse(kFullScreen, cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(0, warnings.size(), warnings.empty() ? "" : warnings[0].c_str());

    for (Fuzz f("display.json", 600); f.next();) {
        const std::string text = f.random.oneIn(30) ? noise<std::string>(f.random, 300) : damageJson(f.random, kFullScreen);
        const char* const at = f.input(text);
        warnings.clear();
        err.clear();
        ScreenConfig got;
        if (!parseScreenConfig(at, text.size(), got, warnings, err)) {
            f.check(!err.empty(), "refused without a word");
            continue;
        }
        f.memory(100, 200000);
        f.check(!got.pages.empty() && got.pages.size() <= kMaxPages && got.activePage < got.pages.size(), "a page that is not there");
        f.check(got.maps().size() <= kMaxMaps, "more maps than there is room for");
        // Written and read again it is the same.
        const std::string written = serializeScreenConfig(got);
        ScreenConfig again;
        f.check(parse(written, again, warnings, err), "it cannot read what it wrote");
        f.check(serializeScreenConfig(again) == written, "it is another one when it is written");
        safeScreenConfig(got);
    }
}

void test_display_json_as_large_as_it_may_be() {
    constexpr size_t kMost = 96 * 1024;  // kMaxScreenJson in src/web/api_screen.cpp
    for (Fuzz f("a large display.json", 60); f.next();) {
        const std::string text = fillJson(f.random, kFullScreen, kMost);
        const char* const at = f.input(text);
        std::vector<std::string> warnings;
        std::string err;
        ScreenConfig cfg;
        if (!parseScreenConfig(at, text.size(), cfg, warnings, err)) continue;
        cfg.sources();
        f.memory(0, 800000);
    }
}

void test_display_json_on_the_screen() {
    for (Fuzz f("the pages of display.json", 60); f.next();) {
        const std::string text = f.round() == 0 ? std::string(kFullScreen) : damageJson(f.random, kFullScreen);
        const char* const at = f.input(text);
        ScreenConfig cfg;
        std::vector<std::string> warnings;
        std::string err;
        if (!parseScreenConfig(at, text.size(), cfg, warnings, err)) continue;
        Dashboard(f, cfg).show(8);
    }
}
