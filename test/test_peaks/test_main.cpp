// Native tests for the highest and the lowest value (dashcore/peaks.h, display.json "peak").

#include <unity.h>

#include <cmath>
#include <string>

#include <dashcore/peaks.h>

#include "../support/screen.h"

using namespace dash;
using testsupport::Screen;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kStale = 1500;

// A dashboard that gets readings: slot 0 is the RPM, 1 the coolant, 2 the oil pressure.
struct Bench {
    Screen screen;
    ValueTable values{3};
    PeakKeeper peaks;
    uint32_t now = 1000;

    explicit Bench(const std::string& list, const std::vector<const char*>& channels = {"rpm", "clt", "oil_press"})
        : screen("{\"values\":[" + list + "]}", channels) {
        configure(1);
    }
    void configure(uint32_t source) { peaks.configure(screen.cfg.values, screen.catalog, source); }
    void read(float rpm, float clt, float oil, uint32_t ms = 33) {
        now += ms;
        values.set(0, rpm, now);
        values.set(1, clt, now);
        values.set(2, oil, now);
        peaks.update(values, now, kStale);
    }
    void expect(size_t index, float value) {
        TEST_ASSERT_TRUE(peaks.peak(index).state == ValueState::Fresh);
        TEST_ASSERT_EQUAL_FLOAT(value, peaks.peak(index).value);
    }
    void expectNone(size_t index) { TEST_ASSERT_TRUE(peaks.peak(index).state == ValueState::Missing); }
};

const char* const kBoth = R"({"key":"clt","peak":"max"},{"key":"rpm"},{"key":"oil_press","peak":"min"})";

}  // namespace

void test_the_highest_value_stays() {
    Bench b(kBoth);
    b.expectNone(0);
    b.read(0, 80, 0);
    b.expect(0, 80);
    b.read(3000, 104, 300);
    b.read(3000, 92, 300);
    b.expect(0, 104);
    b.expectNone(1);  // it was not asked for
    b.expectNone(7);

    // Nothing comes in any more: what was seen stays.
    b.now += 60000;
    b.peaks.update(b.values, b.now, kStale);
    b.expect(0, 104);
    b.read(3000, NAN, 300);
    b.expect(0, 104);
}

// Without the engine the oil pressure is 0, and it takes a moment to build up.
void test_the_lowest_value_counts_while_the_engine_runs() {
    Bench b(kBoth);
    b.read(0, 80, 0);
    b.read(250, 80, 20);      // the starter motor
    b.read(900, 80, 50);
    b.read(900, 80, 120, kEngineAfterMs - 1);
    b.expectNone(2);
    b.read(900, 80, 350, 1);
    b.expect(2, 350);
    b.read(900, 80, 210);
    b.read(900, 80, 260);
    b.expect(2, 210);

    b.read(400, 80, 90);      // switched off
    b.read(0, 80, 0, 60000);
    b.expect(2, 210);
    b.read(900, 80, 10);      // and started again
    b.expect(2, 210);
    b.read(900, 80, 190, kEngineAfterMs);
    b.expect(2, 190);

    // An engine that has run for weeks (the clock's difference does not fit any more).
    for (int i = 0; i < 30; ++i) b.read(900, 80, 200, 24u * 3600 * 1000);
    b.read(900, 80, 185);
    b.expect(2, 185);
}

void test_without_an_rpm_the_lowest_value_always_counts() {
    Bench b(R"({"key":"oil_press","peak":"min"})", {"gear", "clt", "oil_press"});
    b.read(0, 80, 40);
    b.expect(0, 40);
}

void test_start_again() {
    Bench b(kBoth);
    b.read(3000, 104, 300);
    TEST_ASSERT_EQUAL(1, b.peaks.clear());  // the oil pressure had none yet
    b.expectNone(0);
    TEST_ASSERT_EQUAL(0, b.peaks.clear());
    b.read(3000, 90, 300);
    b.expect(0, 90);
}

// A save on the Display tab, or another page: the peaks stay. Another profile: they go.
void test_new_settings() {
    Bench b(kBoth);
    b.read(3000, 104, 300);
    b.read(3000, 90, 300, kEngineAfterMs);
    b.screen = Screen(R"({"values":[{"key":"oil_press","peak":"min"},{"key":"clt","peak":"max"}]})", {"rpm", "clt", "oil_press"});
    b.configure(1);
    b.expect(0, 300);
    b.expect(1, 104);

    b.screen = Screen(R"({"values":[{"key":"oil_press","peak":"max"},{"key":"clt","peak":"max","enabled":false}]})", {"rpm", "clt", "oil_press"});
    b.configure(1);
    b.expectNone(0);  // the lowest is not the highest
    b.expectNone(1);

    b.read(3000, 90, 300);
    b.configure(2);
    b.expectNone(0);
    b.read(3000, 90, 250);
    b.expect(0, 250);
}

void test_the_setting_in_the_file() {
    const std::string json = std::string("{\"values\":[") + kBoth + "]}";
    const Screen s(json, {"clt"});
    TEST_ASSERT_EQUAL(0, s.warnings.size());
    TEST_ASSERT_TRUE(s.cfg.values[0].peak == PeakKind::Max);
    TEST_ASSERT_TRUE(s.cfg.values[1].peak == PeakKind::None);
    TEST_ASSERT_TRUE(s.cfg.values[2].peak == PeakKind::Min);

    const Screen again(serializeScreenConfig(s.cfg), {"clt"});
    for (size_t i = 0; i < 3; ++i) TEST_ASSERT_TRUE(again.cfg.values[i].peak == s.cfg.values[i].peak);
    TEST_ASSERT_TRUE(serializeScreenConfig(Screen(R"({"values":[{"key":"clt"}]})", {}).cfg).find("peak") == std::string::npos);

    const Screen odd(R"({"values":[{"key":"clt","peak":"both"},{"key":"rpm","peak":3},{"key":"map","peak":""}]})", {"clt"});
    TEST_ASSERT_EQUAL(3, odd.warnings.size());
    for (const ScreenValue& v : odd.cfg.values) TEST_ASSERT_TRUE(v.peak == PeakKind::None);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_highest_value_stays);
    RUN_TEST(test_the_lowest_value_counts_while_the_engine_runs);
    RUN_TEST(test_without_an_rpm_the_lowest_value_always_counts);
    RUN_TEST(test_start_again);
    RUN_TEST(test_new_settings);
    RUN_TEST(test_the_setting_in_the_file);
    return UNITY_END();
}
