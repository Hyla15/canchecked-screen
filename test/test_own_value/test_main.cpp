// Native tests for the values that do not come from the CAN bus (dashcore/own_value.h): the
// difference of two values and the G-forces, in the catalog, on the screen, in the value table and
// for the alarm that a signal is lost. The examples in test/fixtures/own_values.json are also those
// of the web page (test/js/own_values.test.mjs).

#include <ArduinoJson.h>
#include <unity.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/gauge.h>
#include <dashcore/latest.h>
#include <dashcore/layout.h>
#include <dashcore/own_value_feed.h>
#include <dashcore/peaks.h>
#include <dashcore/signal_watch.h>

#include "../support/repo_file.h"
#include "../support/screen.h"

using namespace dash;
using testsupport::Screen;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kStale = 500;

JsonDocument examples() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(bool(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/own_values.json"))));
    return doc;
}

// The catalog entry of a key in the examples.
CatalogEntry entryOf(const JsonDocument& doc, const char* key) {
    JsonObjectConst signal = doc["signals"][key];
    if (signal.isNull()) return testsupport::channelEntry(key);
    CatalogEntry e;
    TEST_ASSERT_TRUE(ValueSource::fromKey(key, e.source));
    e.available = true;
    e.label = e.source.ref.signal;
    e.unit = signal["unit"].as<const char*>();
    e.decimals = signal["decimals"];
    return e;
}

// A dashboard with "a" and "b" in the first two places and their difference as diff1.
struct Pair : Screen {
    Pair(const JsonDocument& doc, const char* a, const char* b, const std::string& rest = "")
        : Screen("{\"differences\":[{\"id\":1,\"a\":\"" + std::string(a) + "\",\"b\":\"" + b + "\"}]" + rest + "}", {}) {
        catalog.mutableEntries().push_back(entryOf(doc, a));
        if (std::string(a) != b) catalog.mutableEntries().push_back(entryOf(doc, b));
        addOwnValues(catalog, cfg.differences, warnings);
    }
};

std::string text(JsonVariantConst v) {
    std::string s;
    serializeJson(v, s);
    return s;
}

// A dashboard with the RPM, the AFR and its target, the difference of those two, and what is in
// `values` of display.json.
struct Bench {
    enum : size_t { kRpm, kAfr, kTarget };
    Screen screen;
    ValueTable table;
    OwnValueFeed feed;
    SignalWatch watch;
    AlertEvaluator alerts;
    PeakKeeper peaks;
    uint32_t now = 1000;
    bool sendAfr = true, sendTarget = true, sendRpm = true, sendG = true;
    float afr = 13, target = 12.5f;
    MotionReading g;

    explicit Bench(const std::string& values)
        : screen("{\"differences\":[{\"id\":1,\"a\":\"afr\",\"b\":\"afr_target\"}],\"values\":[" + values + "]}",
                 {"rpm", "afr", "afr_target"}),
          table(3 + kMaxOwnValues) {
        addOwnValues(screen.catalog, screen.cfg.differences, screen.warnings);
        feed.configure(screen.catalog);
        watch.configure(screen.catalog.fromCan(), screen.catalog.findChannel(Channel::Rpm), 1);
        alerts.configure(screen.cfg.values, screen.catalog);
        peaks.configure(screen.cfg.values, screen.catalog, 1);
    }
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 10) {
            now += 10;
            if (sendRpm) table.set(kRpm, 3000, now);
            if (sendAfr) table.set(kAfr, afr, now);
            if (sendTarget) table.set(kTarget, target, now);
            if (sendG) {
                g.atMs = now;
                feed.put(table, g);
            }
            feed.update(table, now, kStale);
            watch.update(table, now, kStale);
            alerts.update(table, now, kStale, &watch);
            peaks.update(table, now, kStale);
        }
    }
    ValueReading read(const char* key) const {
        const int slot = screen.catalog.findKey(key);
        TEST_ASSERT_TRUE(slot >= 0);
        return table.read(size_t(slot), now, kStale);
    }
    std::string alarm(size_t value) const {
        const AlertState s = alerts.state(value);
        return s.active && s.text != nullptr ? s.text : "";
    }
};

}  // namespace

void test_keys() {
    for (const char* key : {"g_lat", "g_long", "g_total", "diff1", "diff8"}) {
        ValueSource s;
        TEST_ASSERT_TRUE_MESSAGE(ValueSource::fromKey(key, s), key);
        TEST_ASSERT_FALSE(s.fromCan());
        TEST_ASSERT_EQUAL_STRING(key, s.key().c_str());
    }
    for (const char* key : {"diff", "diff0", "diff9", "diff01", "diff1 ", "g_up"}) {
        ValueSource s;
        TEST_ASSERT_FALSE_MESSAGE(ValueSource::fromKey(key, s), key);
    }
}

void test_a_difference_on_the_screen() {
    const JsonDocument doc = examples();
    for (JsonObjectConst o : doc["differences"].as<JsonArrayConst>()) {
        std::string rest;
        if (!o["units"].isNull()) rest += ",\"units\":" + text(o["units"]);
        std::string own = o["value"].isNull() ? "{" : text(o["value"]);
        if (!o["value"].isNull()) own.back() = ',';
        rest += ",\"values\":[" + own + "\"key\":\"diff1\"}]";
        const Pair s(doc, o["of"][0], o["of"][1], rest);
        const std::string what = text(o);
        TEST_ASSERT_EQUAL_MESSAGE(0, s.warnings.size(), what.c_str());
        const ValueDisplay d = s.display("diff1");
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["label"], d.label.c_str(), what.c_str());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["unit"], d.unit.c_str(), what.c_str());
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1e-4f, o["scale"][0].as<float>(), d.scale.min, what.c_str());
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1e-4f, o["scale"][1].as<float>(), d.scale.max, what.c_str());

        ValueTable table(s.catalog.size());
        OwnValueFeed feed;
        feed.configure(s.catalog);
        table.set(0, o["a"], 1000);
        table.set(1, o["b"], 1000);
        feed.update(table, 1000, kStale);
        ValueReading r = table.read(size_t(s.catalog.findKey("diff1")), 1000, kStale);
        TEST_ASSERT_TRUE(r.state == ValueState::Fresh);
        r.value = d.number(r.value);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["text"], valueText(r, d.decimals).c_str(), what.c_str());
    }
}

void test_only_values_of_the_same_kind() {
    const JsonDocument doc = examples();
    for (JsonArrayConst o : doc["notTheSameKind"].as<JsonArrayConst>()) {
        const Pair s(doc, o[0], o[1]);
        const std::string what = text(o);
        const int slot = s.catalog.findKey("diff1");
        TEST_ASSERT_TRUE(slot >= 0);
        TEST_ASSERT_FALSE_MESSAGE(s.catalog[size_t(slot)].available, what.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(1, s.warnings.size(), what.c_str());

        ValueTable table(s.catalog.size());
        OwnValueFeed feed;
        feed.configure(s.catalog);
        table.set(0, 1, 1000);
        table.set(1, 1, 1000);
        feed.update(table, 1000, kStale);
        TEST_ASSERT_TRUE(table.read(size_t(slot), 1000, kStale).state == ValueState::Missing);
    }
}

void test_a_difference_of_what_the_profile_does_not_have() {
    Screen s("{\"differences\":[{\"id\":2,\"a\":\"afr\",\"b\":\"afr_target\"}]}", {"rpm", "afr"});
    addOwnValues(s.catalog, s.cfg.differences, s.warnings);
    const int slot = s.catalog.findKey("diff2");
    TEST_ASSERT_TRUE(slot >= 0);
    TEST_ASSERT_FALSE(s.catalog[size_t(slot)].available);
    TEST_ASSERT_EQUAL(0, s.warnings.size());  // another car: nothing is wrong
}

void test_the_g_forces_are_in_any_profile() {
    const JsonDocument doc = examples();
    ValueCatalog none;  // also without a profile
    std::vector<std::string> warnings;
    addOwnValues(none, {}, warnings);
    TEST_ASSERT_EQUAL(kMotionCount, none.size());
    TEST_ASSERT_EQUAL(0, none.fromCan());
    for (JsonObjectConst o : doc["motion"].as<JsonArrayConst>()) {
        const char* key = o["key"];
        const int slot = none.findKey(key);
        TEST_ASSERT_TRUE_MESSAGE(slot >= 0, key);
        const CatalogEntry& e = none[size_t(slot)];
        TEST_ASSERT_TRUE_MESSAGE(e.available, key);
        TEST_ASSERT_EQUAL_STRING(o["label"], e.label.c_str());
        TEST_ASSERT_EQUAL_STRING(o["unit"], e.unit.c_str());
        TEST_ASSERT_EQUAL(o["decimals"].as<int>(), e.decimals);
        const GaugeScale s = defaultGaugeScale(e);
        TEST_ASSERT_EQUAL_FLOAT(o["scale"][0].as<float>(), s.min);
        TEST_ASSERT_EQUAL_FLOAT(o["scale"][1].as<float>(), s.max);
    }
}

void test_they_come_after_the_places_of_the_can_bus() {
    // A list with more values than there is room for: that takes no place of these.
    std::string values;
    for (int i = 0; i < 70; ++i) values += (i ? ",{\"key\":\"" : "{\"key\":\"") + std::to_string(100 + i) + ":S\"}";
    Screen s("{\"differences\":[{\"id\":1,\"a\":\"100:S\",\"b\":\"101:S\"}],\"values\":[" + values + ",{\"key\":\"g_lat\"},{\"key\":\"diff1\"}]}", {});
    ProfileRuntime rt;
    std::string err;
    const std::string signals = "{\"schema\":1,\"messages\":[]}";
    MemorySource source(signals.data(), signals.size());
    TEST_ASSERT_TRUE_MESSAGE(buildRuntime(ProfileMapping{}, source, s.cfg.sources(), 64, rt, err), err.c_str());
    TEST_ASSERT_EQUAL(64, rt.catalog.size());
    addOwnValues(rt.catalog, s.cfg.differences, rt.warnings);
    TEST_ASSERT_EQUAL(64, rt.catalog.fromCan());
    TEST_ASSERT_EQUAL(64 + kMotionCount + 1, rt.catalog.size());
    TEST_ASSERT_EQUAL(64, rt.catalog.findKey("g_lat"));
    TEST_ASSERT_EQUAL(64 + int(kMotionCount), rt.catalog.findKey("diff1"));
}

void test_display_json() {
    Screen s("{\"differences\":[{\"id\":1,\"a\":\"afr\",\"b\":\"afr_target\"},{\"id\":1,\"a\":\"clt\",\"b\":\"iat\"},"
             "{\"id\":9,\"a\":\"clt\",\"b\":\"iat\"},{\"id\":3,\"a\":\"clt\"},{\"id\":4,\"a\":\"diff1\",\"b\":\"afr\"},"
             "{\"id\":5,\"a\":\"g_lat\",\"b\":\"g_long\"},{\"id\":8,\"a\":\"768:Pump\",\"b\":\"map\"}],\"values\":[]}",
             {});
    TEST_ASSERT_EQUAL(5, s.warnings.size());
    TEST_ASSERT_EQUAL(2, s.cfg.differences.size());
    TEST_ASSERT_EQUAL(1, s.cfg.differences[0].id);
    TEST_ASSERT_EQUAL_STRING("afr", s.cfg.differences[0].a.c_str());
    TEST_ASSERT_EQUAL(8, s.cfg.differences[1].id);
    // A and B have to be decoded, also when nothing else shows them.
    const std::vector<ValueSource> sources = s.cfg.sources();
    TEST_ASSERT_EQUAL(4, sources.size());

    const std::string json = serializeScreenConfig(s.cfg);
    const Screen again(json, {});
    TEST_ASSERT_EQUAL(0, again.warnings.size());
    TEST_ASSERT_TRUE(again.cfg.sameSources(s.cfg));
    ScreenConfig swapped = s.cfg;
    std::swap(swapped.differences[0].a, swapped.differences[0].b);
    TEST_ASSERT_FALSE(swapped.sameSources(s.cfg));

    // A file without them stays as it was.
    TEST_ASSERT_TRUE(serializeScreenConfig(defaultScreenConfig()).find("differences") == std::string::npos);
    // Safe mode keeps the values of the list, so also what they are the difference of.
    TEST_ASSERT_TRUE(safeScreenConfig(s.cfg).differences == s.cfg.differences);
}

void test_without_a_or_b_there_is_no_difference() {
    Bench b("{\"key\":\"diff1\",\"peak\":\"max\"}");
    b.run(100);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.5f, b.read("diff1").value);
    b.sendTarget = false;
    b.run(600);
    TEST_ASSERT_TRUE(b.read("diff1").state == ValueState::Missing);
    b.sendTarget = true;
    b.sendAfr = false;
    b.run(600);
    TEST_ASSERT_TRUE(b.read("diff1").state == ValueState::Missing);
    b.sendAfr = true;
    b.afr = 14;
    b.run(20);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.5f, b.read("diff1").value);
    b.afr = 13;
    b.run(20);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.5f, b.peaks.peak(0).value);  // as with any other value

    // The table is cleared for the demo, another profile and a CAN start: back with A and B.
    b.table.clearAll();
    b.feed.update(b.table, b.now + 10, kStale);
    TEST_ASSERT_TRUE(b.read("diff1").state == ValueState::Missing);
    b.run(20);
    TEST_ASSERT_TRUE(b.read("diff1").state == ValueState::Fresh);
    TEST_ASSERT_TRUE(b.read("g_lat").state == ValueState::Fresh);
}

void test_a_difference_of_slow_values_does_not_come_and_go() {
    Bench b("{\"key\":\"diff1\"}");
    b.sendAfr = b.sendTarget = false;
    int gone = 0;
    for (int i = 0; i < 1000; ++i) {  // once a second, right after each other
        if (i % 100 == 0) b.table.set(Bench::kAfr, 13, b.now);
        if (i % 100 == 3) b.table.set(Bench::kTarget, 12, b.now);
        b.run(10);
        if (i > 200 && b.read("diff1").state != ValueState::Fresh) ++gone;
    }
    TEST_ASSERT_EQUAL(0, gone);
}

void test_signal_lost_looks_at_a_and_b() {
    Bench b("{\"key\":\"diff1\",\"alerts\":[{\"when\":\"above\",\"limit\":2,\"style\":\"flash\",\"color\":\"#FF8800\"}]},"
            "{\"key\":\"afr_target\",\"label\":\"Goal\"}");
    b.run(6000);  // the engine runs
    TEST_ASSERT_FALSE(b.alerts.any());
    b.afr = 16;
    b.run(50);
    TEST_ASSERT_TRUE(b.alerts.state(0)[AlertStyle::Flash] == 0xFF8800);
    b.afr = 13;
    b.run(1500);
    TEST_ASSERT_FALSE(b.alerts.any());

    b.sendAfr = false;
    b.run(1000);
    TEST_ASSERT_EQUAL_STRING("AFR signal lost", b.alarm(0).c_str());
    b.sendAfr = true;
    b.run(2000);
    TEST_ASSERT_FALSE(b.alerts.any());
    b.sendTarget = false;
    b.run(1000);
    TEST_ASSERT_EQUAL_STRING("Goal signal lost", b.alarm(0).c_str());
}

void test_signal_lost_does_not_look_at_the_g_forces() {
    const char* alert = "\"alerts\":[{\"when\":\"above\",\"limit\":1,\"style\":\"number\",\"color\":\"#FF0000\"}]";
    Bench b(std::string("{\"key\":\"g_total\",") + alert + "}");
    b.g.g[size_t(Motion::Total)] = 1.2f;
    b.run(6000);  // the engine runs
    TEST_ASSERT_TRUE(b.alerts.state(0)[AlertStyle::Number] == 0xFF0000);  // an alert like any other
    b.sendG = false;
    b.run(5000);
    TEST_ASSERT_TRUE(b.read("g_total").state == ValueState::Stale);
    TEST_ASSERT_FALSE(b.alerts.any());

    // They do not hide that nothing comes in from the bus any more.
    b.sendG = true;
    b.sendRpm = b.sendAfr = b.sendTarget = false;
    b.run(2000);
    TEST_ASSERT_TRUE(b.alerts.noData());
}

void test_the_latest_reading() {
    Latest<MotionReading> box;
    MotionReading r;
    TEST_ASSERT_FALSE(box.take(r));
    for (uint32_t i = 1; i <= 3; ++i) {
        r.atMs = i;
        box.put(r);
    }
    TEST_ASSERT_TRUE(box.take(r));
    TEST_ASSERT_EQUAL(3, r.atMs);
    TEST_ASSERT_FALSE(box.take(r));
}

// Two threads as hard as they can: what is taken is always whole, and never older than the last.
void test_the_latest_reading_between_two_tasks() {
    Latest<MotionReading> box;
    std::atomic<bool> done{false};
    constexpr uint32_t kCount = 300000;
    std::thread writer([&] {
        for (uint32_t i = 1; i <= kCount; ++i) {
            MotionReading r;
            r.atMs = i;
            for (float& g : r.g) g = float(i);
            box.put(r);
        }
        done = true;
    });
    uint32_t last = 0, torn = 0, back = 0;
    for (bool more = true; more;) {
        more = !done;
        MotionReading r;
        while (box.take(r)) {
            for (float g : r.g) torn += g != float(r.atMs);
            back += r.atMs <= last;
            last = r.atMs;
        }
    }
    writer.join();
    TEST_ASSERT_EQUAL(0, torn);
    TEST_ASSERT_EQUAL(0, back);
    TEST_ASSERT_EQUAL(kCount, last);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_keys);
    RUN_TEST(test_a_difference_on_the_screen);
    RUN_TEST(test_only_values_of_the_same_kind);
    RUN_TEST(test_a_difference_of_what_the_profile_does_not_have);
    RUN_TEST(test_the_g_forces_are_in_any_profile);
    RUN_TEST(test_they_come_after_the_places_of_the_can_bus);
    RUN_TEST(test_display_json);
    RUN_TEST(test_without_a_or_b_there_is_no_difference);
    RUN_TEST(test_a_difference_of_slow_values_does_not_come_and_go);
    RUN_TEST(test_signal_lost_looks_at_a_and_b);
    RUN_TEST(test_signal_lost_does_not_look_at_the_g_forces);
    RUN_TEST(test_the_latest_reading);
    RUN_TEST(test_the_latest_reading_between_two_tasks);
    return UNITY_END();
}
