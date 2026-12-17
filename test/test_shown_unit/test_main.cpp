// Native tests for the units a person can choose (dashcore/shown_unit.h): what a number, a
// gauge and an alert become in another unit. The examples are in
// test/fixtures/shown_units.json; test/js/shown_unit.test.mjs checks the web page with the same.

#include <ArduinoJson.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/gauge.h>
#include <dashcore/layout.h>
#include <dashcore/screen_config.h>
#include <dashcore/shown_unit.h>

#include "../support/repo_file.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

JsonDocument examples() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(bool(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/shown_units.json"))));
    return doc;
}

const ShownUnitInfo& unitOf(JsonObjectConst o) {
    ShownUnit u = ShownUnit::Own;
    TEST_ASSERT_TRUE_MESSAGE(shownUnitFromName(o["unit"], u), o["unit"]);
    return *shownUnitInfo(u);
}

CatalogEntry channelEntry(const char* id) {
    CatalogEntry e;
    Channel ch = Channel::Rpm;
    TEST_ASSERT_TRUE_MESSAGE(channelFromId(id, ch), id);
    e.source = ValueSource::ofChannel(ch);
    e.available = true;
    describeChannel(e, ch);
    return e;
}

// A dashboard with these values in its profile and display.json.
struct Screen {
    ScreenConfig cfg;
    ValueCatalog catalog;
    std::vector<std::string> warnings;

    Screen(const std::string& json, const std::vector<const char*>& channels) {
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
        for (const char* id : channels) catalog.mutableEntries().push_back(channelEntry(id));
    }
    ValueDisplay display(const char* key) const {
        AssignedValue a;
        a.slot = catalog.findKey(key);
        for (size_t i = 0; i < cfg.values.size(); ++i) {
            if (cfg.values[i].key == key) a.screenValue = int(i);
        }
        return displayFor(a, cfg, catalog);
    }
};

ValueReading fresh(float value) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = value;
    return r;
}

}  // namespace

void test_numbers() {
    const JsonDocument doc = examples();
    for (JsonObjectConst o : doc["numbers"].as<JsonArrayConst>()) {
        // Through a float, as display.json keeps it, and then exactly: 230, not 229.99999.
        char want[24], got[24];
        snprintf(want, sizeof want, "%.6g", o["shown"].as<double>());
        snprintf(got, sizeof got, "%.12g", shownNumber(unitOf(o), o["own"].as<float>()));
        TEST_ASSERT_EQUAL_STRING_MESSAGE(want, got, o["unit"]);
    }
}

void test_decimals() {
    const JsonDocument doc = examples();
    for (JsonObjectConst o : doc["decimals"].as<JsonArrayConst>()) {
        Channel ch = Channel::Rpm;
        TEST_ASSERT_TRUE(channelFromId(o["channel"], ch));
        TEST_ASSERT_EQUAL_MESSAGE(o["decimals"].as<int>(), shownDecimals(ch, unitOf(o)), o["channel"]);
    }
}

void test_gauges_get_round_ends() {
    const JsonDocument doc = examples();
    for (JsonObjectConst o : doc["gauges"].as<JsonArrayConst>()) {
        ScreenValue v;
        v.hasGaugeMin = !o["min"].isNull();
        v.hasGaugeMax = !o["max"].isNull();
        v.gaugeMin = o["min"] | 0.0f;
        v.gaugeMax = o["max"] | 0.0f;
        const GaugeScale s = gaugeScaleFor(channelEntry(o["channel"]), &v, &unitOf(o));
        const std::string what = std::string(o["channel"] | "") + " in " + (o["unit"] | "");
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(o["shown"][0].as<float>(), s.min, what.c_str());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(o["shown"][1].as<float>(), s.max, what.c_str());
    }
}

// The unit for the whole dashboard, for one value, and a text that only looks like a unit.
void test_which_unit_a_value_gets() {
    const Screen s(R"({"units":{"temperature":"degF","pressure":"bar","speed":"mph"},"values":[
        {"key":"clt"},{"key":"map","showIn":"kPa"},{"key":"oil_press","unit":"psi"},{"key":"fuel_press","showIn":"psi","decimals":1},
        {"key":"iat","showIn":"degC"}]})",
                   {"rpm", "clt", "map", "oil_press", "fuel_press", "iat", "speed", "egt1"});
    TEST_ASSERT_EQUAL(0, s.warnings.size());
    const ValueDisplay clt = s.display("clt");
    TEST_ASSERT_EQUAL_STRING("°F", clt.unit.c_str());
    TEST_ASSERT_EQUAL_STRING("-888", clt.sample.c_str());
    TEST_ASSERT_EQUAL_STRING("190", valueText(clt.reading(fresh(88)), clt.decimals).c_str());
    TEST_ASSERT_EQUAL_STRING("--", valueText(clt.reading(ValueReading{}), clt.decimals).c_str());
    TEST_ASSERT_EQUAL_STRING("kPa", s.display("map").unit.c_str());
    TEST_ASSERT_EQUAL_FLOAT(150, s.display("map").number(150));
    TEST_ASSERT_EQUAL_STRING("°C", s.display("iat").unit.c_str());

    // Maybe converted already by the profile: the number stays as it is.
    const ValueDisplay oil = s.display("oil_press");
    TEST_ASSERT_EQUAL_STRING("psi", oil.unit.c_str());
    TEST_ASSERT_EQUAL_FLOAT(350, oil.number(350));
    TEST_ASSERT_EQUAL_FLOAT(700, oil.scale.max);

    const ValueDisplay fuel = s.display("fuel_press");
    TEST_ASSERT_EQUAL_STRING("psi", fuel.unit.c_str());
    TEST_ASSERT_EQUAL_STRING("43.5", valueText(fuel.reading(fresh(300)), fuel.decimals).c_str());

    // Values that are not in the list, and one without a choice of units.
    TEST_ASSERT_EQUAL_STRING("mph", s.display("speed").unit.c_str());
    TEST_ASSERT_EQUAL_STRING("62", valueText(s.display("speed").reading(fresh(100)), 0).c_str());
    TEST_ASSERT_EQUAL_STRING("-8888", s.display("egt1").sample.c_str());  // to 2282 °F
    TEST_ASSERT_EQUAL_FLOAT(3000, s.display("rpm").number(3000));
}

void test_without_a_choice_nothing_changes() {
    const Screen s(R"({"values":[{"key":"clt"},{"key":"oil_press"}]})", {"clt", "oil_press", "speed"});
    TEST_ASSERT_EQUAL_STRING("°C", s.display("clt").unit.c_str());
    TEST_ASSERT_EQUAL_STRING("kPa", s.display("oil_press").unit.c_str());
    TEST_ASSERT_EQUAL_FLOAT(350, s.display("oil_press").number(350));
    const std::string json = serializeScreenConfig(s.cfg);
    TEST_ASSERT_TRUE(json.find("units") == std::string::npos);
    TEST_ASSERT_TRUE(json.find("showIn") == std::string::npos);
}

void test_the_choice_in_the_file() {
    const Screen s(R"({"units":{"temperature":"degF","pressure":"psi"},"values":[{"key":"clt","showIn":"degC"}]})", {"clt"});
    const std::string json = serializeScreenConfig(s.cfg);
    const Screen again(json, {"clt"});
    TEST_ASSERT_TRUE(again.cfg.units == s.cfg.units);
    TEST_ASSERT_TRUE(again.cfg.units.temperature == ShownUnit::DegF);
    TEST_ASSERT_TRUE(again.cfg.units.speed == ShownUnit::Own);
    TEST_ASSERT_TRUE(again.cfg.values[0].showIn == ShownUnit::DegC);

    // A unit of something else, or of newer firmware: as if nothing was chosen, with a warning.
    const Screen bad(R"({"units":{"temperature":"psi","pressure":"inHg","speed":3},"values":[
        {"key":"clt","showIn":"bar"},{"key":"rpm","showIn":"mph"},{"key":"774:Knock","showIn":"degF"}]})", {"clt"});
    TEST_ASSERT_EQUAL(6, bad.warnings.size());
    TEST_ASSERT_TRUE(bad.cfg.units == UnitChoice{});
    for (const ScreenValue& v : bad.cfg.values) TEST_ASSERT_TRUE(v.showIn == ShownUnit::Own);
}

// 230 °F is 110 °C: that is what display.json has, and when the alert goes off, whatever the
// unit. Its zone on the gauge starts at 230.
void test_an_alert_stays_where_it_is() {
    const std::string rest = R"("values":[{"key":"clt","alerts":[{"when":"above","limit":110,"style":"number"}]}]})";
    for (const char* unit : {"degF", "degC"}) {
        const Screen s(std::string(R"({"units":{"temperature":")") + unit + "\"}," + rest, {"clt"});
        ValueTable values(s.catalog.size());
        AlertEvaluator alerts;
        alerts.configure(s.cfg.values, s.catalog);
        values.set(0, 109.9f, 1000);
        alerts.update(values, 1000, 500);
        TEST_ASSERT_FALSE_MESSAGE(alerts.state(0).active, unit);
        values.set(0, 110.0f, 1100);
        alerts.update(values, 1100, 500);
        TEST_ASSERT_TRUE_MESSAGE(alerts.state(0).active, unit);

        const ValueDisplay d = s.display("clt");
        const std::vector<GaugeZone> zones = gaugeZones(s.cfg.values[0].alerts, d.scale, d.shown);
        TEST_ASSERT_EQUAL(1, zones.size());
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, unit[3] == 'F' ? (230.0f - 100) / 160 : 70.0f / 80, zones[0].from);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_numbers);
    RUN_TEST(test_decimals);
    RUN_TEST(test_gauges_get_round_ends);
    RUN_TEST(test_which_unit_a_value_gets);
    RUN_TEST(test_without_a_choice_nothing_changes);
    RUN_TEST(test_the_choice_in_the_file);
    RUN_TEST(test_an_alert_stays_where_it_is);
    return UNITY_END();
}
