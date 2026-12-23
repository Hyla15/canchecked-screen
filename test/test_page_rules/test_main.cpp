// The pages that come on the screen by themselves (dashcore/page_rules.h), and "pageRules" of display.json.
// test/fixtures/page_rules.json (tools/page_rules_trace.mjs) holds what the mock server's copy does, step by
// step; the results here must be the same.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/gauge.h>
#include <dashcore/page_rules.h>
#include <dashcore/screen_config.h>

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

PageRule rule(const char* key, float limit, uint8_t page, bool below = false, uint32_t forMs = 0) {
    PageRule r;
    r.key = key;
    r.limit = limit;
    r.page = page;
    r.below = below;
    r.forMs = forMs;
    return r;
}

ScreenConfig parsed(const std::string& text, std::vector<std::string>& warnings) {
    ScreenConfig cfg;
    std::string err;
    warnings.clear();
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(text.data(), text.size(), cfg, warnings, err), err.c_str());
    return cfg;
}

std::string withRules(const std::string& rules) {
    return R"({"schema":1,"values":[{"key":"rpm"}],"activePage":1,"pages":[{"layout":"grid6"},{"layout":"quad4"},{"layout":"grid6"}],"pageRules":)" + rules + "}";
}

}  // namespace

void test_same_as_the_mock_server() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, readRepoFile("test/fixtures/page_rules.json")) == DeserializationError::Ok);
    size_t cases = 0;
    for (JsonObjectConst c : doc["cases"].as<JsonArrayConst>()) {
        const std::string name = c["name"];
        // Through display.json, as the dashboard gets them.
        JsonDocument json;
        json["schema"] = 1;
        for (int i = 0; i < 4; ++i) json["pages"][i]["layout"] = "grid6";
        json["pageRules"] = c["rules"];
        std::string text;
        serializeJson(json, text);
        std::vector<std::string> warnings;
        const ScreenConfig cfg = parsed(text, warnings);
        TEST_ASSERT_TRUE_MESSAGE(warnings.empty() && cfg.pageRules.size() == c["rules"].size(), name.c_str());
        std::vector<float> margins;
        for (size_t i = 0; i < cfg.pageRules.size(); ++i) {
            margins.push_back(pageRuleMargin(cfg.pageRules[i], GaugeScale{c["scales"][i][0], c["scales"][i][1]}));
            TEST_ASSERT_FLOAT_WITHIN(0.0005f, c["margins"][i].as<float>(), margins.back());
        }
        PageSwitcher s;
        s.configure(cfg.pageRules, margins, 0);
        for (JsonArrayConst step : c["steps"].as<JsonArrayConst>()) {
            const uint32_t ms = step[0];
            std::vector<ValueReading> readings;
            for (JsonVariantConst v : step[1].as<JsonArrayConst>()) readings.push_back(v.isNull() ? ValueReading{} : fresh(v));
            if (step[2].as<int>() == 1) s.chosen(ms);
            const std::string at = name + " at " + std::to_string(ms) + " ms";
            TEST_ASSERT_EQUAL_MESSAGE(step[3].as<int>(), s.update(readings, ms), at.c_str());
            TEST_ASSERT_EQUAL(step[3].as<int>(), s.showing());
        }
        ++cases;
    }
    TEST_ASSERT_EQUAL(11, cases);
}

void test_without_rules_nothing_changes() {
    PageSwitcher s;
    TEST_ASSERT_EQUAL(-1, s.update({}, 0));
    s.chosen(100);
    TEST_ASSERT_EQUAL(-1, s.update({}, 200));
    s.configure({rule("rpm", 5000, 1)}, {}, 300);  // without a margin, and without a reading
    TEST_ASSERT_EQUAL(-1, s.update({}, 9000));
    ValueReading stale = fresh(9000);
    stale.state = ValueState::Stale;
    TEST_ASSERT_EQUAL(-1, s.update({stale}, 9000));
    TEST_ASSERT_EQUAL(-1, s.update({fresh(NAN)}, 9000));
}

// Settings that are saved while a rule applies: the same rule goes on, also in another place and with
// another page, and still waits when someone chose a page. Another limit is another rule.
void test_other_settings() {
    const PageRule revs = rule("rpm", 5000, 1), hot = rule("clt", 100, 2);
    PageSwitcher s;
    s.configure({revs, hot}, {200, 2}, 0);
    TEST_ASSERT_EQUAL(0, s.update({fresh(6000), fresh(110)}, 0));
    PageRule hotElsewhere = hot;
    hotElsewhere.page = 0;
    s.configure({hotElsewhere, revs}, {2, 200}, 1000);
    TEST_ASSERT_EQUAL(1, s.showing());
    TEST_ASSERT_EQUAL(1, s.update({fresh(110), fresh(6000)}, 1000));  // not 3 seconds there yet
    TEST_ASSERT_EQUAL(0, s.update({fresh(110), fresh(6000)}, 3000));
    s.chosen(4000);
    s.configure({hot, revs}, {2, 200}, 5000);
    TEST_ASSERT_EQUAL(-1, s.update({fresh(110), fresh(6000)}, 9000));
    PageRule lower = revs;
    lower.limit = 4000;
    s.configure({hot, lower}, {2, 200}, 10000);
    TEST_ASSERT_EQUAL(1, s.update({fresh(110), fresh(6000)}, 10033));
    s.configure({hot}, {2}, 20000);
    TEST_ASSERT_EQUAL(-1, s.showing());
}

// After 49.7 days millis() starts again, and a page that was there for weeks can still change.
void test_a_long_time() {
    PageSwitcher s;
    s.configure({rule("rpm", 5000, 1, false, 1000)}, {200}, 0);
    s.chosen(0);
    TEST_ASSERT_EQUAL(-1, s.update({fresh(900)}, 5000));
    uint32_t ms = 0xFFFFFE00u;
    TEST_ASSERT_EQUAL(-1, s.update({fresh(6000)}, ms));
    TEST_ASSERT_EQUAL(-1, s.update({fresh(6000)}, ms + 999));
    TEST_ASSERT_EQUAL(0, s.update({fresh(6000)}, ms + 1000));
    TEST_ASSERT_EQUAL(0, s.update({fresh(900)}, ms + 3999));
    TEST_ASSERT_EQUAL(-1, s.update({fresh(900)}, ms + 4000));
}

// An alert goes on while the page changes: it looks at the values, not at the page.
void test_an_alert_during_a_switch() {
    std::vector<std::string> warnings;
    const ScreenConfig cfg = parsed(
        R"({"schema":1,"values":[{"key":"rpm","alerts":[{"when":"above","limit":6000,"style":"screen","color":"#FF0000","forMs":2000}]}],)"
        R"("pages":[{"layout":"grid6"},{"layout":"quad4"}],"pageRules":[{"key":"rpm","when":"above","limit":5000,"page":1}]})", warnings);
    TEST_ASSERT_TRUE(warnings.empty());
    ValueCatalog catalog;
    CatalogEntry e;
    e.source = ValueSource::ofChannel(Channel::Rpm);
    e.available = true;
    catalog.mutableEntries().push_back(e);
    ValueTable values(1);
    AlertEvaluator alerts, still;  // `still`: of a dashboard that stays on its page
    alerts.configure(cfg.values, catalog);
    still.configure(cfg.values, catalog);
    alerts.setPage({0});
    still.setPage({0});
    PageSwitcher s;
    s.configure(cfg.pageRules, {200}, 0);
    int switches = 0, before = -1, active = 0;
    for (uint32_t ms = 0; ms <= 6000; ms += 50) {
        const float rpm = ms < 1000 ? 3000 : (ms < 5000 ? 6500 : 3000);
        values.set(0, rpm, ms);
        const int now = s.update({values.read(0, ms, 1000)}, ms);
        if (now != before) {
            ++switches;
            alerts.setPage(now == 0 ? std::vector<size_t>{} : std::vector<size_t>{0});  // as LayoutEngine::rebuild
        }
        before = now;
        alerts.update(values, ms, 1000);
        still.update(values, ms, 1000);
        const AlertState a = alerts.state(0), b = still.state(0);
        TEST_ASSERT_EQUAL_MESSAGE(b.active, a.active, std::to_string(ms).c_str());
        TEST_ASSERT_EQUAL_MESSAGE(b.color, a.color, std::to_string(ms).c_str());
        if (ms >= 3000 && ms < 5000) TEST_ASSERT_TRUE(a.active);
        active += a.active;
        TEST_ASSERT_EQUAL_MESSAGE(ms >= 1000 && ms < 5000 ? 0 : -1, now, std::to_string(ms).c_str());
    }
    TEST_ASSERT_EQUAL(2, switches);
    TEST_ASSERT_TRUE(active >= 40 && !alerts.state(0).active);
}

void test_display_json() {
    std::vector<std::string> warnings;
    // Without them there is nothing, and nothing is written.
    ScreenConfig cfg = parsed(withRules("null"), warnings);
    TEST_ASSERT_TRUE(cfg.pageRules.empty() && warnings.empty());
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("pageRules"));

    cfg = parsed(withRules(R"([{"key":"rpm","limit":5000,"page":2},{"key":"g_long","when":"below","limit":-0.6,"forMs":500,"page":0},)"
                           R"({"key":"768:Oil","when":"above","limit":4.5,"forMs":999999,"page":1}])"), warnings);
    TEST_ASSERT_TRUE(warnings.empty());
    TEST_ASSERT_EQUAL(3, cfg.pageRules.size());
    TEST_ASSERT_TRUE(cfg.pageRules[0] == rule("rpm", 5000, 2));
    TEST_ASSERT_TRUE(cfg.pageRules[1] == rule("g_long", -0.6f, 0, true, 500));
    TEST_ASSERT_TRUE(cfg.pageRules[2] == rule("768:Oil", 4.5f, 1, false, kMaxPageRuleForMs));
    TEST_ASSERT_EQUAL(1, cfg.activePage);
    const std::string text = serializeScreenConfig(cfg);
    const ScreenConfig back = parsed(text, warnings);
    TEST_ASSERT_TRUE(back.pageRules == cfg.pageRules);
    TEST_ASSERT_EQUAL_STRING(text.c_str(), serializeScreenConfig(back).c_str());
    // The signal of the DBC is decoded for it.
    const ScreenConfig none = parsed(withRules("[]"), warnings);
    TEST_ASSERT_TRUE(cfg.sources().size() > none.sources().size());
    TEST_ASSERT_FALSE(cfg.sameSources(none));

    // What cannot be used is left out, the others stay.
    for (const char* bad : {R"({"key":"rpm","limit":1,"page":3})", R"({"key":"rpm","limit":1,"page":-1})", R"({"key":"rpm","limit":1,"page":0.5})",
                            R"({"key":"rpm","limit":1})", R"({"key":"rpm","page":1})", R"({"key":"nothing","limit":1,"page":1})",
                            R"({"key":"rpm","when":"bit","limit":1,"page":1})", R"({"key":"rpm","limit":"1","page":1})", "5", "null"}) {
        cfg = parsed(withRules(std::string("[") + bad + R"(,{"key":"rpm","limit":5000,"page":2}])"), warnings);
        TEST_ASSERT_EQUAL_MESSAGE(1, cfg.pageRules.size(), bad);
        TEST_ASSERT_EQUAL_MESSAGE(1, warnings.size(), bad);
        TEST_ASSERT_EQUAL(2, cfg.pageRules[0].page);
    }
    std::string many = "[";
    for (int i = 0; i < 12; ++i) many += std::string(i ? "," : "") + R"({"key":"rpm","limit":5000,"page":2})";
    cfg = parsed(withRules(many + "]"), warnings);
    TEST_ASSERT_EQUAL(kMaxPageRules, cfg.pageRules.size());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_TRUE(safeScreenConfig(cfg).pageRules.empty());  // safe mode shows its own pages
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_same_as_the_mock_server);
    RUN_TEST(test_without_rules_nothing_changes);
    RUN_TEST(test_other_settings);
    RUN_TEST(test_a_long_time);
    RUN_TEST(test_an_alert_during_a_switch);
    RUN_TEST(test_display_json);
    return UNITY_END();
}
