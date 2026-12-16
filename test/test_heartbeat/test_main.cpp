// Unit tests for dashcore/heartbeat.h: the longest pause of a task's loop.

#include <unity.h>

#include "dashcore/heartbeat.h"

using namespace dash;

void setUp() {}
void tearDown() {}

void test_no_gap_before_two_beats() {
    Heartbeat h;
    h.beat(5000);
    TEST_ASSERT_EQUAL_UINT32(0, h.maxGapMs());  // the time before the first beat is no pause
}

void test_longest_gap_and_window() {
    Heartbeat h;
    h.beat(1000);
    h.beat(1033);
    h.beat(1500);  // 467
    h.beat(1533);
    TEST_ASSERT_EQUAL_UINT32(467, h.maxGapMs());
    TEST_ASSERT_EQUAL_UINT32(467, h.takeWindowMaxMs());
    TEST_ASSERT_EQUAL_UINT32(0, h.takeWindowMaxMs());
    h.beat(1600);  // 67
    TEST_ASSERT_EQUAL_UINT32(67, h.takeWindowMaxMs());
    TEST_ASSERT_EQUAL_UINT32(467, h.maxGapMs());
}

void test_across_the_millis_wrap() {
    Heartbeat h;
    h.beat(0xFFFFFFF0u);
    h.beat(0x00000010u);
    TEST_ASSERT_EQUAL_UINT32(0x20, h.maxGapMs());
}

void test_a_stamp_from_the_past_is_no_gap() {
    Heartbeat h;
    h.beat(2000);
    h.beat(1990);  // read before another task's beat: not 49 days
    TEST_ASSERT_EQUAL_UINT32(0, h.maxGapMs());
}

void test_whether_the_task_runs() {
    Heartbeat h;
    TEST_ASSERT_FALSE(h.within(0, 1000));  // never came round, also in the first second
    TEST_ASSERT_FALSE(h.within(500, 1000));
    h.beat(2000);
    TEST_ASSERT_TRUE(h.within(1999, 1000));  // read just before the beat
    TEST_ASSERT_TRUE(h.within(3000, 1000));
    TEST_ASSERT_FALSE(h.within(3001, 1000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_no_gap_before_two_beats);
    RUN_TEST(test_longest_gap_and_window);
    RUN_TEST(test_across_the_millis_wrap);
    RUN_TEST(test_a_stamp_from_the_past_is_no_gap);
    RUN_TEST(test_whether_the_task_runs);
    return UNITY_END();
}
