// Unit tests for dashcore/value_glide.h: a needle that runs to each new reading.

#include <unity.h>

#include <cmath>
#include <vector>

#include "dashcore/value_glide.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

ValueReading fresh(float v, uint32_t atMs, uint32_t periodMs) {
    ValueReading r;
    r.periodMs = periodMs;
    r.state = ValueState::Fresh;
    r.value = v;
    r.atMs = atMs;
    return r;
}

// A value `of(ms)` that is measured every `everyMs`, on a screen that is updated every `updateMs`: where the needle
// is at each update.
template <class Of>
std::vector<float> run(Of of, uint32_t everyMs, uint32_t updateMs, uint32_t ms, uint32_t start = 5000) {
    ValueGlide g;
    std::vector<float> out;
    for (uint32_t t = 0; t < ms; t += updateMs) {
        const uint32_t at = t / everyMs * everyMs;
        ValueReading r = fresh(of(at), start + at, everyMs);
        g.feed(r, start + t);
        out.push_back(r.value);
    }
    return out;
}

}  // namespace

void test_runs_evenly_between_readings() {
    // 1000 a second, measured 20 times a second, 60 updates a second.
    const auto rising = [](uint32_t ms) { return float(ms); };
    const std::vector<float> at = run(rising, 50, 17, 3000);
    for (size_t i = 40; i < at.size(); ++i) TEST_ASSERT_FLOAT_WITHIN(4.0f, 17.0f, at[i] - at[i - 1]);
}

void test_never_further_behind_than_a_reading() {
    for (const uint32_t every : {20u, 50u, 80u, 100u, 200u}) {
        const std::vector<float> at = run([](uint32_t ms) { return float(ms); }, every, 17, 6000);
        const float most = float(std::min<uint32_t>(every, ValueGlide::kMostMs));
        for (size_t i = 100; i < at.size(); ++i) {
            const uint32_t t = uint32_t(i) * 17, measured = t / every * every;
            TEST_ASSERT_TRUE(at[i] <= float(measured) + 0.01f);  // not past what was measured
            if (t - measured >= most) TEST_ASSERT_EQUAL_FLOAT(float(measured), at[i]);
            TEST_ASSERT_TRUE(at[i] >= float(measured) - float(every) - 0.01f);
        }
    }
}

void test_a_step_does_not_go_past_its_end() {
    const std::vector<float> at = run([](uint32_t ms) { return ms < 2000 ? 1000.0f : 6000.0f; }, 100, 20, 4000);
    float before = 0;
    for (const float v : at) {
        TEST_ASSERT_TRUE(v >= before && v >= 1000.0f && v <= 6000.0f);
        before = v;
    }
    TEST_ASSERT_EQUAL_FLOAT(1000.0f, at[99]);
    TEST_ASSERT_EQUAL_FLOAT(6000.0f, at[100 + ValueGlide::kMostMs / 20]);
}

void test_never_back_while_it_rises() {
    // An update now and then comes late, by nearly a whole one.
    for (const uint32_t every : {20u, 25u, 40u, 50u, 100u, 200u}) {
        for (const uint32_t pace : {17u, 20u, 25u, 33u}) {
            ValueGlide g;
            float before = -1;
            for (uint32_t t = 0, n = 0; t < 20000; t += pace + (++n % 31 == 0 ? pace * 4 / 5 : 0)) {
                const uint32_t at = t / every * every;
                ValueReading r = fresh(float(at), 5000 + at, every);
                g.feed(r, 5000 + t);
                TEST_ASSERT_TRUE(r.value >= before - 0.001f && r.value <= float(at) + 0.001f);
                before = r.value;
            }
        }
    }
}

void test_a_value_that_stands_still_stays() {
    for (const float v : run([](uint32_t) { return 88.0f; }, 50, 17, 2000)) TEST_ASSERT_EQUAL_FLOAT(88.0f, v);
}

void test_a_reading_for_every_update_shows_at_once() {
    // Measured more often than the screen shows it: as if there were no glide.
    ValueGlide g;
    for (uint32_t t = 0; t < 2000; t += 33) {
        ValueReading r = fresh(float(t - t % 10), 1000 + t - t % 10, 10);
        g.feed(r, 1000 + t);
        TEST_ASSERT_EQUAL_FLOAT(float(t - t % 10), r.value);
    }
}

void test_gone_and_back() {
    ValueGlide g;
    ValueReading r = fresh(100, 1000, 50);
    g.feed(r, 1000);
    r = fresh(200, 1050, 50);
    g.feed(r, 1060);
    ValueReading gone;
    gone.state = ValueState::Stale;
    gone.value = 200;
    g.feed(gone, 3000);
    TEST_ASSERT_EQUAL_INT(int(ValueState::Stale), int(gone.state));
    r = fresh(5000, 9000, 50);
    g.feed(r, 9001);
    TEST_ASSERT_EQUAL_FLOAT(5000.0f, r.value);
    r = fresh(NAN, 9050, 50);
    g.feed(r, 9051);
    TEST_ASSERT_TRUE(std::isnan(r.value));
}

void test_across_the_wrap_of_the_clock() {
    const std::vector<float> at = run([](uint32_t ms) { return float(ms); }, 50, 17, 4000, 0xFFFFFFFFu - 2000);
    for (size_t i = 40; i < at.size(); ++i) TEST_ASSERT_FLOAT_WITHIN(4.0f, 17.0f, at[i] - at[i - 1]);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_runs_evenly_between_readings);
    RUN_TEST(test_never_further_behind_than_a_reading);
    RUN_TEST(test_a_step_does_not_go_past_its_end);
    RUN_TEST(test_never_back_while_it_rises);
    RUN_TEST(test_a_value_that_stands_still_stays);
    RUN_TEST(test_a_reading_for_every_update_shows_at_once);
    RUN_TEST(test_gone_and_back);
    RUN_TEST(test_across_the_wrap_of_the_clock);
    return UNITY_END();
}
