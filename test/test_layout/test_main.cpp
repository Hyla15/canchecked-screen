// Native tests for the layout registry, the layouts' geometry and value assignment.

#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/background.h>
#include <dashcore/custom_layout.h>
#include <dashcore/gauge_design.h>
#include <dashcore/layout.h>
#include <dashcore/nav.h>
#include <dashcore/screen_config.h>
#include <dashcore/value_catalog.h>

using namespace dash;

namespace {

struct Screen {
    const char* name;
    Viewport vp;
};

const Screen kScreens[] = {
    {"466 round", Viewport(466, 466, true)},
    {"240 round", Viewport(240, 240, true)},
    {"480x320", Viewport(480, 320, false)},
    {"320x480", Viewport(320, 480, false)},
    {"800x480", Viewport(800, 480, false)},
    {"240x240", Viewport(240, 240, false)},
};

bool insideScreen(const Viewport& vp, const Rect& r, int shift) {
    const int x0 = r.x - shift, y0 = r.y - shift, x1 = r.right() + shift, y1 = r.bottom() + shift;
    if (x0 < 0 || y0 < 0 || x1 > vp.width() || y1 > vp.height()) return false;
    if (!vp.round()) return true;
    const double rad = vp.radius();
    const int xs[2] = {x0, x1};
    const int ys[2] = {y0, y1};
    for (int x : xs) {
        for (int y : ys) {
            if (std::hypot(double(x) - vp.cx(), double(y) - vp.cy()) > rad + 0.5) return false;
        }
    }
    return true;
}

bool overlap(const Rect& a, const Rect& b) {
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

bool evenAligned(const Rect& r) { return (r.x % 2 == 0) && (r.y % 2 == 0) && (r.w % 2 == 0) && (r.h % 2 == 0); }

// All 2^n patterns of used slots.
std::vector<std::vector<bool>> usedPatterns(size_t n) {
    std::vector<std::vector<bool>> out;
    for (unsigned mask = 0; mask < (1u << n); ++mask) {
        std::vector<bool> used(n);
        for (size_t i = 0; i < n; ++i) used[i] = (mask >> i) & 1u;
        out.push_back(used);
    }
    return out;
}

ValueCatalog catalogWith(const std::vector<Channel>& channels) {
    ValueCatalog c;
    for (Channel ch : channels) {
        CatalogEntry e;
        e.source = ValueSource::ofChannel(ch);
        e.available = true;
        describeChannel(e, ch);
        c.mutableEntries().push_back(e);
    }
    return c;
}

const std::vector<Channel> kMe442Channels = {
    Channel::Rpm,     Channel::Tps,     Channel::Map,  Channel::Clt,      Channel::Iat,
    Channel::Afr,     Channel::AfrTarget, Channel::Batt, Channel::IgnAdv, Channel::OilPress,
    Channel::OilTemp, Channel::FuelPress, Channel::Egt1, Channel::Gear,   Channel::Speed,
    Channel::ProtectionFlags,
};

size_t countOf(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
    return n;
}

std::vector<std::string> assignedKeys(const std::vector<AssignedValue>& a, const ValueCatalog& c) {
    std::vector<std::string> out;
    for (const AssignedValue& v : a) out.push_back(v.slot < 0 ? "" : c[size_t(v.slot)].source.key());
    return out;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_registry_has_both_layouts() {
    std::vector<const Layout*> all = LayoutRegistry::all();
    TEST_ASSERT_EQUAL(2, all.size());
    TEST_ASSERT_EQUAL_STRING("big1small4", all[0]->meta().id);
    TEST_ASSERT_EQUAL_STRING("grid6", all[1]->meta().id);
    TEST_ASSERT_NOT_NULL(LayoutRegistry::find("grid6"));
    TEST_ASSERT_NULL(LayoutRegistry::find("nope"));
    TEST_ASSERT_EQUAL(2, LayoutRegistry::compatible(Viewport(466, 466, true)).size());
    TEST_ASSERT_EQUAL(0, LayoutRegistry::compatible(Viewport(128, 64, false)).size());

    // A page's layout on a screen: its own, else the first that fits.
    bool fallback = true;
    TEST_ASSERT_EQUAL_PTR(LayoutRegistry::find("grid6"), LayoutRegistry::forScreen("grid6", Viewport(466, 466, true), fallback));
    TEST_ASSERT_FALSE(fallback);
    TEST_ASSERT_EQUAL_PTR(LayoutRegistry::compatible(Viewport(466, 466, true)).front(),
                          LayoutRegistry::forScreen("nope", Viewport(466, 466, true), fallback));
    TEST_ASSERT_TRUE(fallback);
    TEST_ASSERT_NULL(LayoutRegistry::forScreen("grid6", Viewport(128, 64, false), fallback));
    TEST_ASSERT_TRUE(fallback);
}

// Every layout on every screen with every combination of used slots: used slots get a
// rect, unused ones none; everything is even-aligned, inside the visible area (also after
// a 2-pixel shift) and nothing overlaps.
void test_geometry_all_layouts_screens_and_patterns() {
    LayoutSettings settings;
    for (const Layout* layout : LayoutRegistry::all()) {
        const size_t n = layout->meta().slots.size();
        for (const Screen& s : kScreens) {
            if (!layout->supports(s.vp)) continue;
            for (const std::vector<bool>& used : usedPatterns(n)) {
                LayoutPlacement p = layout->arrange(s.vp, settings, used);
                std::string ctx = std::string(layout->meta().id) + " on " + s.name + " used=";
                for (bool u : used) ctx += u ? '1' : '0';

                TEST_ASSERT_EQUAL_MESSAGE(n, p.slots.size(), ctx.c_str());
                TEST_ASSERT_FALSE_MESSAGE(p.status.empty(), ctx.c_str());
                std::vector<Rect> shown = {p.status};
                for (size_t i = 0; i < n; ++i) {
                    std::string c = ctx + " slot " + std::to_string(i);
                    if (!used[i]) {
                        TEST_ASSERT_TRUE_MESSAGE(p.slots[i].empty(), c.c_str());
                        continue;
                    }
                    const Rect& r = p.slots[i];
                    TEST_ASSERT_FALSE_MESSAGE(r.empty(), c.c_str());
                    TEST_ASSERT_TRUE_MESSAGE(r.w >= 40 && r.h >= 24, c.c_str());
                    TEST_ASSERT_TRUE_MESSAGE(evenAligned(r), c.c_str());
                    TEST_ASSERT_TRUE_MESSAGE(insideScreen(s.vp, r, 2), c.c_str());
                    for (const Rect& o : shown) TEST_ASSERT_FALSE_MESSAGE(overlap(r, o), c.c_str());
                    shown.push_back(r);
                }
                TEST_ASSERT_TRUE_MESSAGE(evenAligned(p.status), ctx.c_str());
                TEST_ASSERT_TRUE_MESSAGE(insideScreen(s.vp, p.status, 2), ctx.c_str());
            }
        }
    }
}

void test_fewer_values_get_bigger_cells() {
    const Layout* grid = LayoutRegistry::find("grid6");
    Viewport vp(466, 466, true);
    LayoutSettings settings;
    auto area = [&](int count) {
        std::vector<bool> used(6, false);
        for (int i = 0; i < count; ++i) used[size_t(i)] = true;
        LayoutPlacement p = grid->arrange(vp, settings, used);
        return int(p.slots[0].w) * p.slots[0].h;
    };
    TEST_ASSERT_TRUE(area(1) > area(3));
    TEST_ASSERT_TRUE(area(3) > area(6));

    const Layout* big = LayoutRegistry::find("big1small4");
    LayoutPlacement alone = big->arrange(vp, settings, {true, false, false, false, false});
    LayoutPlacement full = big->arrange(vp, settings, {true, true, true, true, true});
    TEST_ASSERT_TRUE(alone.slots[0].h > full.slots[0].h);
}

void test_big1small4_round_proportions() {
    const Layout* big = LayoutRegistry::find("big1small4");
    LayoutPlacement p = big->arrange(Viewport(466, 466, true), LayoutSettings{},
                                     {true, true, true, true, true});
    // Big value on top, two rows of two below, status at the bottom.
    TEST_ASSERT_TRUE(p.slots[0].bottom() <= p.slots[1].y);
    TEST_ASSERT_EQUAL(p.slots[1].y, p.slots[2].y);
    TEST_ASSERT_EQUAL(p.slots[3].y, p.slots[4].y);
    TEST_ASSERT_TRUE(p.slots[1].bottom() <= p.slots[3].y);
    TEST_ASSERT_TRUE(p.slots[4].bottom() <= p.status.y);
    TEST_ASSERT_TRUE(p.slots[0].w >= 250);  // room for "8888" in a large font
}

void test_settings_are_clamped() {
    const Layout* big = LayoutRegistry::find("big1small4");
    LayoutSettings s;
    TEST_ASSERT_EQUAL_DOUBLE(7500, big->setting(s, "barMax"));
    s.set("barMax", 9000);
    TEST_ASSERT_EQUAL_DOUBLE(9000, big->setting(s, "barMax"));
    s.set("bigBar", 5);
    TEST_ASSERT_EQUAL_DOUBLE(1, big->setting(s, "bigBar"));
    s.set("barMin", 12.7);
    TEST_ASSERT_EQUAL_DOUBLE(13, big->setting(s, "barMin"));  // Int setting
}

void test_auto_assign_prefers_channels() {
    ValueCatalog catalog = catalogWith(kMe442Channels);
    ScreenConfig screen = defaultScreenConfig();
    const Layout* big = LayoutRegistry::find("big1small4");
    std::vector<std::string> keys =
        assignedKeys(assignValues(big->meta(), screen.page(), screen, catalog), catalog);
    std::vector<std::string> want = {"rpm", "clt", "afr", "batt", "oil_temp"};
    TEST_ASSERT_EQUAL(want.size(), keys.size());
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), keys[i].c_str());

    const Layout* grid = LayoutRegistry::find("grid6");
    keys = assignedKeys(assignValues(grid->meta(), screen.page(), screen, catalog), catalog);
    want = {"rpm", "clt", "afr", "batt", "oil_temp", "oil_press"};
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), keys[i].c_str());
}

// A value that came with a page from a file ("auto": false) is not on the pages that choose their values
// themselves, so those stay as they were; where someone puts it, it is shown.
void test_auto_assign_leaves_out_what_a_file_brought() {
    ValueCatalog catalog = catalogWith(kMe442Channels);
    ScreenConfig screen;
    std::vector<std::string> warnings;
    std::string err;
    const std::string json = R"({"schema":1,"values":[{"key":"clt"},{"key":"iat"},{"key":"rpm","auto":false},{"key":"afr","auto":false}],"pages":[{"layout":"big1small4"},)"
                             R"({"layout":"big1small4","assign":["rpm","afr"]}]})";
    TEST_ASSERT_TRUE(parseScreenConfig(json.data(), json.size(), screen, warnings, err));
    TEST_ASSERT_TRUE(warnings.empty());
    const Layout* big = LayoutRegistry::find("big1small4");
    std::vector<std::string> keys = assignedKeys(assignValues(big->meta(), screen.pages[0], screen, catalog), catalog);
    std::sort(keys.begin(), keys.end());
    const std::vector<std::string> want = {"", "", "", "clt", "iat"};
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), keys[i].c_str());
    keys = assignedKeys(assignValues(big->meta(), screen.pages[1], screen, catalog), catalog);
    TEST_ASSERT_EQUAL_STRING("rpm", keys[0].c_str());
    TEST_ASSERT_EQUAL_STRING("afr", keys[1].c_str());
    const std::string text = serializeScreenConfig(screen);
    TEST_ASSERT_EQUAL(2, countOf(text, "\"auto\": false"));
    TEST_ASSERT_EQUAL(0, countOf(serializeScreenConfig(defaultScreenConfig()), "\"auto\": false"));
}

// A page from a file can have its own colours and default look; the others have those of the screen.
void test_a_page_with_its_own_colours() {
    ScreenConfig screen;
    std::vector<std::string> warnings;
    std::string err;
    const std::string json =
        R"({"schema":1,"theme":{"value":"#00FF00"},"gaugeLook":{"design":"sport"},"pages":[{"layout":"grid6"},)"
        R"({"layout":"grid6","theme":{"background":"#101010","value":"#FFEE00","label":"nothing"},"gaugeLook":{"design":"ring","colors":{"fill":"#00FF00"}}},)"
        R"({"layout":"grid6","theme":5,"gaugeLook":{"design":"halves"}}]})";
    TEST_ASSERT_TRUE(parseScreenConfig(json.data(), json.size(), screen, warnings, err));
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL_STRING("page 2: theme.label is not #RRGGBB", warnings[0].c_str());
    const PageConfig &plain = screen.pages[0], &own = screen.pages[1], &odd = screen.pages[2];
    TEST_ASSERT_TRUE(!plain.theme && !plain.gaugeLook);
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, screen.themeOf(plain).value);
    TEST_ASSERT_TRUE(screen.lookOf(plain).design == GaugeDesign::Sport);
    TEST_ASSERT_EQUAL_HEX32(0xFFEE00, screen.themeOf(own).value);
    TEST_ASSERT_EQUAL_HEX32(0x101010, screen.themeOf(own).background);
    TEST_ASSERT_EQUAL_HEX32(Theme{}.label, screen.themeOf(own).label);
    TEST_ASSERT_TRUE(screen.lookOf(own).design == GaugeDesign::Ring);
    TEST_ASSERT_TRUE(!odd.theme && screen.lookOf(odd).design == GaugeDesign::Classic);  // not a design for more values
    // It is written as it was, and the others get nothing new.
    const std::string text = serializeScreenConfig(screen);
    TEST_ASSERT_EQUAL(2, countOf(text, "\"theme\""));
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_EQUAL_STRING(text.c_str(), serializeScreenConfig(back).c_str());
    TEST_ASSERT_TRUE(back.pages[2].gaugeLook.has_value());  // Classic here, whatever the screen has
}

void test_auto_assign_without_preferred_and_disabled() {
    // No AFR, no lambda; battery disabled: slots fall back to the next values in the list.
    ValueCatalog catalog = catalogWith({Channel::Rpm, Channel::Clt, Channel::Batt, Channel::OilTemp,
                                        Channel::Iat, Channel::Map});
    ScreenConfig screen = defaultScreenConfig();
    for (ScreenValue& v : screen.values) {
        if (v.key == "batt") v.enabled = false;
    }
    const Layout* big = LayoutRegistry::find("big1small4");
    std::vector<std::string> keys =
        assignedKeys(assignValues(big->meta(), screen.page(), screen, catalog), catalog);
    // big=rpm, small1=clt, small2 (afr/lambda) -> next free: iat? No: pass 2 fills in list
    // order, and oil_temp is taken by small4 in pass 1, so small2=iat, small3=map.
    std::vector<std::string> want = {"rpm", "clt", "iat", "map", "oil_temp"};
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), keys[i].c_str());
}

void test_explicit_assign() {
    ValueCatalog catalog = catalogWith(kMe442Channels);
    CatalogEntry knock;
    knock.source = ValueSource::ofSignal({774, false, "Knock_Evs_Cnt"});
    knock.available = true;
    knock.label = "Knock_Evs_Cnt";
    catalog.mutableEntries().push_back(knock);

    ScreenConfig screen = defaultScreenConfig();
    ScreenValue kv;
    kv.key = "774:Knock_Evs_Cnt";
    kv.label = "Knock";
    screen.values.push_back(kv);
    PageConfig& page = screen.page();
    page.autoAssign = false;
    page.assign = {"clt", "", "774:Knock_Evs_Cnt", "lambda"};

    const Layout* big = LayoutRegistry::find("big1small4");
    std::vector<AssignedValue> a = assignValues(big->meta(), page, screen, catalog);
    std::vector<std::string> keys = assignedKeys(a, catalog);
    std::vector<std::string> want = {"clt", "", "774:Knock_Evs_Cnt", "", ""};  // lambda unknown
    for (size_t i = 0; i < want.size(); ++i) TEST_ASSERT_EQUAL_STRING(want[i].c_str(), keys[i].c_str());

    ValueDisplay d = displayFor(a[2], screen, catalog);
    TEST_ASSERT_EQUAL_STRING("Knock", d.label.c_str());
    TEST_ASSERT_EQUAL_STRING("8888", d.sample.c_str());
}

// Its alerts are off, so a value that is off must not show either, also on a page that names it.
void test_explicit_assign_leaves_out_a_value_that_is_off() {
    ValueCatalog catalog = catalogWith(kMe442Channels);
    ScreenConfig screen = defaultScreenConfig();
    PageConfig& page = screen.page();
    page.autoAssign = false;
    page.assign = {"rpm", "oil_press", "clt"};
    const Layout* big = LayoutRegistry::find("big1small4");
    auto keys = [&] { return assignedKeys(assignValues(big->meta(), page, screen, catalog), catalog); };
    TEST_ASSERT_EQUAL_STRING("oil_press", keys()[1].c_str());
    ScreenValue* oil = nullptr;
    for (ScreenValue& v : screen.values) {
        if (v.key == "oil_press") oil = &v;
    }
    TEST_ASSERT_NOT_NULL(oil);
    oil->enabled = false;
    TEST_ASSERT_EQUAL_STRING("rpm", keys()[0].c_str());
    TEST_ASSERT_EQUAL_STRING("", keys()[1].c_str());
    TEST_ASSERT_EQUAL_STRING("clt", keys()[2].c_str());

    // The others get its room, as with a slot that is left empty.
    const Viewport vp(466, 466, true);
    const PagePlan off = planPage(*big, page, screen, catalog, vp);
    page.assign[1] = "";
    const PagePlan empty = planPage(*big, page, screen, catalog, vp);
    TEST_ASSERT_EQUAL(empty.placement.slots.size(), off.placement.slots.size());
    for (size_t i = 0; i < empty.placement.slots.size(); ++i) {
        TEST_ASSERT_EQUAL_MEMORY(&empty.placement.slots[i], &off.placement.slots[i], sizeof(Rect));
    }

    // Not in the list at all is not off: the page names it, and it has no alerts to miss.
    page.assign[1] = "oil_press";
    screen.values.erase(screen.values.begin() + (oil - screen.values.data()));
    TEST_ASSERT_EQUAL_STRING("oil_press", keys()[1].c_str());
}

void test_display_samples() {
    ValueCatalog catalog = catalogWith(kMe442Channels);
    ScreenConfig screen = defaultScreenConfig();
    auto sampleOf = [&](Channel ch) {
        AssignedValue a;
        a.slot = catalog.findChannel(ch);
        return displayFor(a, screen, catalog).sample;
    };
    TEST_ASSERT_EQUAL_STRING("8888", sampleOf(Channel::Rpm).c_str());   // 12000 capped at 4 digits
    TEST_ASSERT_EQUAL_STRING("-888", sampleOf(Channel::Clt).c_str());   // -40..150
    TEST_ASSERT_EQUAL_STRING("88.8", sampleOf(Channel::Afr).c_str());
    TEST_ASSERT_EQUAL_STRING("88.8", sampleOf(Channel::Batt).c_str());
    TEST_ASSERT_EQUAL_STRING("-88.8", sampleOf(Channel::IgnAdv).c_str());

    // Overrides from the screen config.
    for (ScreenValue& v : screen.values) {
        if (v.key == "clt") {
            v.label = "Water";
            v.unit = "C";
            v.decimals = 1;
        }
    }
    AssignedValue a;
    a.slot = catalog.findChannel(Channel::Clt);
    a.screenValue = 1;  // "clt" is second in the default list
    ValueDisplay d = displayFor(a, screen, catalog);
    TEST_ASSERT_EQUAL_STRING("Water", d.label.c_str());
    TEST_ASSERT_EQUAL_STRING("C", d.unit.c_str());
    TEST_ASSERT_EQUAL(1, d.decimals);
    TEST_ASSERT_EQUAL_STRING("-888.8", d.sample.c_str());
}

void test_screen_config_round_trip() {
    ScreenConfig cfg = defaultScreenConfig();
    cfg.values[0].label = "Toeren";
    cfg.values[1].enabled = false;
    cfg.values[2].decimals = 2;
    cfg.pages[0].settings.set("barMax", 7200);
    cfg.pages[1].autoAssign = false;
    cfg.pages[1].assign = {"rpm", "", "774:Knock_Evs_Cnt"};
    cfg.activePage = 1;
    cfg.pixelShift = false;

    std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), back, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_EQUAL(cfg.values.size(), back.values.size());
    TEST_ASSERT_EQUAL_STRING("Toeren", back.values[0].label.c_str());
    TEST_ASSERT_FALSE(back.values[1].enabled);
    TEST_ASSERT_EQUAL(2, back.values[2].decimals);
    TEST_ASSERT_EQUAL_DOUBLE(7200, back.pages[0].settings.get("barMax", 0));
    TEST_ASSERT_FALSE(back.pages[1].autoAssign);
    TEST_ASSERT_EQUAL(3, back.pages[1].assign.size());
    TEST_ASSERT_EQUAL_STRING("774:Knock_Evs_Cnt", back.pages[1].assign[2].c_str());
    TEST_ASSERT_EQUAL(1, back.activePage);
    TEST_ASSERT_FALSE(back.pixelShift);

    // Explicit keys are decoded even when they are not in the value list.
    bool found = false;
    for (const ValueSource& s : back.sources()) found = found || s.key() == "774:Knock_Evs_Cnt";
    TEST_ASSERT_TRUE(found);
}

void test_screen_config_tolerates_bad_input() {
    const std::string text =
        R"({"values":[{"key":"rpm"},{"key":"bogus"},{"key":"768:RPM","decimals":99}],
            "pages":[{"layout":"grid6","settings":{"x":true}}],"activePage":7})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err));
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL(2, cfg.values.size());
    TEST_ASSERT_EQUAL(6, cfg.values[1].decimals);
    TEST_ASSERT_EQUAL(0, cfg.activePage);
    TEST_ASSERT_EQUAL_DOUBLE(1, cfg.page().settings.get("x", 0));

    const std::string future = R"({"schema":9})";
    TEST_ASSERT_FALSE(parseScreenConfig(future.data(), future.size(), cfg, warnings, err));
}

void test_switch_layout_keeps_each_layouts_setup() {
    PageConfig page;  // big1small4, auto
    page.settings.set("barMax", 7200);
    page.switchLayout("grid6");
    TEST_ASSERT_EQUAL_STRING("grid6", page.layout.c_str());
    TEST_ASSERT_TRUE(page.autoAssign);
    TEST_ASSERT_FALSE(page.settings.has("barMax"));
    page.autoAssign = false;
    page.assign = {"clt", "rpm"};

    page.switchLayout("big1small4");
    TEST_ASSERT_EQUAL_DOUBLE(7200, page.settings.get("barMax", 0));
    TEST_ASSERT_TRUE(page.autoAssign);
    TEST_ASSERT_EQUAL(1, page.saved.size());

    page.switchLayout("grid6");
    TEST_ASSERT_FALSE(page.autoAssign);
    TEST_ASSERT_EQUAL(2, page.assign.size());
    TEST_ASSERT_EQUAL_STRING("clt", page.assign[0].c_str());
    TEST_ASSERT_EQUAL(1, page.saved.size());  // only big1small4 is saved, never the current one
    TEST_ASSERT_EQUAL_STRING("big1small4", page.saved[0].layout.c_str());

    page.switchLayout("grid6");  // no-op
    TEST_ASSERT_EQUAL(1, page.saved.size());
}

void test_screen_config_saved_theme_refresh_round_trip() {
    ScreenConfig cfg = defaultScreenConfig();
    cfg.pages[0].settings.set("barMax", 6800);
    cfg.pages[0].switchLayout("grid6");
    cfg.pages[0].autoAssign = false;
    cfg.pages[0].assign = {"rpm", "190:Saved_Only"};
    cfg.pages[0].switchLayout("big1small4");  // grid6 with its assignment is now saved
    cfg.refresh = 3;
    cfg.theme.value = 0x12AB34;
    cfg.theme.background = 0x000010;

    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), back, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_EQUAL(3, back.refresh);
    TEST_ASSERT_EQUAL_HEX32(0x12AB34, back.theme.value);
    TEST_ASSERT_EQUAL_HEX32(0x000010, back.theme.background);
    TEST_ASSERT_EQUAL_HEX32(0x808080, back.theme.label);
    TEST_ASSERT_EQUAL_DOUBLE(6800, back.pages[0].settings.get("barMax", 0));
    TEST_ASSERT_EQUAL(1, back.pages[0].saved.size());
    back.pages[0].switchLayout("grid6");
    TEST_ASSERT_FALSE(back.pages[0].autoAssign);
    TEST_ASSERT_EQUAL_STRING("190:Saved_Only", back.pages[0].assign[1].c_str());

    // A saved (inactive) layout's values are not decoded.
    bool found = false;
    for (const ValueSource& src : cfg.sources()) found = found || src.key() == "190:Saved_Only";
    TEST_ASSERT_FALSE(found);
}

void test_screen_config_new_fields_tolerant() {
    const std::string text =
        R"({"refresh":42,"theme":{"value":"#FFF","label":"#00ff00","unit":7},
            "pages":[{"layout":"grid6","saved":{"grid6":{"assign":["x"]},"big1small4":{"assign":"auto"}}},
                     {},{},{},{},{},{},{},{"layout":"grid6"}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(kRefreshMax, cfg.refresh);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, cfg.theme.value);  // "#FFF" rejected, default kept
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, cfg.theme.label);
    TEST_ASSERT_EQUAL(kMaxPages, cfg.pages.size());
    TEST_ASSERT_EQUAL(1, cfg.pages[0].saved.size());  // the current layout is never "saved"
    TEST_ASSERT_EQUAL_STRING("big1small4", cfg.pages[0].saved[0].layout.c_str());
    TEST_ASSERT_EQUAL_STRING("big1small4", cfg.pages[1].layout.c_str());
    TEST_ASSERT_EQUAL(3, warnings.size());  // two colours, too many pages
}

// Gauges: a style per layout slot (kept per layout when switching), per custom item, a
// scale per value and the needle colour; all optional, and missing means as before.
void test_styles_scales_needle_round_trip() {
    ScreenConfig cfg = defaultScreenConfig();
    cfg.pages[0].styles = {WidgetStyle::Both, WidgetStyle::Number, WidgetStyle::Gauge, WidgetStyle::Number};
    cfg.values[0].hasGaugeMax = true;
    cfg.values[0].gaugeMax = 9000;
    cfg.values[1].hasGaugeMin = true;
    cfg.values[1].gaugeMin = 50;
    cfg.theme.needle = 0x00FF00;

    const std::string text = serializeScreenConfig(cfg);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, text.find(R"("both",)"));
    ScreenConfig back;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), back, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_EQUAL(3, back.pages[0].styles.size());  // the trailing number is left out
    TEST_ASSERT_TRUE(back.pages[0].styleOf(0) == WidgetStyle::Both);
    TEST_ASSERT_TRUE(back.pages[0].styleOf(1) == WidgetStyle::Number);
    TEST_ASSERT_TRUE(back.pages[0].styleOf(2) == WidgetStyle::Gauge);
    TEST_ASSERT_TRUE(back.pages[0].styleOf(7) == WidgetStyle::Number);
    TEST_ASSERT_TRUE(back.pages[1].styles.empty());
    TEST_ASSERT_TRUE(back.values[0].hasGaugeMax);
    TEST_ASSERT_FALSE(back.values[0].hasGaugeMin);
    TEST_ASSERT_EQUAL_FLOAT(9000, back.values[0].gaugeMax);
    TEST_ASSERT_EQUAL_FLOAT(50, back.values[1].gaugeMin);
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, back.theme.needle);
    TEST_ASSERT_EQUAL_STRING(text.c_str(), serializeScreenConfig(back).c_str());

    // Defaults: no "styles", no gauge scale; the needle colour is part of the theme.
    const std::string def = serializeScreenConfig(defaultScreenConfig());
    TEST_ASSERT_EQUAL(std::string::npos, def.find("\"styles\""));
    TEST_ASSERT_EQUAL(std::string::npos, def.find("gaugeM"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, def.find(R"("needle": "#FF4A1C")"));

    // Each layout keeps its own styles on a page.
    PageConfig page;
    page.styles = {WidgetStyle::Gauge};
    page.switchLayout("grid6");
    TEST_ASSERT_TRUE(page.styles.empty());
    page.styles = {WidgetStyle::Number, WidgetStyle::Both};
    page.switchLayout("big1small4");
    TEST_ASSERT_TRUE(page.styleOf(0) == WidgetStyle::Gauge);
    page.switchLayout("grid6");
    TEST_ASSERT_TRUE(page.styleOf(1) == WidgetStyle::Both);

    // Unknown styles draw as numbers; a scale that ends below its start is dropped.
    const std::string odd =
        R"({"values":[{"key":"rpm","gaugeMin":5000,"gaugeMax":1000},{"key":"clt","gaugeMax":"x"}],
            "pages":[{"layout":"grid6","styles":["dial","gauge",7],
                      "saved":{"big1small4":{"assign":"auto","styles":["both"]}}}]})";
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(odd.data(), odd.size(), back, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_FALSE(back.values[0].hasGaugeMin || back.values[0].hasGaugeMax);
    TEST_ASSERT_FALSE(back.values[1].hasGaugeMax);
    TEST_ASSERT_EQUAL(2, back.pages[0].styles.size());
    TEST_ASSERT_TRUE(back.pages[0].styleOf(0) == WidgetStyle::Number);
    TEST_ASSERT_TRUE(back.pages[0].styleOf(1) == WidgetStyle::Gauge);
    back.pages[0].switchLayout("big1small4");
    TEST_ASSERT_TRUE(back.pages[0].styleOf(0) == WidgetStyle::Both);

    // The scale reaches the widgets through displayFor().
    ValueCatalog catalog = catalogWith(kMe442Channels);
    AssignedValue a;
    a.slot = catalog.findChannel(Channel::Rpm);
    a.screenValue = 0;
    TEST_ASSERT_EQUAL_FLOAT(9000, displayFor(a, cfg, catalog).scale.max);
    a.screenValue = -1;
    TEST_ASSERT_EQUAL_FLOAT(8000, displayFor(a, cfg, catalog).scale.max);
}

// --- Custom pages ---------------------------------------------------------------------

const char* const kCustomScreen = R"({
  "values": [{"key":"rpm"},{"key":"clt","label":"Water"}],
  "pages": [
    {"layout":"custom","assign":"auto","settings":{},
     "custom":{"mode":"free","w":466,"h":466,"items":[
       {"type":"value","key":"rpm","x":60,"y":80,"w":346,"h":150,"big":true,"bar":true,"barMin":0,"barMax":7000},
       {"type":"value","key":"772:CLT","x":100,"y":200,"w":120,"h":80,"style":"gauge"},
       {"type":"status","x":180,"y":400,"w":106,"h":24},
       {"type":"clock","x":150,"y":20,"w":166,"h":56,"seconds":true,"hour12":false}]}},
    {"layout":"grid6","custom":{"mode":"easy","w":466,"h":466,"items":[{"type":"value","key":"773:Speed","x":0,"y":0,"w":80,"h":80}]}}
  ]})";

void test_custom_page_round_trip() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(kCustomScreen, std::strlen(kCustomScreen), cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(0, warnings.size());
    const PageConfig& p = cfg.pages[0];
    TEST_ASSERT_TRUE(p.isCustom());
    TEST_ASSERT_TRUE(p.custom.freeMode);
    TEST_ASSERT_EQUAL(466, p.custom.width);
    TEST_ASSERT_EQUAL(4, p.custom.items.size());
    TEST_ASSERT_TRUE(p.custom.items[0].big);
    TEST_ASSERT_TRUE(p.custom.items[0].bar);
    TEST_ASSERT_EQUAL_FLOAT(7000.0f, p.custom.items[0].barMax);
    TEST_ASSERT_EQUAL(346, p.custom.items[0].rect.w);
    TEST_ASSERT_TRUE(p.custom.items[0].style == WidgetStyle::Number);
    TEST_ASSERT_TRUE(p.custom.items[1].style == WidgetStyle::Gauge);
    TEST_ASSERT_TRUE(p.custom.items[2].type == CustomItemType::Status);
    TEST_ASSERT_TRUE(p.custom.items[3].type == CustomItemType::Clock);
    TEST_ASSERT_TRUE(p.custom.items[3].seconds);
    TEST_ASSERT_FALSE(p.custom.items[3].hour12);
    TEST_ASSERT_FALSE(cfg.pages[1].custom.freeMode);  // kept while grid6 is used

    // Written and read again: the same.
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig again;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), again, warnings, err));
    TEST_ASSERT_EQUAL(2, again.pages.size());
    for (size_t pg = 0; pg < 2; ++pg) {
        TEST_ASSERT_EQUAL(cfg.pages[pg].custom.items.size(), again.pages[pg].custom.items.size());
        for (size_t i = 0; i < cfg.pages[pg].custom.items.size(); ++i) {
            TEST_ASSERT_TRUE(cfg.pages[pg].custom.items[i] == again.pages[pg].custom.items[i]);
        }
        TEST_ASSERT_EQUAL(cfg.pages[pg].custom.freeMode, again.pages[pg].custom.freeMode);
    }
    TEST_ASSERT_EQUAL_STRING(text.c_str(), serializeScreenConfig(again).c_str());
    TEST_ASSERT_EQUAL(1, countOf(text, "\"style\""));  // only where it is not a number

    // Values of the custom page are decoded; those of a custom layout not in use are not.
    bool clt = false, speed = false;
    for (const ValueSource& s : cfg.sources()) {
        clt = clt || s.key() == "772:CLT";
        speed = speed || s.key() == "773:Speed";
    }
    TEST_ASSERT_TRUE(clt);
    TEST_ASSERT_FALSE(speed);

    // Switching away and back keeps the items.
    cfg.pages[0].switchLayout("grid6");
    cfg.pages[0].switchLayout(kCustomLayoutId);
    TEST_ASSERT_EQUAL(4, cfg.pages[0].custom.items.size());

    // A page without "custom" writes none.
    ScreenConfig def = defaultScreenConfig();
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(def).find("\"custom\""));
}

void test_custom_page_tolerant() {
    std::string items;
    for (int i = 0; i < 14; ++i) {
        items += std::string(i ? "," : "") + R"({"type":"value","key":"rpm","x":0,"y":0,"w":40,"h":40,"big":1,"bar":0})";
    }
    const std::string text = std::string(R"({"pages":[{"layout":"custom","custom":{"mode":"weird","w":-3,"items":[)") +
        R"({"type":"gauge","x":0,"y":0,"w":40,"h":40},)" +
        R"({"type":"value","x":0,"y":0,"w":40,"h":40},)" +
        R"({"type":"value","key":"rpm","x":0,"y":0,"w":10,"h":40},)" +
        R"({"type":"status","x":0,"y":0,"w":40,"h":20},)" +
        R"({"type":"status","x":0,"y":0,"w":40,"h":20},)" +
        R"({"type":"clock","x":0,"y":0,"w":40,"h":20,"hour12":1},)" +
        R"({"type":"clock","x":0,"y":0,"w":40,"h":20},)" + items + "]}}]}";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), err.c_str());
    const CustomLayout& c = cfg.pages[0].custom;
    TEST_ASSERT_FALSE(c.freeMode);
    TEST_ASSERT_FALSE(c.isSet());
    TEST_ASSERT_EQUAL(kMaxCustomItems, c.items.size());
    TEST_ASSERT_TRUE(c.items[0].type == CustomItemType::Status);
    TEST_ASSERT_TRUE(c.items[1].type == CustomItemType::Clock);  // the second clock is ignored
    TEST_ASSERT_TRUE(c.items[1].hour12);
    TEST_ASSERT_TRUE(c.items[2].big);  // 1 and 0 as true and false
    TEST_ASSERT_FALSE(c.items[2].bar);
    TEST_ASSERT_EQUAL(2, warnings.size());  // too many items; 5 ignored
}

void test_custom_arrange() {
    CustomLayout c;
    c.width = 466;
    c.height = 466;
    auto add = [&](int16_t x, int16_t y, int16_t w, int16_t h) {
        CustomItem it;
        it.key = "rpm";
        it.rect = Rect{x, y, w, h};
        c.items.push_back(it);
    };
    add(0, 0, 101, 51);       // clipped by the margin, even-aligned
    add(61, 81, 100, 50);     // odd position: aligned inward
    add(500, 500, 40, 40);    // outside the screen
    add(440, 200, 40, 40);    // partly outside: clipped
    std::vector<Rect> r = arrangeCustom(c, Viewport(466, 466, true), 2);
    TEST_ASSERT_EQUAL(4, r.size());
    TEST_ASSERT_EQUAL(2, r[0].x);
    TEST_ASSERT_EQUAL(2, r[0].y);
    TEST_ASSERT_EQUAL(98, r[0].w);
    TEST_ASSERT_EQUAL(48, r[0].h);
    TEST_ASSERT_EQUAL(62, r[1].x);
    TEST_ASSERT_EQUAL(82, r[1].y);
    TEST_ASSERT_EQUAL(98, r[1].w);
    TEST_ASSERT_TRUE(r[2].empty());
    TEST_ASSERT_EQUAL(464, r[3].right());
    for (const Rect& x : r) {
        if (x.empty()) continue;
        TEST_ASSERT_EQUAL(0, x.x & 1);
        TEST_ASSERT_EQUAL(0, x.y & 1);
        TEST_ASSERT_EQUAL(0, x.w & 1);
        TEST_ASSERT_EQUAL(0, x.h & 1);
    }

    // Scaled to another screen.
    std::vector<Rect> half = arrangeCustom(c, Viewport(233, 233, true), 0);
    TEST_ASSERT_EQUAL(32, half[1].x);  // 61 / 2 = 30.5 -> 31, aligned inward
    TEST_ASSERT_EQUAL(42, half[1].y);  // 81 / 2 = 40.5 -> 41, aligned inward
}

// Dividing lines: along their longer side, as thick as the shorter one.
void test_custom_lines_round_trip() {
    const std::string text = R"({"pages":[{"layout":"custom","custom":{"mode":"easy","w":466,"h":466,"items":[
        {"type":"line","x":40,"y":232,"w":386,"h":2,"color":"#ff8800"},
        {"type":"line","x":230,"y":60,"w":7,"h":300},
        {"type":"line","x":10,"y":20,"w":300,"h":90,"color":"red"},
        {"type":"line","x":10,"y":20,"w":60,"h":-4,"color":"#123456"},
        {"type":"line","x":10,"y":20,"w":12,"h":4},
        {"type":"value","key":"rpm","x":0,"y":0,"w":80,"h":80}]}}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(1, warnings.size());  // the one that is too short
    const std::vector<CustomItem>& items = cfg.pages[0].custom.items;
    TEST_ASSERT_EQUAL(5, items.size());
    const struct {
        int16_t w, h;
        uint32_t color;
    } expected[] = {{386, 2, 0xFF8800}, {8, 300, kLineDefaultColor}, {300, 20, kLineDefaultColor}, {60, 2, 0x123456}};
    for (size_t i = 0; i < 4; ++i) {
        TEST_ASSERT_TRUE(items[i].type == CustomItemType::Line);
        TEST_ASSERT_EQUAL(expected[i].w, items[i].rect.w);
        TEST_ASSERT_EQUAL(expected[i].h, items[i].rect.h);
        TEST_ASSERT_EQUAL_HEX32(expected[i].color, items[i].color);
    }
    const std::string written = serializeScreenConfig(cfg);
    TEST_ASSERT_EQUAL(4, countOf(written, "\"line\""));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, written.find("\"#FF8800\""));
    ScreenConfig again;
    warnings.clear();
    TEST_ASSERT_TRUE(parseScreenConfig(written.data(), written.size(), again, warnings, err));
    TEST_ASSERT_TRUE(warnings.empty());
    for (size_t i = 0; i < items.size(); ++i) TEST_ASSERT_TRUE(items[i] == again.pages[0].custom.items[i]);
    // A line is not a value: it is assigned nothing, and the profile decodes nothing for it.
    const auto a = assignCustom(cfg.pages[0].custom, cfg, catalogWith({Channel::Rpm}));
    TEST_ASSERT_EQUAL(5, a.size());
    TEST_ASSERT_EQUAL(-1, a[0].slot);
    TEST_ASSERT_TRUE(a[4].slot >= 0);
}

// Twelve items and twelve lines, whatever order they are in.
void test_custom_lines_have_room_of_their_own() {
    std::string items;
    for (int i = 0; i < 15; ++i) {
        items += std::string(i ? "," : "") + R"({"type":"line","x":0,"y":10,"w":100,"h":4},)" +
                 R"({"type":"value","key":"rpm","x":0,"y":0,"w":40,"h":40})";
    }
    const std::string text = R"({"pages":[{"layout":"custom","custom":{"w":466,"h":466,"items":[)" + items + "]}}]}";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err));
    size_t lines = 0;
    for (const CustomItem& it : cfg.pages[0].custom.items) lines += it.type == CustomItemType::Line;
    TEST_ASSERT_EQUAL(kMaxCustomLines, lines);
    TEST_ASSERT_EQUAL(kMaxCustomLines + kMaxCustomItems, cfg.pages[0].custom.items.size());
    TEST_ASSERT_EQUAL(1, warnings.size());
}

void test_custom_arrange_lines() {
    CustomLayout c;
    c.width = 466;
    c.height = 466;
    const auto placed = [&](Rect r, const Viewport& vp, int16_t margin = 2) {
        CustomItem it;
        it.type = CustomItemType::Line;
        it.rect = r;
        c.items.assign(1, it);
        return arrangeCustom(c, vp, margin)[0];
    };
    const auto check = [](const Rect& want, const Rect& got) {
        TEST_ASSERT_EQUAL(want.x, got.x);
        TEST_ASSERT_EQUAL(want.y, got.y);
        TEST_ASSERT_EQUAL(want.w, got.w);
        TEST_ASSERT_EQUAL(want.h, got.h);
    };
    const Viewport vp(466, 466, true);
    // Where the editor put it (even places and sizes), of every thickness, either way.
    for (int16_t t = kLineMinThickness; t <= kLineMaxThickness; t = int16_t(t + 2)) {
        for (const int16_t at : {100, 102, 232}) {
            check(Rect{40, at, 386, t}, placed(Rect{40, at, 386, t}, vp));
            check(Rect{at, 40, t, 386}, placed(Rect{at, 40, t, 386}, vp));
        }
    }
    check(Rect{2, 232, 462, 2}, placed(Rect{0, 232, 466, 2}, vp));       // its ends are cut off for the pixel shift
    check(Rect{42, 232, 98, 4}, placed(Rect{41, 232, 100, 3}, vp));      // odd: an even place, never too thin
    check(Rect{40, 2, 100, 2}, placed(Rect{40, 0, 100, 2}, vp));         // on the edge: just within it
    check(Rect{460, 40, 4, 100}, placed(Rect{464, 40, 4, 100}, vp));
    TEST_ASSERT_TRUE(placed(Rect{40, 500, 100, 4}, vp).empty());         // beside the screen
    TEST_ASSERT_TRUE(placed(Rect{-90, 100, 94, 4}, vp).empty());         // nothing left of it
    // On a screen of another size: as thick as it was.
    check(Rect{20, 114, 192, 6}, placed(Rect{40, 230, 386, 6}, Viewport(233, 233, true), 0));
    for (int16_t y = -30; y < 500; ++y) {
        for (const int16_t t : {2, 4, 5, 20}) {
            const Rect r = placed(Rect{40, y, 300, t}, vp);
            if (r.empty()) continue;
            TEST_ASSERT_TRUE(r.y >= 2 && r.bottom() <= 464 && ((r.x | r.y | r.w | r.h) & 1) == 0);
        }
    }
}

// Where the label of a number goes: per slot of a layout and per item, only written when not in
// the middle.
void test_label_aligns_round_trip() {
    ScreenConfig cfg = defaultScreenConfig();
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("labelAlign"));
    cfg.pages[0].labelAligns = {LabelAlign::Center, LabelAlign::Left, LabelAlign::Right, LabelAlign::Center};
    cfg.pages[0].switchLayout("grid6");  // each layout its own
    TEST_ASSERT_TRUE(cfg.pages[0].labelAligns.empty());
    cfg.pages[0].labelAligns = {LabelAlign::Right};
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(warnings.empty());
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(0) == LabelAlign::Right);
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(5) == LabelAlign::Center);
    back.pages[0].switchLayout("big1small4");
    TEST_ASSERT_EQUAL(3, back.pages[0].labelAligns.size());  // without the default at the end
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(1) == LabelAlign::Left);
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(2) == LabelAlign::Right);

    const std::string custom = R"({"pages":[{"layout":"custom","labelAligns":["top",5,"left"],"custom":{"items":[
        {"type":"value","key":"rpm","x":0,"y":0,"w":80,"h":80,"labelAlign":"left"},
        {"type":"value","key":"clt","x":0,"y":0,"w":80,"h":80,"labelAlign":"under"}]}}]})";
    TEST_ASSERT_TRUE(parseScreenConfig(custom.data(), custom.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(0) == LabelAlign::Center);
    TEST_ASSERT_TRUE(back.pages[0].labelAlignOf(2) == LabelAlign::Left);
    TEST_ASSERT_TRUE(back.pages[0].custom.items[0].labelAlign == LabelAlign::Left);
    TEST_ASSERT_TRUE(back.pages[0].custom.items[1].labelAlign == LabelAlign::Center);
    TEST_ASSERT_EQUAL(1, countOf(serializeScreenConfig(back), "\"labelAlign\""));
}

void test_custom_assign() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(kCustomScreen, std::strlen(kCustomScreen), cfg, warnings, err));
    ValueCatalog catalog = catalogWith({Channel::Rpm, Channel::Clt});
    const auto a = assignCustom(cfg.pages[0].custom, cfg, catalog);
    TEST_ASSERT_EQUAL(4, a.size());
    TEST_ASSERT_EQUAL(catalog.findKey("rpm"), a[0].slot);
    TEST_ASSERT_EQUAL(0, a[0].screenValue);
    TEST_ASSERT_EQUAL(-1, a[1].slot);         // not in this catalog
    TEST_ASSERT_EQUAL(-1, a[1].screenValue);  // not in the value list
    TEST_ASSERT_EQUAL(-1, a[2].slot);         // status line
    TEST_ASSERT_EQUAL(-1, a[3].slot);         // clock
}

void test_custom_assign_leaves_out_a_value_that_is_off() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(kCustomScreen, std::strlen(kCustomScreen), cfg, warnings, err));
    const ValueCatalog catalog = catalogWith({Channel::Rpm, Channel::Clt});
    cfg.pages[0].custom.items[1].key = "clt";
    cfg.values[0].enabled = false;
    const auto a = assignCustom(cfg.pages[0].custom, cfg, catalog);
    TEST_ASSERT_EQUAL(4, a.size());
    TEST_ASSERT_EQUAL(-1, a[0].slot);
    TEST_ASSERT_EQUAL(catalog.findKey("clt"), a[1].slot);
    TEST_ASSERT_EQUAL(1, a[1].screenValue);
}

void test_refresh_levels_and_colors() {
    TEST_ASSERT_EQUAL_UINT32(0, refreshIntervalMs(kRefreshMax));
    TEST_ASSERT_EQUAL_UINT32(0, refreshIntervalMs(200));
    for (uint8_t l = 1; l <= kRefreshMax; ++l) {
        TEST_ASSERT_TRUE(refreshIntervalMs(l) < refreshIntervalMs(uint8_t(l - 1)));
    }
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, toRgb565(0xFFFFFF));
    TEST_ASSERT_EQUAL_HEX16(0x8410, toRgb565(0x808080));  // the phase-2 label grey
    TEST_ASSERT_EQUAL_HEX16(0xBDF7, toRgb565(0xBDBDBD));
    TEST_ASSERT_EQUAL_HEX16(0xF800, toRgb565(0xFF0000));
    TEST_ASSERT_EQUAL_HEX16(0x07E0, toRgb565(0x00FF00));
}

void test_nav_actions_and_pages() {
    NavAction a;
    TEST_ASSERT_TRUE(navActionFromName("Left", a));
    TEST_ASSERT_EQUAL(int(NavAction::Left), int(a));
    TEST_ASSERT_TRUE(navActionFromName("click", a));
    TEST_ASSERT_EQUAL_STRING("click", navActionName(a));
    TEST_ASSERT_FALSE(navActionFromName("leftx", a));
    TEST_ASSERT_FALSE(navActionFromName(nullptr, a));
    TEST_ASSERT_EQUAL(1, pageAfter(NavAction::Right, 0, 3));
    TEST_ASSERT_EQUAL(0, pageAfter(NavAction::Right, 2, 3));
    TEST_ASSERT_EQUAL(2, pageAfter(NavAction::Left, 0, 3));
    TEST_ASSERT_EQUAL(1, pageAfter(NavAction::Up, 1, 3));
    TEST_ASSERT_EQUAL(0, pageAfter(NavAction::Right, 0, 1));
    TEST_ASSERT_EQUAL(0, pageAfter(NavAction::Left, 5, 0));
}

// A swipe while the settings are written waits, and the next one counts on from it.
void test_a_swipe_waits_until_the_page_can_be_shown() {
    PageWish wish;
    TEST_ASSERT_FALSE(wish.waits() || wish.tooLate(100000));
    const uint32_t t = 0xFFFFFF00u;  // also when the clock begins again
    wish.ask(2, t);
    TEST_ASSERT_TRUE(wish.waits() && wish.page() == 2);
    TEST_ASSERT_FALSE(wish.tooLate(t + 1000));
    wish.ask(pageAfter(NavAction::Right, wish.page(), 5), t + 1000);
    TEST_ASSERT_EQUAL(3, wish.page());
    TEST_ASSERT_FALSE(wish.tooLate(t + 1000 + PageWish::kWaitMs - 1));
    TEST_ASSERT_TRUE(wish.tooLate(t + 1000 + PageWish::kWaitMs));
    TEST_ASSERT_FALSE(wish.waits() || wish.tooLate(t + 9000));
    wish.ask(1, t);
    wish.shown();
    TEST_ASSERT_FALSE(wish.waits());
}

// The corners of a round screen are left out; every pixel inside the circle is kept.
void test_visible_part() {
    const Viewport round(466, 466, true);
    const Rect all = round.visiblePart(Rect{0, 0, 466, 466});
    TEST_ASSERT_EQUAL(466, all.w);
    TEST_ASSERT_EQUAL(466, all.h);
    TEST_ASSERT_TRUE(round.visiblePart(Rect{0, 0, 30, 30}).empty());
    for (int16_t y = 0; y < 466; y = int16_t(y + 16)) {
        const Rect row{0, y, 466, int16_t(std::min(16, 466 - y))};
        const Rect seen = round.visiblePart(row);
        TEST_ASSERT_EQUAL(y, seen.y);
        TEST_ASSERT_EQUAL(row.h, seen.h);
        TEST_ASSERT_TRUE(seen.x % 2 == 0 && seen.w % 2 == 0);
        TEST_ASSERT_TRUE(seen.x >= 0 && seen.right() <= 466);
        for (int py = row.y; py < row.bottom(); ++py) {
            for (int px = 0; px < 466; ++px) {
                const bool inside = std::hypot(px + 0.5 - 233, py + 0.5 - 233) <= 233;
                if (inside) TEST_ASSERT_TRUE(px >= seen.x && px < seen.right());
            }
        }
    }
    TEST_ASSERT_TRUE(round.visiblePart(Rect{0, 0, 466, 16}).w < 200);

    const Rect r = Viewport(480, 320, false).visiblePart(Rect{470, 0, 20, 10});
    TEST_ASSERT_EQUAL(470, r.x);
    TEST_ASSERT_EQUAL(10, r.w);  // a rectangular screen: only what sticks out is cut off
}

// A sprite created with the panel's orientation (w/h swapped for odd rotations) and
// drawn with the screen's rotation must land, pixel for pixel, where the rotated screen
// expects it when pushed unrotated to rotateToPanel(rect).
void test_rotate_to_panel_matches_sprite_rotation() {
    const int16_t sizes[][2] = {{466, 466}, {480, 320}, {320, 480}};
    const Rect rects[] = {{0, 0, 10, 4}, {98, 50, 270, 168}, {20, 224, 210, 78}, {6, 2, 2, 2}};
    for (const auto& s : sizes) {
        for (uint8_t rot = 0; rot < 4; ++rot) {
            const int16_t logicalW = (rot & 1) ? s[1] : s[0];
            const int16_t logicalH = (rot & 1) ? s[0] : s[1];
            for (const Rect& r : rects) {
                if (r.x + r.w > logicalW || r.y + r.h > logicalH) continue;
                const Rect pr = rotateToPanel(r, rot, s[0], s[1]);
                TEST_ASSERT_TRUE(pr.x >= 0 && pr.y >= 0);
                TEST_ASSERT_TRUE(pr.x + pr.w <= s[0] && pr.y + pr.h <= s[1]);
                TEST_ASSERT_EQUAL_INT(int(r.w) * r.h, int(pr.w) * pr.h);
                TEST_ASSERT_EQUAL_INT((rot & 1) ? r.h : r.w, pr.w);
                // Even in, even out (the AMOLED window needs even x/y/w/h).
                if (r.x % 2 == 0 && r.y % 2 == 0 && r.w % 2 == 0 && r.h % 2 == 0) {
                    TEST_ASSERT_EQUAL_INT(0, pr.x % 2);
                    TEST_ASSERT_EQUAL_INT(0, pr.y % 2);
                }
                for (int16_t y = 0; y < r.h; y = int16_t(y + (r.h > 8 ? r.h / 4 : 1))) {
                    for (int16_t x = 0; x < r.w; x = int16_t(x + (r.w > 8 ? r.w / 4 : 1))) {
                        int16_t sx, sy, px, py;
                        // Inside the sprite (its own panel size is pr.w x pr.h).
                        rotatePointToPanel(x, y, rot, pr.w, pr.h, sx, sy);
                        // On the whole screen.
                        rotatePointToPanel(int16_t(r.x + x), int16_t(r.y + y), rot, s[0], s[1], px, py);
                        TEST_ASSERT_EQUAL_INT(px, pr.x + sx);
                        TEST_ASSERT_EQUAL_INT(py, pr.y + sy);
                        int16_t lx, ly;
                        rotatePointFromPanel(px, py, rot, s[0], s[1], lx, ly);
                        TEST_ASSERT_EQUAL_INT(r.x + x, lx);
                        TEST_ASSERT_EQUAL_INT(r.y + y, ly);
                        float mx, my;  // the middle of that pixel
                        rotatePlaceToPanel(r.x + x + 0.5f, r.y + y + 0.5f, rot, s[0], s[1], mx, my);
                        TEST_ASSERT_EQUAL_FLOAT(px + 0.5f, mx);
                        TEST_ASSERT_EQUAL_FLOAT(py + 0.5f, my);
                    }
                }
            }
        }
    }
    // Rotation 1 on the round 466 screen: logical top-left goes to the panel's top-right.
    int16_t px, py;
    rotatePointToPanel(0, 0, 1, 466, 466, px, py);
    TEST_ASSERT_EQUAL_INT(465, px);
    TEST_ASSERT_EQUAL_INT(0, py);
}

void test_alert_rules_round_trip_and_tolerance() {
    const char* json = R"({"schema":1,"values":[
        {"key":"clt","alerts":[
            {"when":"above","limit":105,"style":"number","color":"#FFA500"},
            {"when":"above","limit":110.5,"style":"flash","color":"#ff0000"},
            {"when":"below","limit":-5,"style":"background"},
            {"limit":1},
            {"when":"above","limit":1,"style":"number","color":"red"}]}],
        "pages":[{"layout":"grid6","assign":"auto"}]})";
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(dash::parseScreenConfig(json, strlen(json), cfg, warnings, err));
    const auto& a = cfg.values[0].alerts;
    TEST_ASSERT_EQUAL(4, int(a.size()));  // the one without a style is dropped
    TEST_ASSERT_TRUE(a[0].when == dash::AlertWhen::Above);
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, a[0].color);
    TEST_ASSERT_TRUE(a[1].style == dash::AlertStyle::Flash);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 110.5f, a[1].limit);
    TEST_ASSERT_TRUE(a[2].when == dash::AlertWhen::Below);
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, a[2].color);  // default colour
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, a[3].color);  // "red" is refused, default kept
    TEST_ASSERT_EQUAL(2, int(warnings.size()));

    const std::string text = dash::serializeScreenConfig(cfg);
    dash::ScreenConfig back;
    warnings.clear();
    TEST_ASSERT_TRUE(dash::parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_EQUAL(0, int(warnings.size()));
    TEST_ASSERT_EQUAL(4, int(back.values[0].alerts.size()));
    TEST_ASSERT_TRUE(back.values[0].alerts[2].style == dash::AlertStyle::Background);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -5.0f, back.values[0].alerts[2].limit);
    TEST_ASSERT_EQUAL_STRING(text.c_str(), dash::serializeScreenConfig(back).c_str());
}

static dash::AlertRule rule(dash::AlertWhen when, float limit, dash::AlertStyle style, uint32_t color) {
    dash::AlertRule r;
    r.when = when;
    r.limit = limit;
    r.style = style;
    r.color = color;
    return r;
}

// An evaluator with the channels it looks at; their slot is their place in the list.
struct AlertBench {
    explicit AlertBench(const std::vector<Channel>& channels) : catalog(catalogWith(channels)), table(channels.size()) {}
    // A new reading, and the rules checked.
    void at(size_t slot, float value, uint32_t nowMs) {
        table.set(slot, value, nowMs);
        ev.update(table, nowMs, kStaleMs);
    }
    bool active(size_t index = 0) const { return ev.state(index).active; }

    static constexpr uint32_t kStaleMs = 500;
    ValueCatalog catalog;
    ValueTable table;
    AlertEvaluator ev;
};

void test_alert_evaluator() {
    std::vector<dash::ScreenValue> values(3);
    values[0].key = "clt";
    values[0].alerts = {rule(dash::AlertWhen::Above, 105, dash::AlertStyle::Number, 0xFFA500),
                        rule(dash::AlertWhen::Above, 110, dash::AlertStyle::Flash, 0xFF0000),
                        rule(dash::AlertWhen::Below, 10, dash::AlertStyle::Background, 0x0000FF)};
    values[1].key = "batt";
    values[1].enabled = false;  // a value that is off never alerts
    values[1].alerts = {rule(dash::AlertWhen::Below, 12, dash::AlertStyle::Flash, 0x00FF00)};
    values[2].key = "afr";
    AlertBench bench({Channel::Clt, Channel::Batt, Channel::Afr});
    AlertEvaluator& ev = bench.ev;
    ev.configure(values, bench.catalog);

    bench.at(0, 90, 0);
    TEST_ASSERT_FALSE(ev.state(0).active);
    bench.at(0, 106, 100);
    TEST_ASSERT_TRUE(ev.state(0).active);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Number);
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, ev.state(0).color);
    uint32_t color = 0;
    TEST_ASSERT_FALSE(ev.flash(color));

    bench.at(0, 111, 200);  // both active: the flash wins
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Flash);
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, color);

    bench.at(0, 107, 300);  // below the flash limit: the flash is held for a second
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Flash);
    bench.at(0, 100, 200 + dash::kAlertHoldMs);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Number);  // the number rule held longer
    bench.at(0, 100, 100 + dash::kAlertHoldMs + 400);
    TEST_ASSERT_FALSE(ev.state(0).active);

    bench.at(0, 115, 5000);
    bench.table.clear(0);
    ev.update(bench.table, 5050, AlertBench::kStaleMs);  // missing data ends the alert at once
    TEST_ASSERT_FALSE(ev.state(0).active);
    TEST_ASSERT_FALSE(ev.flash(color));

    bench.at(0, 5, 6000);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Background);
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, ev.state(0).color);

    bench.at(1, 11, 6000);
    TEST_ASSERT_FALSE(ev.state(1).active);
    TEST_ASSERT_TRUE(dash::flashOn(0));
    TEST_ASSERT_FALSE(dash::flashOn(dash::kFlashHalfPeriodMs));
}

// "Oil pressure too low, but only with the engine running."
void test_alert_with_a_condition() {
    std::vector<ScreenValue> values(1);
    values[0].key = "oil_press";
    values[0].alerts = {rule(AlertWhen::Below, 100, AlertStyle::Flash, 0xFF0000)};
    values[0].alerts[0].onlyIf = {"rpm", AlertWhen::Above, 500};
    constexpr size_t kOil = 0, kRpm = 1;
    AlertBench bench({Channel::OilPress, Channel::Rpm});
    bench.ev.configure(values, bench.catalog);

    bench.at(kOil, 0, 0);  // no RPM yet: not known, so no alert
    TEST_ASSERT_FALSE(bench.active());
    bench.at(kRpm, 0, 100);  // ignition on, engine off
    TEST_ASSERT_FALSE(bench.active());
    bench.at(kRpm, 500, 200);  // "above" is at or above
    TEST_ASSERT_TRUE(bench.active());
    bench.at(kRpm, 499, 300);  // held for a second, as without a condition
    bench.at(kOil, 0, 300);
    TEST_ASSERT_TRUE(bench.active());
    bench.at(kRpm, 0, 200 + kAlertHoldMs);
    TEST_ASSERT_FALSE(bench.active());
    bench.at(kOil, 300, 1300);  // enough pressure: the condition alone is no alert
    bench.at(kRpm, 3000, 1300);
    TEST_ASSERT_FALSE(bench.active());

    // The RPM does not come any more: it counts as not known, not as its last value.
    bench.at(kOil, 0, 1400);
    TEST_ASSERT_TRUE(bench.active());
    for (uint32_t t = 1500; t <= 1400 + ValueTable::kMaxStaleAfterMs + kAlertHoldMs + 100; t += 100) bench.at(kOil, 0, t);
    TEST_ASSERT_FALSE(bench.active());

    // Below, and a value the profile does not have.
    values[0].alerts[0].onlyIf = {"rpm", AlertWhen::Below, 500};
    bench.ev.configure(values, bench.catalog);
    bench.at(kOil, 0, 10000);
    bench.at(kRpm, 400, 10000);
    TEST_ASSERT_TRUE(bench.active());
    values[0].alerts[0].onlyIf.key = "tps";
    bench.ev.configure(values, bench.catalog);
    bench.at(kOil, 0, 10100);
    TEST_ASSERT_FALSE(bench.active());
}

// "Too lean, for at least two seconds."
void test_alert_that_must_last() {
    std::vector<ScreenValue> values(1);
    values[0].key = "afr";
    values[0].alerts = {rule(AlertWhen::Above, 15, AlertStyle::Flash, 0xFF0000)};
    values[0].alerts[0].forMs = 2000;
    values[0].alerts[0].onlyIf = {"tps", AlertWhen::Above, 80};
    constexpr size_t kAfr = 0, kTps = 1;
    AlertBench bench({Channel::Afr, Channel::Tps});
    bench.ev.configure(values, bench.catalog);
    const auto at = [&](uint32_t t, float afr, float tps) {
        bench.table.set(kTps, tps, t);
        bench.at(kAfr, afr, t);
        return bench.active();
    };
    TEST_ASSERT_FALSE(at(1000, 16, 100));
    TEST_ASSERT_FALSE(at(2900, 16, 100));
    TEST_ASSERT_FALSE(at(2950, 14, 100));  // fine again in time
    TEST_ASSERT_FALSE(at(3100, 16, 100));  // counts from the start again
    TEST_ASSERT_FALSE(at(4500, 16, 20));   // the condition must last as long
    TEST_ASSERT_FALSE(at(4600, 16, 100));
    bench.ev.configure(values, bench.catalog);  // another page: keeps counting
    TEST_ASSERT_FALSE(at(6599, 16, 100));
    TEST_ASSERT_TRUE(at(6600, 16, 100));
    TEST_ASSERT_TRUE(at(7000, 14, 100));   // held for a second
    TEST_ASSERT_TRUE(at(7100, 16, 100));   // still on: no new wait
    TEST_ASSERT_TRUE(at(8000, 14, 100));
    TEST_ASSERT_FALSE(at(8100, 14, 100));
    TEST_ASSERT_FALSE(at(8200, 16, 100));  // over: waits again
}

// An alert of a value that is not on the page that is up.
void test_alert_off_the_page() {
    std::vector<ScreenValue> values(4);
    values[0].key = "clt";
    values[0].alerts = {rule(AlertWhen::Above, 105, AlertStyle::Number, 0xFFA500)};
    values[1].key = "oil_press";
    values[1].alerts = {rule(AlertWhen::Below, 100, AlertStyle::Flash, 0xFF0000)};
    values[1].alerts[0].text = "OIL PRESSURE";
    values[2].key = "batt";
    values[2].alerts = {rule(AlertWhen::Below, 12, AlertStyle::Number, 0x00FF00),
                        rule(AlertWhen::Below, 11, AlertStyle::Flash, 0x0000FF)};
    values[2].alerts[1].otherPages = false;
    values[2].alerts[1].text = "ONLY HERE";
    values[3].key = "protection_flags";
    values[3].alerts = {rule(AlertWhen::Bit, 0, AlertStyle::Background, 0x123456)};
    values[3].alerts[0].bit = 2;
    constexpr size_t kClt = 0, kOil = 1, kBatt = 2, kProt = 3;
    AlertBench bench({Channel::Clt, Channel::OilPress, Channel::Batt, Channel::ProtectionFlags});
    AlertEvaluator& ev = bench.ev;
    ev.configure(values, bench.catalog);
    ev.setPage({kClt, 9});  // 9: no such value
    TEST_ASSERT_EQUAL(-1, ev.offPage());

    bench.at(kClt, 110, 100);  // on the page: it shows there
    TEST_ASSERT_TRUE(bench.active(kClt));
    TEST_ASSERT_EQUAL(-1, ev.offPage());

    // Only its milder alert is for every page; the flash is for the pages with the battery.
    bench.at(kBatt, 10, 200);
    TEST_ASSERT_EQUAL(kBatt, ev.offPage());
    TEST_ASSERT_TRUE(ev.state(kBatt).style == AlertStyle::Number);
    TEST_ASSERT_NULL(ev.state(kBatt).text);
    uint32_t color = 0;
    TEST_ASSERT_FALSE(ev.flash(color));
    TEST_ASSERT_EQUAL(0, ev.acknowledge());  // a click does not stop what nobody sees

    // The most severe style first, then the order of the list.
    bench.at(kProt, 4, 300);
    TEST_ASSERT_EQUAL(kProt, ev.offPage());
    TEST_ASSERT_EQUAL(2, ev.state(kProt).bit);
    TEST_ASSERT_EQUAL(-1, ev.state(kBatt).bit);
    bench.at(kOil, 0, 400);
    TEST_ASSERT_EQUAL(kOil, ev.offPage());
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL(1, ev.acknowledge());  // it stops flashing, and stays
    TEST_ASSERT_FALSE(ev.flash(color));
    TEST_ASSERT_EQUAL(kOil, ev.offPage());
    TEST_ASSERT_EQUAL_STRING("OIL PRESSURE", ev.state(kOil).text);

    // The page with the battery and the oil pressure: nothing is missing but the bits.
    ev.setPage({kOil, kBatt});
    TEST_ASSERT_EQUAL(kProt, ev.offPage());
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, color);
    TEST_ASSERT_EQUAL_STRING("ONLY HERE", ev.state(kBatt).text);
}

// "Show it for ten seconds at most."
void test_alert_that_shows_for_a_time() {
    std::vector<ScreenValue> values(1);
    values[0].key = "clt";
    values[0].alerts = {rule(AlertWhen::Above, 100, AlertStyle::Number, 0xFFA500),
                        rule(AlertWhen::Above, 105, AlertStyle::Flash, 0xFF0000)};
    values[0].alerts[1].showMs = 10000;
    AlertBench bench({Channel::Clt});
    bench.ev.configure(values, bench.catalog);
    const auto flashes = [&](uint32_t t, float clt) {
        bench.at(0, clt, t);
        return bench.ev.state(0).style == AlertStyle::Flash && bench.active();
    };
    TEST_ASSERT_TRUE(flashes(1000, 110));
    TEST_ASSERT_TRUE(flashes(10999, 110));
    TEST_ASSERT_FALSE(flashes(11000, 110));  // its time is up, while it is still true
    TEST_ASSERT_TRUE(bench.active());        // the other one has no limit
    bench.ev.configure(values, bench.catalog);
    TEST_ASSERT_FALSE(flashes(12000, 110));  // not again on another page
    TEST_ASSERT_FALSE(flashes(12100, 104));  // around the limit: still the same alert
    TEST_ASSERT_FALSE(flashes(12200, 110));
    TEST_ASSERT_FALSE(flashes(12300, 104));
    TEST_ASSERT_FALSE(flashes(13300, 104));  // over
    TEST_ASSERT_TRUE(flashes(13400, 110));   // a new one shows again
    TEST_ASSERT_TRUE(flashes(23399, 110));
    TEST_ASSERT_FALSE(flashes(23400, 110));

    // Only for the pages with this value: the time starts when such a page is up.
    values[0].alerts = {values[0].alerts[1]};
    values[0].alerts[0].otherPages = false;
    bench.ev.configure(values, bench.catalog);
    TEST_ASSERT_FALSE(flashes(30000, 110));
    TEST_ASSERT_FALSE(flashes(60000, 110));
    bench.ev.setPage({0});
    TEST_ASSERT_TRUE(flashes(60100, 110));
    TEST_ASSERT_TRUE(flashes(70099, 110));
    TEST_ASSERT_FALSE(flashes(70100, 110));
}

// "Once it is on, keep it on for a minute", also when the value is back sooner.
void test_alert_that_stays_for_a_time() {
    std::vector<ScreenValue> values(1);
    values[0].key = "rpm";
    values[0].alerts = {rule(AlertWhen::Above, 900, AlertStyle::Number, 0x000000)};
    values[0].alerts[0].keepMs = 60000;
    AlertBench bench({Channel::Rpm});
    bench.ev.configure(values, bench.catalog);
    bench.at(0, 899, 0);
    TEST_ASSERT_FALSE(bench.active());
    bench.at(0, 950, 1000);  // at once
    TEST_ASSERT_TRUE(bench.active());
    bench.at(0, 800, 5000);
    TEST_ASSERT_TRUE(bench.active());
    bench.at(0, 950, 30000);  // again: the minute does not start again
    bench.at(0, 800, 60999);
    TEST_ASSERT_TRUE(bench.active());
    bench.at(0, 800, 61000);
    TEST_ASSERT_FALSE(bench.active());

    bench.at(0, 950, 70000);  // longer than a minute: as long as it lasts, and the usual second
    bench.at(0, 950, 140000);
    bench.at(0, 800, 140000 + kAlertHoldMs - 1);
    TEST_ASSERT_TRUE(bench.active());
    bench.at(0, 800, 140000 + kAlertHoldMs);
    TEST_ASSERT_FALSE(bench.active());

    bench.at(0, 950, 150000);  // without data it ends, as any alert
    bench.table.clear(0);
    bench.ev.update(bench.table, 150100, AlertBench::kStaleMs);
    TEST_ASSERT_FALSE(bench.active());

    values[0].alerts[0].showMs = 10000;  // both: "at most" wins
    bench.ev.configure(values, bench.catalog);
    bench.ev.setPage({0});
    bench.at(0, 950, 200000);
    TEST_ASSERT_TRUE(bench.active());
    bench.at(0, 800, 210000);
    TEST_ASSERT_FALSE(bench.active());
}

// The whole screen in a colour, as long as the alert is on.
void test_alert_over_the_whole_screen() {
    std::vector<ScreenValue> values(2);
    values[0].key = "clt";
    values[0].alerts = {rule(AlertWhen::Above, 100, AlertStyle::Background, 0x00FF00),
                        rule(AlertWhen::Above, 105, AlertStyle::Screen, 0xFFA500)};
    values[1].key = "batt";
    values[1].alerts = {rule(AlertWhen::Below, 12, AlertStyle::Flash, 0xFF0000)};
    AlertBench bench({Channel::Clt, Channel::Batt});
    bench.ev.configure(values, bench.catalog);
    bench.ev.setPage({1});
    uint32_t color = 0;
    bench.at(0, 101, 0);
    TEST_ASSERT_FALSE(bench.ev.wholeScreen(color));
    bench.at(0, 110, 100);
    TEST_ASSERT_TRUE(bench.ev.state(0).style == AlertStyle::Screen);  // stronger than the background
    TEST_ASSERT_TRUE(bench.ev.wholeScreen(color));
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, color);
    TEST_ASSERT_FALSE(bench.ev.flash(color));
    TEST_ASSERT_EQUAL(0, bench.ev.offPage());  // and the strip says which value it is
    bench.at(1, 11, 100);  // one that flashes goes over it
    TEST_ASSERT_TRUE(bench.ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, color);
    TEST_ASSERT_TRUE(bench.ev.wholeScreen(color));
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, color);
    TEST_ASSERT_EQUAL(2, bench.ev.acknowledge());  // a click: the screen is the page's again
    TEST_ASSERT_FALSE(bench.ev.wholeScreen(color));
    TEST_ASSERT_FALSE(bench.ev.flash(color));
    TEST_ASSERT_TRUE(bench.ev.state(0).style == AlertStyle::Background);
}

// "The screen flashes red and the number turns purple": two alerts of one value.
void test_alerts_of_one_value_together() {
    constexpr uint32_t kRed = 0xFF0000, kPurple = 0xD400FF, kWhite = 0xFFFFFF;
    const AlertRule flash = rule(AlertWhen::Above, 900, AlertStyle::Flash, kRed);
    const AlertRule number = rule(AlertWhen::Above, 900, AlertStyle::Number, kPurple);
    for (const auto& rules : {std::vector<AlertRule>{flash, number}, std::vector<AlertRule>{number, flash}}) {
        std::vector<ScreenValue> values(1);
        values[0].key = "rpm";
        values[0].alerts = rules;
        AlertBench bench({Channel::Rpm});
        bench.ev.configure(values, bench.catalog);
        bench.at(0, 899, 0);
        uint32_t color = 0;
        TEST_ASSERT_FALSE(bench.ev.flash(color));
        TEST_ASSERT_EQUAL_HEX32(kWhite, valueColors(bench.ev.state(0), kWhite, Behind{}).number);
        bench.at(0, 950, 100);
        TEST_ASSERT_TRUE(bench.ev.flash(color));
        TEST_ASSERT_EQUAL_HEX32(kRed, color);
        for (const Behind& b : {Behind{}, coveredBy(kRed)}) {  // between the flashes, and in them
            TEST_ASSERT_EQUAL_HEX32(kPurple, valueColors(bench.ev.state(0), kWhite, b).number);
        }
        TEST_ASSERT_EQUAL_HEX32(kRed, bench.ev.state(0).color);  // the strip has one colour: the strongest

        // A click: no flashing, and the number in its colour still shows the alert.
        TEST_ASSERT_EQUAL(1, bench.ev.acknowledge());
        TEST_ASSERT_FALSE(bench.ev.flash(color));
        const ValueColors c = valueColors(bench.ev.state(0), kWhite, Behind{});
        TEST_ASSERT_EQUAL_HEX32(kPurple, c.number);
        TEST_ASSERT_FALSE(c.filled);
    }

    // All four kinds, each with its own limit; of two of the same kind the last one counts.
    std::vector<ScreenValue> values(1);
    values[0].key = "clt";
    values[0].alerts = {rule(AlertWhen::Above, 100, AlertStyle::Number, 0x000001),
                        rule(AlertWhen::Above, 105, AlertStyle::Background, 0x000002),
                        rule(AlertWhen::Above, 110, AlertStyle::Screen, 0x000003),
                        rule(AlertWhen::Above, 115, AlertStyle::Number, 0x000004)};
    AlertBench bench({Channel::Clt});
    bench.ev.configure(values, bench.catalog);
    const auto shows = [&](AlertStyle s) { return bench.ev.state(0)[s]; };
    bench.at(0, 111, 0);
    TEST_ASSERT_EQUAL_HEX32(0x000001, shows(AlertStyle::Number));
    TEST_ASSERT_EQUAL_HEX32(0x000002, shows(AlertStyle::Background));
    TEST_ASSERT_EQUAL_HEX32(0x000003, shows(AlertStyle::Screen));
    TEST_ASSERT_EQUAL_HEX32(kNoColor, shows(AlertStyle::Flash));
    bench.at(0, 116, 100);
    TEST_ASSERT_EQUAL_HEX32(0x000004, shows(AlertStyle::Number));
}

// An alert's colour is taken as it was chosen, whatever the page's background is.
void test_alert_colors() {
    constexpr uint32_t kBlack = 0x000000, kWhite = 0xFFFFFF, kRed = 0xFF0000;
    const auto alert = [](AlertStyle style, uint32_t color) {
        AlertState a;
        a.active = true;
        a.colors[size_t(style)] = color;
        return a;
    };
    const uint32_t colors[] = {kBlack, 0x202020, 0x808080, kWhite, kRed, 0x00FF00, 0x0000FF, 0xFFFF00, 0x400000};
    for (uint32_t page : colors) {
        Behind behind;
        behind.color = page;
        for (uint32_t rgb : colors) {
            for (bool onFace : {false, true}) {
                const ValueColors c = valueColors(alert(AlertStyle::Number, rgb), kRed, behind, onFace);
                TEST_ASSERT_EQUAL_HEX32(rgb, c.number);
                TEST_ASSERT_FALSE(c.filled);
                TEST_ASSERT_EQUAL_HEX32(kNoColor, c.alertBehind);
            }
            // One or the other: an alert that takes the screen leaves the number as it is, between
            // the flashes and in them.
            for (AlertStyle style : {AlertStyle::Screen, AlertStyle::Flash}) {
                for (const Behind& b : {behind, coveredBy(rgb)}) {
                    const ValueColors c = valueColors(alert(style, rgb), kRed, b);
                    TEST_ASSERT_EQUAL_HEX32(valueColors(AlertState{}, kRed, b).number, c.number);
                    if (standsOut(kRed, b.color)) TEST_ASSERT_EQUAL_HEX32(kRed, c.number);
                    TEST_ASSERT_FALSE(c.filled);
                }
            }
            ValueColors c = valueColors(alert(AlertStyle::Background, rgb), kRed, behind);
            TEST_ASSERT_TRUE(c.filled);
            TEST_ASSERT_EQUAL_HEX32(rgb, c.fill);
            TEST_ASSERT_EQUAL_HEX32(rgb, c.alertBehind);
            TEST_ASSERT_TRUE(standsOut(c.number, rgb));  // also a red number on red

            // The whole screen: the numbers without an alert of their own can still be read.
            const Behind covered = coveredBy(rgb);
            TEST_ASSERT_EQUAL_HEX32(rgb, covered.color);
            c = valueColors(AlertState{}, kRed, covered);
            TEST_ASSERT_FALSE(c.filled);
            TEST_ASSERT_TRUE(standsOut(c.number, rgb));
            TEST_ASSERT_EQUAL_HEX32(rgb, c.alertBehind);
            TEST_ASSERT_EQUAL_HEX32(kBlack, valueColors(alert(AlertStyle::Number, kBlack), kRed, covered).number);

            for (const Behind& b : {behind, covered}) {
                c = stripColors(rgb, b);
                TEST_ASSERT_TRUE(standsOut(c.fill, b.color));  // a bar from edge to edge
                TEST_ASSERT_TRUE(standsOut(c.number, c.fill));
            }
        }
    }
    // Two of one value: a block behind the number, and the number in a colour of its own.
    AlertState both = alert(AlertStyle::Background, kRed);
    both.colors[size_t(AlertStyle::Number)] = 0xD400FF;
    const Behind black;
    TEST_ASSERT_EQUAL_HEX32(kRed, valueColors(both, kWhite, black).fill);
    TEST_ASSERT_EQUAL_HEX32(0xD400FF, valueColors(both, kWhite, black).number);
    TEST_ASSERT_EQUAL_HEX32(0x101010, valueColors(AlertState{}, 0x101010, black).number);  // without an alert
    // The digits of a dial lie on its own face, whatever is around it.
    TEST_ASSERT_EQUAL_HEX32(kWhite, valueColors(AlertState{}, kWhite, coveredBy(kWhite), true).number);

    for (uint32_t v = 0; v <= 0xFFFF; ++v) TEST_ASSERT_EQUAL(v, toRgb565(toRgb888(uint16_t(v))));

    // The see-through colour is never one that is drawn in: a black number on a dark GIF.
    TEST_ASSERT_EQUAL_HEX16(0x0001, unusedNear(0x0000, {kBlack, kWhite}));
    const uint16_t dark = unusedNear(0x0001, {kBlack, kWhite});
    TEST_ASSERT_TRUE(dark != 0x0000 && dark != 0x0001);
    TEST_ASSERT_FALSE(standsOut(toRgb888(dark), kBlack));
}

void test_alert_strip() {
    for (const Viewport& vp : {Viewport(466, 466, true), Viewport(240, 240, true), Viewport(480, 320, false)}) {
        const Rect r = alertStripRect(vp);
        TEST_ASSERT_EQUAL(0, (r.x | r.y | r.w | r.h) & 1);
        TEST_ASSERT_TRUE(r.y > vp.cy());  // the largest value stays free
        TEST_ASSERT_TRUE(vp.bandPx(r.y, r.h, 10).w > vp.width() * 6 / 10);  // room for the text
        // The status line stays free, also when the pixel shift moves it up.
        const Layout* layout = LayoutRegistry::find("grid6");
        TEST_ASSERT_NOT_NULL(layout);
        const Rect status = layout->arrange(vp, {}, std::vector<bool>(6, true)).status;
        TEST_ASSERT_FALSE(intersects(r, offsetRect(status, 0, -2)));
    }
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColorOn(0xFF0000));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColorOn(0x0000FF));
    TEST_ASSERT_EQUAL_HEX32(0x000000, textColorOn(0xFFA500));
    TEST_ASSERT_EQUAL_HEX32(0x000000, textColorOn(0xFFFF00));

    ValueReading r;
    TEST_ASSERT_EQUAL_STRING("--", valueText(r, 1).c_str());
    r.state = ValueState::Fresh;
    r.value = 0.84f;
    TEST_ASSERT_EQUAL_STRING("0.8", valueText(r, 1).c_str());
    r.value = -0.04f;
    TEST_ASSERT_EQUAL_STRING("0.0", valueText(r, 1).c_str());
    r.value = -12.6f;
    TEST_ASSERT_EQUAL_STRING("-13", valueText(r, 0).c_str());
    r.value = 1e9f;
    TEST_ASSERT_EQUAL_STRING("1000000000.0000", valueText(r, 4).c_str());
    TEST_ASSERT_EQUAL_STRING("1e+09", valueText(r, 6).c_str());  // never the first part of a number
    r.state = ValueState::Stale;
    TEST_ASSERT_EQUAL_STRING("--", valueText(r, 0).c_str());
}

void test_alert_choices_in_the_file() {
    const char* json = R"({"values":[{"key":"clt","alerts":[
        {"limit":100,"style":"number"},
        {"limit":101,"style":"screen","showMs":10000,"otherPages":false},
        {"limit":102,"style":"number","showMs":9999999,"keepMs":9999999,"otherPages":true},
        {"limit":103,"style":"number","showMs":"x","keepMs":60000,"otherPages":"no"}]}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(json, std::strlen(json), cfg, warnings, err));
    const auto& a = cfg.values[0].alerts;
    TEST_ASSERT_EQUAL(4, a.size());
    const uint32_t showMs[] = {0, 10000, kMaxAlertShowMs, 0};
    const uint32_t keepMs[] = {0, 0, kMaxAlertShowMs, 60000};
    for (size_t i = 0; i < 4; ++i) {
        TEST_ASSERT_EQUAL(showMs[i], a[i].showMs);
        TEST_ASSERT_EQUAL(keepMs[i], a[i].keepMs);
        TEST_ASSERT_TRUE(a[i].style == (i == 1 ? AlertStyle::Screen : AlertStyle::Number));
        TEST_ASSERT_EQUAL(i != 1, a[i].otherPages);
    }
    const std::string text = serializeScreenConfig(cfg);
    TEST_ASSERT_EQUAL(1, countOf(text, "\"otherPages\": false"));
    TEST_ASSERT_EQUAL(1, countOf(text, "\"otherPages\""));
    TEST_ASSERT_EQUAL(2, countOf(text, "\"showMs\""));
    TEST_ASSERT_EQUAL(2, countOf(text, "\"keepMs\""));
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.values[0].alerts == a);
}

void test_alert_condition_in_the_file() {
    const char* json = R"({"values":[{"key":"oil_press","alerts":[
        {"when":"below","limit":100,"style":"flash","if":{"key":"768:RPM","when":"above","limit":1500.5},"forMs":1500},
        {"when":"below","limit":90,"style":"flash","if":{"key":"clt","limit":60},"forMs":999999},
        {"when":"below","limit":80,"style":"flash","if":{"key":"rpm"},"forMs":-5},
        {"when":"below","limit":70,"style":"flash","if":{"key":"rpm","when":"bit","limit":1},"forMs":"x"}]}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(json, std::strlen(json), cfg, warnings, err));
    const auto& a = cfg.values[0].alerts;
    TEST_ASSERT_EQUAL(4, a.size());
    TEST_ASSERT_EQUAL_STRING("768:RPM", a[0].onlyIf.key.c_str());
    TEST_ASSERT_TRUE(a[0].onlyIf.when == AlertWhen::Above);
    TEST_ASSERT_EQUAL_FLOAT(1500.5f, a[0].onlyIf.limit);
    TEST_ASSERT_EQUAL(1500, a[0].forMs);
    TEST_ASSERT_TRUE(a[1].onlyIf.when == AlertWhen::Above);
    TEST_ASSERT_EQUAL(kMaxAlertForMs, a[1].forMs);
    // A condition that cannot be read: the alert works without it, and the file says so.
    for (size_t i : {2, 3}) {
        TEST_ASSERT_TRUE(a[i].onlyIf.key.empty());
        TEST_ASSERT_EQUAL(0, a[i].forMs);
    }
    TEST_ASSERT_EQUAL(2, warnings.size());
    TEST_ASSERT_EQUAL_STRING("display.json: the condition of an alert of oil_press is not complete; the alert works without it",
                             warnings[0].c_str());

    // What a condition looks at is decoded, also when no page shows it.
    const std::vector<ValueSource> sources = cfg.sources();
    TEST_ASSERT_TRUE(std::any_of(sources.begin(), sources.end(), [](const ValueSource& s) { return s.key() == "768:RPM"; }));

    const std::string text = serializeScreenConfig(cfg);
    TEST_ASSERT_EQUAL(2, countOf(text, "\"if\""));
    TEST_ASSERT_EQUAL(2, countOf(text, "\"forMs\""));
    ScreenConfig back;
    warnings.clear();
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_TRUE(back.values[0].alerts == a);
}

void test_alert_bits_text_and_acknowledge() {
    const char* json = R"({"schema":1,"values":[
        {"key":"protection_flags","alerts":[
            {"when":"bit","bit":1,"style":"flash","color":"#FF0000","text":"OIL PRESSURE"},
            {"when":"bit","bit":0,"style":"background","text":"An alert text that is far too long"},
            {"when":"bit","bit":32,"style":"number"},
            {"when":"bit","style":"number"}]}],
        "pages":[{"layout":"grid6","assign":"auto"}]})";
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(dash::parseScreenConfig(json, strlen(json), cfg, warnings, err));
    const auto& a = cfg.values[0].alerts;
    TEST_ASSERT_EQUAL(2, int(a.size()));  // bit 32 and a missing bit are refused
    TEST_ASSERT_EQUAL(2, int(warnings.size()));
    TEST_ASSERT_TRUE(a[0].when == dash::AlertWhen::Bit);
    TEST_ASSERT_EQUAL(1, a[0].bit);
    TEST_ASSERT_EQUAL_STRING("OIL PRESSURE", a[0].text.c_str());
    TEST_ASSERT_EQUAL(int(dash::kMaxAlertText), int(a[1].text.size()));
    const std::string text = dash::serializeScreenConfig(cfg);
    TEST_ASSERT_TRUE(text.find("\"bit\": 1") != std::string::npos);
    TEST_ASSERT_TRUE(text.find("\"limit\"") == std::string::npos);  // bit rules have no limit
    dash::ScreenConfig back;
    TEST_ASSERT_TRUE(dash::parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.values[0].alerts[0] == a[0]);

    AlertBench bench({Channel::ProtectionFlags});
    AlertEvaluator& ev = bench.ev;
    ev.configure(cfg.values, bench.catalog);
    bench.at(0, 4, 0);  // bit 2 only: no rule
    TEST_ASSERT_FALSE(ev.state(0).active);
    bench.at(0, 3, 100);  // bits 0 and 1
    dash::AlertState s = ev.state(0);
    TEST_ASSERT_TRUE(s.style == dash::AlertStyle::Flash);
    TEST_ASSERT_EQUAL_STRING("OIL PRESSURE", s.text);
    uint32_t color = 0;
    TEST_ASSERT_TRUE(ev.flash(color));

    TEST_ASSERT_EQUAL(1, int(ev.acknowledge()));
    s = ev.state(0);
    TEST_ASSERT_TRUE(s.active);
    TEST_ASSERT_TRUE(s.acknowledged);
    TEST_ASSERT_TRUE(s.style == dash::AlertStyle::Background);
    TEST_ASSERT_FALSE(ev.flash(color));
    ev.configure(cfg.values, bench.catalog);  // same rules (page switch, pixel shift): stays acknowledged
    bench.at(0, 3, 200);
    TEST_ASSERT_FALSE(ev.flash(color));

    bench.at(0, 1, 300);                       // bit 1 gone, held
    bench.at(0, 1, 300 + dash::kAlertHoldMs);  // ended: the acknowledgement too
    TEST_ASSERT_EQUAL_STRING(a[1].text.c_str(), ev.state(0).text);
    bench.at(0, 2, 3000);  // again: flashes again
    TEST_ASSERT_TRUE(ev.flash(color));
    bench.at(0, -2, 3100);  // negative values have no bits
    bench.at(0, -2, 3100 + dash::kAlertHoldMs);
    TEST_ASSERT_FALSE(ev.state(0).active);

    cfg.values[0].alerts[0].color = 0x00FF00;  // a changed rule starts fresh
    bench.at(0, 2, 5000);
    ev.acknowledge();
    ev.configure(cfg.values, bench.catalog);
    bench.at(0, 2, 5100);
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, color);
}

// --- Gauge designs and page backgrounds -------------------------------------------------

const char* const kDesignScreen = R"({
  "values": [{"key":"rpm"}],
  "gaugeLook": {"design":"vintage","arc":240,"minorTicks":false,"needle":"thin","colors":{"needle":"#112233","face":"#EEE4CC"}},
  "stillWhileDriving": {"enabled":true,"speed":25,"rpm":99999},
  "pages": [
    {"layout":"custom","background":{"type":"gif","file":"2","darken":35,"animal":"cat"},
     "custom":{"mode":"free","w":466,"h":466,"items":[
       {"type":"value","key":"rpm","x":60,"y":80,"w":300,"h":300,"style":"both",
        "look":{"design":"ring","band":"thick","scaleNumbers":false,"colors":{"fill":"#FFB000","face":"none"}}},
       {"type":"value","key":"rpm","x":0,"y":0,"w":100,"h":100,"style":"gauge","look":{"design":"classic"}}]}},
    {"layout":"grid6","background":{"animal":"monkey","animalSize":5}},
    {"layout":"grid6","background":{"type":"picture","file":4,"darken":500,"animalSize":2}},
    {"layout":"grid6","background":{"type":"hologram","animal":"dragon"}},
    {"layout":"grid6","background":{"animal":"raccoon","animalSize":-3}}
  ]})";

void test_designs_and_backgrounds_round_trip() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(kDesignScreen, std::strlen(kDesignScreen), cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(2, warnings.size());  // the hologram and the dragon

    // The default look; colours equal to the design's defaults are not kept.
    TEST_ASSERT_TRUE(cfg.gaugeLook.design == GaugeDesign::Vintage);
    TEST_ASSERT_TRUE(cfg.gaugeLook.arc == GaugeArc::A240);
    TEST_ASSERT_FALSE(cfg.gaugeLook.minorTicks);
    TEST_ASSERT_TRUE(cfg.gaugeLook.needle == GaugeThickness::Thin);
    TEST_ASSERT_TRUE(cfg.gaugeLook.hasOwn(LookRole::Needle));
    TEST_ASSERT_FALSE(cfg.gaugeLook.hasOwn(LookRole::Face));  // #EEE4CC is Vintage's own
    TEST_ASSERT_EQUAL_HEX32(0x112233, cfg.gaugeLook.colors[size_t(LookRole::Needle)]);
    TEST_ASSERT_TRUE(cfg.stillWhileDriving.enabled);
    TEST_ASSERT_EQUAL(25, cfg.stillWhileDriving.speed);
    TEST_ASSERT_EQUAL(kStillRpmMax, cfg.stillWhileDriving.rpm);  // clamped

    // An item's own look; "look": {"design":"classic"} is kept: the item does not follow the
    // default look.
    const CustomItem& ring = cfg.pages[0].custom.items[0];
    TEST_ASSERT_TRUE(ring.hasLook);
    TEST_ASSERT_TRUE(ring.look.design == GaugeDesign::Ring);
    TEST_ASSERT_TRUE(ring.look.band == GaugeThickness::Thick);
    TEST_ASSERT_FALSE(ring.look.scaleNumbers);
    TEST_ASSERT_TRUE(ring.look.hasOwn(LookRole::Fill));
    TEST_ASSERT_FALSE(ring.look.hasOwn(LookRole::Face));  // none is Ring's default
    TEST_ASSERT_TRUE(cfg.pages[0].custom.items[1].hasLook);
    TEST_ASSERT_TRUE(isDefaultLook(cfg.pages[0].custom.items[1].look));

    // Backgrounds.
    const PageBackground& gif = cfg.pages[0].background;
    TEST_ASSERT_TRUE(gif.type == BackgroundType::Gif);
    TEST_ASSERT_EQUAL(2, gif.file);
    TEST_ASSERT_EQUAL(35, gif.darken);
    TEST_ASSERT_TRUE(gif.animal == Animal::Cat);
    TEST_ASSERT_EQUAL(kCritterDefaultSize, gif.animalSize);
    TEST_ASSERT_TRUE(cfg.pages[1].background.type == BackgroundType::Theme);
    TEST_ASSERT_TRUE(cfg.pages[1].background.animal == Animal::Monkey);
    TEST_ASSERT_EQUAL(5, cfg.pages[1].background.animalSize);
    TEST_ASSERT_EQUAL(4, cfg.pages[2].background.file);       // a number is read too
    TEST_ASSERT_EQUAL(kMaxDarken, cfg.pages[2].background.darken);  // clamped
    TEST_ASSERT_TRUE(cfg.pages[3].background.isDefault());     // what it does not know: the theme
    TEST_ASSERT_EQUAL(1, cfg.pages[4].background.animalSize);  // clamped

    // Written and read again: the same, and only what differs from the defaults.
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.gaugeLook == cfg.gaugeLook);
    TEST_ASSERT_TRUE(back.stillWhileDriving == cfg.stillWhileDriving);
    for (size_t i = 0; i < cfg.pages.size(); ++i) TEST_ASSERT_TRUE(back.pages[i].background == cfg.pages[i].background);
    TEST_ASSERT_TRUE(back.pages[0].custom.items[0] == ring);
    TEST_ASSERT_EQUAL_STRING(text.c_str(), serializeScreenConfig(back).c_str());
    TEST_ASSERT_EQUAL(5, countOf(text, "\"background\""));  // the theme's and 4 pages (not the one that fell back)
    TEST_ASSERT_EQUAL(1, countOf(text, "\"file\": \"2\""));  // ids are written as text
    // The size only with an animal and when it is not the default.
    TEST_ASSERT_EQUAL(2, countOf(text, "\"animalSize\""));
    TEST_ASSERT_EQUAL(1, countOf(text, "\"animalSize\": 5"));
    TEST_ASSERT_EQUAL(1, countOf(text, "\"animalSize\": 1"));
    TEST_ASSERT_EQUAL(0, countOf(text, "#EEE4CC"));
    TEST_ASSERT_EQUAL(std::string::npos, text.find("\"face\""));  // both faces are their design's default

    // The defaults write nothing new: older firmware reads the file as before.
    const std::string def = serializeScreenConfig(defaultScreenConfig());
    TEST_ASSERT_EQUAL(std::string::npos, def.find("gaugeLook"));
    TEST_ASSERT_EQUAL(std::string::npos, def.find("stillWhileDriving"));
    TEST_ASSERT_EQUAL(1, countOf(def, "\"background\""));  // the theme's only
    TEST_ASSERT_EQUAL(std::string::npos, def.find("\"look\""));
}

// A design on a plate: how much the plate and the track hide, and where the item puts its zones and
// its middle. Only what was chosen is written.
void test_plate_settings_round_trip() {
    const char* text = R"({"values":["rpm","clt","afr"],"pages":[{"layout":"custom","custom":{"w":466,"h":466,"items":[
        {"type":"value","key":"clt","x":2,"y":2,"w":300,"h":300,"style":"both","zoneLow":70,"zoneHigh":105.5,
         "look":{"design":"zones","needle":"thick","colors":{"rim":"none","low":"#00FF00","track":"#112233"},"opacity":{"face":60,"track":50}}},
        {"type":"value","key":"afr","x":2,"y":2,"w":300,"h":300,"style":"both","middle":14.7,"zoneLow":"x",
         "look":{"design":"picture","colors":{"track":"none"},"opacity":{"track":45,"face":0,"rim":20,"what":1}}},
        {"type":"value","key":"rpm","x":2,"y":2,"w":300,"h":300,"style":"both","look":{"design":"ring","opacity":{"track":900}}},
        {"type":"value","key":"rpm","x":2,"y":2,"w":300,"h":300,"style":"both","look":{"design":"a newer one"}}]}}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text, std::strlen(text), cfg, warnings, err));
    const std::vector<CustomItem>& items = cfg.pages[0].custom.items;
    TEST_ASSERT_EQUAL(4, items.size());
    const CustomItem& zones = items[0];
    TEST_ASSERT_TRUE(zones.look.design == GaugeDesign::Zones);
    TEST_ASSERT_EQUAL_FLOAT(70, zones.zoneLow);
    TEST_ASSERT_EQUAL_FLOAT(105.5f, zones.zoneHigh);
    TEST_ASSERT_TRUE(std::isnan(zones.middle));
    TEST_ASSERT_EQUAL(60, zones.look.opacity(LookRole::Face));
    TEST_ASSERT_EQUAL(100, zones.look.opacity(LookRole::Track));  // it has no track
    TEST_ASSERT_TRUE(zones.look.hasOwn(LookRole::Rim) && zones.look.hasOwn(LookRole::Low) && !zones.look.hasOwn(LookRole::Track));
    TEST_ASSERT_TRUE(zones.look.needle == GaugeThickness::Thick);
    const CustomItem& picture = items[1];
    TEST_ASSERT_EQUAL_FLOAT(14.7f, picture.middle);
    TEST_ASSERT_TRUE(std::isnan(picture.zoneLow));
    TEST_ASSERT_TRUE(picture.look.hasOwn(LookRole::Track));
    TEST_ASSERT_EQUAL(1, picture.look.opacity(LookRole::Face));
    TEST_ASSERT_EQUAL(100, items[2].look.opacity(LookRole::Track));
    TEST_ASSERT_TRUE(items[3].look == defaultLook(GaugeDesign::Classic));  // what older firmware does with these designs

    const std::string saved = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(saved.data(), saved.size(), back, warnings, err));
    for (size_t i = 0; i < items.size(); ++i) TEST_ASSERT_TRUE(back.pages[0].custom.items[i] == items[i]);
    TEST_ASSERT_EQUAL_STRING(saved.c_str(), serializeScreenConfig(back).c_str());
    TEST_ASSERT_EQUAL(1, countOf(saved, "\"zoneLow\""));
    TEST_ASSERT_EQUAL(1, countOf(saved, "\"middle\": 14.7"));
    TEST_ASSERT_EQUAL(2, countOf(saved, "\"opacity\""));
}

// A gauge with more values: which they are, and what it shows of them in its own way.
void test_gauge_parts_round_trip() {
    const char* text = R"({"values":["rpm",{"key":"clt","gaugeMin":50,"gaugeMax":130}],
        "gaugeLook":{"design":"trio"},"pages":[{"layout":"custom","custom":{"w":466,"h":466,"items":[
        {"type":"value","key":"rpm","x":2,"y":2,"w":300,"h":300,"style":"both","look":{"design":"halves"},
         "parts":[{"key":"map","label":"Engine","gaugeMax":7000},{"key":"clt","color":"#85B7EB","gaugeMin":"x"},
                  {"key":"oil_temp","color":"#00ff00","label":"Oil","gaugeMin":60},{"key":"map"}]},
        {"type":"value","key":"rpm","x":2,"y":2,"w":300,"h":300,"style":"both","look":{"design":"quarters"},
         "parts":[{},{},{"key":"batt"},{},{"key":""}]},
        {"type":"value","key":"rpm","x":2,"y":2,"w":300,"h":300,"style":"both","look":{"design":"ring"},"parts":[{},{"key":"egt1"}]}]}}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text, std::strlen(text), cfg, warnings, err));
    TEST_ASSERT_TRUE(isDefaultLook(cfg.gaugeLook));  // a default look has no values of its own
    const std::vector<CustomItem>& items = cfg.pages[0].custom.items;
    const std::vector<GaugePart>& parts = items[0].parts;
    TEST_ASSERT_EQUAL(3, parts.size());  // Half rings has three
    TEST_ASSERT_EQUAL_STRING("", parts[0].key.c_str());  // the item's own value
    TEST_ASSERT_EQUAL_STRING("Engine", parts[0].label.c_str());
    TEST_ASSERT_TRUE(std::isnan(parts[0].gaugeMin));
    TEST_ASSERT_EQUAL_FLOAT(7000, parts[0].gaugeMax);
    TEST_ASSERT_EQUAL_STRING("clt", parts[1].key.c_str());
    TEST_ASSERT_EQUAL_HEX32(kNoColor, parts[1].color);  // what the design has there
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, parts[2].color);
    TEST_ASSERT_EQUAL(3, items[1].parts.size());
    TEST_ASSERT_TRUE(items[1].parts[1] == GaugePart{});
    TEST_ASSERT_TRUE(items[2].parts.empty());  // Ring has one value

    // They have a place in the table of values too.
    std::string keys;
    for (const ValueSource& s : cfg.sources()) keys += s.key() + " ";
    TEST_ASSERT_EQUAL_STRING("clt rpm oil_temp batt ", keys.c_str());

    const std::string saved = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(saved.data(), saved.size(), back, warnings, err));
    for (size_t i = 0; i < items.size(); ++i) TEST_ASSERT_TRUE(back.pages[0].custom.items[i] == items[i]);
    TEST_ASSERT_EQUAL_STRING(saved.c_str(), serializeScreenConfig(back).c_str());
    TEST_ASSERT_EQUAL(2, countOf(saved, "\"parts\""));

    // Its own label and scale over those of the value list, each on its own.
    ValueCatalog catalog;
    CatalogEntry e;
    e.source = ValueSource::ofChannel(Channel::Clt);
    e.label = "CLT";
    e.available = true;
    catalog.mutableEntries().push_back(e);
    const AssignedValue clt = namedValue("clt", cfg, catalog);
    TEST_ASSERT_EQUAL(0, clt.slot);
    TEST_ASSERT_EQUAL(-1, namedValue("", cfg, catalog).slot);
    GaugePart own;
    own.label = "Water";
    own.gaugeMax = 110;
    const ValueDisplay d = displayFor(clt, cfg, catalog, &own);
    TEST_ASSERT_EQUAL_STRING("Water", d.label.c_str());
    TEST_ASSERT_EQUAL_FLOAT(50, d.scale.min);
    TEST_ASSERT_EQUAL_FLOAT(110, d.scale.max);
    TEST_ASSERT_EQUAL_FLOAT(130, displayFor(clt, cfg, catalog).scale.max);
}

// A file from before there were designs and backgrounds reads and writes exactly as before.
void test_old_files_unchanged() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(kCustomScreen, std::strlen(kCustomScreen), cfg, warnings, err));
    TEST_ASSERT_TRUE(isDefaultLook(cfg.gaugeLook));
    for (const PageConfig& p : cfg.pages) TEST_ASSERT_TRUE(p.background.isDefault());
    for (const CustomItem& it : cfg.pages[0].custom.items) TEST_ASSERT_FALSE(it.hasLook);
    const std::string text = serializeScreenConfig(cfg);
    TEST_ASSERT_EQUAL(std::string::npos, text.find("look"));
    TEST_ASSERT_EQUAL(1, countOf(text, "\"background\""));  // the theme's only
    TEST_ASSERT_EQUAL(std::string::npos, text.find("stillWhileDriving"));
    TEST_ASSERT_TRUE(text.find("\"schema\": 1") != std::string::npos);
}

// The animation holds still while driving, unless that was turned off: by the speed, or the RPM
// without one.
void test_still_while_driving() {
    StillWhileDriving s;
    TEST_ASSERT_TRUE(backgroundStill(s, true, 100, true, 6000));   // on by default
    s.enabled = false;
    TEST_ASSERT_FALSE(backgroundStill(s, true, 100, true, 6000));
    s.enabled = true;
    TEST_ASSERT_TRUE(backgroundStill(s, true, 11, true, 900));      // above the speed
    TEST_ASSERT_FALSE(backgroundStill(s, true, 10, true, 6000));    // the speed decides
    TEST_ASSERT_TRUE(backgroundStill(s, false, 0, true, 2600));     // no speed: the RPM
    TEST_ASSERT_FALSE(backgroundStill(s, false, 0, true, 2500));
    TEST_ASSERT_FALSE(backgroundStill(s, false, 0, false, 0));      // nothing known: moves

    // A file without it: on, and written without it. Turned off: stays off, also when read again.
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    const char* off = R"({"schema":1,"pages":[{"layout":"grid6"}],"stillWhileDriving":{"enabled":false,"speed":10,"rpm":2500}})";
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(off, std::strlen(off), cfg, warnings, err), err.c_str());
    TEST_ASSERT_FALSE(cfg.stillWhileDriving.enabled);
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.c_str(), text.size(), back, warnings, err));
    TEST_ASSERT_FALSE(back.stillWhileDriving.enabled);
    const char* none = R"({"schema":1,"pages":[{"layout":"grid6"}]})";
    ScreenConfig plain;
    TEST_ASSERT_TRUE(parseScreenConfig(none, std::strlen(none), plain, warnings, err));
    TEST_ASSERT_TRUE(plain.stillWhileDriving.enabled);
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(plain).find("stillWhileDriving"));
}

// --- Page plans, alerts and the parser's error paths --------------------------------------

void test_plan_page() {
    const Layout* grid = LayoutRegistry::find("grid6");
    const ValueCatalog catalog = catalogWith({Channel::Rpm, Channel::Clt});
    const Viewport vp(466, 466, true);
    ScreenConfig cfg;
    for (const char* key : {"rpm", "clt"}) {
        ScreenValue v;
        v.key = key;
        cfg.values.push_back(v);
    }
    PageConfig page;
    page.layout = "grid6";
    const PagePlan plan = planPage(*grid, page, cfg, catalog, vp);
    // The same as assigning and arranging by hand: only slots with a value get room.
    const std::vector<AssignedValue> assigned = assignValues(grid->meta(), page, cfg, catalog);
    std::vector<bool> used;
    for (const AssignedValue& a : assigned) used.push_back(a.slot >= 0);
    const LayoutPlacement placement = grid->arrange(vp, page.settings, used);
    TEST_ASSERT_EQUAL(grid->meta().slots.size(), plan.assigned.size());
    TEST_ASSERT_EQUAL(plan.assigned.size(), plan.placement.slots.size());
    int shown = 0;
    for (size_t i = 0; i < plan.assigned.size(); ++i) {
        TEST_ASSERT_EQUAL(assigned[i].slot, plan.assigned[i].slot);
        TEST_ASSERT_EQUAL(assigned[i].screenValue, plan.assigned[i].screenValue);
        TEST_ASSERT_EQUAL(used[i], !plan.placement.slots[i].empty());
        TEST_ASSERT_EQUAL(placement.slots[i].x, plan.placement.slots[i].x);
        TEST_ASSERT_EQUAL(placement.slots[i].w, plan.placement.slots[i].w);
        shown += used[i] ? 1 : 0;
    }
    TEST_ASSERT_EQUAL(2, shown);
    TEST_ASSERT_EQUAL(placement.status.y, plan.placement.status.y);
}

void test_layout_lookup() {
    // A setting the layout does not know: as it is in the file, or 0.
    const Layout* big = LayoutRegistry::find("big1small4");
    LayoutSettings settings;
    TEST_ASSERT_EQUAL_DOUBLE(0, big->setting(settings, "ofNewerFirmware"));
    settings.set("ofNewerFirmware", 3.5);
    TEST_ASSERT_EQUAL_DOUBLE(3.5, big->setting(settings, "ofNewerFirmware"));

    // A layout that is not there, or does not fit: the first that does fit.
    bool fallback = false;
    TEST_ASSERT_TRUE(LayoutRegistry::forScreen("grid6", Viewport(466, 466, true), fallback) == LayoutRegistry::find("grid6"));
    TEST_ASSERT_FALSE(fallback);
    const Layout* first = LayoutRegistry::forScreen("ofNewerFirmware", Viewport(466, 466, true), fallback);
    TEST_ASSERT_TRUE(fallback);
    TEST_ASSERT_TRUE(first == LayoutRegistry::all().front());
    TEST_ASSERT_NULL(LayoutRegistry::forScreen("grid6", Viewport(40, 40, true), fallback));
    TEST_ASSERT_TRUE(fallback);
    TEST_ASSERT_FALSE(LayoutRegistry::add(nullptr));
    TEST_ASSERT_FALSE(LayoutRegistry::add(big));  // an id only once
}

void test_layout_settings() {
    LayoutSettings s;
    s.set("barMax", 7000);
    s.set("x", 1);
    s.set("barMax", 8000);  // replaced, not added
    TEST_ASSERT_EQUAL(2, s.items().size());
    TEST_ASSERT_EQUAL_DOUBLE(8000, s.get("barMax", 0));
    TEST_ASSERT_TRUE(s.has("x"));
    TEST_ASSERT_FALSE(s.has("y"));
    TEST_ASSERT_EQUAL_DOUBLE(9, s.get("y", 9));
}

void test_switch_layout_replaces_an_old_copy() {
    // A file that (wrongly) has the current layout among the saved ones: one copy stays.
    PageConfig page;
    page.layout = "grid6";
    page.assign = {"rpm"};
    page.autoAssign = false;
    LayoutState old;
    old.layout = "grid6";
    page.saved = {old};
    page.switchLayout("big1small4");
    TEST_ASSERT_EQUAL(1, page.saved.size());
    TEST_ASSERT_EQUAL_STRING("grid6", page.saved[0].layout.c_str());
    TEST_ASSERT_FALSE(page.saved[0].autoAssign);
    TEST_ASSERT_EQUAL(1, page.saved[0].assign.size());
    TEST_ASSERT_TRUE(page.autoAssign);  // big1small4 starts afresh
}

// A number that is too large for a float is none: it became infinite, and was written back as null.
void test_numbers_that_are_too_large() {
    const std::string json =
        R"({"values":[{"key":"clt","gaugeMin":-1e999,"gaugeMax":1e30,"gradient":{"points":[{"at":0,"color":"#000000"},
             {"at":1e39,"color":"#FFFFFF"},{"at":1e9,"color":"#FF0000"}]}}],
            "pages":[{"layout":"grid6","settings":{"a":1e999,"b":3}},
                     {"layout":"custom","custom":{"w":466,"h":466,"items":[
              {"type":"value","key":"clt","x":60,"y":80,"w":346,"h":150,"bar":true,"barMin":-1e999,"barMax":1e39,"middle":1e300,"zoneHigh":90}]}}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
    TEST_ASSERT_FALSE(cfg.values[0].hasGaugeMin || cfg.values[0].hasGaugeMax);
    TEST_ASSERT_EQUAL(2, cfg.values[0].gradient.points.size());
    TEST_ASSERT_EQUAL_FLOAT(1e9f, cfg.values[0].gradient.points[1].at);
    TEST_ASSERT_FALSE(cfg.pages[0].settings.has("a"));
    TEST_ASSERT_EQUAL_DOUBLE(3, cfg.pages[0].settings.get("b", 0));
    const CustomItem& item = cfg.pages[1].custom.items.at(0);
    TEST_ASSERT_EQUAL_FLOAT(0, item.barMin);
    TEST_ASSERT_EQUAL_FLOAT(7500, item.barMax);
    TEST_ASSERT_TRUE(std::isnan(item.middle));
    TEST_ASSERT_EQUAL_FLOAT(90, item.zoneHigh);
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("null"));
}

// The file can be 96 KB: a few letters in it may not become megabytes that stay in memory.
void test_a_display_json_asks_for_no_more_than_there_can_be() {
    const auto many = [](int count, const std::string& what) {
        std::string list;
        for (int i = 0; i < count; ++i) list += what + ",";
        list.pop_back();
        return list;
    };
    const std::string name(4000, 'x');
    std::string settings, saved;
    for (int i = 0; i < 100; ++i) {
        settings += "\"s" + std::to_string(i) + "\":1,";
        saved += "\"layout" + std::to_string(i) + "\":{\"assign\":[" + many(40, "0") + "]},";
    }
    settings.pop_back();
    saved.pop_back();
    const std::string json = "{\"values\":[{\"key\":\"rpm\",\"label\":\"" + name + "é\",\"unit\":\"" + name + "\"}," + many(400, "{\"key\":\"1:a\"}") +
                             "],\"pages\":[{\"layout\":\"grid6\",\"assign\":[" + many(1000, "\"rpm\"") + "],\"settings\":{" + settings +
                             "},\"saved\":{" + saved + "}}]}";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(kMaxScreenValues, cfg.values.size());
    TEST_ASSERT_EQUAL(kMaxLabelText, cfg.values[0].label.size());
    TEST_ASSERT_EQUAL(kMaxLabelText, cfg.values[0].unit.size());
    TEST_ASSERT_EQUAL(16, cfg.pages[0].assign.size());
    TEST_ASSERT_EQUAL(32, cfg.pages[0].settings.items().size());
    TEST_ASSERT_EQUAL(16, cfg.pages[0].saved.size());
    TEST_ASSERT_EQUAL(16, cfg.pages[0].saved[0].assign.size());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL_STRING("display.json: more than 256 values, the rest is ignored", warnings[0].c_str());

    // The name of a signal is its label.
    ProfileMapping map;
    const std::string signals = "{\"messages\":[{\"id\":1,\"signals\":[{\"name\":\"" + name + "\",\"start\":0,\"len\":8,\"order\":\"intel\",\"unit\":\"" + name + "\"}]}]}";
    MemorySource src(signals);
    ValueSource wanted;
    TEST_ASSERT_TRUE(ValueSource::fromKey("1:" + name, wanted));
    ProfileRuntime rt;
    TEST_ASSERT_TRUE_MESSAGE(buildRuntime(map, src, {wanted}, 64, rt, err), err.c_str());
    TEST_ASSERT_TRUE(rt.catalog[0].available);
    TEST_ASSERT_EQUAL(kMaxLabelText, rt.catalog[0].label.size());
    TEST_ASSERT_EQUAL(kMaxLabelText, rt.catalog[0].unit.size());
}

void test_screen_config_errors() {
    ScreenConfig cfg;
    cfg.refresh = 9;
    std::vector<std::string> warnings;
    std::string err;
    const auto parse = [&](const std::string& json) { return parseScreenConfig(json.data(), json.size(), cfg, warnings, err); };
    TEST_ASSERT_FALSE(parse("{\"values\":["));
    TEST_ASSERT_EQUAL_STRING("display.json: IncompleteInput", err.c_str());
    TEST_ASSERT_FALSE(parse("[]"));
    TEST_ASSERT_EQUAL_STRING("display.json: not a JSON object", err.c_str());
    TEST_ASSERT_FALSE(parse(R"({"schema":2})"));
    TEST_ASSERT_EQUAL_STRING("display.json was written by newer firmware (schema 2)", err.c_str());
    TEST_ASSERT_EQUAL(9, cfg.refresh);  // a refused file changes nothing

    // Every alert beyond the fourth is dropped, with one warning; a text is cut between
    // characters.
    const std::string a = R"({"limit":1,"style":"number"},)";
    TEST_ASSERT_TRUE(parse(R"({"values":[{"key":"clt","alerts":[)" + a + a + a +
                           R"({"limit":1,"style":"flash","text":"1234567890123456789é"},)" + a + a +
                           R"({"limit":1,"style":"number"}]}]})"));
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL_STRING("display.json: clt has more than 4 alerts, the rest is ignored", warnings[0].c_str());
    TEST_ASSERT_EQUAL(kMaxAlertsPerValue, cfg.values[0].alerts.size());
    TEST_ASSERT_EQUAL_STRING("1234567890123456789", cfg.values[0].alerts[3].text.c_str());

    // Numbers outside their range are brought back into it, with a warning where the user
    // chose them.
    warnings.clear();
    TEST_ASSERT_TRUE(parse(R"({"refresh":-3,"activePage":-1,"shiftLight":{"enabled":1,"rpm":99999},
        "startup":{"animation":"dog","seconds":0},"stillWhileDriving":{"enabled":true,"speed":-4,"rpm":1e6},
        "pages":[{"layout":""}]})"));
    TEST_ASSERT_EQUAL(3, warnings.size());
    TEST_ASSERT_EQUAL(0, cfg.refresh);
    TEST_ASSERT_EQUAL(0, cfg.activePage);
    TEST_ASSERT_TRUE(cfg.shiftLight.enabled);
    TEST_ASSERT_EQUAL(kShiftRpmMax, cfg.shiftLight.rpm);
    TEST_ASSERT_TRUE(cfg.startup.animation == StartupAnimation::Raccoon);
    TEST_ASSERT_EQUAL(kStartupSecondsMin, cfg.startup.seconds);
    TEST_ASSERT_EQUAL(0, cfg.stillWhileDriving.speed);
    TEST_ASSERT_EQUAL(kStillRpmMax, cfg.stillWhileDriving.rpm);
    TEST_ASSERT_EQUAL_STRING("big1small4", cfg.pages[0].layout.c_str());
    TEST_ASSERT_EQUAL(2000, refreshIntervalMs(0));
    TEST_ASSERT_EQUAL(0, refreshIntervalMs(200));  // as the highest level
}

void test_names_round_trip() {
    for (AlertStyle s : {AlertStyle::Number, AlertStyle::Background, AlertStyle::Flash}) {
        AlertStyle back;
        TEST_ASSERT_TRUE(alertStyleFromName(alertStyleName(s), back));
        TEST_ASSERT_TRUE(back == s);
    }
    for (BackgroundType t : {BackgroundType::Theme, BackgroundType::Picture, BackgroundType::Gif}) {
        BackgroundType back;
        TEST_ASSERT_TRUE(backgroundTypeFromName(backgroundTypeName(t), back));
        TEST_ASSERT_TRUE(back == t);
    }
    for (Animal a : {Animal::Raccoon, Animal::Cat, Animal::Monkey}) {
        Animal back;
        TEST_ASSERT_TRUE(animalFromName(animalName(a), back));
        TEST_ASSERT_TRUE(back == a);
    }
    for (StartupAnimation a : {StartupAnimation::Off, StartupAnimation::Raccoon, StartupAnimation::Cat,
                               StartupAnimation::Monkey, StartupAnimation::Custom}) {
        StartupAnimation back;
        TEST_ASSERT_TRUE(startupAnimationFromName(startupAnimationName(a), back));
        TEST_ASSERT_TRUE(back == a);
    }
    // "No animal" is left out of the file: its name is empty and reads as nothing.
    TEST_ASSERT_EQUAL_STRING("", animalName(Animal::None));
    Animal animal = Animal::Cat;
    TEST_ASSERT_FALSE(animalFromName("", animal));
    TEST_ASSERT_TRUE(animal == Animal::Cat);  // unknown: untouched

    AlertStyle style;
    BackgroundType type;
    StartupAnimation startup;
    for (const char* bad : {static_cast<const char*>(nullptr), "", "Flash", "Gif", "Off", "dog"}) {
        TEST_ASSERT_FALSE(alertStyleFromName(bad, style));
        TEST_ASSERT_FALSE(backgroundTypeFromName(bad, type));
        TEST_ASSERT_FALSE(animalFromName(bad, animal));
        TEST_ASSERT_FALSE(startupAnimationFromName(bad, startup));
    }
}

void test_alert_text_of_a_milder_rule() {
    // The strongest rule decides colour and style; without a text of its own it shows the
    // text of another active rule.
    std::vector<ScreenValue> values(1);
    values[0].key = "clt";
    AlertRule warm = rule(AlertWhen::Above, 100, AlertStyle::Number, 0xFFA500);
    warm.text = "WARM";
    values[0].alerts = {rule(AlertWhen::Below, 0, AlertStyle::Number, 0x0000FF), warm,
                        rule(AlertWhen::Above, 110, AlertStyle::Flash, 0xFF0000)};
    values[0].alerts[0].text = "COLD";
    AlertBench bench({Channel::Clt});
    const AlertEvaluator& ev = bench.ev;
    bench.ev.configure(values, bench.catalog);
    bench.at(0, 120, 1000);
    const AlertState s = ev.state(0);
    TEST_ASSERT_TRUE(s.style == AlertStyle::Flash);
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, s.color);
    TEST_ASSERT_EQUAL_STRING("WARM", s.text);
    TEST_ASSERT_FALSE(ev.state(7).active);  // no such value
}

void test_custom_item_too_small_for_the_screen() {
    // What is left of an item at the edge must be at least 8 pixels.
    CustomLayout c;
    c.width = c.height = 466;
    CustomItem item;
    item.key = "rpm";
    item.rect = Rect{460, 200, 60, 60};
    c.items = {item};
    TEST_ASSERT_TRUE(arrangeCustom(c, Viewport(466, 466, true), 0)[0].empty());
}

void test_colours_must_be_rrggbb() {
    ScreenConfig cfg;
    for (const char* bad : {"#12345G", "#12345", "#1234567", "123456", "", "red"}) {
        const std::string json = std::string(R"({"theme":{"value":")") + bad + "\"}}";
        std::vector<std::string> warnings;
        std::string err;
        TEST_ASSERT_TRUE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err));
        TEST_ASSERT_EQUAL_MESSAGE(1, warnings.size(), bad);
        TEST_ASSERT_EQUAL_STRING("display.json: theme.value is not #RRGGBB", warnings[0].c_str());
        TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, cfg.theme.value);
    }
}

void test_split_into_nothing() {
    TEST_ASSERT_EQUAL(0, splitColumns(Rect{0, 0, 100, 100}, 0, 4).size());
    TEST_ASSERT_EQUAL(0, splitRows(Rect{0, 0, 100, 100}, -1, 4).size());
}

// A display.json that is there but cannot be used: the user's alerts are off, which has to be said, and nothing may be saved over it.
void test_a_screen_file_that_cannot_be_used_is_no_missing_one() {
    std::vector<std::string> warnings;
    TEST_ASSERT_FALSE(screenFromFile(false, nullptr, warnings).unread);  // a new dashboard
    TEST_ASSERT_TRUE(warnings.empty());

    const std::string good = serializeScreenConfig(defaultScreenConfig());
    TEST_ASSERT_FALSE(screenFromFile(true, &good, warnings).unread);
    TEST_ASSERT_TRUE(warnings.empty());

    const std::string half = good.substr(0, good.size() / 2), nothing;
    for (const std::string* text : {static_cast<const std::string*>(nullptr), &half, &nothing}) {
        warnings.clear();
        const FoundScreen found = screenFromFile(true, text, warnings);
        TEST_ASSERT_TRUE(found.unread);
        TEST_ASSERT_EQUAL_STRING(good.c_str(), [&] {
            ScreenConfig c = found.config;
            // How much the logs may take is not known: no log of the user goes for the standard limits.
            TEST_ASSERT_EQUAL(LogConfig::kMostMB, c.log.maxMB);
            TEST_ASSERT_EQUAL(30, c.log.minutes);
            c.log = LogConfig{};
            return serializeScreenConfig(c);
        }().c_str());
        TEST_ASSERT_EQUAL(1, warnings.size());
        TEST_ASSERT_TRUE(warnings[0].find("WITHOUT your alerts") != std::string::npos);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_registry_has_both_layouts);
    RUN_TEST(test_geometry_all_layouts_screens_and_patterns);
    RUN_TEST(test_fewer_values_get_bigger_cells);
    RUN_TEST(test_big1small4_round_proportions);
    RUN_TEST(test_settings_are_clamped);
    RUN_TEST(test_auto_assign_prefers_channels);
    RUN_TEST(test_auto_assign_without_preferred_and_disabled);
    RUN_TEST(test_auto_assign_leaves_out_what_a_file_brought);
    RUN_TEST(test_a_page_with_its_own_colours);
    RUN_TEST(test_explicit_assign);
    RUN_TEST(test_explicit_assign_leaves_out_a_value_that_is_off);
    RUN_TEST(test_display_samples);
    RUN_TEST(test_screen_config_round_trip);
    RUN_TEST(test_screen_config_tolerates_bad_input);
    RUN_TEST(test_visible_part);
    RUN_TEST(test_rotate_to_panel_matches_sprite_rotation);
    RUN_TEST(test_switch_layout_keeps_each_layouts_setup);
    RUN_TEST(test_screen_config_saved_theme_refresh_round_trip);
    RUN_TEST(test_screen_config_new_fields_tolerant);
    RUN_TEST(test_styles_scales_needle_round_trip);
    RUN_TEST(test_custom_page_round_trip);
    RUN_TEST(test_custom_lines_round_trip);
    RUN_TEST(test_custom_lines_have_room_of_their_own);
    RUN_TEST(test_custom_arrange_lines);
    RUN_TEST(test_label_aligns_round_trip);
    RUN_TEST(test_custom_page_tolerant);
    RUN_TEST(test_custom_arrange);
    RUN_TEST(test_custom_assign);
    RUN_TEST(test_custom_assign_leaves_out_a_value_that_is_off);
    RUN_TEST(test_refresh_levels_and_colors);
    RUN_TEST(test_nav_actions_and_pages);
    RUN_TEST(test_a_swipe_waits_until_the_page_can_be_shown);
    RUN_TEST(test_alert_rules_round_trip_and_tolerance);
    RUN_TEST(test_alert_evaluator);
    RUN_TEST(test_alert_with_a_condition);
    RUN_TEST(test_alert_that_must_last);
    RUN_TEST(test_alert_off_the_page);
    RUN_TEST(test_alert_that_shows_for_a_time);
    RUN_TEST(test_alert_that_stays_for_a_time);
    RUN_TEST(test_alert_over_the_whole_screen);
    RUN_TEST(test_alerts_of_one_value_together);
    RUN_TEST(test_alert_colors);
    RUN_TEST(test_alert_strip);
    RUN_TEST(test_alert_choices_in_the_file);
    RUN_TEST(test_alert_condition_in_the_file);
    RUN_TEST(test_alert_bits_text_and_acknowledge);
    RUN_TEST(test_designs_and_backgrounds_round_trip);
    RUN_TEST(test_plate_settings_round_trip);
    RUN_TEST(test_gauge_parts_round_trip);
    RUN_TEST(test_old_files_unchanged);
    RUN_TEST(test_still_while_driving);
    RUN_TEST(test_plan_page);
    RUN_TEST(test_layout_lookup);
    RUN_TEST(test_layout_settings);
    RUN_TEST(test_switch_layout_replaces_an_old_copy);
    RUN_TEST(test_numbers_that_are_too_large);
    RUN_TEST(test_a_display_json_asks_for_no_more_than_there_can_be);
    RUN_TEST(test_screen_config_errors);
    RUN_TEST(test_names_round_trip);
    RUN_TEST(test_alert_text_of_a_milder_rule);
    RUN_TEST(test_custom_item_too_small_for_the_screen);
    RUN_TEST(test_colours_must_be_rrggbb);
    RUN_TEST(test_split_into_nothing);
    RUN_TEST(test_a_screen_file_that_cannot_be_used_is_no_missing_one);
    return UNITY_END();
}
