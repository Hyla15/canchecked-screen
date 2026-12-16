// Unit tests for the clock helpers: calendar arithmetic, PCF85063 registers, the clock
// text and the time zone check.

#include <unity.h>

#include <cstring>

#include "dashcore/clock_util.h"

void setUp() {}
void tearDown() {}

void test_calendar() {
    TEST_ASSERT_EQUAL_INT64(0, dash::daysFromCivil(1970, 1, 1));
    TEST_ASSERT_EQUAL_INT64(20797, dash::daysFromCivil(2026, 12, 10));
    TEST_ASSERT_EQUAL_INT64(11016, dash::daysFromCivil(2000, 2, 29));
    int y;
    unsigned m, d;
    for (int64_t days = -800; days < 60000; days += 37) {
        dash::civilFromDays(days, y, m, d);
        TEST_ASSERT_EQUAL_INT64(days, dash::daysFromCivil(y, m, d));
    }
    dash::civilFromDays(20797, y, m, d);
    TEST_ASSERT_EQUAL(2026, y);
    TEST_ASSERT_EQUAL(12, m);
    TEST_ASSERT_EQUAL(10, d);
}

void test_rtc_round_trip() {
    // 2026-12-10 13:45:07 UTC, a Thursday.
    const int64_t t = dash::daysFromCivil(2026, 12, 10) * 86400 + 13 * 3600 + 45 * 60 + 7;
    uint8_t regs[dash::kRtcRegCount];
    dash::rtcEncode(t, regs);
    const uint8_t expected[] = {0x07, 0x45, 0x13, 0x10, 4, 0x12, 0x26};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, regs, dash::kRtcRegCount);
    int64_t back = 0;
    TEST_ASSERT_TRUE(dash::rtcDecode(regs, back));
    TEST_ASSERT_EQUAL_INT64(t, back);

    // Leap day and the last second of a year.
    const int64_t leap = dash::daysFromCivil(2028, 2, 29) * 86400 + 23 * 3600 + 59 * 60 + 59;
    dash::rtcEncode(leap, regs);
    TEST_ASSERT_TRUE(dash::rtcDecode(regs, back));
    TEST_ASSERT_EQUAL_INT64(leap, back);
}

void test_rtc_invalid() {
    const int64_t t = dash::daysFromCivil(2026, 6, 1) * 86400;
    uint8_t regs[dash::kRtcRegCount];
    int64_t out = 0;

    dash::rtcEncode(t, regs);
    regs[0] |= 0x80;  // oscillator stopped (power lost without a battery)
    TEST_ASSERT_FALSE(dash::rtcDecode(regs, out));

    dash::rtcEncode(t, regs);
    regs[1] = 0x6A;  // not BCD
    TEST_ASSERT_FALSE(dash::rtcDecode(regs, out));

    dash::rtcEncode(t, regs);
    regs[3] = 0x31;  // 31 June
    TEST_ASSERT_FALSE(dash::rtcDecode(regs, out));

    dash::rtcEncode(t, regs);
    regs[6] = 0x00;  // 2000: the chip's reset value, never set
    TEST_ASSERT_FALSE(dash::rtcDecode(regs, out));
}

void test_clock_text() {
    char s[16];
    dash::formatClock(14, 5, 9, false, false, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("14:05", s);
    dash::formatClock(14, 5, 9, true, false, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("14:05:09", s);
    dash::formatClock(14, 5, 9, false, true, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("2:05 PM", s);
    dash::formatClock(0, 30, 0, true, true, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("12:30:00 AM", s);
    dash::formatClock(12, 0, 0, false, true, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("12:00 PM", s);
    dash::formatClock(7, 3, 0, false, false, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("07:03", s);
    dash::clockUnknown(false, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("--:--", s);
    TEST_ASSERT_EQUAL_STRING("12:00:00 PM", dash::clockSample(true, true));
}

void test_time_zone_check() {
    TEST_ASSERT_TRUE(dash::validTimeZone("CET-1CEST,M3.5.0,M10.5.0/3"));
    TEST_ASSERT_TRUE(dash::validTimeZone("STD-5:30"));
    TEST_ASSERT_TRUE(dash::validTimeZone("<+09>-9"));
    TEST_ASSERT_FALSE(dash::validTimeZone(""));
    TEST_ASSERT_FALSE(dash::validTimeZone("CET -1"));
    TEST_ASSERT_FALSE(dash::validTimeZone("CET-1;reboot"));
    TEST_ASSERT_FALSE(dash::validTimeZone(std::string(64, 'A')));
    TEST_ASSERT_FALSE(dash::validTimeZone(std::string("CET\0-1", 6)));
}

void test_rtc_before_1970_and_out_of_range() {
    // 1969-12-31 23:59:59 was a Wednesday; the chip has no years before 2000 or after 2099.
    uint8_t regs[dash::kRtcRegCount];
    dash::rtcEncode(-1, regs);
    const uint8_t expected[] = {0x59, 0x59, 0x23, 0x31, 3, 0x12, 0x00};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, regs, dash::kRtcRegCount);
    dash::rtcEncode(dash::daysFromCivil(2150, 1, 1) * 86400, regs);
    TEST_ASSERT_EQUAL_HEX8(0x99, regs[6]);
}

void test_clock_samples() {
    // The widest text of each form; the widget makes room for it.
    TEST_ASSERT_EQUAL_STRING("12:00:00 PM", dash::clockSample(true, true));
    TEST_ASSERT_EQUAL_STRING("12:00 PM", dash::clockSample(false, true));
    TEST_ASSERT_EQUAL_STRING("00:00:00", dash::clockSample(true, false));
    TEST_ASSERT_EQUAL_STRING("00:00", dash::clockSample(false, false));
    char s[16] = "x";
    dash::clockUnknown(true, s, sizeof s);
    TEST_ASSERT_EQUAL_STRING("--:--:--", s);
    dash::formatClock(1, 2, 3, true, false, s, 0);  // no room at all: nothing written
    TEST_ASSERT_EQUAL_STRING("--:--:--", s);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_calendar);
    RUN_TEST(test_rtc_round_trip);
    RUN_TEST(test_rtc_invalid);
    RUN_TEST(test_clock_text);
    RUN_TEST(test_time_zone_check);
    RUN_TEST(test_rtc_before_1970_and_out_of_range);
    RUN_TEST(test_clock_samples);
    return UNITY_END();
}
