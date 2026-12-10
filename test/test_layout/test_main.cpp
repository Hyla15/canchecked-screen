// Native tests for the layout registry, the layouts' geometry and value assignment.

#include <unity.h>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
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
        const ChannelInfo& info = channelInfo(ch);
        e.label = info.label;
        e.unit = info.unit;
        e.decimals = info.decimals;
        e.hasRange = true;
        e.rangeMin = info.plausibleMin;
        e.rangeMax = info.plausibleMax;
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

static dash::ValueReading fresh(float v) {
    dash::ValueReading r;
    r.state = dash::ValueState::Fresh;
    r.value = v;
    return r;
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
    dash::AlertEvaluator ev;
    ev.configure(values);
    TEST_ASSERT_TRUE(ev.hasRules(0));
    TEST_ASSERT_FALSE(ev.hasRules(1));
    TEST_ASSERT_FALSE(ev.hasRules(2));

    ev.update(0, fresh(90), 0);
    TEST_ASSERT_FALSE(ev.state(0).active);
    ev.update(0, fresh(106), 100);
    TEST_ASSERT_TRUE(ev.state(0).active);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Number);
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, ev.state(0).color);
    uint32_t color = 0;
    TEST_ASSERT_FALSE(ev.flash(color));

    ev.update(0, fresh(111), 200);  // both active: the flash wins
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Flash);
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, color);

    ev.update(0, fresh(107), 300);  // below the flash limit: the flash is held for a second
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Flash);
    ev.update(0, fresh(100), 200 + dash::kAlertHoldMs);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Number);  // the number rule held longer
    ev.update(0, fresh(100), 100 + dash::kAlertHoldMs + 400);
    TEST_ASSERT_FALSE(ev.state(0).active);

    ev.update(0, fresh(115), 5000);
    dash::ValueReading stale;
    stale.state = dash::ValueState::Stale;
    stale.value = 115;
    ev.update(0, stale, 5050);  // missing data ends the alert at once
    TEST_ASSERT_FALSE(ev.state(0).active);
    TEST_ASSERT_FALSE(ev.flash(color));

    ev.update(0, fresh(5), 6000);
    TEST_ASSERT_TRUE(ev.state(0).style == dash::AlertStyle::Background);
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, ev.state(0).color);

    ev.update(1, fresh(11), 6000);
    TEST_ASSERT_FALSE(ev.state(1).active);
    TEST_ASSERT_TRUE(dash::flashOn(0));
    TEST_ASSERT_FALSE(dash::flashOn(dash::kFlashHalfPeriodMs));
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

    dash::AlertEvaluator ev;
    ev.configure(cfg.values);
    ev.update(0, fresh(4), 0);  // bit 2 only: no rule
    TEST_ASSERT_FALSE(ev.state(0).active);
    ev.update(0, fresh(3), 100);  // bits 0 and 1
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
    ev.configure(cfg.values);  // same rules (page switch, pixel shift): stays acknowledged
    ev.update(0, fresh(3), 200);
    TEST_ASSERT_FALSE(ev.flash(color));

    ev.update(0, fresh(1), 300);                       // bit 1 gone, held
    ev.update(0, fresh(1), 300 + dash::kAlertHoldMs);  // ended: the acknowledgement too
    TEST_ASSERT_EQUAL_STRING(a[1].text.c_str(), ev.state(0).text);
    ev.update(0, fresh(2), 3000);  // again: flashes again
    TEST_ASSERT_TRUE(ev.flash(color));
    ev.update(0, fresh(-2), 3100);  // negative values have no bits
    ev.update(0, fresh(-2), 3100 + dash::kAlertHoldMs);
    TEST_ASSERT_FALSE(ev.state(0).active);

    cfg.values[0].alerts[0].color = 0x00FF00;  // a changed rule starts fresh
    ev.update(0, fresh(2), 5000);
    ev.acknowledge();
    ev.configure(cfg.values);
    ev.update(0, fresh(2), 5100);
    TEST_ASSERT_TRUE(ev.flash(color));
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, color);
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
    RUN_TEST(test_explicit_assign);
    RUN_TEST(test_display_samples);
    RUN_TEST(test_screen_config_round_trip);
    RUN_TEST(test_screen_config_tolerates_bad_input);
    RUN_TEST(test_rotate_to_panel_matches_sprite_rotation);
    RUN_TEST(test_switch_layout_keeps_each_layouts_setup);
    RUN_TEST(test_screen_config_saved_theme_refresh_round_trip);
    RUN_TEST(test_screen_config_new_fields_tolerant);
    RUN_TEST(test_refresh_levels_and_colors);
    RUN_TEST(test_nav_actions_and_pages);
    RUN_TEST(test_alert_rules_round_trip_and_tolerance);
    RUN_TEST(test_alert_evaluator);
    RUN_TEST(test_alert_bits_text_and_acknowledge);
    return UNITY_END();
}
