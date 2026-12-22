// Unit tests for dashcore/retry.h: when to start a part of the board again (the screen; the CAN
// controller too, see test_can_retry).

#include <unity.h>

#include "dashcore/retry.h"

using namespace dash;

void setUp() {}
void tearDown() {}

void test_nothing_to_do_while_it_works() {
    Retry r;
    TEST_ASSERT_FALSE(r.failing());
    TEST_ASSERT_FALSE(r.attemptDue(100000));
    TEST_ASSERT_FALSE(r.failingFor(100000, 0));
}

void test_it_never_gives_up() {
    Retry r;
    uint32_t t = 500;
    uint32_t attempts = 0;
    r.failed(t);
    for (const uint32_t end = t + 3600 * 1000; t < end; t += 100) {
        if (!r.attemptDue(t)) continue;
        ++attempts;
        r.failed(t);
    }
    // After 1, 2 and 4 s, then every 10 s for an hour.
    TEST_ASSERT_EQUAL_UINT32(3 + (3600 - 7) / 10, attempts);
    TEST_ASSERT_EQUAL_UINT32(attempts + 1, r.failures());
    TEST_ASSERT_TRUE(r.failingFor(t, 3500 * 1000));
}

void test_a_start_that_works_ends_it() {
    Retry r;
    r.failed(1000);
    r.failed(2000);
    r.started();
    TEST_ASSERT_FALSE(r.failing());
    TEST_ASSERT_FALSE(r.attemptDue(60000));
    // The next failure begins with the short wait again.
    r.failed(70000);
    TEST_ASSERT_TRUE(r.attemptDue(71000));
    TEST_ASSERT_FALSE(r.failingFor(71000, 5000));
}

void test_the_log_does_not_fill_up() {
    Retry r;
    int lines = 0;
    for (uint32_t i = 0; i < 360; ++i) {  // an hour
        r.failed(i * 10000);
        if (r.worthALine()) ++lines;
    }
    TEST_ASSERT_EQUAL(4 + 12, lines);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_to_do_while_it_works);
    RUN_TEST(test_it_never_gives_up);
    RUN_TEST(test_a_start_that_works_ends_it);
    RUN_TEST(test_the_log_does_not_fill_up);
    return UNITY_END();
}
