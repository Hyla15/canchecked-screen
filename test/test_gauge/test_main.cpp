// Native tests for the analog gauges: styles, default scales, where the dial goes, the
// round tick values and the coloured zones from alert rules. web/js/model/gauge.js has the
// same rules; test/js/gauge.test.mjs checks the same cases.

#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include <dashcore/gauge.h>
#include <dashcore/widget_style.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

CatalogEntry channelEntry(Channel ch) {
    CatalogEntry e;
    e.source = ValueSource::ofChannel(ch);
    e.available = true;
    e.hasRange = true;
    e.rangeMin = channelInfo(ch).plausibleMin;
    e.rangeMax = channelInfo(ch).plausibleMax;
    return e;
}

bool inside(const Rect& r, int16_t w, int16_t h) {
    return !r.empty() && r.x >= 0 && r.y >= 0 && r.right() <= w && r.bottom() <= h;
}

}  // namespace

void test_style_names() {
    WidgetStyle s = WidgetStyle::Number;
    TEST_ASSERT_TRUE(widgetStyleFromName("gauge", s));
    TEST_ASSERT_TRUE(s == WidgetStyle::Gauge);
    TEST_ASSERT_TRUE(widgetStyleFromName("both", s));
    TEST_ASSERT_TRUE(s == WidgetStyle::Both);
    TEST_ASSERT_TRUE(widgetStyleFromName("number", s));
    TEST_ASSERT_TRUE(s == WidgetStyle::Number);
    TEST_ASSERT_FALSE(widgetStyleFromName("dial", s));
    TEST_ASSERT_FALSE(widgetStyleFromName(nullptr, s));
    TEST_ASSERT_TRUE(s == WidgetStyle::Number);  // unchanged
    TEST_ASSERT_EQUAL_STRING("both", widgetStyleName(WidgetStyle::Both));
    TEST_ASSERT_FALSE(hasDial(WidgetStyle::Number));
    TEST_ASSERT_TRUE(hasDial(WidgetStyle::Gauge));
}

void test_default_scales() {
    GaugeScale s;
    TEST_ASSERT_TRUE(defaultGaugeScale(Channel::Rpm, s));
    TEST_ASSERT_EQUAL_FLOAT(0, s.min);
    TEST_ASSERT_EQUAL_FLOAT(8000, s.max);
    TEST_ASSERT_TRUE(defaultGaugeScale(Channel::Clt, s));
    TEST_ASSERT_EQUAL_FLOAT(40, s.min);
    TEST_ASSERT_EQUAL_FLOAT(120, s.max);
    TEST_ASSERT_FALSE(defaultGaugeScale(Channel::ProtectionFlags, s));

    // Every channel but the bit mask has one, and it lies inside the plausible range.
    for (size_t i = 0; i < kChannelCount; ++i) {
        const Channel ch = Channel(i);
        if (ch == Channel::ProtectionFlags) continue;
        TEST_ASSERT_TRUE_MESSAGE(defaultGaugeScale(ch, s), channelInfo(ch).id);
        TEST_ASSERT_TRUE_MESSAGE(s.min < s.max, channelInfo(ch).id);
        TEST_ASSERT_TRUE_MESSAGE(s.min >= channelInfo(ch).plausibleMin && s.max <= channelInfo(ch).plausibleMax,
                                 channelInfo(ch).id);
    }

    // Without one: the plausible range; a signal without a range: 0-100.
    s = defaultGaugeScale(channelEntry(Channel::ProtectionFlags));
    TEST_ASSERT_EQUAL_FLOAT(65535, s.max);
    CatalogEntry sig;
    sig.source = ValueSource::ofSignal(SignalRef{774, false, "Knock"});
    s = defaultGaugeScale(sig);
    TEST_ASSERT_EQUAL_FLOAT(0, s.min);
    TEST_ASSERT_EQUAL_FLOAT(100, s.max);
}

void test_scale_overrides() {
    const CatalogEntry rpm = channelEntry(Channel::Rpm);
    ScreenValue v;
    v.key = "rpm";
    TEST_ASSERT_TRUE(gaugeScaleFor(rpm, &v) == (GaugeScale{0, 8000}));
    TEST_ASSERT_TRUE(gaugeScaleFor(rpm, nullptr) == (GaugeScale{0, 8000}));
    v.hasGaugeMax = true;
    v.gaugeMax = 9000;
    TEST_ASSERT_TRUE(gaugeScaleFor(rpm, &v) == (GaugeScale{0, 9000}));
    v.hasGaugeMin = true;
    v.gaugeMin = 1000;
    TEST_ASSERT_TRUE(gaugeScaleFor(rpm, &v) == (GaugeScale{1000, 9000}));
    // An end below the start: the default.
    v.hasGaugeMax = false;
    v.gaugeMin = 8500;
    TEST_ASSERT_TRUE(gaugeScaleFor(rpm, &v) == (GaugeScale{0, 8000}));
}

void test_geometry_square_and_round_screen() {
    // A whole round screen: a 270° dial in the middle, as large as the area allows.
    GaugeGeometry g = gaugeGeometry(450, 450, WidgetStyle::Both);
    TEST_ASSERT_TRUE(g.valid());
    TEST_ASSERT_EQUAL_FLOAT(135, g.start);
    TEST_ASSERT_EQUAL_FLOAT(270, g.sweep);
    TEST_ASSERT_EQUAL_FLOAT(223, g.r);
    TEST_ASSERT_EQUAL_FLOAT(225, g.cx);
    TEST_ASSERT_EQUAL_FLOAT(225, g.cy);
    TEST_ASSERT_TRUE(inside(g.number, 450, 450));
    TEST_ASSERT_TRUE(inside(g.label, 450, 450));
    TEST_ASSERT_TRUE(g.number.y > g.cy);              // in the opening, under the hub
    TEST_ASSERT_TRUE(g.label.y >= g.number.bottom());  // the label under the digits

    // Gauge only: no digits, the label in the opening.
    g = gaugeGeometry(450, 450, WidgetStyle::Gauge);
    TEST_ASSERT_TRUE(g.number.empty());
    TEST_ASSERT_TRUE(inside(g.label, 450, 450));

    // Too small for a dial.
    TEST_ASSERT_FALSE(gaugeGeometry(40, 30, WidgetStyle::Both).valid());
    TEST_ASSERT_FALSE(gaugeGeometry(0, 0, WidgetStyle::Gauge).valid());
}

void test_geometry_wide_area() {
    // Wide and low: a 180° dial with the label under it is larger than a 270° one.
    GaugeGeometry g = gaugeGeometry(400, 120, WidgetStyle::Gauge);
    TEST_ASSERT_EQUAL_FLOAT(180, g.start);
    TEST_ASSERT_EQUAL_FLOAT(180, g.sweep);
    TEST_ASSERT_TRUE(g.r > 80);
    TEST_ASSERT_TRUE(g.label.y > g.cy);
    // The 270° dial wins when the digits need room too and the area is not that wide.
    g = gaugeGeometry(400, 120, WidgetStyle::Both);
    TEST_ASSERT_EQUAL_FLOAT(270, g.sweep);
    TEST_ASSERT_EQUAL_FLOAT(66, g.r);
    TEST_ASSERT_TRUE(inside(g.number, 400, 120));
}

// Every size from small to large: the dial and its text stay inside the widget.
void test_geometry_stays_inside() {
    for (WidgetStyle style : {WidgetStyle::Gauge, WidgetStyle::Both}) {
        for (int16_t w = 40; w <= 480; w = int16_t(w + 22)) {
            for (int16_t h = 30; h <= 480; h = int16_t(h + 26)) {
                const GaugeGeometry g = gaugeGeometry(w, h, style);
                if (!g.valid()) continue;
                char msg[48];
                snprintf(msg, sizeof msg, "%dx%d %s", w, h, widgetStyleName(style));
                TEST_ASSERT_TRUE_MESSAGE(g.cx - g.r >= 1.9f && g.cx + g.r <= w - 1.9f, msg);
                TEST_ASSERT_TRUE_MESSAGE(g.cy - g.r >= 1.9f, msg);
                if (g.sweep == 270) TEST_ASSERT_TRUE_MESSAGE(g.cy + 0.74f * g.r <= h - 1.9f, msg);
                TEST_ASSERT_TRUE_MESSAGE(inside(g.label, w, h), msg);
                TEST_ASSERT_TRUE_MESSAGE(style == WidgetStyle::Gauge ? g.number.empty() : inside(g.number, w, h), msg);
                // Text never sits where the needle sweeps: in the opening of a 270° dial,
                // under the centre line of a 180° one.
                TEST_ASSERT_TRUE_MESSAGE(g.label.y > g.cy, msg);
                if (!g.number.empty()) TEST_ASSERT_TRUE_MESSAGE(g.number.y > g.cy, msg);
            }
        }
    }
}

void test_fraction_angle_point() {
    const GaugeScale rpm{0, 8000};
    TEST_ASSERT_EQUAL_FLOAT(0.5f, gaugeFraction(4000, rpm));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, gaugeFraction(-300, rpm));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, gaugeFraction(9100, rpm));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, gaugeFraction(NAN, rpm));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, gaugeFraction(5, GaugeScale{3, 3}));

    const GaugeGeometry g = gaugeGeometry(450, 450, WidgetStyle::Both);
    TEST_ASSERT_EQUAL_FLOAT(135, gaugeAngle(g, 0));
    TEST_ASSERT_EQUAL_FLOAT(270, gaugeAngle(g, 0.5f));  // straight up
    TEST_ASSERT_EQUAL_FLOAT(405, gaugeAngle(g, 1));
    float x, y;
    gaugePoint(g, 270, 100, x, y);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, g.cx, x);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, g.cy - 100, y);
    gaugePoint(g, 135, 100, x, y);  // bottom left
    TEST_ASSERT_TRUE(x < g.cx && y > g.cy);
}

void test_ticks() {
    GaugeTicks t = gaugeTicks(GaugeScale{0, 8000}, 8);
    TEST_ASSERT_EQUAL_DOUBLE(1000, t.step);
    TEST_ASSERT_EQUAL(9, t.majors);
    TEST_ASSERT_EQUAL(5, t.minors);
    TEST_ASSERT_EQUAL_DOUBLE(1000, t.divisor);
    TEST_ASSERT_EQUAL_STRING("0", gaugeTickText(t, 0).c_str());
    TEST_ASSERT_EQUAL_STRING("8", gaugeTickText(t, 8000).c_str());

    t = gaugeTicks(GaugeScale{0.7f, 1.3f}, 8);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.1, t.step);
    TEST_ASSERT_EQUAL(7, t.majors);
    TEST_ASSERT_EQUAL(1, t.decimals);
    TEST_ASSERT_EQUAL_STRING("0.7", gaugeTickText(t, t.first).c_str());
    TEST_ASSERT_EQUAL_STRING("1.3", gaugeTickText(t, t.first + 6 * t.step).c_str());

    t = gaugeTicks(GaugeScale{40, 120}, 6);
    TEST_ASSERT_EQUAL_DOUBLE(20, t.step);
    TEST_ASSERT_EQUAL(5, t.majors);
    TEST_ASSERT_EQUAL(4, t.minors);  // steps of 2 x 10^n in quarters
    TEST_ASSERT_EQUAL_DOUBLE(1, t.divisor);

    // A step that divides the scale evenly beats the first one that fits.
    t = gaugeTicks(GaugeScale{0, 150}, 8);
    TEST_ASSERT_EQUAL_DOUBLE(25, t.step);
    TEST_ASSERT_EQUAL(7, t.majors);

    t = gaugeTicks(GaugeScale{-10, 50}, 8);
    TEST_ASSERT_EQUAL_DOUBLE(10, t.step);
    TEST_ASSERT_EQUAL_DOUBLE(-10, t.first);
    TEST_ASSERT_EQUAL_STRING("-10", gaugeTickText(t, -10).c_str());
    TEST_ASSERT_EQUAL_STRING("0", gaugeTickText(t, -1e-9).c_str());  // never "-0"

    // No round step fits evenly: the last tick may come before the end.
    t = gaugeTicks(GaugeScale{0, 700}, 6);
    TEST_ASSERT_EQUAL_DOUBLE(200, t.step);
    TEST_ASSERT_EQUAL(4, t.majors);

    // An odd scale: the first tick is the first round value inside it.
    t = gaugeTicks(GaugeScale{13, 87}, 8);
    TEST_ASSERT_EQUAL_DOUBLE(10, t.step);
    TEST_ASSERT_EQUAL_DOUBLE(20, t.first);
    TEST_ASSERT_EQUAL(7, t.majors);

    // Not two intervals of a round step: the two ends.
    t = gaugeTicks(GaugeScale{0, 1}, 1);
    TEST_ASSERT_EQUAL(2, t.majors);
    TEST_ASSERT_EQUAL_DOUBLE(0, t.first);
    TEST_ASSERT_EQUAL_DOUBLE(1, t.step);

    TEST_ASSERT_EQUAL(0, gaugeTicks(GaugeScale{5, 5}, 8).majors);

    // Room per radius.
    TEST_ASSERT_EQUAL(10, gaugeMaxIntervals(200));
    TEST_ASSERT_EQUAL(4, gaugeMaxIntervals(30));
    TEST_ASSERT_FALSE(gaugeTickLabels(40));
    TEST_ASSERT_TRUE(gaugeTickLabels(60));
}

void test_zones_from_alerts() {
    std::vector<AlertRule> rules(4);
    rules[0].when = AlertWhen::Above;
    rules[0].limit = 105;
    rules[0].color = 0xFF0000;
    rules[1].when = AlertWhen::Below;
    rules[1].limit = 60;
    rules[1].color = 0x0000FF;
    rules[2].when = AlertWhen::Bit;
    rules[2].bit = 3;
    rules[3].when = AlertWhen::Above;
    rules[3].limit = 200;  // beyond the end of the scale: nothing to colour
    const std::vector<GaugeZone> z = gaugeZones(rules, GaugeScale{40, 120});
    TEST_ASSERT_EQUAL(2, z.size());
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.8125f, z[0].from);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, z[0].to);
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, z[0].color);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, z[1].from);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.25f, z[1].to);
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, z[1].color);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_style_names);
    RUN_TEST(test_default_scales);
    RUN_TEST(test_scale_overrides);
    RUN_TEST(test_geometry_square_and_round_screen);
    RUN_TEST(test_geometry_wide_area);
    RUN_TEST(test_geometry_stays_inside);
    RUN_TEST(test_fraction_angle_point);
    RUN_TEST(test_ticks);
    RUN_TEST(test_zones_from_alerts);
    return UNITY_END();
}
