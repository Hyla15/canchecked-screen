// Unit tests for dashcore/repeat_filter.h: an ECU that nobody acknowledges sends the same old frame again and again.

#include <unity.h>

#include <initializer_list>

#include "dashcore/repeat_filter.h"
#include "dashcore/value_table.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

CanFrame frame(uint32_t id, uint8_t first, uint32_t atMs) {
    CanFrame f;
    f.id = id;
    f.dlc = 8;
    f.data[0] = first;
    f.timestampMs = atMs;
    return f;
}

}  // namespace

void test_an_old_value_does_not_stay_fresh() {
    for (const uint32_t start : {1000u, 0xFFFFFFFFu - 700}) {
        RepeatFilter filter;
        ValueTable values(2);
        uint32_t now = start;
        // Two messages, each with new data every 20 ms, and somebody who acknowledges them.
        for (int i = 0; i < 100; ++i, now += 10) {
            const CanFrame f = frame(i % 2 == 0 ? 0x300 : 0x301, uint8_t(i / 2), now);
            TEST_ASSERT_TRUE(filter.isNew(f));
            values.set(size_t(i % 2), float(f.data[0]), now);
        }
        // Nobody does any more: the first of them, for ten seconds, twice every ms.
        const uint32_t since = now;
        for (; now - since < 10000; ++now) {
            for (int k = 0; k < 2; ++k) {
                const CanFrame f = frame(0x300, 50, now);
                if (filter.isNew(f)) values.set(0, 50, now);
            }
            if (now - since > 510) TEST_ASSERT_EQUAL_INT(int(ValueState::Stale), int(values.read(0, now, 500).state));
        }
        // Acknowledged again: what comes next is new at once.
        TEST_ASSERT_TRUE(filter.isNew(frame(0x301, 200, now)));
        TEST_ASSERT_TRUE(filter.isNew(frame(0x300, 200, now)));
    }
}

void test_a_pause_does_not_make_it_new() {
    RepeatFilter filter;
    uint32_t now = 1000;
    for (int i = 0; i < 20; ++i, ++now) filter.isNew(frame(0x300, 1, now));
    for (const uint32_t pause : {45u, 200u, 900u}) {
        TEST_ASSERT_FALSE(filter.isNew(frame(0x300, 1, now += pause)));
        for (int i = 0; i < 5; ++i) TEST_ASSERT_FALSE(filter.isNew(frame(0x300, 1, ++now)));
    }
    // So long that it must have started again.
    TEST_ASSERT_TRUE(filter.isNew(frame(0x300, 1, now + 1500)));
}

void test_a_message_that_stands_still_is_new_each_time() {
    // The only message on the bus, always with the same data, on a bus where somebody acknowledges.
    for (const uint32_t period : {5u, 10u, 20u, 100u, 1000u}) {
        RepeatFilter filter;
        for (uint32_t i = 0; i < 200; ++i) TEST_ASSERT_TRUE(filter.isNew(frame(0x300, 7, 1000 + i * period)));
    }
    // More of them in a burst, each with the same data as last time.
    RepeatFilter filter;
    for (uint32_t i = 0; i < 200; ++i) {
        for (uint32_t id = 0; id < 9; ++id) TEST_ASSERT_TRUE(filter.isNew(frame(0x300 + id, 7, 1000 + i * 20 + id / 4)));
    }
}

void test_an_old_frame_through_a_contact_that_rattles() {
    // The ECU repeats it, but there are gaps of some ms in what comes in, and errors.
    RepeatFilter filter;
    TEST_ASSERT_TRUE(filter.isNew(frame(0x300, 7, 1000), false));
    uint32_t now = 1000;
    for (const uint32_t gap : {5u, 9u, 2u, 40u, 5u, 300u, 12u}) TEST_ASSERT_FALSE(filter.isNew(frame(0x300, 7, now += gap), false));
    TEST_ASSERT_TRUE(filter.isNew(frame(0x300, 8, now += 5), false));
    TEST_ASSERT_TRUE(filter.isNew(frame(0x301, 7, now += 5), false));
    TEST_ASSERT_TRUE(filter.isNew(frame(0x301, 7, now += 1500), false));
}

void test_messages_that_take_turns_are_new_also_with_errors() {
    // Somebody else acknowledges: one message a hundred times a second with the same data, and two that come now and then.
    RepeatFilter filter;
    int repeats = 0;
    for (uint32_t i = 0; i < 1000; ++i) {
        const uint32_t now = 1000 + i * 10;
        repeats += !filter.isNew(frame(0x300, 7, now), false);
        if (i % 20 == 3) repeats += !filter.isNew(frame(0x301, 7, now + 2), false);
        if (i % 50 == 7) repeats += !filter.isNew(frame(0x302, 7, now + 4), false);
    }
    TEST_ASSERT_LESS_THAN(30, repeats);  // only until it is seen
    // They stop taking turns: the ECU is stuck at one of them.
    uint32_t now = 1000 + 1000 * 10;
    int fresh = 0;
    for (int i = 0; i < 1000; ++i) fresh += filter.isNew(frame(0x300, 7, now += 5), false);
    TEST_ASSERT_LESS_THAN(210, fresh);  // a second
    // What was a while ago says nothing any more.
    TEST_ASSERT_TRUE(filter.isNew(frame(0x301, 7, now += 5), false));
    TEST_ASSERT_FALSE(filter.isNew(frame(0x301, 7, now += 5), false));
}

void test_what_makes_a_frame_another_one() {
    const CanFrame f = frame(0x300, 1, 1000);
    const auto after = [&](CanFrame next) {
        RepeatFilter filter;
        for (int i = 0; i < 10; ++i) filter.isNew(f);
        return filter.isNew(next);
    };
    TEST_ASSERT_FALSE(after(f));
    CanFrame other = f;
    other.extended = true;
    TEST_ASSERT_TRUE(after(other));
    other = f;
    other.data[7] = 1;  // a counter, or the next part of a multiplexed message
    TEST_ASSERT_TRUE(after(other));
    other = f;
    other.dlc = 7;
    TEST_ASSERT_TRUE(after(other));

    RepeatFilter filter;
    for (int i = 0; i < 10; ++i) filter.isNew(f);
    filter.reset();
    TEST_ASSERT_TRUE(filter.isNew(f));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_old_value_does_not_stay_fresh);
    RUN_TEST(test_a_pause_does_not_make_it_new);
    RUN_TEST(test_a_message_that_stands_still_is_new_each_time);
    RUN_TEST(test_an_old_frame_through_a_contact_that_rattles);
    RUN_TEST(test_messages_that_take_turns_are_new_also_with_errors);
    RUN_TEST(test_what_makes_a_frame_another_one);
    return UNITY_END();
}
