// Native tests for the G-meter (g_meter.h): the same shapes and texts as the web page
// (test/fixtures/panels.json), where its ball goes, the way it leaves, and that drawing what changed gives
// the whole picture.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include <dashcore/g_meter.h>
#include <dashcore/screen_config.h>

#include "../support/picture.h"
#include "../support/repo_file.h"
#include "../support/shapes.h"

using namespace dash;
using testsupport::Blocks;
using testsupport::Picture;
using testsupport::expectNear;
using testsupport::expectShapes;
using testsupport::hexOf;
using testsupport::lookOf;

void setUp() {}
void tearDown() {}

namespace {

ValueReading fresh(float v) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = v;
    return r;
}

// A G-meter in a picture.
struct Meter {
    Meter(const Rect& area, uint8_t rotation, const GMeterOptions& o = {}) : picture(area, rotation) {
        text.to = &picture;
        look = defaultLook(GaugeDesign::GMeter);
        ValueDisplay total;
        total.unit = "g";
        total.decimals = 2;
        total.sample = "8.88";
        TEST_ASSERT_TRUE(meter.configure(area.w, area.h, look, Theme{}, o, total));
        inks.nothing = 0x0001;
        inks.face = toRgb565(meter.face().color);
    }
    void now(float right, float forwards) {
        reading.lateral = fresh(right);
        reading.longitudinal = fresh(forwards);
        reading.total.number = fresh(std::hypot(right, forwards));
        reading.peaks = &peaks;
        peaks.update(reading.lateral, reading.longitudinal);
    }
    void lost() { reading.lateral = reading.longitudinal = reading.total.number = ValueReading{}; }
    const std::vector<Rect>& draw(uint32_t ms) {
        const bool dial = meter.update(reading, Behind{}, ms);
        if (!begun || dial) {
            std::vector<GaugeShape> shapes;
            meter.dial(shapes);
            if (!begun) scene.begin(picture.canvas, inks);
            scene.setDial(shapes);
            begun = true;
        }
        std::vector<GaugeShape> shapes;
        meter.moving(shapes);
        std::vector<PlacedText> texts;
        meter.texts(text, texts);
        return scene.draw(shapes, texts, text);
    }
    std::vector<PlacedText> texts() {
        std::vector<PlacedText> t;
        meter.texts(text, t);
        return t;
    }

    Picture picture;
    Blocks text;
    GaugeLook look;
    GMeter meter;
    MotionPeaks peaks;
    GMeter::Reading reading;
    PlateInks inks;
    PlateScene scene;
    bool begun = false;
};

size_t pixelsIn(const std::vector<Rect>& parts) {
    size_t n = 0;
    for (const Rect& r : parts) n += size_t(r.w) * r.h;
    return n;
}

GMeterOptions optionsOf(JsonObjectConst o) {
    GMeterOptions g;
    g.range = o["range"];
    g.trail = o["trail"];
    g.flip = o["flip"];
    g.peaks = o["peaks"];
    return g;
}

}  // namespace

void test_matches_the_web() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/panels.json")));
    Theme theme;
    JsonObjectConst t = doc["theme"];
    theme.background = hexOf(t["background"]);
    theme.value = hexOf(t["value"]);
    theme.label = hexOf(t["label"]);
    theme.unit = hexOf(t["unit"]);
    theme.bar = hexOf(t["bar"]);
    theme.needle = hexOf(t["needle"]);
    size_t n = 0;
    for (JsonObjectConst c : doc["gMeters"].as<JsonArrayConst>()) {
        const GaugeLook look = lookOf(c["look"], GaugeDesign::GMeter);
        const GMeterOptions o = optionsOf(c["options"]);
        const GaugeGeometry g = gaugeGeometry(c["w"], c["h"], WidgetStyle::Both, look.design, look.arc);
        const LookColors colors = lookColors(look, theme);
        const std::string where = "G-meter " + std::to_string(n++);
        TEST_ASSERT_TRUE(g.valid());
        std::vector<GaugeShape> shapes;
        gMeterDial(g, colors, o, shapes);
        expectShapes(c["dial"], shapes, where + " dial");
        std::vector<PlatePoint> way;
        size_t i = 0;
        for (JsonArrayConst f : c["forces"].as<JsonArrayConst>()) {
            way.push_back(ballPlace(o, f[0], f[1]));
            expectNear(c["way"][i++], "x", way.back().x, where);
            expectNear(c["way"][i - 1], "y", way.back().y, where);
        }
        gMeterBall(g, colors, way, shapes);
        expectShapes(c["ball"], shapes, where + " ball");
        const GMeterTexts at = gMeterTexts(g, o);
        const struct {
            const char* name;
            const GaugeText& text;
        } texts[] = {{"total", at.total}, {"up", at.up}, {"right", at.right}, {"down", at.down}, {"left", at.left}};
        for (const auto& x : texts) {
            JsonObjectConst want = c["texts"][x.name];
            expectNear(want, "x", x.text.x, where + x.name);
            expectNear(want, "baseline", x.text.baseline, where + x.name);
            expectNear(want, "size", x.text.size, where + x.name);
            expectNear(want, "room", x.text.room, where + x.name);
            TEST_ASSERT_EQUAL_STRING(want["color"] | "", lookRoleName(x.text.color));
        }
    }
    TEST_ASSERT_EQUAL(9, n);
}

void test_the_ball_goes_where_you_are_pushed() {
    GMeterOptions o;
    TEST_ASSERT_TRUE(ballPlace(o, 0, -0.5f).y < 0);  // braking: up
    TEST_ASSERT_TRUE(ballPlace(o, 0.5f, 0).x < 0);   // a right-hand bend: to the left
    TEST_ASSERT_EQUAL(MotionPeaks::Back, ballSides(o).up);
    TEST_ASSERT_EQUAL(MotionPeaks::Right, ballSides(o).left);
    o.flip = true;
    TEST_ASSERT_TRUE(ballPlace(o, 0, -0.5f).y > 0);
    TEST_ASSERT_EQUAL(MotionPeaks::Forward, ballSides(o).up);
    const PlatePoint far = ballPlace(o, 5, 5);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 54 * 1.1f, std::hypot(far.x, far.y));
}

// The number and the most in each direction; "--" and no ball without the sensor.
void test_what_it_says() {
    Meter m(Rect{0, 0, 300, 300}, 0);
    m.now(0.3f, 0.4f);
    m.now(-0.6f, -0.8f);
    m.draw(1000);
    std::vector<PlacedText> t = m.texts();
    TEST_ASSERT_EQUAL(5, t.size());
    TEST_ASSERT_EQUAL_STRING("1.00", t[0].text.c_str());
    TEST_ASSERT_EQUAL_STRING("0.80", t[1].text.c_str());  // up: backwards, the brakes
    TEST_ASSERT_EQUAL_STRING("0.60", t[2].text.c_str());  // right: a left-hand bend
    TEST_ASSERT_EQUAL_STRING("0.40", t[3].text.c_str());
    TEST_ASSERT_EQUAL_STRING("0.30", t[4].text.c_str());
    m.peaks.clear();
    m.lost();
    m.draw(1033);
    t = m.texts();
    TEST_ASSERT_EQUAL_STRING("--", t[0].text.c_str());
    TEST_ASSERT_EQUAL_STRING("", t[1].text.c_str());
    std::vector<GaugeShape> shapes;
    m.meter.moving(shapes);
    TEST_ASSERT_TRUE(shapes.empty());
}

// The trail is as long as it is set, whatever the pace of the updates.
void test_the_length_of_the_trail() {
    for (const uint8_t seconds : {uint8_t(0), uint8_t(2), uint8_t(8)}) {
        for (const uint32_t pace : {33u, 95u}) {
            GMeterOptions o;
            o.trail = seconds;
            Meter m(Rect{0, 0, 300, 300}, 0, o);
            // To the left at an even pace: how far the way reaches back tells how long it is.
            uint32_t ms = 5000;
            const float perSecond = 0.05f;
            for (; ms < 5000 + 12000; ms += pace) {
                m.now(perSecond * float(ms - 5000) / 1000, 0);
                m.draw(ms);
            }
            std::vector<GaugeShape> shapes;
            m.meter.moving(shapes);
            float first = shapes.back().x, last = shapes.back().x;
            for (const GaugeShape& s : shapes) {
                if (s.kind != GaugeShape::Kind::Disc || s.r <= 0) continue;
                first = std::max(first, s.x);
                last = std::min(last, s.x);
            }
            const float unit = 300 / 2.0f / 79, perG = 54 * unit;
            TEST_ASSERT_FLOAT_WITHIN(perG * perSecond * 0.5f + 1.5f, perG * perSecond * seconds, first - last);
            if (seconds == 0) TEST_ASSERT_EQUAL(1, shapes.size());
        }
    }
}

// Whatever it does, drawing what changed gives what drawing all of it gives, on a screen turned any way.
void test_a_change_gives_the_whole_picture() {
    std::mt19937 rnd(3);
    for (const Rect& place : {Rect{2, 2, 462, 462}, Rect{40, 100, 150, 180}}) {
        for (uint8_t rotation = 0; rotation < 4; ++rotation) {
            Meter m(place, rotation);
            float right = 0, forwards = 0;
            for (int step = 0; step < 40; ++step) {
                const float jump = step % 9 == 8 ? 0.8f : 0.05f;
                right += (float(rnd() % 1000) / 1000 - 0.5f) * jump;
                forwards += (float(rnd() % 1000) / 1000 - 0.5f) * jump;
                if (step % 17 == 16) m.lost();
                else m.now(right, forwards);
                m.draw(uint32_t(1000 + step * 60));
                // The same, drawn whole.
                Picture whole(place, rotation);
                Blocks text;
                text.to = &whole;
                PlateScene scene;
                std::vector<GaugeShape> shapes;
                std::vector<PlacedText> texts;
                m.meter.dial(shapes);
                scene.begin(whole.canvas, m.inks);
                scene.setDial(shapes);
                m.meter.moving(shapes);
                m.meter.texts(text, texts);
                scene.draw(shapes, texts, text);
                TEST_ASSERT_TRUE_MESSAGE(whole.px == m.picture.px, ("step " + std::to_string(step) + " turned " + std::to_string(rotation)).c_str());
            }
        }
    }
}

// While driving only a small part of a full screen changes in an update.
void test_only_what_changed() {
    Meter m(Rect{2, 2, 462, 462}, 0);
    size_t worst = 0;
    for (int i = 0; i < 200; ++i) {
        const float t = float(i) * 0.033f;
        m.now(0.7f * std::sin(t * 1.3f), 0.5f * std::cos(t));
        const size_t n = pixelsIn(m.draw(uint32_t(1000 + i * 33)));
        if (i > 100) worst = std::max(worst, n);  // the maxima have settled
    }
    TEST_MESSAGE((std::to_string(worst) + " pixels of 213444").c_str());
    TEST_ASSERT_LESS_THAN(30000, worst);
    m.draw(1000 + 199 * 33);
    TEST_ASSERT_TRUE(m.draw(1000 + 199 * 33).empty());
}

// In display.json: what is stored, what is refused, and one per page.
void test_the_item() {
    const std::string json = R"({"schema":1,"pages":[{"layout":"custom","custom":{"mode":"free","w":466,"h":466,"items":[
        {"type":"gmeter","x":10,"y":12,"w":300,"h":300,"range":1.5,"trail":60,"flip":true,"look":{"colors":{"needle":"#00FF00","fill":"#993C1D"},"opacity":{"face":40}}},
        {"type":"gmeter","x":0,"y":0,"w":200,"h":200},
        {"type":"hologram","x":0,"y":0,"w":200,"h":200}]}}]})";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string error;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, error), error.c_str());
    TEST_ASSERT_EQUAL(1, cfg.pages[0].custom.items.size());
    const CustomItem& it = cfg.pages[0].custom.items[0];
    TEST_ASSERT_TRUE(it.type == CustomItemType::GMeter);
    TEST_ASSERT_EQUAL_FLOAT(1.5f, it.meter.range);
    TEST_ASSERT_EQUAL(10, it.meter.trail);
    TEST_ASSERT_TRUE(it.meter.flip && it.meter.peaks);
    TEST_ASSERT_TRUE(it.look.design == GaugeDesign::GMeter);
    TEST_ASSERT_TRUE(it.look.hasOwn(LookRole::Needle));
    TEST_ASSERT_FALSE(it.look.hasOwn(LookRole::Fill));
    TEST_ASSERT_EQUAL(40, it.look.faceOpacity);
    TEST_ASSERT_FALSE(warnings.empty());

    const std::string out = serializeScreenConfig(cfg);
    ScreenConfig again;
    warnings.clear();
    TEST_ASSERT_TRUE(parseScreenConfig(out.data(), out.size(), again, warnings, error));
    TEST_ASSERT_TRUE(warnings.empty());
    TEST_ASSERT_TRUE(again.pages[0].custom.items[0] == it);
    JsonDocument doc;
    deserializeJson(doc, out);
    JsonObjectConst stored = doc["pages"][0]["custom"]["items"][0];
    TEST_ASSERT_EQUAL_STRING("gmeter", stored["type"] | "");
    TEST_ASSERT_TRUE(stored["look"]["design"].isNull());
    TEST_ASSERT_TRUE(stored["look"]["colors"]["fill"].isNull());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_matches_the_web);
    RUN_TEST(test_the_ball_goes_where_you_are_pushed);
    RUN_TEST(test_what_it_says);
    RUN_TEST(test_the_length_of_the_trail);
    RUN_TEST(test_a_change_gives_the_whole_picture);
    RUN_TEST(test_only_what_changed);
    RUN_TEST(test_the_item);
    return UNITY_END();
}
