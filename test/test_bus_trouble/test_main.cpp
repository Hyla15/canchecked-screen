// Unit tests for dashcore/bus_company.h and dashcore/held_up.h: who else is on the bus, and what the screen says while trouble on it
// keeps the values away.

#include <unity.h>

#include <initializer_list>

#include "dashcore/bus_company.h"
#include "dashcore/held_up.h"

using namespace dash;
using Who = BusCompany::Who;

void setUp() {}
void tearDown() {}

void test_an_ecu_that_nobody_acknowledges_fills_the_bus_with_one_frame() {
    // Frames of 8 bytes, with a long ID and the most stuff bits to a short one without.
    for (const uint32_t bitrate : {125000u, 250000u, 500000u, 1000000u}) {
        for (const uint32_t bits : {170u, 130u, 80u}) {
            BusCompany c;
            c.trouble();
            TEST_ASSERT_TRUE(c.who() == Who::Unknown);
            c.second(bitrate, 1, bitrate / bits);
            TEST_ASSERT_TRUE(c.who() == Who::Nobody);
        }
    }
    // Half a second of errors before the frames look clean, and a dashboard that did not see all of them.
    BusCompany c;
    c.second(250000, 1, 900);
    TEST_ASSERT_TRUE(c.who() == Who::Nobody);
    c.trouble();  // whether that is still so has to show again
    TEST_ASSERT_TRUE(c.who() == Who::Unknown);
}

void test_frames_that_go_on_are_acknowledged_by_somebody() {
    for (const uint32_t frames : {5u, 50u, 380u, 4000u}) {
        BusCompany c;
        for (int s = 0; s < 3; ++s) {
            TEST_ASSERT_TRUE(c.who() == Who::Unknown);
            c.second(500000, frames, 0);
        }
        TEST_ASSERT_TRUE(c.who() == Who::Others);
        // Known for good: that device can have the bad contact, or be the one that is disturbed.
        c.trouble();
        c.second(500000, 1, 3500);
        TEST_ASSERT_TRUE(c.who() == Who::Others);
    }
    // A device that starts later than the ECU.
    BusCompany c;
    c.second(500000, 1, 3500);
    TEST_ASSERT_TRUE(c.who() == Who::Nobody);
    c.second(500000, 380, 12);
    TEST_ASSERT_TRUE(c.who() == Who::Unknown);
    c.second(500000, 380, 12);
    c.second(500000, 380, 12);
    TEST_ASSERT_TRUE(c.who() == Who::Others);
    // One second that looks like it, while the ECU starts: in doubt that time, and no longer.
    BusCompany d;
    d.second(500000, 380, 0);
    d.second(500000, 1, 3500);
    TEST_ASSERT_TRUE(d.who() == Who::Unknown);
    d.trouble();
    d.second(500000, 1, 3500);
    TEST_ASSERT_TRUE(d.who() == Who::Nobody);
}

void test_in_doubt_nobody_knows() {
    const struct { uint32_t fresh, repeats; } seconds[] = {
        {0, 0},       // silent, or only errors
        {4, 0},       // an ECU with hardly any frames
        {1, 500},     // one message, always the same data, every 2 ms: not a full bus
        {200, 1600},  // an ECU that keeps putting new data in the frame that it repeats
        {900, 900},
    };
    BusCompany c;
    for (const auto& s : seconds) {
        c.second(250000, s.fresh, s.repeats);
        TEST_ASSERT_TRUE(c.who() == Who::Unknown);
    }
}

namespace {

// One look every 100 ms.
struct Screen {
    HeldUp heldUp;
    uint32_t t = 0xFFFFF000u;  // across the wrap of millis()
    void look(uint32_t fresh, uint32_t repeats, uint32_t errors, bool moves = false, bool others = false) {
        HeldUp::Seen s;
        s.fresh = fresh;
        s.repeats = repeats;
        s.errors = errors;
        s.moves = moves;
        heldUp.look(t += 100, s, others);
    }
};

}  // namespace

void test_a_short_disturbance_is_not_worth_a_word() {
    Screen s;
    for (int i = 0; i < 20; ++i) s.look(38, 0, 0);
    TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::None);
    // A second of errors, then the ECU repeats one frame for two and a bit: 3.4 s.
    for (int i = 0; i < 34; ++i) {
        i < 10 ? s.look(0, 0, 60) : s.look(i == 10, 180, 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() != Excuse::None);
        TEST_ASSERT_FALSE(s.heldUp.say());
    }
    s.look(38, 0, 0);
    TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::None);
    // And the next one begins to count from the last values before it.
    for (int i = 0; i < 34; ++i) s.look(0, 180, 0);
    TEST_ASSERT_FALSE(s.heldUp.say());
    s.look(0, 180, 0);
    TEST_ASSERT_TRUE(s.heldUp.say());
    s.look(1, 0, 0);  // the first new frame
    TEST_ASSERT_FALSE(s.heldUp.say());
}

void test_a_silent_bus_is_not_trouble() {
    Screen s;
    for (int i = 0; i < 100; ++i) {
        s.look(0, 0, 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::None);
    }
    // A wire that hangs loose picks up something now and then: every 600 ms.
    for (int i = 0; i < 600; ++i) {
        s.look(0, 0, i % 6 == 0, i % 6 == 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() != Excuse::All);
        TEST_ASSERT_FALSE(s.heldUp.say());
    }
    // At random moments, two a second: hardly ever anything else than silence.
    uint32_t random = 5;
    int excused = 0;
    for (int i = 0; i < 6000; ++i) {
        random = random * 1664525u + 1013904223u;
        const bool error = (random >> 8) % 5 == 0;
        s.look(0, 0, error);
        excused += s.heldUp.excuse() != Excuse::None;
    }
    TEST_ASSERT_LESS_THAN(120, excused);
    // An ECU that starts after that: the time without values does not count, the ignition was off.
    for (int i = 0; i < 60; ++i) s.look(0, 0, 0);
    for (int i = 0; i < 30; ++i) {
        s.look(0, 180, 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::All);
        TEST_ASSERT_FALSE(s.heldUp.say());
    }
    s.look(38, 0, 0);
    // Trouble that ends in silence: the ignition was switched off.
    for (int i = 0; i < 60; ++i) s.look(0, 0, 9);
    TEST_ASSERT_TRUE(s.heldUp.say());
    int looks = 0;
    for (; s.heldUp.excuse() != Excuse::None; ++looks) s.look(0, 0, 0);
    TEST_ASSERT_EQUAL_INT(5, looks);
    TEST_ASSERT_FALSE(s.heldUp.say());
}

void test_any_sign_of_life_counts() {
    // At a wrong bitrate there can be no errors, only a line that moves; and the detection uses up the good frames.
    Screen s;
    for (int i = 0; i < 40; ++i) s.look(0, 0, 0, i % 4 == 0);
    TEST_ASSERT_TRUE(s.heldUp.say());
}

void test_values_that_come_in_are_no_trouble() {
    Screen s;
    // An error now and then. That is a large share of so few frames, for a moment.
    for (int i = 0; i < 100; ++i) {
        s.look(38, 0, i % 10 == 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() != Excuse::All);
        TEST_ASSERT_FALSE(s.heldUp.say());
    }
    // Another device begins to acknowledge: a repeated frame or two between the others.
    for (int i = 0; i < 50; ++i) {
        s.look(35, 1, 0);
        TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::None);
    }
    // One in four goes wrong: a slow message can be among them, but there are values.
    for (int i = 0; i < 50; ++i) {
        s.look(30, 0, 10, false, true);
        TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::Part);  // somebody else acknowledges: this can last
        TEST_ASSERT_FALSE(s.heldUp.say());
    }
    s.look(30, 0, 10);
    TEST_ASSERT_TRUE(s.heldUp.excuse() == Excuse::All);
    TEST_ASSERT_FALSE(s.heldUp.say());
    // Alone, with a contact that rattles: a new frame now and then says little, so it is told as well.
    s.look(38, 0, 0);
    for (int i = 0; i < 36; ++i) s.look(3, 2, 10);
    TEST_ASSERT_TRUE(s.heldUp.say());
    s.look(38, 0, 0);
    TEST_ASSERT_FALSE(s.heldUp.say());
    // An ECU that keeps the frame it repeats up to date: one message of many.
    for (int i = 0; i < 36; ++i) s.look(2, 170, 0);
    TEST_ASSERT_TRUE(s.heldUp.say());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_ecu_that_nobody_acknowledges_fills_the_bus_with_one_frame);
    RUN_TEST(test_frames_that_go_on_are_acknowledged_by_somebody);
    RUN_TEST(test_in_doubt_nobody_knows);
    RUN_TEST(test_a_short_disturbance_is_not_worth_a_word);
    RUN_TEST(test_a_silent_bus_is_not_trouble);
    RUN_TEST(test_any_sign_of_life_counts);
    RUN_TEST(test_values_that_come_in_are_no_trouble);
    return UNITY_END();
}
