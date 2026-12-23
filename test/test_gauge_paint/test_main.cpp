// Native tests for how a gauge on a plate gets into its pixels (gauge_paint.h): what is drawn again
// after a change gives the same picture as drawing all of it, on a screen turned any way, and it
// is only a small part of it.

#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <dashcore/fast_math.h>
#include <dashcore/gauge_design.h>
#include <dashcore/gauge_paint.h>
#include <dashcore/plate_gauge.h>

#include "../support/helper_thread.h"
#include "../support/picture.h"

using namespace dash;
using testsupport::Blocks;
using testsupport::Picture;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint16_t kNothing = 0x0001, kFaceInk = 0x0801, kTrackInk = 0x0821;

// A gauge with one value in a picture.
struct Gauge {
    Gauge(GaugeDesign d, const Rect& area, uint8_t rotation, bool veils = false) : look(defaultLook(d)), picture(area, rotation) {
        text.to = &picture;
        geo = gaugeGeometry(area.w, area.h, WidgetStyle::Both, d, look.arc);
        colors = lookColors(look, Theme{});
        inks.nothing = kNothing;
        inks.face = veils ? kFaceInk : toRgb565(colors[LookRole::Face]);
        inks.track = kTrackInk;
        inks.faceVeil = inks.trackVeil = veils;
        value.scale = GaugeScale{0, 8000};
        value.zones = {GaugeZone{0.8f, 1.0f, 0xFF2020}};
    }
    // One for every place of the design, each somewhere else on its scale.
    std::vector<GaugeValue> values() const {
        std::vector<GaugeValue> all(designValues(look.design), value);
        for (size_t i = 0; i < all.size(); ++i) {
            all[i].fraction = std::fmod(value.fraction + 0.17f * float(i), 1.0f);
            all[i].fill = designValueColor(look.design, i);
            if (i == 1) all[i].patch = patch;
        }
        return all;
    }
    void start() {
        std::vector<GaugeShape> dial;
        dialShapes(geo, look, colors, values(), dial);
        scene.begin(picture.canvas, inks, nullptr, help);
        scene.setDial(dial);
        seen = std::make_unique<SparseBlock>(sparse());
    }
    // The picture as the compositor has it.
    SparseBlock sparse() const {
        SparseBlock s(picture.canvas.pixels, panelColor(inks.nothing));
        if (inks.faceVeil) s.setVeil(0, Veil{panelColor(inks.face), 0x39E7, 128});
        if (inks.trackVeil) s.setVeil(1, Veil{panelColor(inks.track), 0x7BEF, 64});
        return s;
    }
    // Whether the compositor knows of everything there is, without having looked at all of it.
    bool allSeen() const {
        SparseBlock all = sparse();
        all.look(all.area());
        std::vector<uint16_t> want(picture.px.size(), 0x1234), got = want;
        all.layOver(PixelBlock{want.data(), all.area()});
        seen->layOver(PixelBlock{got.data(), all.area()});
        return want == got;
    }
    const std::vector<Rect>& draw() {
        std::vector<GaugeShape> shapes;
        valueShapes(geo, look, colors, values(), ValueShapeColors{}, shapes);
        std::vector<PlacedText> texts;
        const std::string number = value.fresh ? std::to_string(int(std::lround(value.fraction * 8000))) : "--";
        for (const GaugeText& t : plateTexts(geo, look, true)) {
            if ((t.what == GaugeText::What::Peak && value.peak < 0) || t.what == GaugeText::What::ColdValue) continue;
            const bool digits = t.what != GaugeText::What::Label && t.what != GaugeText::What::ColdMax && t.what != GaugeText::What::Name && t.what != GaugeText::What::LabelPeak && t.what != GaugeText::What::Peak;
            texts.push_back(placeText(text, t, digits ? number : label, digits ? "u" : "", digits ? "8888" : label));
            texts.back().color = toRgb565(colors[t.color]);
            texts.back().unitColor = toRgb565(colors[LookRole::Unit]);
        }
        return scene.draw(shapes, texts, text, seen.get());
    }

    GaugeLook look;
    Picture picture;
    Blocks text;
    GaugeGeometry geo;
    LookColors colors;
    PlateInks inks;
    GaugeValue value;
    uint32_t patch = kNoColor;  // behind the second value
    std::string label = "RPM";
    SharedWork* help = nullptr;
    PlateScene scene;
    std::unique_ptr<SparseBlock> seen;
};

size_t pixelsIn(const std::vector<Rect>& parts) {
    size_t n = 0;
    for (const Rect& r : parts) n += size_t(r.w) * r.h;
    return n;
}

// How far two colours are apart in their worst part (of 63).
int apart(uint16_t a, uint16_t b) {
    a = panelColor(a);
    b = panelColor(b);
    return std::max({2 * std::abs((a >> 11) - (b >> 11)), std::abs(((a >> 5) & 63) - ((b >> 5) & 63)), 2 * std::abs((a & 31) - (b & 31))});
}

}  // namespace

// Whatever a value does, drawing what changed gives what drawing all of it gives, also when two cores draw
// it together.
void test_a_change_gives_the_whole_picture() {
    HelperThread thread;
    std::mt19937 rnd(7);
    const Rect places[] = {{2, 2, 462, 462}, {40, 100, 180, 150}, {200, 60, 90, 120}};
    for (size_t d = size_t(GaugeDesign::Zones); d < kGaugeDesigns; ++d) {
        for (uint8_t rotation = 0; rotation < 4; ++rotation) {
            for (const Rect& place : places) {
                for (const bool veils : {false, true}) {
                    if (veils && rotation != 1) continue;
                    Gauge g(GaugeDesign(d), place, rotation, veils);
                    g.patch = place.w == 180 ? 0xC00000 : kNoColor;
                    TEST_ASSERT_TRUE(g.geo.valid());
                    g.help = &thread;
                    g.start();
                    g.draw();
                    float f = 0.3f;
                    for (int step = 0; step < (place.w > 400 ? 14 : 30); ++step) {
                        f += (float(rnd() % 1000) / 1000 - 0.45f) * (step % 5 == 0 ? 0.8f : 0.06f);
                        f = std::max(0.0f, std::min(1.0f, f));
                        g.value.fresh = step % 9 != 8;
                        g.value.fraction = f;
                        g.value.peak = std::max(g.value.peak, step > 3 ? f : -1.0f);
                        g.value.color = step % 7 == 6 ? 0xFFD000 : kNoColor;
                        g.label = step % 6 == 5 ? "TOO HIGH" : "RPM";
                        g.draw();
                        TEST_ASSERT_TRUE_MESSAGE(g.allSeen(), gaugeDesignName(GaugeDesign(d)));

                        Gauge all(GaugeDesign(d), place, rotation, veils);
                        all.value = g.value;
                        all.label = g.label;
                        all.patch = g.patch;
                        all.start();
                        all.draw();
                        size_t different = 0;
                        for (size_t i = 0; i < g.picture.px.size(); ++i) {
                            const int by = apart(g.picture.px[i], all.picture.px[i]);
                            if (by == 0) continue;
                            ++different;
                            // The band of Swell gets thicker at the same pace, but for the rounding.
                            if (by > 4) {
                                char at[120];
                                std::snprintf(at, sizeof at, "%s turned %d, %dx%d, step %d: pixel %d,%d is %04X, not %04X", gaugeDesignName(GaugeDesign(d)),
                                              rotation, place.w, place.h, step, int(i % size_t(g.picture.canvas.pixels.area.w)),
                                              int(i / size_t(g.picture.canvas.pixels.area.w)), panelColor(g.picture.px[i]), panelColor(all.picture.px[i]));
                                TEST_FAIL_MESSAGE(at);
                            }
                        }
                        TEST_ASSERT_LESS_OR_EQUAL_MESSAGE(GaugeDesign(d) == GaugeDesign::Swell ? 60 : 0, different, gaugeDesignName(GaugeDesign(d)));
                    }
                }
            }
        }
    }
}

// Turning the screen turns the picture, to the pixel but for the rounding of the soft edges.
void test_turned_the_same() {
    for (size_t d = size_t(GaugeDesign::Zones); d < kGaugeDesigns; ++d) {
        const Rect place{60, 40, 240, 240};
        Gauge up(GaugeDesign(d), place, 0);
        up.value.fresh = true;
        up.value.fraction = 0.63f;
        up.value.peak = 0.81f;
        up.start();
        up.draw();
        for (uint8_t rotation = 1; rotation < 4; ++rotation) {
            Gauge g(GaugeDesign(d), place, rotation);
            g.value = up.value;
            g.start();
            g.draw();
            size_t different = 0;
            for (int y = 0; y < place.h; ++y) {
                for (int x = 0; x < place.w; ++x) different += apart(panelColor(up.picture.at(x, y)), panelColor(g.picture.at(x, y))) > 6;
            }
            TEST_ASSERT_LESS_THAN_MESSAGE(12, different, gaugeDesignName(GaugeDesign(d)));
        }
    }
}

// A value that moves one step of its scale leaves nearly all of a large gauge alone.
void test_only_what_changed() {
    struct {
        GaugeDesign design;
        size_t most;  // pixels, of the 213444 of the widget, with a number that changes completely
    } const kMost[] = {
        {GaugeDesign::Zones, 36000}, {GaugeDesign::Peak, 30000}, {GaugeDesign::Middle, 30000}, {GaugeDesign::Picture, 30000},
        {GaugeDesign::Swell, 30000}, {GaugeDesign::Rays, 32000}, {GaugeDesign::Level, 48000},  {GaugeDesign::Rolling, 95000},
        {GaugeDesign::Limit, 36000},
        {GaugeDesign::Rings, 40000}, {GaugeDesign::Halves, 55000}, {GaugeDesign::Gear, 62000}, {GaugeDesign::Trio, 32000},
        {GaugeDesign::Bars, 40000},  {GaugeDesign::Quarters, 82000},
    };
    for (const auto& m : kMost) {
        Gauge g(m.design, Rect{2, 2, 462, 462}, 0);
        g.value.zones.clear();
        g.value.fresh = true;
        g.value.fraction = designValues(m.design) > 1 ? 0.02f : 0.3f;  // no value falls back to its start
        g.start();
        g.draw();
        size_t worst = 0;
        for (int i = 0; i < 60; ++i) {
            g.value.fraction += 0.01f;
            worst = std::max(worst, pixelsIn(g.draw()));
        }
        char at[80];
        std::snprintf(at, sizeof at, "%s: %u pixels", gaugeDesignName(m.design), unsigned(worst));
        TEST_MESSAGE(at);
        TEST_ASSERT_LESS_THAN_MESSAGE(m.most, worst, at);
        TEST_ASSERT_TRUE_MESSAGE(g.draw().empty(), "nothing changed");
    }
}

// What the loops per pixel use instead of the slow functions of the chip.
void test_fast_math_is_close_enough() {
    float root = 0, inverse = 0, angle = 0;
    for (float v = 0.0001f; v < 600000; v *= 1.0007f) {
        root = std::max(root, std::fabs(fastRoot(v) / std::sqrt(v) - 1));
        inverse = std::max(inverse, std::fabs(fastInverse(v) * v - 1));
        const float x = std::cos(v), y = std::sin(v);
        if (std::fabs(std::atan2(y, x)) < 3.1415f) angle = std::max(angle, std::fabs(fastAngle(y * v, x * v) - std::atan2(y, x)));
    }
    TEST_ASSERT_TRUE(root < 1e-6f);
    TEST_ASSERT_TRUE(inverse < 1e-6f);
    TEST_ASSERT_TRUE(angle < 2e-5f);
    TEST_ASSERT_EQUAL_FLOAT(0, fastRoot(0));
    TEST_ASSERT_EQUAL_FLOAT(0, fastRoot(-3));
    TEST_ASSERT_EQUAL_FLOAT(0, fastAngle(0, 0));
    for (int i = -40; i <= 440; ++i) {
        const float v = float(i) / 40;  // through whole numbers, and past both ends
        TEST_ASSERT_EQUAL(std::max(1, std::min(9, int(std::floor(v)))), clampDown(v, 1, 9));
        TEST_ASSERT_EQUAL(std::max(1, std::min(9, int(std::ceil(v)))), clampUp(v, 1, 9));
    }
}

// The edges lie where the shapes say: what they cover, counted, is their size.
void test_shapes_cover_their_size() {
    const Rect area{0, 0, 200, 200};
    const auto covered = [&](const GaugeShape& s, uint8_t rotation) {
        Picture p(area, rotation);
        std::fill(p.px.begin(), p.px.end(), uint16_t(0));
        PlateInks inks;
        ShapePainter painter;
        painter.prepare(p.canvas, inks, {s});
        const Rect all = p.canvas.pixels.area;
        ShapePainter::Part in;
        painter.begin(all, in);
        for (int y = all.y; y < all.bottom(); ++y) ShapePainter::paintRow(in, y, p.canvas.pixels.at(0, y));
        double sum = 0;
        for (const uint16_t c : p.px) sum += (panelColor(c) >> 5 & 63) / 63.0;
        return sum;
    };
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        GaugeShape s;
        s.color = 0xFFFFFF;
        s.kind = GaugeShape::Kind::Disc;
        s.x = s.y = 100;
        s.r = 80.3f;
        TEST_ASSERT_FLOAT_WITHIN(40, 3.14159f * 80.3f * 80.3f, covered(s, rotation));
        s.r = 4.4f;  // a small one is painted in another way
        TEST_ASSERT_FLOAT_WITHIN(1, 3.14159f * 4.4f * 4.4f, covered(s, rotation));
        s.r = 80.3f;
        s.cut = true;
        s.y0 = 100;
        s.y1 = 400;
        TEST_ASSERT_FLOAT_WITHIN(40, 3.14159f * 80.3f * 80.3f / 2, covered(s, rotation));
        s.cut = false;
        s.kind = GaugeShape::Kind::Arc;
        s.r0 = 80;
        s.r1 = s.r2 = 70.5f;
        for (const float sweep : {2.0f, 47.0f, 135.0f, 200.0f, 270.0f, 360.0f}) {
            s.a0 = 135;
            s.a1 = 135 + sweep;
            const float want = 3.14159f * (80 * 80 - 70.5f * 70.5f) * sweep / 360;
            TEST_ASSERT_FLOAT_WITHIN(want * 0.01f + 2, want, covered(s, rotation));
        }
        s.kind = GaugeShape::Kind::Line;
        s.x = 60;
        s.y = 50;
        s.x1 = 130;
        s.y1 = 92;
        const float length = std::hypot(70.0f, 42.0f);
        for (const auto& t : {std::pair<float, float>{6, 6}, {0.5f, 0.5f}, {9, 0}, {0.3f, 0.3f}}) {
            s.t0 = t.first;
            s.t1 = t.second;
            const float want = length * (t.first + t.second);
            TEST_ASSERT_FLOAT_WITHIN(want * 0.03f + 2, want, covered(s, rotation));
        }
    }
}

// What lets the background through is drawn in its own ink, without a mix of it and another.
void test_veils_have_no_soft_edges() {
    Gauge g(GaugeDesign::Peak, Rect{0, 0, 300, 300}, 0, true);
    g.look.setColor(LookRole::Rim, kNoColor);
    g.colors = lookColors(g.look, Theme{});
    g.value.zones.clear();
    g.label = "";
    g.start();
    g.draw();
    for (int y = 0; y < 300; ++y) {
        for (int x = 0; x < 300; ++x) {
            const uint16_t c = g.picture.at(x, y);
            const bool text = std::abs(x - 150) < 90 && std::abs(y - 150) < 60;
            TEST_ASSERT_TRUE(text || c == kNothing || c == kFaceInk || c == kTrackInk);
        }
    }
    TEST_ASSERT_EQUAL_HEX16(kNothing, g.picture.at(2, 2));
    TEST_ASSERT_EQUAL_HEX16(kFaceInk, g.picture.at(150, 60));
    TEST_ASSERT_EQUAL_HEX16(kTrackInk, g.picture.at(150, 28));
}

void test_a_long_text_gets_smaller() {
    Blocks b;
    GaugeText at;
    at.x = 100;
    at.baseline = 50.4f;
    at.size = 40;
    at.room = 110;
    const PlacedText fits = placeText(b, at, "12", "", "8888");
    TEST_ASSERT_EQUAL_FLOAT(40, fits.size);
    TEST_ASSERT_EQUAL(50, fits.baseline);
    TEST_ASSERT_EQUAL(100, fits.x + fits.w / 2);
    // For the widest it can get, so that the size does not change with the value.
    const PlacedText wide = placeText(b, at, "12", "km/h", "8888");
    TEST_ASSERT_TRUE(wide.size < 30);
    TEST_ASSERT_LESS_OR_EQUAL(110, b.width("8888", "km/h", wide.size));
    TEST_ASSERT_TRUE(placeText(b, at, "1234567", "", "8888").size < 40);
}

namespace {

ValueReading fresh(float value) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = value;
    return r;
}

PlateValue plateValue(const char* label, const char* unit, float min, float max, uint8_t decimals = 0, const char* peak = "") {
    PlateValue v;
    v.display.label = label;
    v.display.unit = unit;
    v.display.decimals = decimals;
    v.display.sample = "888";
    v.display.scale = GaugeScale{min, max};
    v.gauge = placeOnScale(v.display, {}, NAN, NAN, NAN);
    v.peakWord = peak;
    return v;
}

AlertState alert(AlertStyle style, uint32_t color, const char* text = nullptr) {
    AlertState a;
    a.active = true;
    a.style = style;
    a.color = color;
    a.colors[size_t(style)] = color;
    a.text = text;
    return a;
}

PlateReading now(float value) {
    PlateReading r;
    r.meter = r.number = fresh(value);
    return r;
}

// The texts of a plate, one per line.
std::string said(const PlateGauge& g, std::vector<PlacedText>* placed = nullptr) {
    Blocks b;
    std::vector<PlacedText> texts;
    g.texts(b, texts);
    std::string out;
    for (const PlacedText& t : texts) out += t.text + (t.unit.empty() ? "" : "|" + t.unit) + "\n";
    if (placed != nullptr) *placed = texts;
    return out;
}

const uint32_t kWhite = 0xFFFFFF, kRed = 0xFF0000;

}  // namespace

// What a plate says of its value: a short unit behind the number and a long one behind the label,
// "--" without a value, the peak, and an alert's text instead of the label.
void test_what_a_plate_says() {
    PlateGauge g;
    const GaugeLook peak = defaultLook(GaugeDesign::Peak);
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, peak, Theme{}, {plateValue("Water", "\xC2\xB0" "C", 40, 120, 0, "max")}));
    TEST_ASSERT_TRUE(g.update({now(92)}, Behind{}) == false);
    TEST_ASSERT_EQUAL_STRING("92|\xC2\xB0" "C\nWater\n\n", said(g).c_str());
    PlateReading r = now(92.4f);
    r.peak = fresh(104);
    r.number = fresh(91.6f);  // the averaged one
    g.update({r}, Behind{});
    TEST_ASSERT_EQUAL_STRING("92|\xC2\xB0" "C\nWater\nmax 104\n", said(g).c_str());
    r.alert = alert(AlertStyle::Number, kRed, "TOO HOT");
    g.update({r}, Behind{});
    std::vector<PlacedText> texts;
    TEST_ASSERT_EQUAL_STRING("92|\xC2\xB0" "C\nTOO HOT\nmax 104\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(toRgb565(kRed), texts[0].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(kRed), texts[1].color);
    PlateReading gone;
    gone.meter.state = gone.number.state = ValueState::Stale;
    g.update({gone}, Behind{});
    TEST_ASSERT_EQUAL_STRING("--|\xC2\xB0" "C\nWater\n\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0x424242), texts[0].color);

    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Swell), Theme{}, {plateValue("RPM", "rpm", 0, 8000)}));
    g.update({now(5400)}, Behind{});
    TEST_ASSERT_EQUAL_STRING("5400\nRPM\n", said(g).c_str());
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Swell), Theme{}, {plateValue("Oil", "kPa", 0, 800)}));
    TEST_ASSERT_EQUAL_STRING("\nOil kPa\n", said(g).c_str());
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Gauge, defaultLook(GaugeDesign::Swell), Theme{}, {plateValue("Water", "\xC2\xB0" "C", 0, 100)}));
    TEST_ASSERT_EQUAL_STRING("Water \xC2\xB0" "C\n", said(g).c_str());
    TEST_ASSERT_FALSE(g.configure(60, 60, WidgetStyle::Both, defaultLook(GaugeDesign::Swell), Theme{}, {plateValue("RPM", "rpm", 0, 8000)}));
}

// A plate with more values: each with its own unit, alert, peak and "--", and an alert changes only the
// part of its own value.
void test_a_plate_with_more_values() {
    const auto shapeWith = [](const std::vector<GaugeShape>& shapes, uint32_t color) {
        return std::any_of(shapes.begin(), shapes.end(), [&](const GaugeShape& s) { return s.color == color; });
    };
    PlateGauge g;
    std::vector<PlateValue> v = {plateValue("RPM", "rpm", 0, 8000, 0, "max"), plateValue("Water", "\xC2\xB0" "C", 40, 120), plateValue("Oil", "\xC2\xB0" "C", 40, 160)};
    for (size_t i = 0; i < v.size(); ++i) v[i].gauge.fill = designValueColor(GaugeDesign::Halves, i);
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Halves), Theme{}, v));
    PlateReading rpm = now(4200), water = now(88), oil = now(96);
    rpm.peak = fresh(6100);
    TEST_ASSERT_FALSE(g.update({rpm, water, oil}, Behind{}));
    std::vector<PlacedText> texts;
    TEST_ASSERT_EQUAL_STRING("4200\nRPM|max 6100\n88|\xC2\xB0\nWater\n96|\xC2\xB0\nOil\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, texts[0].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0x85B7EB), texts[2].color);

    // The number of one of them in colour: only its number, its text and its meter.
    oil.alert = alert(AlertStyle::Number, kRed, "OIL HOT");
    TEST_ASSERT_FALSE(g.update({rpm, water, oil}, Behind{}));
    TEST_ASSERT_EQUAL_STRING("4200\nRPM|max 6100\n88|\xC2\xB0\nWater\n96|\xC2\xB0\nOIL HOT\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, texts[0].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0x85B7EB), texts[2].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(kRed), texts[4].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(kRed), texts[5].color);
    std::vector<GaugeShape> shapes;
    g.moving(shapes);
    TEST_ASSERT_TRUE(shapeWith(shapes, 0x85B7EB) && shapeWith(shapes, kRed) && !shapeWith(shapes, 0xD85A30));

    // And its background: a patch behind its texts. The plate stays black.
    const uint32_t grey = 0xC0C0C0;  // hides the label's colour
    oil.alert = alert(AlertStyle::Background, grey);
    TEST_ASSERT_TRUE(g.update({rpm, water, oil}, Behind{}));
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{0x000000, kWholeShare}));
    g.dial(shapes);
    TEST_ASSERT_TRUE(shapeWith(shapes, grey));
    said(g, &texts);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, texts[0].color);
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0xB3B3B3), texts[3].color);  // the label of another one
    TEST_ASSERT_EQUAL_HEX16(0x0000, texts[5].color);
    TEST_ASSERT_FALSE(g.update({rpm, water, oil}, Behind{}));
    TEST_ASSERT_TRUE(g.update({rpm, water, now(96)}, Behind{}));  // it is over

    // One without data, and a place without a value.
    PlateReading gone;
    gone.meter.state = gone.number.state = ValueState::Stale;
    g.update({rpm, gone, now(96)}, Behind{});
    TEST_ASSERT_EQUAL_STRING("4200\nRPM|max 6100\n--|\xC2\xB0\nWater\n96|\xC2\xB0\nOil\n", said(g).c_str());
    v.pop_back();
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Halves), Theme{}, v));
    TEST_ASSERT_EQUAL(3, g.values());
    g.update({rpm, water, PlateReading{}}, Behind{});
    TEST_ASSERT_EQUAL_STRING("4200\nRPM|max 6100\n88|\xC2\xB0\nWater\n\n\n", said(g).c_str());

    // The other ways of writing a value.
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Rings), Theme{}, {v[0], v[1]}));
    g.update({rpm, water}, Behind{});
    TEST_ASSERT_EQUAL_STRING("4200\nRPM\nWater|88 \xC2\xB0" "C\n", said(g).c_str());
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Gear), Theme{}, {v[0], plateValue("Gear", "", 0, 6)}));
    g.update({rpm, now(4)}, Behind{});
    TEST_ASSERT_EQUAL_STRING("4200|rpm\n4\nGear\n", said(g).c_str());
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Bars), Theme{}, {plateValue("Oil", "bar", 0, 8, 1), v[1], v[1]}));
    g.update({now(4.24f), water, water}, Behind{});
    TEST_ASSERT_EQUAL_STRING("4.2\nOil\n88\nWater\n88\nWater\n", said(g).c_str());

    // An alert over the whole screen: all of it can still be read.
    g.update({now(4.24f), water, water}, coveredBy(0xE0E0E0));
    said(g, &texts);
    for (const PlacedText& t : texts) TEST_ASSERT_EQUAL_HEX16(0x0000, t.color);
}

// Limit is a plain ring with its label, until the engine is cold: then it has a mark at the RPM to stay
// under, says which one, and how warm the engine is. The text of an alert comes before that.
void test_the_mark_of_a_cold_engine() {
    const uint32_t red = 0xE24B4A;
    PlateGauge g;
    const auto mark = [&]() -> const GaugeShape* {
        static std::vector<GaugeShape> shapes;
        g.moving(shapes);
        const auto it = std::find_if(shapes.begin(), shapes.end(), [&](const GaugeShape& s) { return s.color == red; });
        return it == shapes.end() ? nullptr : &*it;
    };
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Limit), Theme{}, {plateValue("RPM", "", 0, 8000)}));
    PlateReading r = now(3400);
    TEST_ASSERT_FALSE(g.update({r}, Behind{}));
    TEST_ASSERT_EQUAL_STRING("3400\nRPM\n\n", said(g).c_str());
    TEST_ASSERT_NULL(mark());

    ColdNow cold;
    cold.rpm = 4000;
    cold.line = valueLine(plateValue("Oil T", "\xC2\xB0" "C", 0, 150).display, fresh(48.4f));
    TEST_ASSERT_EQUAL_STRING("Oil T 48 \xC2\xB0" "C", cold.line.c_str());
    r.cold = &cold;
    TEST_ASSERT_FALSE(g.update({r}, Behind{}));  // the plate itself stays
    std::vector<PlacedText> texts;
    TEST_ASSERT_EQUAL_STRING("3400\nCold, max 4000\nOil T 48 \xC2\xB0" "C\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0x85B7EB), texts[1].color);
    TEST_ASSERT_NOT_NULL(mark());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 150, mark()->x);  // half of a scale to 8000: at the top
    TEST_ASSERT_TRUE(mark()->y < 60);
    for (const PlacedText& t : texts) TEST_ASSERT_TRUE(t.x > 40 && t.x + t.w < 260);

    r.alert = alert(AlertStyle::Number, kRed, "OIL LOW");
    g.update({r}, Behind{});
    TEST_ASSERT_EQUAL_STRING("3400\nOIL LOW\nOil T 48 \xC2\xB0" "C\n", said(g).c_str());
    r.alert = AlertState{};
    r.cold = nullptr;
    g.update({r}, Behind{});
    TEST_ASSERT_EQUAL_STRING("3400\nRPM\n\n", said(g, &texts).c_str());
    TEST_ASSERT_EQUAL_HEX16(toRgb565(0xB3B3B3), texts[1].color);
    TEST_ASSERT_NULL(mark());

    // Without digits, and with a limit past the end of the scale.
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Gauge, defaultLook(GaugeDesign::Limit), Theme{}, {plateValue("RPM", "", 0, 3000)}));
    r.cold = &cold;
    g.update({r}, Behind{});
    TEST_ASSERT_EQUAL_STRING("Cold, max 4000\nOil T 48 \xC2\xB0" "C\n", said(g).c_str());
    TEST_ASSERT_NOT_NULL(mark());
}

// A gradient colours the number, the meter or both, and an alert's colour comes before it.
void test_a_gradient_on_a_plate() {
    const auto meterHas = [](const PlateGauge& g, uint32_t color) {
        std::vector<GaugeShape> shapes;
        g.moving(shapes);
        return std::any_of(shapes.begin(), shapes.end(), [&](const GaugeShape& s) { return s.color == color; });
    };
    const uint32_t blue = 0x2050FF, green = 0x00FF00;
    std::vector<PlacedText> texts;
    PlateGauge g;
    PlateValue v = plateValue("Water", "\xC2\xB0" "C", 40, 120);
    for (const GradientOn on : {GradientOn::Both, GradientOn::Number, GradientOn::Meter}) {
        v.gradient.on = on;
        v.gradient.points = {{60, blue}, {110, green}};
        TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Peak), Theme{}, {v}));
        g.update({now(50)}, Behind{});
        said(g, &texts);
        TEST_ASSERT_EQUAL_HEX16(on == GradientOn::Meter ? 0xFFFF : toRgb565(blue), texts[0].color);
        TEST_ASSERT_TRUE(meterHas(g, blue) == (on != GradientOn::Number));
        TEST_ASSERT_FALSE(g.update({now(115)}, Behind{}));  // the plate itself stays
        said(g, &texts);
        TEST_ASSERT_EQUAL_HEX16(on == GradientOn::Meter ? 0xFFFF : toRgb565(green), texts[0].color);
        TEST_ASSERT_TRUE(meterHas(g, green) == (on != GradientOn::Number));

        PlateReading r = now(115);
        r.alert = alert(AlertStyle::Number, kRed);
        g.update({r}, Behind{});
        said(g, &texts);
        TEST_ASSERT_EQUAL_HEX16(toRgb565(kRed), texts[0].color);
        TEST_ASSERT_TRUE(meterHas(g, kRed) && !meterHas(g, green));
        r.alert = alert(AlertStyle::Background, green);  // the colour it has: that would not show
        g.update({r}, Behind{});
        said(g, &texts);
        TEST_ASSERT_NOT_EQUAL(toRgb565(green), texts[0].color);
        TEST_ASSERT_FALSE(meterHas(g, green));

        PlateReading gone;
        gone.meter.state = gone.number.state = ValueState::Stale;
        g.update({gone}, Behind{});
        said(g, &texts);
        TEST_ASSERT_EQUAL_HEX16(toRgb565(0x424242), texts[0].color);
        TEST_ASSERT_FALSE(meterHas(g, blue) || meterHas(g, green));
    }

    // Each value has its own.
    std::vector<PlateValue> all = {plateValue("RPM", "rpm", 0, 8000), v, plateValue("Oil", "\xC2\xB0" "C", 40, 160)};
    for (size_t i = 0; i < all.size(); ++i) all[i].gauge.fill = designValueColor(GaugeDesign::Halves, i);
    TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, defaultLook(GaugeDesign::Halves), Theme{}, all));
    g.update({now(4200), now(115), now(96)}, Behind{});
    TEST_ASSERT_TRUE(meterHas(g, green) && meterHas(g, 0xD85A30) && !meterHas(g, 0x85B7EB));
}

// What an alert does to the plate: one behind the value colours it, one over the whole screen
// shows through it, and all that is on it stays readable.
void test_alerts_and_the_plate() {
    PlateGauge g;
    GaugeLook look = defaultLook(GaugeDesign::Peak);
    g.configure(300, 300, WidgetStyle::Both, look, Theme{}, {plateValue("Water", "", 40, 120)});
    g.update({now(92)}, Behind{});
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{0x000000, kWholeShare}));
    TEST_ASSERT_TRUE(g.track() == PlateVeil{});

    PlateReading r = now(92);
    r.alert = alert(AlertStyle::Background, kWhite);
    TEST_ASSERT_TRUE(g.update({r}, Behind{}));
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{kWhite, kWholeShare}));
    std::vector<PlacedText> texts;
    said(g, &texts);
    TEST_ASSERT_EQUAL_HEX16(0x0000, texts[0].color);
    TEST_ASSERT_TRUE(g.update({now(92)}, Behind{}));  // over: all as before
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{0x000000, kWholeShare}));

    g.update({now(92)}, coveredBy(kRed));
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{0x000000, 0}));
    said(g, &texts);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, texts[0].color);
    // A flash alone changes nothing that is drawn, when all of it can be seen on the colour.
    TEST_ASSERT_FALSE(g.update({now(92)}, coveredBy(0x0000C0)));
    TEST_ASSERT_FALSE(g.update({now(92)}, Behind{}));
}

// The plate and the track let through what lies behind them for the share that was chosen: a track
// on a plate that does counts with it, and on one that does not it is only another colour.
void test_shares_of_plate_and_track() {
    PlateGauge g;
    const auto set = [&](GaugeLook look) {
        TEST_ASSERT_TRUE(g.configure(300, 300, WidgetStyle::Both, look, Theme{}, {plateValue("Water", "", 40, 120)}));
        g.update({now(92)}, Behind{});
    };
    set(defaultLook(GaugeDesign::Picture));
    TEST_ASSERT_EQUAL_HEX32(kNoColor, g.face().color);
    TEST_ASSERT_TRUE(g.track() == (PlateVeil{0x000000, 14}));  // 45 %

    GaugeLook look = defaultLook(GaugeDesign::Peak);
    look.setOpacity(LookRole::Track, 50);
    look.setColor(LookRole::Track, kWhite);
    set(look);
    TEST_ASSERT_TRUE(g.track() == PlateVeil{});
    std::vector<GaugeShape> dial;
    g.dial(dial);
    const auto track = std::find_if(dial.begin(), dial.end(), [](const GaugeShape& s) { return s.veil == GaugeShape::Veil::Track; });
    TEST_ASSERT_TRUE(track != dial.end());
    TEST_ASSERT_EQUAL_HEX32(0x808080, track->color);

    look.setOpacity(LookRole::Face, 50);
    set(look);
    TEST_ASSERT_TRUE(g.face() == (PlateVeil{0x000000, 16}));
    TEST_ASSERT_EQUAL(24, g.track().share);  // three quarters: half, and half of what was left
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAA, g.track().color);
    g.update({now(92)}, coveredBy(kRed));
    TEST_ASSERT_TRUE(g.track() == (PlateVeil{kWhite, 16}));
    look.setColor(LookRole::Track, kNoColor);
    set(look);
    TEST_ASSERT_TRUE(g.track() == PlateVeil{});
}

// The limits of the zones: as chosen, or those of the value's alerts.
void test_places_on_the_scale() {
    ValueDisplay d;
    d.scale = GaugeScale{0, 200};
    const auto at = [&](const std::vector<GaugeZone>& zones, float low, float high, float middle, float wantLow, float wantHigh, float wantMiddle) {
        const GaugeValue v = placeOnScale(d, zones, low, high, middle);
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, wantLow, v.low);
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, wantHigh, v.high);
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, wantMiddle, v.middle);
    };
    const float l = GaugeValue::kZoneLow, h = GaugeValue::kZoneHigh;
    at({}, NAN, NAN, NAN, l, h, 0.5f);
    at({}, 20, 150, 50, 0.1f, 0.75f, 0.25f);
    at({{0.9f, 1, 1}, {0.8f, 1, 2}, {0, 0.1f, 3}}, NAN, NAN, NAN, 0.1f, 0.8f, 0.5f);
    at({{0.8f, 1, 2}}, NAN, 180, NAN, l, 0.9f, 0.5f);
    at({{0.2f, 1, 2}}, NAN, NAN, NAN, 0.2f, 0.2f, 0.5f);  // a limit below where the first zone would end
    at({}, 190, NAN, NAN, 0.95f, 0.95f, 0.5f);
    at({}, 150, 100, NAN, 0.5f, 0.5f, 0.5f);
    d.shown = Conversion{1.8, 32};  // typed in its own unit, shown in another
    d.scale = GaugeScale{32, 212};
    at({}, 50, NAN, NAN, 0.5f, h, 0.5f);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_what_a_plate_says);
    RUN_TEST(test_a_plate_with_more_values);
    RUN_TEST(test_the_mark_of_a_cold_engine);
    RUN_TEST(test_a_gradient_on_a_plate);
    RUN_TEST(test_alerts_and_the_plate);
    RUN_TEST(test_shares_of_plate_and_track);
    RUN_TEST(test_places_on_the_scale);
    RUN_TEST(test_fast_math_is_close_enough);
    RUN_TEST(test_shapes_cover_their_size);
    RUN_TEST(test_a_change_gives_the_whole_picture);
    RUN_TEST(test_turned_the_same);
    RUN_TEST(test_only_what_changed);
    RUN_TEST(test_veils_have_no_soft_edges);
    RUN_TEST(test_a_long_text_gets_smaller);
    return UNITY_END();
}
