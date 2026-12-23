// Unit tests for dashcore/frame_pace.h: how often the screen is updated.

#include <unity.h>

#include "dashcore/frame_pace.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

struct Screen {
    FramePace pace;
    uint32_t now;
    int changes = 0;
    uint32_t slowest = 0, fastest = 1000;  // period since reset()

    explicit Screen(uint32_t start = 1000) : now(start) { pace.begin(now); }
    // `took(i)`: us that update i takes. Updates follow each other in the pace, later when one takes longer.
    template <class Took>
    void run(uint32_t ms, Took took) {
        const uint32_t until = now + ms;
        for (uint32_t i = 0; int32_t(until - now) > 0; ++i) {
            const uint32_t us = took(i);
            const uint32_t period = pace.periodMs();
            if (pace.updated(now + us / 1000, us)) ++changes;
            now += us / 1000 > period ? us / 1000 : period;
            if (pace.periodMs() > slowest) slowest = pace.periodMs();
            if (pace.periodMs() < fastest) fastest = pace.periodMs();
        }
    }
    void reset() {
        changes = 0;
        slowest = 0;
        fastest = 1000;
    }
};

auto always(uint32_t us) {
    return [us](uint32_t) { return us; };
}

}  // namespace

void test_starts_at_thirty() {
    Screen s;
    TEST_ASSERT_EQUAL_UINT32(33, s.pace.periodMs());
}

void test_a_quiet_page_gets_the_fastest_pace_soon() {
    Screen s;
    s.run(8000, always(5000));
    TEST_ASSERT_EQUAL_UINT32(17, s.pace.periodMs());
    TEST_ASSERT_EQUAL_INT(3, s.changes);
    s.reset();
    s.run(600000, always(5000));
    TEST_ASSERT_EQUAL_INT(0, s.changes);
}

void test_each_page_gets_the_pace_that_leaves_room() {
    const struct {
        uint32_t tookUs, periodMs;
    } kPages[] = {{13000, 17}, {14500, 20}, {18000, 25}, {21000, 33}, {30000, 33}, {45000, 33}};
    for (const auto& page : kPages) {
        Screen s;
        s.run(60000, always(page.tookUs));
        TEST_ASSERT_EQUAL_UINT32(page.periodMs, s.pace.periodMs());
    }
}

void test_goes_back_within_a_second_or_so_when_it_gets_busy() {
    Screen s;
    s.run(10000, always(12000));
    TEST_ASSERT_EQUAL_UINT32(17, s.pace.periodMs());
    s.run(1100, always(19000));
    TEST_ASSERT_EQUAL_UINT32(20, s.pace.periodMs());
    s.run(4000, always(30000));
    TEST_ASSERT_EQUAL_UINT32(33, s.pace.periodMs());
}

void test_one_long_update_changes_nothing() {
    Screen s;
    s.run(10000, always(10000));
    s.reset();
    s.run(60000, [](uint32_t i) { return i % 60 == 59 ? 50000u : 10000u; });  // a log that is written, once a second
    TEST_ASSERT_EQUAL_INT(0, s.changes);
}

void test_does_not_jump_to_and_fro() {
    // It fits by the look of it, but not once it is tried: the faster pace makes the updates longer.
    Screen s;
    for (int second = 0; second < 1800; ++second) {
        s.run(1000, always(s.pace.periodMs() == 17 ? 18000 : 13000));
    }
    TEST_ASSERT_LESS_THAN_INT(80, s.changes);
    s.reset();
    for (int second = 0; second < 600; ++second) {
        s.run(1000, always(s.pace.periodMs() == 17 ? 18000 : 13000));
    }
    TEST_ASSERT_LESS_THAN_INT(24, s.changes);  // once a minute at most by then
}

void test_another_page_begins_again() {
    Screen s;
    s.run(10000, always(5000));
    s.pace.begin(s.now);
    TEST_ASSERT_EQUAL_UINT32(33, s.pace.periodMs());
    s.run(8000, always(5000));
    TEST_ASSERT_EQUAL_UINT32(17, s.pace.periodMs());
}

void test_a_limit() {
    Screen s;
    s.pace.limit(1);
    s.run(20000, always(5000));
    TEST_ASSERT_EQUAL_UINT32(25, s.pace.periodMs());
    s.pace.limit(0);
    s.run(100, always(5000));
    TEST_ASSERT_EQUAL_UINT32(33, s.pace.periodMs());
    s.pace.limit(99);
    s.run(20000, always(5000));
    TEST_ASSERT_EQUAL_UINT32(17, s.pace.periodMs());
}

void test_across_the_wrap_of_the_clock() {
    Screen s(0xFFFFFFFFu - 3000);
    s.run(8000, always(5000));
    TEST_ASSERT_EQUAL_UINT32(17, s.pace.periodMs());
    s.run(2000, always(30000));
    TEST_ASSERT_GREATER_THAN_UINT32(17, s.pace.periodMs());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_starts_at_thirty);
    RUN_TEST(test_a_quiet_page_gets_the_fastest_pace_soon);
    RUN_TEST(test_each_page_gets_the_pace_that_leaves_room);
    RUN_TEST(test_goes_back_within_a_second_or_so_when_it_gets_busy);
    RUN_TEST(test_one_long_update_changes_nothing);
    RUN_TEST(test_does_not_jump_to_and_fro);
    RUN_TEST(test_another_page_begins_again);
    RUN_TEST(test_a_limit);
    RUN_TEST(test_across_the_wrap_of_the_clock);
    return UNITY_END();
}
