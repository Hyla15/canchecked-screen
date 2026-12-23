// Unit tests for dashcore/bitrate_probe.h: what is heard at a bitrate says whether it is the right one.

#include <unity.h>

#include "dashcore/bitrate_probe.h"

using namespace dash;
using Verdict = BitrateProbe::Verdict;

void setUp() {}
void tearDown() {}

namespace {

// Looks every 10 ms, as the firmware does, until there is a verdict: `frames(ms)` and `errors(ms)` say how many
// there were so long after the start. Returns after how many ms, and the verdict in `v`.
template <class Frames, class Errors>
uint32_t listen(Frames frames, Errors errors, Verdict& v, uint32_t mostMs = 5000, uint32_t start = 1000) {
    BitrateProbe p(start);
    for (uint32_t ms = 10; ms <= mostMs; ms += 10) {
        v = p.look(start + ms, frames(ms), errors(ms));
        if (v != Verdict::Listen) return ms;
    }
    return mostMs;
}

uint32_t none(uint32_t) { return 0; }

}  // namespace

void test_a_busy_bus_is_known_in_a_moment() {
    Verdict v;
    const uint32_t ms = listen([](uint32_t t) { return t * 410 / 1000; }, none, v);
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(v));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(20, ms);
}

void test_a_wrong_bitrate_on_a_busy_bus_too() {
    Verdict v;
    const uint32_t ms = listen(none, [](uint32_t t) { return t * 6; }, v);
    TEST_ASSERT_EQUAL(int(Verdict::Wrong), int(v));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(10, ms);
}

// Measured on the bench on 2026-12-23: 119 frames and 5 errors at the right bitrate, which was turned down. The
// ECU's first frames were not acknowledged.
void test_errors_at_the_beginning_do_not_turn_the_right_bitrate_down() {
    Verdict v;
    const uint32_t ms = listen([](uint32_t t) { return t < 40 ? 0 : (t - 40) * 410 / 1000; },
                               [](uint32_t t) { return t < 40 ? t / 8 : 5; }, v);
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(v));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(60, ms);
}

void test_an_error_between_good_frames_starts_the_count_again() {
    BitrateProbe p(0);
    TEST_ASSERT_EQUAL(int(Verdict::Listen), int(p.look(10, 4, 0)));
    TEST_ASSERT_EQUAL(int(Verdict::Listen), int(p.look(20, 8, 1)));
    TEST_ASSERT_EQUAL(int(Verdict::Listen), int(p.look(30, 12, 1)));
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(p.look(40, 13, 1)));
}

// A bad contact: the bitrate is known, but it is not the moment to acknowledge.
void test_errors_all_the_time_between_good_frames() {
    Verdict v;
    const uint32_t ms = listen([](uint32_t t) { return t / 5; }, [](uint32_t t) { return t / 10; }, v);
    TEST_ASSERT_EQUAL(int(Verdict::RightNoisy), int(v));
    TEST_ASSERT_EQUAL_UINT32(BitrateProbe::kBadContactMs, ms);
}

void test_a_bus_with_one_message_ten_times_a_second() {
    Verdict v;
    uint32_t ms = listen([](uint32_t t) { return t / 100; }, none, v);
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(v));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(400, ms);
    // At a wrong bitrate each frame gives a few errors, and never twenty.
    ms = listen(none, [](uint32_t t) { return t < 100 ? 0 : 3; }, v);
    TEST_ASSERT_EQUAL(int(Verdict::Wrong), int(v));
    TEST_ASSERT_EQUAL_UINT32(100 + BitrateProbe::kErrorsMs, ms);
}

void test_a_bus_with_one_message_a_second() {
    Verdict v;
    const uint32_t ms = listen([](uint32_t t) { return t / 1000; }, none, v);
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(v));
    TEST_ASSERT_EQUAL_UINT32(2000, ms);
}

void test_a_silent_bus_says_nothing() {
    BitrateProbe p(0);
    TEST_ASSERT_EQUAL(int(Verdict::Listen), int(p.look(5000, 0, 0)));
    TEST_ASSERT_TRUE(p.silent());
    p.look(5010, 0, 1);
    TEST_ASSERT_FALSE(p.silent());
}

void test_across_the_wrap_around_of_the_clock() {
    Verdict v;
    const uint32_t start = 0xFFFFFFFFu - 50;
    uint32_t ms = listen([](uint32_t t) { return t / 100; }, none, v, 5000, start);
    TEST_ASSERT_EQUAL(int(Verdict::Right), int(v));
    ms = listen(none, [](uint32_t t) { return t < 30 ? 0 : 2; }, v, 5000, start);
    TEST_ASSERT_EQUAL(int(Verdict::Wrong), int(v));
    TEST_ASSERT_EQUAL_UINT32(30 + BitrateProbe::kErrorsMs, ms);
}

void test_the_likely_bitrate_first_and_each_one_once() {
    uint32_t list[kMostBitrates];
    TEST_ASSERT_EQUAL_UINT32(4, bitratesToTry(250000, list));
    const uint32_t want[] = {250000, 500000, 1000000, 125000};
    TEST_ASSERT_EQUAL_UINT32_ARRAY(want, list, 4);
    TEST_ASSERT_EQUAL_UINT32(4, bitratesToTry(500000, list));
    TEST_ASSERT_EQUAL_UINT32(500000, list[0]);
    TEST_ASSERT_EQUAL_UINT32(1000000, list[1]);
    // One that is not among the usual ones comes on top of them.
    TEST_ASSERT_EQUAL_UINT32(5, bitratesToTry(800000, list));
    TEST_ASSERT_EQUAL_UINT32(4, bitratesToTry(0, list));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_busy_bus_is_known_in_a_moment);
    RUN_TEST(test_a_wrong_bitrate_on_a_busy_bus_too);
    RUN_TEST(test_errors_at_the_beginning_do_not_turn_the_right_bitrate_down);
    RUN_TEST(test_an_error_between_good_frames_starts_the_count_again);
    RUN_TEST(test_errors_all_the_time_between_good_frames);
    RUN_TEST(test_a_bus_with_one_message_ten_times_a_second);
    RUN_TEST(test_a_bus_with_one_message_a_second);
    RUN_TEST(test_a_silent_bus_says_nothing);
    RUN_TEST(test_across_the_wrap_around_of_the_clock);
    RUN_TEST(test_the_likely_bitrate_first_and_each_one_once);
    return UNITY_END();
}
