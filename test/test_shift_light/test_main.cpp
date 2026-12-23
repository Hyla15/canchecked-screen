// Native tests for the shift lights: the steps and their colours, following the RPM (with
// hysteresis and flashing), where the lights go on different screens, and display.json.
// test/fixtures/shift_lights.json (tools/shift_light_trace.mjs) holds what the web page's copy
// computes; the results here must be the same. And what they do while the engine is cold.

#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include <dashcore/cold_engine.h>
#include <dashcore/screen_config.h>
#include <dashcore/shift_light.h>

#include "../support/repo_file.h"

using namespace dash;
using testsupport::readRepoFile;

void setUp() {}
void tearDown() {}

namespace {

ValueReading fresh(float v) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = v;
    return r;
}

constexpr ShiftShape kShapes[] = {ShiftShape::Top, ShiftShape::Half, ShiftShape::Ring};
constexpr ShiftStyle kStyles[] = {ShiftStyle::Dots, ShiftStyle::Solid};

ShiftLightConfig lights(ShiftShape shape, ShiftStyle style, int rpm = 6500) {
    ShiftLightConfig cfg;
    cfg.enabled = true;
    cfg.rpm = rpm;
    cfg.shape = shape;
    cfg.style = style;
    return cfg;
}

ShiftLight lightAt(int rpm, ShiftShape shape = ShiftShape::Top) {
    ShiftLight s;
    s.configure(lights(shape, ShiftStyle::Dots, rpm));
    return s;
}

// The dots of the shape at the top, which has been there from the start.
constexpr int kDots = shiftLightCount(ShiftShape::Top);
constexpr int kSteps = shiftSteps(ShiftShape::Top);

}  // namespace

void test_steps_and_colours() {
    const float expected[] = {5200.0f, 5416.667f, 5633.333f, 5850.0f, 6066.667f, 6283.333f, 6500.0f};
    for (int step = 1; step <= kSteps + 1; ++step) {
        TEST_ASSERT_FLOAT_WITHIN(0.01f, expected[step - 1], shiftStepRpm(6500, step, kSteps));
    }
    const int steps[kDots] = {1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1};
    const uint32_t g = 0x00FF00, o = 0xFF8C00, r = 0xFF0000;
    const uint32_t colours[kDots] = {g, g, g, o, o, r, o, o, g, g, g};
    for (int i = 0; i < kDots; ++i) {
        TEST_ASSERT_EQUAL_INT(steps[i], shiftLightStep(i, kDots));
        TEST_ASSERT_EQUAL_HEX32(colours[i], shiftStepColor(steps[i], kSteps));
    }
}

// More lights, the same colours at the same RPM: green from 80 %, orange from 90 % and red from
// about 97 % of the shift RPM (the first step past it).
void test_every_shape_has_the_colours_at_the_same_rpm() {
    for (const ShiftShape shape : kShapes) {
        const int count = shiftLightCount(shape), steps = shiftSteps(shape);
        TEST_ASSERT_EQUAL_INT(1, count % 2);  // one in the middle
        TEST_ASSERT_EQUAL_INT(steps, shiftLightStep(count / 2, count));
        TEST_ASSERT_EQUAL_INT(1, shiftLightStep(0, count));
        TEST_ASSERT_EQUAL_INT(1, shiftLightStep(count - 1, count));
        const float oneStep = 1300.0f / float(steps);
        uint32_t before = 0;
        for (int step = 1; step <= steps; ++step) {
            const float rpm = shiftStepRpm(6500, step, steps);
            const uint32_t color = shiftStepColor(step, steps);
            const float from = color == 0x00FF00 ? 5200 : (color == 0xFF8C00 ? 5850 : 6283.3f);
            if (color != before) TEST_ASSERT_TRUE(rpm > from - 0.1f && rpm < from + oneStep);
            before = color;
        }
        TEST_ASSERT_EQUAL_HEX32(0xFF0000, before);
        TEST_ASSERT_EQUAL_FLOAT(6500, shiftStepRpm(6500, steps + 1, steps));
    }
}

void test_follows_the_rpm() {
    ShiftLight s = lightAt(6500);
    const struct {
        float rpm;
        int level;
    } rising[] = {{0, 0}, {5199, 0}, {5200, 1}, {5500, 2}, {5900, 4}, {6283, 5}, {6284, 6}, {6499, 6}, {6500, 7}, {9000, 7}};
    for (const auto& c : rising) {
        s.update(fresh(c.rpm), 0);
        TEST_ASSERT_EQUAL_INT_MESSAGE(c.level, s.level(), std::to_string(c.rpm).c_str());
    }
    // Down again: a step goes off a quarter step (about 54 rpm here) below where it came on.
    s.update(fresh(6460), 0);
    TEST_ASSERT_EQUAL_INT(7, s.level());
    s.update(fresh(6440), 0);
    TEST_ASSERT_EQUAL_INT(6, s.level());
    s.update(fresh(6490), 0);  // back up, not yet at the shift RPM
    TEST_ASSERT_EQUAL_INT(6, s.level());
    s.update(fresh(5160), 0);
    TEST_ASSERT_EQUAL_INT(1, s.level());
    s.update(fresh(5140), 0);
    TEST_ASSERT_EQUAL_INT(0, s.level());
    s.update(fresh(7000), 0);  // a jump lights everything at once
    TEST_ASSERT_EQUAL_INT(7, s.level());
    s.update(fresh(3000), 0);  // and a drop puts everything out at once
    TEST_ASSERT_EQUAL_INT(0, s.level());
}

// All of them follow the RPM like that, step by step and back, without flicker.
void test_longer_shapes_follow_the_rpm() {
    for (const ShiftShape shape : {ShiftShape::Half, ShiftShape::Ring}) {
        ShiftLight s = lightAt(6500, shape);
        TEST_ASSERT_EQUAL_INT(shiftSteps(shape), s.steps());
        int last = 0;
        for (float rpm = 5000; rpm <= 6600; rpm += 5) {
            s.update(fresh(rpm), 0);
            TEST_ASSERT_TRUE(s.level() == last || s.level() == last + 1);
            last = s.level();
            s.update(fresh(rpm - 50), 0);  // a needle that trembles
            TEST_ASSERT_EQUAL_INT(last, s.level());
        }
        TEST_ASSERT_TRUE(s.flashing());
        s.update(fresh(5140), 0);
        TEST_ASSERT_EQUAL_INT(0, s.level());
        s.update(fresh(6499), 0);
        TEST_ASSERT_FALSE(s.flashing());
        for (int i = 0; i < shiftLightCount(shape); ++i) TEST_ASSERT_TRUE(s.lit(i));
    }
    // Another shape or style starts from scratch.
    ShiftLight s = lightAt(6500);
    s.update(fresh(7000), 0);
    s.configure(lights(ShiftShape::Ring, ShiftStyle::Dots));
    TEST_ASSERT_EQUAL_INT(0, s.level());
}

void test_off_without_data() {
    ShiftLight s = lightAt(6500);
    s.update(fresh(7000), 0);
    TEST_ASSERT_EQUAL_INT(7, s.level());
    ValueReading stale = fresh(7000);
    stale.state = ValueState::Stale;
    s.update(stale, 0);
    TEST_ASSERT_EQUAL_INT(0, s.level());
    s.update(fresh(7000), 0);
    s.update(ValueReading{}, 0);
    TEST_ASSERT_EQUAL_INT(0, s.level());
    s.update(fresh(NAN), 0);
    TEST_ASSERT_EQUAL_INT(0, s.level());

    ShiftLight off;  // switched off
    off.update(fresh(9000), 0);
    TEST_ASSERT_EQUAL_INT(0, off.level());

    // A new shift RPM starts from scratch.
    s.update(fresh(6400), 0);
    TEST_ASSERT_EQUAL_INT(6, s.level());
    ShiftLightConfig cfg;
    cfg.enabled = true;
    cfg.rpm = 8000;
    s.configure(cfg);
    TEST_ASSERT_EQUAL_INT(0, s.level());
    s.update(fresh(6400), 0);
    TEST_ASSERT_EQUAL_INT(1, s.level());
}

void test_which_dots_are_lit() {
    ShiftLight s = lightAt(6500);
    for (int step = 0; step <= kSteps; ++step) {
        s.update(fresh(step == 0 ? 1000 : shiftStepRpm(6500, step, kSteps) + 1), 0);
        TEST_ASSERT_FALSE(s.flashing());
        for (int i = 0; i < kDots; ++i) TEST_ASSERT_EQUAL(shiftLightStep(i, kDots) <= step, s.lit(i));
    }
}

// Whenever the shift RPM is reached, the flash starts with every dot on and then keeps its
// rhythm; it does not depend on what time it is.
void test_flash_starts_with_the_dots_on() {
    for (uint32_t start : {0u, 150u, 4294967200u}) {  // the last one wraps around during the flash
        ShiftLight s = lightAt(6500);
        s.update(fresh(5000), start - 33);
        for (uint32_t ms = 0; ms < 500; ms += 33) {
            s.update(fresh(6600), start + ms);
            TEST_ASSERT_TRUE(s.flashing());
            for (int i = 0; i < kDots; ++i) TEST_ASSERT_EQUAL(ms / 100 % 2 == 0, s.lit(i));
        }
        s.update(fresh(6400), start + 550);  // shifted too early: everything on, no flash
        TEST_ASSERT_FALSE(s.flashing());
        TEST_ASSERT_TRUE(s.lit(0));
        s.update(fresh(6600), start + 750);  // and a new flash
        TEST_ASSERT_TRUE(s.lit(0));
        s.update(fresh(6600), start + 850);
        TEST_ASSERT_FALSE(s.lit(0));
    }
}

namespace {

struct Dot {
    int x, y, r;
};
// The dots, left to right.
std::vector<Dot> dotsOn(const Viewport& vp, ShiftShape shape) {
    std::vector<Dot> out;
    for (const ShiftLamp& l : shiftLamps(lights(shape, ShiftStyle::Dots), vp)) {
        TEST_ASSERT_EQUAL_INT(int(out.size()), l.light);
        TEST_ASSERT_TRUE(l.shape.kind == LightShape::Kind::Disc);
        TEST_ASSERT_EQUAL_INT(l.shape.box.w, l.shape.box.h);
        const int r = l.shape.box.w / 2;
        out.push_back(Dot{l.shape.box.x + r, l.shape.box.y + r, r});
    }
    return out;
}

const Viewport kScreens[] = {Viewport(466, 466, true),  Viewport(240, 240, true),  Viewport(480, 320, false),
                             Viewport(320, 480, false), Viewport(800, 480, false), Viewport(240, 240, false)};

}  // namespace

void test_dots_on_screens() {
    for (const Viewport& vp : kScreens) {
        for (const ShiftShape shape : kShapes) {
            const std::vector<Dot> dots = dotsOn(vp, shape);
            const int count = shiftLightCount(shape);
            TEST_ASSERT_EQUAL_UINT(size_t(count), dots.size());
            const Dot& middle = dots[size_t(count / 2)];
            TEST_ASSERT_EQUAL_INT(vp.cx(), middle.x);
            int lowest = 0;
            for (int i = 0; i < count; ++i) {
                const Dot& d = dots[size_t(i)];
                const Dot& mirror = dots[size_t(count - 1 - i)];
                TEST_ASSERT_EQUAL_INT(2 * vp.cx(), d.x + mirror.x);
                TEST_ASSERT_EQUAL_INT(d.y, mirror.y);
                TEST_ASSERT_TRUE(d.r >= 4 && d.r <= 16);
                TEST_ASSERT_TRUE(d.y >= middle.y);  // the middle one is the highest
                lowest = std::max(lowest, d.y);
                const Dot& next = dots[size_t((i + 1) % count)];  // of the ring also from the last to the first
                if (i + 1 < count || shape == ShiftShape::Ring) {
                    TEST_ASSERT_TRUE_MESSAGE(std::hypot(d.x - next.x, d.y - next.y) > d.r + next.r + 1, "dots touch");
                }
                // The whole dot is visible, also after the pixel shift.
                if (vp.round()) {
                    TEST_ASSERT_TRUE(std::hypot(d.x - vp.cx(), d.y - vp.cy()) + d.r + 2 <= vp.radius());
                } else {
                    TEST_ASSERT_TRUE(d.x - d.r - 2 >= 0 && d.x + d.r + 2 < vp.width() && d.y - d.r - 2 >= 0 &&
                                     d.y + d.r + 2 < vp.height());
                }
            }
            // How far down they go: to about halfway, or to the bottom.
            if (shape == ShiftShape::Half) TEST_ASSERT_INT_WITHIN(vp.height() / 12, vp.cy(), lowest);
            if (shape == ShiftShape::Ring) TEST_ASSERT_TRUE(lowest > vp.height() * 9 / 10);
        }
    }
    // The 466 px round screen of the Waveshare board, as before there were other shapes.
    const std::vector<Dot> d = dotsOn(Viewport(466, 466, true), ShiftShape::Top);
    TEST_ASSERT_EQUAL_INT(12, d[0].r);
    TEST_ASSERT_EQUAL_INT(95, d[0].x);
    TEST_ASSERT_EQUAL_INT(68, d[0].y);
    TEST_ASSERT_EQUAL_INT(203, d[4].x);
    TEST_ASSERT_EQUAL_INT(20, d[4].y);
    TEST_ASSERT_EQUAL_INT(233, d[5].x);
    TEST_ASSERT_EQUAL_INT(18, d[5].y);
    TEST_ASSERT_EQUAL_INT(371, d[10].x);
}

// A solid band: against the edge, without gaps, the same on both sides.
void test_solid_band_on_screens() {
    for (const Viewport& vp : kScreens) {
        for (const ShiftShape shape : kShapes) {
            const std::vector<ShiftLamp> lamps = shiftLamps(lights(shape, ShiftStyle::Solid), vp);
            const int count = shiftLightCount(shape);
            std::vector<int> pieces(size_t(count), 0);
            for (const ShiftLamp& l : lamps) {
                TEST_ASSERT_TRUE(l.light >= 0 && l.light < count);
                ++pieces[size_t(l.light)];
            }
            for (int n : pieces) TEST_ASSERT_TRUE(n >= 1 && n <= 2);
            if (vp.round()) {
                TEST_ASSERT_EQUAL_UINT(size_t(count), lamps.size());
                for (size_t i = 0; i < lamps.size(); ++i) {
                    const LightShape& s = lamps[i].shape;
                    TEST_ASSERT_TRUE(s.kind == LightShape::Kind::Arc);
                    TEST_ASSERT_EQUAL_FLOAT(vp.radius(), s.outer);
                    TEST_ASSERT_TRUE(s.inner < s.outer - 5 && s.inner > s.outer * 0.9f);
                    TEST_ASSERT_EQUAL_FLOAT(-lamps[lamps.size() - 1 - i].shape.to, s.from);
                    if (i > 0) TEST_ASSERT_TRUE(s.from == lamps[i - 1].shape.to);  // to the bit: no gap
                }
                const float ends = shape == ShiftShape::Top ? 44 : (shape == ShiftShape::Half ? 90 : 180);
                TEST_ASSERT_EQUAL_FLOAT(ends, lamps.back().shape.to);
                continue;
            }
            // Along the edge of a rectangular screen every pixel is in one of them, as far as they go.
            const auto covered = [&](int x, int y) {
                int n = 0;
                for (const ShiftLamp& l : lamps) {
                    TEST_ASSERT_TRUE(l.shape.kind == LightShape::Kind::Box);
                    const Rect& b = l.shape.box;
                    TEST_ASSERT_TRUE(b.x >= 0 && b.y >= 0 && b.right() <= vp.width() && b.bottom() <= vp.height());
                    n += x >= b.x && x < b.right() && y >= b.y && y < b.bottom();
                }
                return n;
            };
            for (int y = 0; y < vp.height(); ++y) {
                const bool wanted = shape == ShiftShape::Ring || (shape == ShiftShape::Half && y < vp.cy() - 1);
                const bool none = shape == ShiftShape::Top ? y > 20 : (shape == ShiftShape::Half && y > vp.cy() + 1);
                if (wanted) TEST_ASSERT_TRUE(covered(0, y) > 0 && covered(vp.width() - 1, y) > 0);
                if (none) TEST_ASSERT_TRUE(covered(0, y) == 0 && covered(vp.width() - 1, y) == 0);
            }
            for (int x = 0; x < vp.width(); ++x) {
                if (shape != ShiftShape::Top) TEST_ASSERT_TRUE(covered(x, 0) > 0);
                TEST_ASSERT_EQUAL(shape == ShiftShape::Ring, covered(x, vp.height() - 1) > 0);
            }
        }
    }
}

// The web page's previews put every light in the same place (tools/shift_light_trace.mjs).
void test_same_as_the_web_page() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, readRepoFile("test/fixtures/shift_lights.json")) == DeserializationError::Ok);
    size_t cases = 0;
    for (JsonObjectConst c : doc["cases"].as<JsonArrayConst>()) {
        ShiftLightConfig cfg = lights(ShiftShape::Top, ShiftStyle::Dots, c["rpm"]);
        TEST_ASSERT_TRUE(shiftShapeFromName(c["shape"], cfg.shape));
        TEST_ASSERT_TRUE(shiftStyleFromName(c["style"], cfg.style));
        const Viewport vp(c["w"], c["h"], c["round"]);
        const std::vector<ShiftLamp> lamps = shiftLamps(cfg, vp);
        JsonArrayConst want = c["lamps"];
        TEST_ASSERT_EQUAL_UINT(want.size(), lamps.size());
        const int count = shiftLightCount(cfg.shape), steps = shiftSteps(cfg.shape);
        for (size_t i = 0; i < lamps.size(); ++i) {
            const LightShape& s = lamps[i].shape;
            JsonArrayConst w = want[i];
            TEST_ASSERT_EQUAL_INT(w[0].as<int>(), lamps[i].light);
            const int step = shiftLightStep(lamps[i].light, count);
            uint32_t rgb = 0;
            TEST_ASSERT_TRUE(parseHexColor(w[1], rgb));
            TEST_ASSERT_EQUAL_HEX32(rgb, shiftStepColor(step, steps));
            TEST_ASSERT_FLOAT_WITHIN(0.01f, w[2].as<float>(), shiftStepRpm(cfg.rpm, step, steps));
            const std::string kind = w[3];
            if (kind == "arc") {
                TEST_ASSERT_TRUE(s.kind == LightShape::Kind::Arc);
                const float got[] = {s.cx, s.cy, s.inner, s.outer, s.from, s.to};
                for (size_t k = 0; k < 6; ++k) TEST_ASSERT_FLOAT_WITHIN(0.001f, w[4 + k].as<float>(), got[k]);
            } else {
                TEST_ASSERT_TRUE(s.kind == (kind == "disc" ? LightShape::Kind::Disc : LightShape::Kind::Box));
                const int got[] = {s.box.x, s.box.y, s.box.w, s.box.h};
                for (size_t k = 0; k < 4; ++k) TEST_ASSERT_EQUAL_INT(w[4 + k].as<int>(), got[k]);
            }
        }
        ++cases;
    }
    TEST_ASSERT_EQUAL_UINT(3 * 2 * 4, cases);
}

void test_display_json() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    const std::string old = R"({"schema":1,"pages":[{"layout":"grid6"}]})";
    TEST_ASSERT_TRUE(parseScreenConfig(old.data(), old.size(), cfg, warnings, err));
    TEST_ASSERT_FALSE(cfg.shiftLight.enabled);
    TEST_ASSERT_EQUAL_INT(kShiftRpmDefault, cfg.shiftLight.rpm);

    const std::string on = R"({"schema":1,"shiftLight":{"enabled":true,"rpm":7200}})";
    TEST_ASSERT_TRUE(parseScreenConfig(on.data(), on.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.shiftLight.enabled);
    TEST_ASSERT_EQUAL_INT(7200, cfg.shiftLight.rpm);
    TEST_ASSERT_TRUE(warnings.empty());

    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.shiftLight == cfg.shiftLight);

    const std::string odd = R"({"schema":1,"shiftLight":{"enabled":1,"rpm":50000.4}})";
    TEST_ASSERT_TRUE(parseScreenConfig(odd.data(), odd.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.shiftLight.enabled);
    TEST_ASSERT_EQUAL_INT(kShiftRpmMax, cfg.shiftLight.rpm);
    TEST_ASSERT_EQUAL_UINT(1, warnings.size());

    warnings.clear();
    const std::string low = R"({"schema":1,"shiftLight":{"enabled":false,"rpm":6999.6}})";
    TEST_ASSERT_TRUE(parseScreenConfig(low.data(), low.size(), cfg, warnings, err));
    TEST_ASSERT_FALSE(cfg.shiftLight.enabled);
    TEST_ASSERT_EQUAL_INT(7000, cfg.shiftLight.rpm);
    TEST_ASSERT_TRUE(warnings.empty());

    // The shape and the style are only written when they are not the first of their kind, so the
    // file of a dashboard that does not use them stays as it was.
    TEST_ASSERT_TRUE(cfg.shiftLight.shape == ShiftShape::Top && cfg.shiftLight.style == ShiftStyle::Dots);
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("\"shape\""));
    for (const ShiftShape shape : kShapes) {
        for (const ShiftStyle style : kStyles) {
            cfg.shiftLight = lights(shape, style, 7100);
            const std::string written = serializeScreenConfig(cfg);
            TEST_ASSERT_TRUE(parseScreenConfig(written.data(), written.size(), back, warnings, err));
            TEST_ASSERT_TRUE(back.shiftLight == cfg.shiftLight);
        }
    }
    TEST_ASSERT_TRUE(warnings.empty());
    const std::string newer = R"({"schema":1,"shiftLight":{"enabled":true,"shape":"spiral","style":3}})";
    TEST_ASSERT_TRUE(parseScreenConfig(newer.data(), newer.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.shiftLight == lights(ShiftShape::Top, ShiftStyle::Dots));
    TEST_ASSERT_EQUAL_UINT(1, warnings.size());  // a style that is not a text is none
}

// Engines that warm up and cool down around the limit, lose their temperature and have it back, step by
// step as the web page has them.
void test_cold_engine_same_as_the_web_page() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, readRepoFile("test/fixtures/shift_lights.json")) == DeserializationError::Ok);
    size_t cases = 0;
    for (JsonObjectConst c : doc["cold"].as<JsonArrayConst>()) {
        const std::string name = c["name"];
        // Through display.json, as the dashboard gets it.
        JsonDocument json;
        json["schema"] = 1;
        json["shiftLight"] = c["usual"];
        json["coldEngine"] = c["cold"];
        std::string text;
        serializeJson(json, text);
        ScreenConfig cfg;
        std::vector<std::string> warnings;
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), name.c_str());
        ColdEngine engine;
        engine.configure(cfg.coldEngine, 1);
        for (JsonArrayConst step : c["steps"].as<JsonArrayConst>()) {
            const uint32_t ms = step[0];
            engine.update(step[1].isNull() ? ValueReading{} : fresh(step[1]), ms);
            const std::string at = name + " at " + std::to_string(ms) + " ms";
            TEST_ASSERT_EQUAL_MESSAGE(step[2].as<int>() == 1, engine.cold(), at.c_str());
            const ShiftLightConfig now = engine.cold() ? coldShiftLight(cfg.shiftLight, cfg.coldEngine) : cfg.shiftLight;
            TEST_ASSERT_EQUAL_MESSAGE(step[3].as<int>() == 1, now.enabled, at.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(step[4].as<int>(), now.rpm, at.c_str());
        }
        ++cases;
    }
    TEST_ASSERT_EQUAL(7, cases);
}

// The lights go to the lower RPM and back at once, also in the middle of a flash.
void test_lights_of_a_cold_engine() {
    ColdEngineConfig cold;
    cold.enabled = true;
    const ShiftLightConfig usual = lights(ShiftShape::Half, ShiftStyle::Solid);
    const ShiftLightConfig lower = coldShiftLight(usual, cold);
    TEST_ASSERT_EQUAL(4000, lower.rpm);
    TEST_ASSERT_TRUE(lower.shape == ShiftShape::Half && lower.style == ShiftStyle::Solid);
    ShiftLight s;
    s.configure(lower);
    s.update(fresh(4100), 0);
    TEST_ASSERT_TRUE(s.flashing());
    s.configure(usual);  // warm
    s.update(fresh(4100), 33);
    TEST_ASSERT_EQUAL(0, s.level());
    s.configure(lower);
    s.update(fresh(4100), 66);
    TEST_ASSERT_TRUE(s.flashing() && s.lit(0));
    s.configure(ShiftLightConfig{});  // and with the usual lights off
    s.update(fresh(9000), 99);
    TEST_ASSERT_EQUAL(0, s.level());
}

// Another profile, value or limit starts again; the same settings once more do not.
void test_a_cold_engine_starts_again() {
    ColdEngineConfig cfg;
    cfg.enabled = true;
    ColdEngine e;
    e.configure(cfg, 1);
    e.update(fresh(80), 0);
    TEST_ASSERT_FALSE(e.cold());
    e.update(fresh(68), 5000);  // not 5 under it
    e.configure(cfg, 1);
    e.update(fresh(68), 9000);
    TEST_ASSERT_FALSE(e.cold());
    e.configure(cfg, 2);
    TEST_ASSERT_FALSE(e.cold());  // nothing is known yet
    e.update(fresh(68), 9033);
    TEST_ASSERT_TRUE(e.cold());
    cfg.below = 60;
    e.configure(cfg, 2);
    e.update(fresh(68), 9066);
    TEST_ASSERT_FALSE(e.cold());
    cfg.enabled = false;
    e.configure(cfg, 2);
    e.update(fresh(10), 9099);
    TEST_ASSERT_FALSE(e.cold());
    // Across the moment that millis() starts again.
    cfg.enabled = true;
    e.configure(cfg, 2);
    e.update(fresh(20), 0xFFFFFF00u);
    e.update(fresh(70), 0xFFFFFF80u);
    TEST_ASSERT_TRUE(e.cold());
    e.update(fresh(70), 0x00000400u);
    TEST_ASSERT_FALSE(e.cold());
}

void test_cold_engine_display_json() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    const auto read = [&](const char* cold) {
        const std::string text = std::string(R"({"schema":1,"values":[{"key":"rpm"}],"pages":[{"layout":"grid6"}],"coldEngine":)") + cold + "}";
        warnings.clear();
        TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err));
    };
    // Without it nothing changes, and it is not written.
    read("null");
    TEST_ASSERT_TRUE(cfg.coldEngine == ColdEngineConfig{} && !cfg.coldEngine.on());
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("coldEngine"));

    read(R"({"enabled":true,"key":"768:Oil","below":65.5,"rpm":3800,"color":"#00a0ff"})");
    TEST_ASSERT_TRUE(cfg.coldEngine.on() && warnings.empty());
    TEST_ASSERT_EQUAL_STRING("768:Oil", cfg.coldEngine.key.c_str());
    TEST_ASSERT_EQUAL_FLOAT(65.5f, cfg.coldEngine.below);
    TEST_ASSERT_EQUAL_HEX32(0x00A0FF, cfg.coldEngine.color);
    TEST_ASSERT_EQUAL(1, cfg.sources().size() - 1);  // the RPM, and the signal of the DBC that has to be decoded
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.coldEngine == cfg.coldEngine);

    // One that is off keeps its settings, but needs nothing to be decoded.
    read(R"({"enabled":false,"key":"768:Oil","rpm":3800})");
    TEST_ASSERT_FALSE(cfg.coldEngine.on());
    TEST_ASSERT_EQUAL(1, cfg.sources().size());
    TEST_ASSERT_TRUE(serializeScreenConfig(cfg).find("768:Oil") != std::string::npos);

    // Without a value it is off (the difference that it looked at was removed), and stays so.
    read(R"({"enabled":true,"key":""})");
    TEST_ASSERT_TRUE(!cfg.coldEngine.enabled && cfg.coldEngine.key.empty() && warnings.empty());
    TEST_ASSERT_TRUE(serializeScreenConfig(cfg).find("coldEngine") != std::string::npos);
    // Nor with one that cannot be used; what else is odd has its default or its nearest.
    read(R"({"enabled":true,"key":"no such value"})");
    TEST_ASSERT_TRUE(!cfg.coldEngine.enabled && warnings.size() == 1);
    read(R"({"enabled":true,"below":1e30})");
    TEST_ASSERT_TRUE(!cfg.coldEngine.enabled && warnings.size() == 1);
    read(R"({"enabled":1,"below":"cold","rpm":99999,"color":"blue"})");
    TEST_ASSERT_TRUE(cfg.coldEngine.on() && warnings.size() == 2);
    TEST_ASSERT_EQUAL_FLOAT(70, cfg.coldEngine.below);
    TEST_ASSERT_EQUAL(kShiftRpmMax, cfg.coldEngine.rpm);
    TEST_ASSERT_EQUAL_HEX32(kColdColorDefault, cfg.coldEngine.color);
    read("[1,2]");
    TEST_ASSERT_TRUE(cfg.coldEngine == ColdEngineConfig{});
    // Safe mode is without it.
    cfg.coldEngine.enabled = true;
    TEST_ASSERT_FALSE(safeScreenConfig(cfg).coldEngine.on());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_steps_and_colours);
    RUN_TEST(test_every_shape_has_the_colours_at_the_same_rpm);
    RUN_TEST(test_follows_the_rpm);
    RUN_TEST(test_longer_shapes_follow_the_rpm);
    RUN_TEST(test_off_without_data);
    RUN_TEST(test_which_dots_are_lit);
    RUN_TEST(test_flash_starts_with_the_dots_on);
    RUN_TEST(test_dots_on_screens);
    RUN_TEST(test_solid_band_on_screens);
    RUN_TEST(test_same_as_the_web_page);
    RUN_TEST(test_display_json);
    RUN_TEST(test_cold_engine_same_as_the_web_page);
    RUN_TEST(test_lights_of_a_cold_engine);
    RUN_TEST(test_a_cold_engine_starts_again);
    RUN_TEST(test_cold_engine_display_json);
    return UNITY_END();
}
