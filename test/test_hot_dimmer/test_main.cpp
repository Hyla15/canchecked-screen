// Unit tests for dashcore/hot_dimmer.h: the screen while the display itself is too hot.

#include <unity.h>

#include <cmath>
#include <initializer_list>

#include "dashcore/hot_dimmer.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

struct Bench {
    HotDimmer d;
    HotConfig cfg;
    uint32_t now;
    int turns = 0;  // how often it went the other way

    explicit Bench(bool on = true, uint32_t start = 1000) : now(start) {
        cfg.enabled = on;
        cfg.limitC = 80;
    }
    // `temp(ms)` for so long; the most that the brightness changed in one update.
    template <class Temp>
    int run(uint32_t ms, Temp temp, uint8_t chosen = 200) {
        int most = 0, way = 0;
        for (uint32_t t = 0; t < ms; t += 33, now += 33) {
            const int before = d.brightness(chosen);
            d.update(cfg, temp(t), now);
            const int step = d.brightness(chosen) - before;
            most = std::max(most, std::abs(step));
            if (step != 0) {
                if (way * step < 0) ++turns;
                way = step;
            }
        }
        return most;
    }
};

auto at(float c) {
    return [c](uint32_t) { return c; };
}

}  // namespace

void test_off_is_as_if_it_were_not_there() {
    Bench b(false);
    b.run(300000, at(120));
    TEST_ASSERT_FALSE(b.d.dims(200));
    for (int v = 0; v <= 255; ++v) TEST_ASSERT_EQUAL_UINT8(v, b.d.brightness(uint8_t(v)));
}

void test_nothing_below_the_limit() {
    Bench b;
    b.run(300000, at(79.9f));
    TEST_ASSERT_FALSE(b.d.dims(200));
    TEST_ASSERT_EQUAL_UINT8(200, b.d.brightness(200));
}

void test_dims_calmly_and_stays_readable() {
    Bench b;
    const int step = b.run(20000, at(85));
    TEST_ASSERT_TRUE(b.d.dims(200));
    TEST_ASSERT_LESS_OR_EQUAL_INT(1, step);
    b.run(300000, at(85));
    TEST_ASSERT_EQUAL_UINT8(60, b.d.brightness(200));
    TEST_ASSERT_EQUAL_UINT8(77, b.d.brightness(255));
    TEST_ASSERT_EQUAL_UINT8(40, b.d.brightness(100));
    // One that was chosen darker than that already is not made brighter.
    TEST_ASSERT_EQUAL_UINT8(8, b.d.brightness(8));
    TEST_ASSERT_EQUAL_UINT8(0, b.d.brightness(0));
}

void test_comes_back_by_itself() {
    Bench b;
    b.run(120000, at(85));
    b.run(120000, at(78));  // cooler, but not enough: it stays
    TEST_ASSERT_EQUAL_UINT8(60, b.d.brightness(200));
    const int step = b.run(200000, at(74));
    TEST_ASSERT_LESS_OR_EQUAL_INT(1, step);
    TEST_ASSERT_FALSE(b.d.dims(200));
    TEST_ASSERT_EQUAL_UINT8(200, b.d.brightness(200));
}

void test_does_not_go_to_and_fro() {
    // Around the limit, with the noise of a sensor.
    Bench b;
    b.run(600000, [](uint32_t t) { return 80 + 2 * std::sin(float(t) / 700.0f); });
    TEST_ASSERT_EQUAL_INT(0, b.turns);
    // A screen that cools down by being dimmed, and warms up again: one calm swing at a time.
    Bench c;
    float temp = 84;
    c.run(3600000, [&](uint32_t) {
        const float to = 60 + 25 * float(c.d.brightness(200)) / 200.0f;
        return temp += (to - temp) * 33 / 120000.0f;
    });
    TEST_ASSERT_LESS_THAN_INT(20, c.turns);
}

void test_a_moment_of_heat_does_nothing() {
    Bench b;
    for (int i = 0; i < 20; ++i) {
        b.run(3000, at(95));
        b.run(3000, at(60));
    }
    TEST_ASSERT_FALSE(b.d.dims(200));
}

void test_without_a_reading_nothing_is_dimmed() {
    Bench b;
    b.run(300000, at(NAN));
    TEST_ASSERT_FALSE(b.d.dims(200));
    b.run(120000, at(90));
    TEST_ASSERT_TRUE(b.d.dims(200));
    b.run(200000, at(NAN));  // the sensor stops: back to what was chosen
    TEST_ASSERT_FALSE(b.d.dims(200));
    b.run(60000, at(INFINITY));
    TEST_ASSERT_FALSE(b.d.dims(200));
}

void test_switched_off_while_dimmed() {
    Bench b;
    b.run(120000, at(90));
    b.cfg.enabled = false;
    b.run(33, at(90));
    TEST_ASSERT_EQUAL_UINT8(200, b.d.brightness(200));
}

void test_across_the_wrap_of_the_clock_and_after_weeks() {
    Bench b(true, 0xFFFFFFFFu - 20000);
    b.run(60000, at(90));
    TEST_ASSERT_TRUE(b.d.dims(200));
    // Weeks of nothing special, looked at now and then.
    HotDimmer d;
    uint32_t now = 0;
    for (int i = 0; i < 2000; ++i, now += 3600000) d.update(b.cfg, 60, now);
    for (int i = 0; i < 400; ++i, now += 100) d.update(b.cfg, 90, now);
    TEST_ASSERT_TRUE(d.dims(200));
}

void test_the_notice_comes_now_and_then() {
    HotNotice n;
    uint32_t shown = 0, now = 0xFFFFFFFFu - 30000;
    for (int i = 0; i < 100; ++i, now += 100) TEST_ASSERT_FALSE(n.shows(false, now));
    for (int i = 0; i < 600; ++i, now += 100) shown += n.shows(true, now);
    TEST_ASSERT_EQUAL_UINT32(HotNotice::kFirstMs / 100, shown);
    shown = 0;
    for (int i = 0; i < 6000; ++i, now += 100) shown += n.shows(true, now);
    TEST_ASSERT_EQUAL_UINT32(10 * HotNotice::kAgainMs / 100, shown);
    TEST_ASSERT_FALSE(n.shows(false, now));
    TEST_ASSERT_TRUE(n.shows(true, now + 100));
}

void test_a_dark_screen_is_not_dimmed() {
    // Someone who drives at night has it darker already than it is ever dimmed to.
    Bench b;
    b.run(300000, at(95), 40);
    for (const int chosen : {8, 40}) {
        TEST_ASSERT_EQUAL_UINT8(chosen, b.d.brightness(uint8_t(chosen)));
        TEST_ASSERT_FALSE(b.d.dims(uint8_t(chosen)));
    }
    TEST_ASSERT_TRUE(b.d.dims(41));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_off_is_as_if_it_were_not_there);
    RUN_TEST(test_nothing_below_the_limit);
    RUN_TEST(test_dims_calmly_and_stays_readable);
    RUN_TEST(test_comes_back_by_itself);
    RUN_TEST(test_does_not_go_to_and_fro);
    RUN_TEST(test_a_moment_of_heat_does_nothing);
    RUN_TEST(test_without_a_reading_nothing_is_dimmed);
    RUN_TEST(test_switched_off_while_dimmed);
    RUN_TEST(test_across_the_wrap_of_the_clock_and_after_weeks);
    RUN_TEST(test_the_notice_comes_now_and_then);
    RUN_TEST(test_a_dark_screen_is_not_dimmed);
    return UNITY_END();
}
