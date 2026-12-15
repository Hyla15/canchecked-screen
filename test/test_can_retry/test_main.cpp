// Unit tests for dashcore/can_retry.h: when to start the CAN controller again, and when (and
// how seldom) to restart the board for it.

#include <unity.h>

#include "dashcore/can_retry.h"

using namespace dash;

void setUp() {}
void tearDown() {}

void test_nothing_to_do_while_it_works() {
    CanRetry r;
    TEST_ASSERT_FALSE(r.failing());
    TEST_ASSERT_FALSE(r.attemptDue(100000));
    TEST_ASSERT_FALSE(r.restartDue(100000));
}

void test_attempts_after_1_2_4_then_every_10_s() {
    CanRetry r;
    uint32_t t = 5000;
    r.failed(t);
    TEST_ASSERT_FALSE(r.attemptDue(t + 999));
    TEST_ASSERT_TRUE(r.attemptDue(t + 1000));
    t += 1000;
    r.failed(t);
    TEST_ASSERT_FALSE(r.attemptDue(t + 1999));
    TEST_ASSERT_TRUE(r.attemptDue(t + 2000));
    t += 2000;
    r.failed(t);
    TEST_ASSERT_TRUE(r.attemptDue(t + 4000));
    t += 4000;
    r.failed(t);
    TEST_ASSERT_FALSE(r.attemptDue(t + 9999));
    TEST_ASSERT_TRUE(r.attemptDue(t + 10000));
    TEST_ASSERT_EQUAL_UINT32(4, r.failures());
    TEST_ASSERT_EQUAL_UINT32(10000, CanRetry::delayAfter(1000));
}

void test_restart_after_30_s_of_failures() {
    CanRetry r;
    r.failed(1000);
    r.failed(2000);
    TEST_ASSERT_FALSE(r.restartDue(30999));
    TEST_ASSERT_TRUE(r.restartDue(31000));
}

void test_a_working_start_cancels_the_restart() {
    CanRetry r;
    r.failed(1000);
    r.started();
    TEST_ASSERT_FALSE(r.failing());
    TEST_ASSERT_FALSE(r.restartDue(100000));
    // A new failure counts from itself.
    r.failed(200000);
    TEST_ASSERT_FALSE(r.restartDue(229999));
    TEST_ASSERT_TRUE(r.restartDue(230000));
}

void test_after_a_restart_for_can_the_next_waits_10_minutes() {
    CanRetry r(/*restartedForCan=*/true);
    r.failed(2000);
    TEST_ASSERT_FALSE(r.restartDue(2000 + 30000));
    TEST_ASSERT_FALSE(r.restartDue(2000 + 599999));
    TEST_ASSERT_TRUE(r.restartDue(2000 + 600000));
    TEST_ASSERT_TRUE(r.attemptDue(2000 + 1000));  // attempts go on meanwhile
}

void test_a_working_start_clears_the_restart_memory() {
    CanRetry r(/*restartedForCan=*/true);
    r.started();
    TEST_ASSERT_FALSE(r.restartedForCan());
    r.failed(1000);
    TEST_ASSERT_TRUE(r.restartDue(31000));
}

void test_across_the_millis_wrap() {
    CanRetry r;
    const uint32_t t = 0xFFFFF000u;
    r.failed(t);
    TEST_ASSERT_TRUE(r.attemptDue(t + 1000));  // wraps to a small number
    TEST_ASSERT_FALSE(r.restartDue(t + 20000));
    TEST_ASSERT_TRUE(r.restartDue(t + 30000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_to_do_while_it_works);
    RUN_TEST(test_attempts_after_1_2_4_then_every_10_s);
    RUN_TEST(test_restart_after_30_s_of_failures);
    RUN_TEST(test_a_working_start_cancels_the_restart);
    RUN_TEST(test_after_a_restart_for_can_the_next_waits_10_minutes);
    RUN_TEST(test_a_working_start_clears_the_restart_memory);
    RUN_TEST(test_across_the_millis_wrap);
    return UNITY_END();
}
