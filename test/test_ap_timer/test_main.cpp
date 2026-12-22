// Native tests for how long the dashboard's own Wi-Fi stays on (dashcore/ap_timer.h).

#include <unity.h>

#include <initializer_list>

#include <dashcore/ap_timer.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t kMinute = 60000;
}

void test_off_after_the_minutes_when_nobody_comes() {
    for (const uint32_t start : {0u, 5000u, 0xFFFFF000u}) {  // also across the wrap of millis()
        ApTimer t;
        t.start(start);
        t.update(start, false);
        TEST_ASSERT_EQUAL_UINT32(10 * kMinute, t.leftMs(start, 10));
        TEST_ASSERT_EQUAL_UINT32(1, t.leftMs(start + 10 * kMinute - 1, 10));
        TEST_ASSERT_EQUAL_UINT32(0, t.leftMs(start + 10 * kMinute, 10));
        TEST_ASSERT_EQUAL_UINT32(0, t.leftMs(start + 60 * kMinute, 10));
        TEST_ASSERT_EQUAL_UINT32(0, t.leftMs(start + 2 * kMinute, 2));
    }
}

void test_ten_minutes_more_after_the_last_phone() {
    for (const uint32_t start : {0u, 0xFFFFF000u}) {
        ApTimer t;
        t.start(start);
        // On it from the second minute until long after the time was up.
        for (uint32_t m = 2; m <= 45; ++m) {
            t.update(start + m * kMinute, true);
            TEST_ASSERT_TRUE(t.leftMs(start + m * kMinute, 10) >= 10 * kMinute);
        }
        const uint32_t gone = start + 45 * kMinute;
        t.update(gone + 1, false);
        TEST_ASSERT_EQUAL_UINT32(10 * kMinute - 1, t.leftMs(gone + 1, 10));
        // It fell asleep and comes back in the ninth minute: from then on again.
        t.update(gone + 9 * kMinute, true);
        t.update(gone + 9 * kMinute + 20, false);
        TEST_ASSERT_EQUAL_UINT32(1, t.leftMs(gone + 19 * kMinute - 1, 10));
        TEST_ASSERT_EQUAL_UINT32(0, t.leftMs(gone + 19 * kMinute, 10));
    }
}

void test_a_phone_never_makes_it_shorter() {
    ApTimer t;
    t.start(0);
    t.update(kMinute, true);
    TEST_ASSERT_EQUAL_UINT32(59 * kMinute, t.leftMs(kMinute, 60));
    TEST_ASSERT_EQUAL_UINT32(10 * kMinute, t.leftMs(kMinute, 5));
}

void test_a_new_start_forgets_the_phone() {
    ApTimer t;
    t.start(0);
    t.update(kMinute, true);
    t.start(2 * kMinute);
    TEST_ASSERT_EQUAL_UINT32(5 * kMinute, t.leftMs(2 * kMinute, 5));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_off_after_the_minutes_when_nobody_comes);
    RUN_TEST(test_ten_minutes_more_after_the_last_phone);
    RUN_TEST(test_a_phone_never_makes_it_shorter);
    RUN_TEST(test_a_new_start_forgets_the_phone);
    return UNITY_END();
}
