// Native tests for the shift lights: the steps and their colours, following the RPM (with
// hysteresis and flashing), where the dots go on different screens, and display.json.
// test/js/shift_light.test.mjs checks the same numbers for the web page's copy.

#include <unity.h>

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include <dashcore/screen_config.h>
#include <dashcore/shift_light.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

ValueReading fresh(float v) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = v;
    return r;
}

ShiftLight lightAt(int rpm) {
    ShiftLight s;
    ShiftLightConfig cfg;
    cfg.enabled = true;
    cfg.rpm = rpm;
    s.configure(cfg);
    return s;
}

}  // namespace

void test_steps_and_colours() {
    const float expected[] = {5200.0f, 5416.667f, 5633.333f, 5850.0f, 6066.667f, 6283.333f, 6500.0f};
    for (int step = 1; step <= kShiftSteps + 1; ++step) {
        TEST_ASSERT_FLOAT_WITHIN(0.01f, expected[step - 1], shiftStepRpm(6500, step));
    }
    const int steps[kShiftDots] = {1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1};
    const uint32_t g = 0x00FF00, o = 0xFF8C00, r = 0xFF0000;
    const uint32_t colours[kShiftDots] = {g, g, g, o, o, r, o, o, g, g, g};
    for (int i = 0; i < kShiftDots; ++i) {
        TEST_ASSERT_EQUAL_INT(steps[i], shiftDotStep(i));
        TEST_ASSERT_EQUAL_HEX32(colours[i], shiftDotColor(i));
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
    for (int step = 0; step <= kShiftSteps; ++step) {
        s.update(fresh(step == 0 ? 1000 : shiftStepRpm(6500, step) + 1), 0);
        TEST_ASSERT_FALSE(s.flashing());
        for (int i = 0; i < kShiftDots; ++i) TEST_ASSERT_EQUAL(shiftDotStep(i) <= step, s.lit(i));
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
            for (int i = 0; i < kShiftDots; ++i) TEST_ASSERT_EQUAL(ms / 100 % 2 == 0, s.lit(i));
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

void test_dots_on_screens() {
    const Viewport screens[] = {Viewport(466, 466, true),  Viewport(240, 240, true),  Viewport(480, 320, false),
                                Viewport(320, 480, false), Viewport(800, 480, false), Viewport(240, 240, false)};
    for (const Viewport& vp : screens) {
        const std::vector<ShiftDot> dots = shiftLightDots(vp);
        TEST_ASSERT_EQUAL_UINT(size_t(kShiftDots), dots.size());
        const ShiftDot& middle = dots[kShiftDots / 2];
        TEST_ASSERT_EQUAL_INT(vp.cx(), middle.x);
        for (int i = 0; i < kShiftDots; ++i) {
            const ShiftDot& d = dots[size_t(i)];
            const ShiftDot& mirror = dots[size_t(kShiftDots - 1 - i)];
            TEST_ASSERT_EQUAL_INT(2 * vp.cx(), d.x + mirror.x);
            TEST_ASSERT_EQUAL_INT(d.y, mirror.y);
            TEST_ASSERT_TRUE(d.r >= 4 && d.r <= 16);
            TEST_ASSERT_TRUE(d.y >= middle.y);  // the middle one is the highest
            if (i > 0) {
                const ShiftDot& prev = dots[size_t(i - 1)];
                TEST_ASSERT_TRUE_MESSAGE(std::hypot(d.x - prev.x, d.y - prev.y) > d.r + prev.r + 2, "dots touch");
            }
            // The whole dot is visible, also after the pixel shift.
            if (vp.round()) {
                TEST_ASSERT_TRUE(std::hypot(d.x - vp.cx(), d.y - vp.cy()) + d.r + 2 <= vp.radius());
            } else {
                TEST_ASSERT_TRUE(d.x - d.r - 2 >= 0 && d.x + d.r + 2 < vp.width() && d.y - d.r - 2 >= 0);
            }
        }
    }
    // The 466 px round screen of the Waveshare board, as test/js/shift_light.test.mjs.
    const std::vector<ShiftDot> d = shiftLightDots(Viewport(466, 466, true));
    TEST_ASSERT_EQUAL_INT(12, d[0].r);
    TEST_ASSERT_EQUAL_INT(95, d[0].x);
    TEST_ASSERT_EQUAL_INT(68, d[0].y);
    TEST_ASSERT_EQUAL_INT(203, d[4].x);
    TEST_ASSERT_EQUAL_INT(20, d[4].y);
    TEST_ASSERT_EQUAL_INT(233, d[5].x);
    TEST_ASSERT_EQUAL_INT(18, d[5].y);
    TEST_ASSERT_EQUAL_INT(371, d[10].x);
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
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_steps_and_colours);
    RUN_TEST(test_follows_the_rpm);
    RUN_TEST(test_off_without_data);
    RUN_TEST(test_which_dots_are_lit);
    RUN_TEST(test_flash_starts_with_the_dots_on);
    RUN_TEST(test_dots_on_screens);
    RUN_TEST(test_display_json);
    return UNITY_END();
}
