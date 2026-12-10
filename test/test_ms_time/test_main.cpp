// Unit tests for the millis() helpers (dashcore/ms_time.h): a stamp a little later than
// `now` (another task wrote it after `now` was read) must count as "just now", not as 49
// days ago, and everything must keep working across the wrap-around after 49.7 days.

#include <unity.h>

#include "dashcore/ms_time.h"

using namespace dash;

void setUp() {}
void tearDown() {}

constexpr uint32_t kWrap = 0xFFFFFFFFu;  // the last millis() before the wrap-around

void test_since_is_signed() {
    TEST_ASSERT_EQUAL_INT32(0, msSince(1000, 1000));
    TEST_ASSERT_EQUAL_INT32(250, msSince(1250, 1000));
    TEST_ASSERT_EQUAL_INT32(-3, msSince(1000, 1003));  // stamp from another task, just after now
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, msSince(0x7FFFFFFFu, 0));
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, msSince(0, 0x80000000u));
    TEST_ASSERT_EQUAL_INT32(-1, msSince(0, 1));
    TEST_ASSERT_EQUAL_INT32(-1, msSince(kWrap, 0));
}

void test_since_across_the_wrap() {
    TEST_ASSERT_EQUAL_INT32(21, msSince(5, kWrap - 15));
    TEST_ASSERT_EQUAL_INT32(-21, msSince(kWrap - 15, 5));
    TEST_ASSERT_EQUAL_INT32(1, msSince(0, kWrap));
}

void test_until() {
    TEST_ASSERT_EQUAL_INT32(500, msUntil(1000, 1500));
    TEST_ASSERT_EQUAL_INT32(-500, msUntil(1500, 1000));
    TEST_ASSERT_EQUAL_INT32(10, msUntil(kWrap - 4, 5));
}

void test_elapsed() {
    TEST_ASSERT_FALSE(msElapsed(1999, 0, 2000));
    TEST_ASSERT_TRUE(msElapsed(2000, 0, 2000));
    TEST_ASSERT_TRUE(msElapsed(50000, 0, 2000));
    // A change stamped just after `now` has not been quiet for 2 s (the page was saved at
    // once with the unsigned difference).
    TEST_ASSERT_FALSE(msElapsed(1000, 1001, 2000));
    TEST_ASSERT_FALSE(msElapsed(1000, 1001, 0));
    TEST_ASSERT_TRUE(msElapsed(1000, 1000, 0));
    // Across the wrap-around.
    TEST_ASSERT_FALSE(msElapsed(kWrap - 100 + 1999, kWrap - 100, 2000));
    TEST_ASSERT_TRUE(msElapsed(kWrap - 100 + 2000, kWrap - 100, 2000));
}

void test_reached() {
    TEST_ASSERT_FALSE(msReached(999, 1000));
    TEST_ASSERT_TRUE(msReached(1000, 1000));
    TEST_ASSERT_TRUE(msReached(1001, 1000));
    TEST_ASSERT_FALSE(msReached(kWrap, 3));  // due after the wrap-around
    TEST_ASSERT_TRUE(msReached(3, kWrap));
}

void test_age() {
    TEST_ASSERT_EQUAL_UINT32(0, msAge(1000, 1000));
    TEST_ASSERT_EQUAL_UINT32(400, msAge(1400, 1000));
    TEST_ASSERT_EQUAL_UINT32(0, msAge(1000, 1004));  // newer than now: brand new
    TEST_ASSERT_EQUAL_UINT32(30, msAge(10, kWrap - 19));
}

// The patterns this replaces, kept as a reminder of why: the unsigned difference says a
// stamp 1 ms after `now` is 49 days old.
void test_unsigned_difference_was_wrong() {
    const uint32_t now = 1000, stamp = 1001;
    TEST_ASSERT_TRUE(now - stamp > 2000u);
    TEST_ASSERT_FALSE(msElapsed(now, stamp, 2000));
    TEST_ASSERT_TRUE(msSince(now, stamp) <= 500);  // "data within 500 ms"
}

static_assert(msSince(10, 4) == 6, "usable in constant expressions");
static_assert(msAge(4, 10) == 0, "usable in constant expressions");

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_since_is_signed);
    RUN_TEST(test_since_across_the_wrap);
    RUN_TEST(test_until);
    RUN_TEST(test_elapsed);
    RUN_TEST(test_reached);
    RUN_TEST(test_age);
    RUN_TEST(test_unsigned_difference_was_wrong);
    return UNITY_END();
}
