// Unit tests for dashcore/crash_guard.h: when the dashboard starts in safe mode.

#include <unity.h>

#include "dashcore/crash_guard.h"
#include "dashcore/rtc_count.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {
uint32_t after(ResetCause c, uint32_t stored, bool valid = true) { return CrashGuard::countAfterReset(c, valid, stored); }
}  // namespace

void test_three_crashes_in_a_row_give_safe_mode() {
    uint32_t n = after(ResetCause::PowerOn, 0, false);
    TEST_ASSERT_EQUAL_UINT32(0, n);
    n = after(ResetCause::Crash, n);
    n = after(ResetCause::Crash, n);
    TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::Off);
    n = after(ResetCause::Crash, n);
    TEST_ASSERT_EQUAL_UINT32(3, n);
    TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::Standard);
}

// It can be the profile or an alert that crashes: safe mode does not try those for ever.
void test_three_more_give_no_values() {
    uint32_t n = 3;
    for (int i = 0; i < 2; ++i) {
        n = after(ResetCause::Crash, n);
        TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::Standard);
    }
    for (int i = 0; i < 3; ++i) {
        n = after(ResetCause::Crash, n);
        TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::NoValues);
        n = after(ResetCause::Brownout, n);  // starting the engine is no way out
        TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::NoValues);
    }
    TEST_ASSERT_TRUE(CrashGuard::stage(after(ResetCause::Software, n)) == SafeStage::Off);
}

// Or opening the storage does: then that stays closed.
void test_three_more_leave_the_storage_closed() {
    uint32_t n = 8;
    TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::NoValues);
    n = after(ResetCause::Crash, n);
    TEST_ASSERT_TRUE(CrashGuard::stage(n) == SafeStage::NoStorage);
    TEST_ASSERT_TRUE(CrashGuard::stage(0xFFFFu) == SafeStage::NoStorage);
    TEST_ASSERT_TRUE(CrashGuard::stage(after(ResetCause::PowerOn, n)) == SafeStage::Off);
}

void test_a_brownout_neither_counts_nor_clears() {
    TEST_ASSERT_EQUAL_UINT32(2, after(ResetCause::Brownout, 2));
    TEST_ASSERT_EQUAL_UINT32(0, after(ResetCause::Brownout, 0));
    TEST_ASSERT_EQUAL_UINT32(0, after(ResetCause::Brownout, 7, /*valid=*/false));
}

void test_a_restart_or_reset_pin_starts_again() {
    TEST_ASSERT_EQUAL_UINT32(0, after(ResetCause::Software, 5));
    TEST_ASSERT_EQUAL_UINT32(0, after(ResetCause::External, 5));
    TEST_ASSERT_EQUAL_UINT32(0, after(ResetCause::PowerOn, 5));
}

void test_a_crash_after_power_on_counts_one() {
    TEST_ASSERT_EQUAL_UINT32(1, after(ResetCause::Crash, 1234, /*valid=*/false));
}

void test_the_count_does_not_wrap() {
    TEST_ASSERT_EQUAL_UINT32(0xFFFFu, after(ResetCause::Crash, 0xFFFFu));
}

void test_rtc_count() {
    RtcCount r{};
    r.magic = 0x12345678;
    TEST_ASSERT_FALSE(r.valid());
    r.set(2);
    TEST_ASSERT_TRUE(r.valid());
    TEST_ASSERT_EQUAL_UINT32(2, r.count);
    r.count = 3;  // random RAM, or a half-written record
    TEST_ASSERT_FALSE(r.valid());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_three_crashes_in_a_row_give_safe_mode);
    RUN_TEST(test_three_more_give_no_values);
    RUN_TEST(test_three_more_leave_the_storage_closed);
    RUN_TEST(test_a_brownout_neither_counts_nor_clears);
    RUN_TEST(test_a_restart_or_reset_pin_starts_again);
    RUN_TEST(test_a_crash_after_power_on_counts_one);
    RUN_TEST(test_the_count_does_not_wrap);
    RUN_TEST(test_rtc_count);
    return UNITY_END();
}
