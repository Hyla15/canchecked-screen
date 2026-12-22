// Native tests for the colour that goes along with a value (dashcore/gradient.h). The examples are in
// test/fixtures/gradients.json; test/js/gradient.test.mjs checks the web page with the same. What a
// gauge does with them is in test_gauge_paint.

#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <dashcore/gradient.h>
#include <dashcore/screen_config.h>
#include <dashcore/units.h>

#include "../support/repo_file.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

JsonDocument examples() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(bool(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/gradients.json"))));
    return doc;
}

// display.json with this gradient for one value, as the dashboard reads it.
ScreenConfig configWith(JsonVariantConst gradient, std::vector<std::string>& warnings) {
    JsonDocument doc;
    doc["values"][0]["key"] = "clt";
    doc["values"][0]["gradient"] = gradient;
    std::string text, err;
    serializeJson(doc, text);
    ScreenConfig cfg;
    warnings.clear();
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), err.c_str());
    return cfg;
}

}  // namespace

void test_the_colours_along_a_gradient() {
    const JsonDocument doc = examples();
    std::vector<std::string> warnings;
    for (JsonObjectConst o : doc["gradients"].as<JsonArrayConst>()) {
        const ValueGradient g = configWith(o["gradient"], warnings).values[0].gradient;
        TEST_ASSERT_EQUAL(0, warnings.size());
        std::vector<uint32_t> all;
        g.colors(all);
        for (JsonArrayConst c : o["colors"].as<JsonArrayConst>()) {
            char got[8];
            const uint32_t color = g.at(c[0].as<float>());
            snprintf(got, sizeof got, "#%06X", unsigned(color));
            TEST_ASSERT_EQUAL_STRING(c[1].as<const char*>(), got);
            TEST_ASSERT_TRUE(std::find(all.begin(), all.end(), color) != all.end());
        }
        TEST_ASSERT_EQUAL_HEX32(kNoColor, g.at(NAN));
    }
}

void test_what_has_the_colours() {
    ValueGradient g;
    TEST_ASSERT_EQUAL_HEX32(kNoColor, g.forNumber(50));
    g.points = {{40, 0x0000FF}, {90, 0xFFFFFF}};
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, g.forNumber(20));
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, g.forMeter(20));
    g.on = GradientOn::Number;
    TEST_ASSERT_EQUAL_HEX32(kNoColor, g.forMeter(20));
    g.on = GradientOn::Meter;
    TEST_ASSERT_EQUAL_HEX32(kNoColor, g.forNumber(20));
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, g.forMeter(20));

    // The points are in the channel's own unit, the readings in the one that is shown.
    Conversion fahrenheit;
    fahrenheit.scale = 1.8;
    fahrenheit.offset = 32;
    const ValueGradient f = g.shown(fahrenheit);
    TEST_ASSERT_EQUAL_FLOAT(104, f.points[0].at);
    TEST_ASSERT_EQUAL_FLOAT(194, f.points[1].at);
    TEST_ASSERT_EQUAL_HEX32(g.at(65), f.at(149));
    TEST_ASSERT_TRUE(f.on == GradientOn::Meter);
}

// A white tint on a cream dial would be a needle that nobody sees.
void test_a_tint_can_be_seen() {
    const uint32_t cream = 0xEFE6D2, white = 0xFFFFFF, blue = 0x378ADD;
    TEST_ASSERT_EQUAL_HEX32(0x000000, visibleTint(white, kNoColor, cream, 100));
    TEST_ASSERT_EQUAL_HEX32(blue, visibleTint(blue, kNoColor, cream, 100));
    TEST_ASSERT_EQUAL_HEX32(white, visibleTint(white, kNoColor, cream, 20));  // mostly what lies behind it
    TEST_ASSERT_EQUAL_HEX32(white, visibleTint(white, kNoColor, kNoColor, 100));
    TEST_ASSERT_NOT_EQUAL(blue, visibleTint(blue, 0x3080E0, cream, 100));  // an alert's colour behind it
    TEST_ASSERT_EQUAL_HEX32(kNoColor, visibleTint(kNoColor, kNoColor, cream, 100));
}

void test_the_gradient_in_the_file() {
    const JsonDocument doc = examples();
    std::vector<std::string> warnings;
    for (JsonVariantConst o : doc["none"].as<JsonArrayConst>()) {
        const ScreenConfig cfg = configWith(o, warnings);
        TEST_ASSERT_TRUE(cfg.values[0].gradient.empty());
        TEST_ASSERT_EQUAL(1, warnings.size());
        TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("gradient"));
    }
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(defaultScreenConfig()).find("gradient"));

    // From low to high, no more than four, and the same again after a round trip.
    JsonDocument many;
    TEST_ASSERT_FALSE(bool(deserializeJson(many, R"({"on":"number","points":[{"at":90,"color":"#ffffff"},{"at":40,"color":"#378ADD"},
        {"at":110,"color":"#E24B4A"},{"at":100.5,"color":"#EF9F27"},{"at":120,"color":"#000000"}]})")));
    const ScreenConfig cfg = configWith(many, warnings);
    const ValueGradient& g = cfg.values[0].gradient;
    TEST_ASSERT_EQUAL(4, g.points.size());
    TEST_ASSERT_TRUE(g.on == GradientOn::Number);
    TEST_ASSERT_EQUAL_FLOAT(40, g.points[0].at);
    TEST_ASSERT_EQUAL_FLOAT(100.5f, g.points[2].at);
    TEST_ASSERT_EQUAL_HEX32(0xE24B4A, g.points[3].color);
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.values[0].gradient == g);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_colours_along_a_gradient);
    RUN_TEST(test_what_has_the_colours);
    RUN_TEST(test_a_tint_can_be_seen);
    RUN_TEST(test_the_gradient_in_the_file);
    return UNITY_END();
}
