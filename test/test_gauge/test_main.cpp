// Native tests for the analog gauges: styles, default scales, where the dial goes, the
// round tick values and the coloured zones from alert rules; the designs (Classic, Sport,
// Ring, Segments, Vintage) with their looks and the shapes they draw. web/js/model/gauge.js
// and gauge_design.js have the same rules; test/js/gauge.test.mjs checks the same cases, and
// test/fixtures/gauge_designs.json (tools/gauge_trace.mjs) holds what the web computes for
// every design, compared here.

#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/gauge.h>
#include <dashcore/gauge_design.h>
#include <dashcore/needle_sweep.h>
#include <dashcore/widget_style.h>

#include "../support/repo_file.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

CatalogEntry channelEntry(Channel ch) {
    CatalogEntry e;
    e.source = ValueSource::ofChannel(ch);
    e.available = true;
    describeChannel(e, ch);
    return e;
}

bool inside(const Rect& r, int16_t w, int16_t h) {
    return !r.empty() && r.x >= 0 && r.y >= 0 && r.right() <= w && r.bottom() <= h;
}

using testsupport::readRepoFile;

bool sameRect(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

uint32_t hexOf(const char* s) { return s == nullptr ? kNoColor : uint32_t(std::strtoul(s + 1, nullptr, 16)); }

WidgetStyle styleOf(const char* name) {
    WidgetStyle s = WidgetStyle::Number;
    widgetStyleFromName(name, s);
    return s;
}

GaugeDesign designOf(const char* name) {
    GaugeDesign d = GaugeDesign::Classic;
    TEST_ASSERT_TRUE(gaugeDesignFromName(name, d));
    return d;
}

GaugeArc arcOf(const char* name) {
    GaugeArc a = GaugeArc::Auto;
    TEST_ASSERT_TRUE(gaugeArcFromName(name, a));
    return a;
}

GaugeLook lookOf(JsonObjectConst o) {
    GaugeLook l = defaultLook(designOf(o["design"] | "classic"));
    l.arc = arcOf(o["arc"] | "auto");
    l.scaleNumbers = o["scaleNumbers"] | true;
    l.minorTicks = o["minorTicks"] | designMinorTicks(l.design);
    gaugeThicknessFromName(o["needle"] | "normal", l.needle);
    gaugeThicknessFromName(o["band"] | "normal", l.band);
    for (JsonPairConst kv : o["colors"].as<JsonObjectConst>()) {
        LookRole r;
        TEST_ASSERT_TRUE(lookRoleFromName(kv.key().c_str(), r));
        const char* c = kv.value().as<const char*>();
        l.setColor(r, std::strcmp(c, "none") == 0 ? kNoColor : hexOf(c));
    }
    for (JsonPairConst kv : o["opacity"].as<JsonObjectConst>()) {
        LookRole r;
        TEST_ASSERT_TRUE(lookRoleFromName(kv.key().c_str(), r));
        l.setOpacity(r, kv.value().as<int>());
    }
    return l;
}

const char* kindName(GaugeShape::Kind k) {
    switch (k) {
        case GaugeShape::Kind::Arc: return "arc";
        case GaugeShape::Kind::Disc: return "disc";
        case GaugeShape::Kind::Line: return "line";
        case GaugeShape::Kind::Rect: return "rect";
        case GaugeShape::Kind::Num: return "num";
        case GaugeShape::Kind::Text: return "text";
    }
    return "";
}

const char* fontName(GaugeFont f) {
    return f == GaugeFont::SansBold ? "sansBold" : (f == GaugeFont::Serif ? "serif" : "sans");
}

void expectNear(JsonObjectConst o, const char* field, float got, const std::string& where) {
    if (o[field].isNull()) return;
    const float want = o[field].as<float>();
    if (std::fabs(want - got) > 0.02f) {
        const std::string msg = where + ": " + field + " is " + std::to_string(got) + ", the web has " + std::to_string(want);
        TEST_FAIL_MESSAGE(msg.c_str());
    }
}

void expectShapes(JsonArrayConst want, const std::vector<GaugeShape>& got, const std::string& where) {
    if (want.size() != got.size()) {
        const std::string msg = where + ": " + std::to_string(got.size()) + " shapes, the web has " + std::to_string(want.size());
        TEST_FAIL_MESSAGE(msg.c_str());
    }
    size_t i = 0;
    for (JsonObjectConst o : want) {
        const GaugeShape& s = got[i];
        const std::string at = where + " shape " + std::to_string(i++);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["k"] | "", kindName(s.kind), at.c_str());
        const bool line = s.kind == GaugeShape::Kind::Line;
        expectNear(o, line ? "x0" : "x", s.x, at);
        expectNear(o, line ? "y0" : "y", s.y, at);
        expectNear(o, "x1", s.x1, at);
        expectNear(o, "y1", s.y1, at);
        expectNear(o, "t0", s.t0, at);
        expectNear(o, "t1", s.t1, at);
        expectNear(o, "r", s.r, at);
        expectNear(o, "w", s.w, at);
        expectNear(o, "h", s.h, at);
        expectNear(o, "r0", s.r0, at);
        expectNear(o, "r1", s.r1, at);
        expectNear(o, "r2", s.r2, at);
        if (s.cut) expectNear(o, "y0", s.y0, at);
        expectNear(o, "a0", s.a0, at);
        expectNear(o, "a1", s.a1, at);
        expectNear(o, "a", s.a, at);
        expectNear(o, "rIn", s.rIn, at);
        expectNear(o, "size", s.size, at);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(hexOf(o["color"] | static_cast<const char*>(nullptr)), s.color, at.c_str());
        if (!o["text"].isNull()) TEST_ASSERT_EQUAL_STRING_MESSAGE(o["text"] | "", s.text.c_str(), at.c_str());
        if (!o["font"].isNull()) TEST_ASSERT_EQUAL_STRING_MESSAGE(o["font"] | "", fontName(s.font), at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cap0"] | 0, s.cap0 ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cap1"] | 0, s.cap1 ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["hole"] | 0, s.hole ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["block"] | -1, s.block, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["flat"] | 0, s.flat ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cut"] | 0, s.cut ? 1 : 0, at.c_str());
        const char* const veil = s.veil == GaugeShape::Veil::Face ? "face" : (s.veil == GaugeShape::Veil::Track ? "track" : "");
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["veil"] | "", veil, at.c_str());
    }
}

Theme themeOf(JsonObjectConst th) {
    Theme theme;
    theme.background = hexOf(th["background"]);
    theme.value = hexOf(th["value"]);
    theme.label = hexOf(th["label"]);
    theme.unit = hexOf(th["unit"]);
    theme.bar = hexOf(th["bar"]);
    theme.needle = hexOf(th["needle"]);
    return theme;
}

std::vector<GaugeZone> zonesOf(JsonArrayConst list) {
    std::vector<GaugeZone> zones;
    for (JsonObjectConst z : list) zones.push_back({z["from"], z["to"], hexOf(z["color"])});
    return zones;
}

const char* whatName(GaugeText::What w) {
    switch (w) {
        case GaugeText::What::Number: return "number";
        case GaugeText::What::Label: return "label";
        case GaugeText::What::LabelUnit: return "labelUnit";
        case GaugeText::What::Peak: return "peak";
        case GaugeText::What::Name: return "name";
        case GaugeText::What::Plain: return "plain";
        case GaugeText::What::Degrees: return "degrees";
        case GaugeText::What::NumberUnit: return "numberUnit";
        case GaugeText::What::Line: return "line";
        case GaugeText::What::LabelPeak: return "labelPeak";
    }
    return "";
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

void test_design_names_and_defaults() {
    const char* names[] = {"classic", "sport", "ring",  "segments", "vintage", "zones", "peak",
                           "middle",  "picture", "swell", "rays",   "level",   "rolling",
                           "rings",   "halves",  "gear",  "trio",   "bars",    "quarters"};
    TEST_ASSERT_EQUAL(kGaugeDesigns, sizeof names / sizeof names[0]);
    for (int i = 0; i < int(kGaugeDesigns); ++i) {
        GaugeDesign d;
        TEST_ASSERT_TRUE(gaugeDesignFromName(names[i], d));
        TEST_ASSERT_EQUAL_STRING(names[i], gaugeDesignName(d));
    }
    GaugeDesign d;
    TEST_ASSERT_FALSE(gaugeDesignFromName("fancy", d));
    TEST_ASSERT_EQUAL_FLOAT(24, gaugeDesignMinRadius(GaugeDesign::Classic));
    TEST_ASSERT_EQUAL_FLOAT(32, gaugeDesignMinRadius(GaugeDesign::Segments));
    // A design without a face of its own draws on black: none of its colours is (nearly) black.
    for (int i = 0; i < int(kGaugeDesigns); ++i) {
        if (std::strcmp(designDefaultColor(GaugeDesign(i), LookRole::Face), "none") != 0) continue;
        for (size_t r = 0; r < kLookRoles; ++r) {
            const char* c = designDefaultColor(GaugeDesign(i), LookRole(r));
            if (c == nullptr || c[0] != '#') continue;
            if (LookRole(r) == LookRole::Face || LookRole(r) == LookRole::Track) continue;
            const uint32_t v = hexOf(c);
            const uint32_t brightest = std::max({v >> 16, (v >> 8) & 0xFF, v & 0xFF});
            TEST_ASSERT_TRUE_MESSAGE(brightest >= 0x28, c);
        }
    }
    TEST_ASSERT_FALSE(designHasNeedle(GaugeDesign::Ring));
    TEST_ASSERT_TRUE(designHasBand(GaugeDesign::Segments));
    TEST_ASSERT_FALSE(designMinorTicks(GaugeDesign::Ring));
    TEST_ASSERT_TRUE(designMinorTicks(GaugeDesign::Vintage));
}

void test_look_colors_and_defaults() {
    GaugeLook l = defaultLook(GaugeDesign::Sport);
    TEST_ASSERT_TRUE(l == defaultLook(GaugeDesign::Sport));
    TEST_ASSERT_FALSE(isDefaultLook(l));
    TEST_ASSERT_TRUE(isDefaultLook(defaultLook(GaugeDesign::Classic)));
    l.setColor(LookRole::Rim, 0xE0262C);  // the default: not kept
    TEST_ASSERT_FALSE(l.hasOwn(LookRole::Rim));
    l.setColor(LookRole::Rim, 0x00FF00);
    TEST_ASSERT_TRUE(l.hasOwn(LookRole::Rim));
    l.setColor(LookRole::Track, 0x123456);  // Sport has no track
    TEST_ASSERT_FALSE(l.hasOwn(LookRole::Track));
    l.setColor(LookRole::Rim, 0x00FF00);
    l.setColor(LookRole::Rim, kNoColor);  // only the face may be none: back to the default
    TEST_ASSERT_FALSE(l.hasOwn(LookRole::Rim));
    l.setColor(LookRole::Rim, 0x00FF00);
    l.setColor(LookRole::Face, kNoColor);
    TEST_ASSERT_TRUE(l.hasOwn(LookRole::Face));
    Theme t;
    const LookColors c = lookColors(l, t);
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, c[LookRole::Rim]);
    TEST_ASSERT_EQUAL_HEX32(kNoColor, c[LookRole::Face]);
    // Classic takes the theme's colours.
    const LookColors classic = lookColors(defaultLook(GaugeDesign::Classic), t);
    TEST_ASSERT_EQUAL_HEX32(t.label, classic[LookRole::Rim]);
    TEST_ASSERT_EQUAL_HEX32(t.unit, classic[LookRole::Major]);
    TEST_ASSERT_EQUAL_HEX32(t.needle, classic[LookRole::Needle]);
    TEST_ASSERT_EQUAL_HEX32(t.value, classic[LookRole::Digits]);
    TEST_ASSERT_EQUAL_HEX32(kNoColor, classic[LookRole::Face]);
    TEST_ASSERT_EQUAL_HEX32(0x808080, mixColor(0x000000, 0xFFFFFF, 0.5f));
}

// Classic with its defaults is the dial as it was: the same geometry as without a look.
void test_classic_is_the_old_dial() {
    for (int w = 40; w <= 466; w += 37) {
        for (int h = 30; h <= 466; h += 41) {
            for (WidgetStyle st : {WidgetStyle::Gauge, WidgetStyle::Both}) {
                const GaugeGeometry a = gaugeGeometry(int16_t(w), int16_t(h), st);
                const GaugeGeometry b = gaugeGeometry(int16_t(w), int16_t(h), st, GaugeDesign::Classic, GaugeArc::Auto);
                TEST_ASSERT_EQUAL(a.valid(), b.valid());
                TEST_ASSERT_EQUAL_FLOAT(a.r, b.r);
                TEST_ASSERT_EQUAL_FLOAT(a.cx, b.cx);
                TEST_ASSERT_EQUAL_FLOAT(a.cy, b.cy);
                TEST_ASSERT_EQUAL_FLOAT(a.start, b.start);
                TEST_ASSERT_EQUAL_FLOAT(a.sweep, b.sweep);
                TEST_ASSERT_TRUE(sameRect(a.number, b.number));
                TEST_ASSERT_TRUE(sameRect(a.label, b.label));
            }
        }
    }
}

// Every design and arc: the same place for the dial as the web computes.
void test_geometry_matches_the_web() {
    const std::string text = readRepoFile("test/fixtures/gauge_designs.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    size_t n = 0;
    for (JsonArrayConst c : doc["geometry"].as<JsonArrayConst>()) {
        const int16_t w = c[0], h = c[1];
        const GaugeGeometry g = gaugeGeometry(w, h, styleOf(c[2]), designOf(c[3]), arcOf(c[4]));
        char where[96];
        std::snprintf(where, sizeof where, "%dx%d %s %s %s", w, h, c[2].as<const char*>(), c[3].as<const char*>(),
                      c[4].as<const char*>());
        TEST_ASSERT_EQUAL_MESSAGE(c[5].as<int>(), g.valid() ? 1 : 0, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[6].as<float>(), g.cx, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[7].as<float>(), g.cy, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[8].as<float>(), g.r, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[9].as<float>(), g.start, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[10].as<float>(), g.sweep, where);
        TEST_ASSERT_EQUAL_MESSAGE(c[11].as<int>(), g.half ? 1 : 0, where);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c[12].as<float>(), g.bottom, where);
        for (int k = 0; k < 2; ++k) {
            JsonArrayConst b = c[13 + k];
            const Rect& r = k == 0 ? g.number : g.label;
            if (b.isNull()) {
                TEST_ASSERT_TRUE_MESSAGE(r.empty(), where);
                continue;
            }
            TEST_ASSERT_EQUAL_MESSAGE(b[0].as<int>(), r.x, where);
            TEST_ASSERT_EQUAL_MESSAGE(b[1].as<int>(), r.y, where);
            TEST_ASSERT_EQUAL_MESSAGE(b[2].as<int>(), r.w, where);
            TEST_ASSERT_EQUAL_MESSAGE(b[3].as<int>(), r.h, where);
        }
        ++n;
    }
    TEST_ASSERT_EQUAL(8 * 2 * 4 * kGaugeDesigns, n);
}

// The shapes of every design, with its defaults and with a look of its own: as the web.
void test_shapes_match_the_web() {
    const std::string text = readRepoFile("test/fixtures/gauge_designs.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    const Theme theme = themeOf(doc["theme"]);
    const std::vector<GaugeZone> zones = zonesOf(doc["zones"]);
    size_t n = 0;
    for (JsonObjectConst c : doc["shapes"].as<JsonArrayConst>()) {
        const GaugeLook look = lookOf(c["look"]);
        const GaugeGeometry g = gaugeGeometry(c["w"], c["h"], styleOf(c["style"]), look.design, look.arc);
        TEST_ASSERT_TRUE(g.valid());
        const GaugeScale scale{c["scale"]["min"], c["scale"]["max"]};
        const LookColors colors = lookColors(look, theme);
        const std::string where = std::string(gaugeDesignName(look.design)) + " " + std::to_string(c["w"].as<int>()) +
                                  "x" + std::to_string(c["h"].as<int>()) + (look.own ? " (own look)" : "");
        std::vector<GaugeShape> shapes;
        dialShapes(g, look, colors, scale, zones, shapes);
        expectShapes(c["dial"], shapes, where + " dial");
        ValueShapeColors vc;
        vc.background = theme.background;
        valueShapes(g, look, colors, zones, true, 0.37f, vc, shapes);
        expectShapes(c["value"], shapes, where + " at 0.37");
        ValueShapeColors alert = vc;
        alert.alert = 0xFFD000;
        valueShapes(g, look, colors, zones, true, 0.93f, alert, shapes);
        expectShapes(c["alert"], shapes, where + " alert");
        valueShapes(g, look, colors, zones, false, 0, vc, shapes);
        expectShapes(c["stale"], shapes, where + " stale");
        peakShapes(g, look, colors, 0.7f, vc.background, shapes);
        expectShapes(c["peak"], shapes, where + " peak");
        ++n;
    }
    TEST_ASSERT_EQUAL(20, n);
}

// The designs on a plate: the shapes and texts, for every kind of value, as the web.
void test_plates_match_the_web() {
    const std::string text = readRepoFile("test/fixtures/gauge_designs.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    const Theme theme = themeOf(doc["theme"]);
    size_t n = 0;
    for (JsonObjectConst p : doc["plates"].as<JsonArrayConst>()) {
        const GaugeLook look = lookOf(p["look"]);
        const WidgetStyle style = styleOf(p["style"]);
        const GaugeGeometry g = gaugeGeometry(p["w"], p["h"], style, look.design, look.arc);
        TEST_ASSERT_TRUE(g.valid() && designHasPlate(look.design));
        const LookColors colors = lookColors(look, theme);
        const std::string where = std::string(gaugeDesignName(look.design)) + " " + (p["style"] | "") + (look.own ? " (own look)" : "");

        const std::vector<GaugeText> texts = plateTexts(g, look, style == WidgetStyle::Both);
        TEST_ASSERT_EQUAL_MESSAGE(p["texts"].size(), texts.size(), where.c_str());
        size_t t = 0;
        for (JsonObjectConst o : p["texts"].as<JsonArrayConst>()) {
            TEST_ASSERT_EQUAL_STRING_MESSAGE(o["what"] | "", whatName(texts[t].what), where.c_str());
            TEST_ASSERT_EQUAL_STRING_MESSAGE(o["color"] | "", lookRoleName(texts[t].color), where.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(o["value"].as<int>(), texts[t].value, where.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(o["own"].as<bool>(), texts[t].own, where.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(o["onPatch"].as<bool>(), texts[t].onPatch, where.c_str());
            expectNear(o, "x", texts[t].x, where);
            expectNear(o, "baseline", texts[t].baseline, where);
            expectNear(o, "size", texts[t].size, where);
            expectNear(o, "room", texts[t].room, where);
            ++t;
        }

        int number = 0;
        for (JsonObjectConst c : p["cases"].as<JsonArrayConst>()) {
            std::vector<GaugeValue> values;
            for (JsonObjectConst o : c["values"].as<JsonArrayConst>()) {
                GaugeValue v;
                v.scale = GaugeScale{o["scale"]["min"], o["scale"]["max"]};
                v.zones = zonesOf(o["zones"]);
                v.low = o["low"] | GaugeValue::kZoneLow;
                v.high = o["high"] | GaugeValue::kZoneHigh;
                v.middle = o["middle"] | 0.5f;
                v.fresh = o["fresh"] | false;
                v.fraction = o["fraction"] | 0.0f;
                v.peak = o["peak"] | -1.0f;
                v.color = hexOf(o["color"] | static_cast<const char*>(nullptr));
                v.used = o["used"] | true;
                v.fill = hexOf(o["fill"] | "#FFFFFF");
                v.patch = hexOf(o["patch"] | static_cast<const char*>(nullptr));
                values.push_back(v);
            }
            const std::string at = where + " case " + std::to_string(number++);
            std::vector<GaugeShape> shapes;
            dialShapes(g, look, colors, values, shapes);
            expectShapes(c["dial"], shapes, at + " dial");
            ValueShapeColors vc;
            vc.background = theme.background;
            valueShapes(g, look, colors, values, vc, shapes);
            expectShapes(c["value"], shapes, at + " value");
            ++n;
        }
    }
    TEST_ASSERT_EQUAL((kGaugeDesigns - 5) * 4 * 4, n);

    // The colours of the values of a design with more than one.
    size_t designs = 0;
    for (JsonPairConst kv : doc["parts"].as<JsonObjectConst>()) {
        const GaugeDesign d = designOf(kv.key().c_str());
        JsonArrayConst colors = kv.value();
        TEST_ASSERT_EQUAL_MESSAGE(colors.size(), designValues(d), kv.key().c_str());
        for (size_t i = 0; i < colors.size(); ++i) TEST_ASSERT_EQUAL_HEX32(hexOf(colors[i]), designValueColor(d, i));
        ++designs;
    }
    for (size_t d = 0; d < kGaugeDesigns; ++d) designs -= designValues(GaugeDesign(d)) > 1;
    TEST_ASSERT_EQUAL(0, designs);
}

void test_ring_and_blocks() {
    const GaugeLook ring = defaultLook(GaugeDesign::Ring);
    const GaugeGeometry g = gaugeGeometry(300, 300, WidgetStyle::Both, GaugeDesign::Ring, GaugeArc::Auto);
    float outer, inner;
    bandRadii(g, ring, outer, inner);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, g.r - 1, outer);
    TEST_ASSERT_TRUE(inner < outer && inner > g.r * 0.7f);
    GaugeLook thick = ring;
    thick.band = GaugeThickness::Thick;
    float o2, i2;
    bandRadii(g, thick, o2, i2);
    TEST_ASSERT_TRUE(i2 < inner);

    // The fill: nothing at 0, one round-ended piece, cut where it crosses a zone.
    const LookColors c = lookColors(ring, Theme{});
    std::vector<GaugeShape> s;
    valueShapes(g, ring, c, {}, true, 0, ValueShapeColors{}, s);
    TEST_ASSERT_EQUAL(0, s.size());
    valueShapes(g, ring, c, {}, true, 0.5f, ValueShapeColors{}, s);
    TEST_ASSERT_EQUAL(1, s.size());
    TEST_ASSERT_TRUE(s[0].cap0 && s[0].cap1);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, gaugeAngle(g, 0.5f), s[0].a1);
    const std::vector<GaugeZone> zones = {{0.4f, 1.0f, 0xFF0000}};
    valueShapes(g, ring, c, zones, true, 0.6f, ValueShapeColors{}, s);
    TEST_ASSERT_EQUAL(2, s.size());
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, s[1].color);
    TEST_ASSERT_FALSE(s[0].cap1);

    // Blocks: a sensible count, lit by the value, each inside the sweep.
    const GaugeLook seg = defaultLook(GaugeDesign::Segments);
    const GaugeGeometry sg = gaugeGeometry(300, 300, WidgetStyle::Both, GaugeDesign::Segments, GaugeArc::Auto);
    const int n = segmentCount(sg, seg);
    TEST_ASSERT_TRUE(n >= 10 && n <= 48);
    TEST_ASSERT_EQUAL(0, segmentsLit(0, n));
    TEST_ASSERT_EQUAL(n, segmentsLit(1, n));
    TEST_ASSERT_EQUAL(int(std::lround(0.5f * float(n))), segmentsLit(0.5f, n));
    float a0, a1, b0, b1;
    segmentAngles(sg, n, 0, a0, a1);
    TEST_ASSERT_TRUE(a0 > sg.start && a1 > a0);
    segmentAngles(sg, n, n - 1, b0, b1);
    TEST_ASSERT_TRUE(b1 < sg.start + sg.sweep);
    const LookColors sc = lookColors(seg, Theme{});
    valueShapes(sg, seg, sc, {}, true, 0.5f, ValueShapeColors{}, s);
    TEST_ASSERT_EQUAL(segmentsLit(0.5f, n), int(s.size()));
    for (size_t i = 0; i < s.size(); ++i) TEST_ASSERT_EQUAL(int(i), s[i].block);
    std::vector<GaugeShape> dial;
    dialShapes(sg, seg, sc, GaugeScale{0, 100}, {}, dial);
    int blocks = 0;
    for (const GaugeShape& d : dial) blocks += d.block >= 0 ? 1 : 0;
    TEST_ASSERT_EQUAL(n, blocks);  // every block is in the dial, dimmed
}

// A place too small for a design's dial shows the number; each design has its minimum.
void test_needles_swing_once() {
    NeedleSweep s;
    TEST_ASSERT_EQUAL_FLOAT(0, s.share(1000));
    s.arm();
    TEST_ASSERT_TRUE(s.on());
    // It begins with the first update that asks, however late that is, and also when the clock turns over.
    for (const uint32_t start : {5000u, 0xFFFFFF00u}) {
        s.arm();
        TEST_ASSERT_EQUAL_FLOAT(0, s.share(start));
        float before = 0, most = 0;
        bool back = false;
        for (uint32_t t = 33; t < NeedleSweep::kMs; t += 33) {
            const float now = s.share(start + t);
            if (now < before) back = true;
            TEST_ASSERT_TRUE_MESSAGE(back ? now <= before : now >= before, "up, and then down");
            most = std::max(most, now);
            before = now;
        }
        TEST_ASSERT_TRUE(most > 0.98f && before < 0.02f && s.on());
        TEST_ASSERT_EQUAL_FLOAT(0, s.share(start + NeedleSweep::kMs));
        TEST_ASSERT_FALSE(s.on());
    }
    s.arm();
    s.share(0);
    s.stop();
    TEST_ASSERT_EQUAL_FLOAT(0, s.share(500));

    // From where the needle is to the end; without a value from where the meter is empty.
    const GaugeScale scale{40, 120};
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = 60;
    sweepMeter(r, scale, 0, 0);
    TEST_ASSERT_EQUAL_FLOAT(60, r.value);
    sweepMeter(r, scale, 0.5f, 0);
    TEST_ASSERT_EQUAL_FLOAT(90, r.value);
    sweepMeter(r, scale, 1, 0);
    TEST_ASSERT_EQUAL_FLOAT(120, r.value);
    ValueReading none;
    sweepMeter(none, scale, 0, 0.5f);
    TEST_ASSERT_TRUE(none.state != ValueState::Fresh);
    sweepMeter(none, scale, 0.5f, 0.5f);
    TEST_ASSERT_TRUE(none.state == ValueState::Fresh);
    TEST_ASSERT_EQUAL_FLOAT(100, none.value);
}

void test_design_minimum_size() {
    for (int d = 0; d < int(kGaugeDesigns); ++d) {
        const GaugeDesign design = GaugeDesign(d);
        bool seenSmall = false, seenBig = false;
        for (int side = 30; side <= 140; side += 2) {
            const GaugeGeometry g = gaugeGeometry(int16_t(side), int16_t(side), WidgetStyle::Both, design, GaugeArc::Auto);
            if (g.valid()) {
                TEST_ASSERT_TRUE(g.r >= gaugeDesignMinRadius(design));
                seenBig = true;
            } else {
                TEST_ASSERT_FALSE(seenBig);  // once it fits, larger fits too
                seenSmall = true;
            }
        }
        TEST_ASSERT_TRUE(seenSmall && seenBig);
    }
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
    RUN_TEST(test_design_names_and_defaults);
    RUN_TEST(test_look_colors_and_defaults);
    RUN_TEST(test_classic_is_the_old_dial);
    RUN_TEST(test_geometry_matches_the_web);
    RUN_TEST(test_shapes_match_the_web);
    RUN_TEST(test_plates_match_the_web);
    RUN_TEST(test_ring_and_blocks);
    RUN_TEST(test_needles_swing_once);
    RUN_TEST(test_design_minimum_size);
    return UNITY_END();
}
