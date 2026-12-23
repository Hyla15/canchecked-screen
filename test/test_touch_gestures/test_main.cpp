// Native tests for the touch screen's gestures (dashcore/touch_gestures.h): readings come every
// 20 ms, as the touch task reads the controller.

#include <unity.h>

#include <cstdint>
#include <vector>

#include <dashcore/touch_gestures.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kStep = 20;

// A finger on the screen, reading by reading; every gesture it made is kept.
struct Finger {
    GestureReader reader;
    uint32_t now = 1000;
    std::vector<Gesture> seen;

    void read(uint8_t fingers, int x, int y) {
        now += kStep;
        const Gesture g = reader.update(fingers, int16_t(x), int16_t(y), now);
        if (g != Gesture::None) seen.push_back(g);
    }
    // From (x0, y0) to (x1, y1) in `steps` readings, still on the screen afterwards.
    void move(int x0, int y0, int x1, int y1, int steps = 5) {
        for (int i = 0; i <= steps; ++i) read(1, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
    }
    void stay(int x, int y, uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += kStep) read(1, x, y);
    }
    void lift(uint32_t ms = kStep) {
        for (uint32_t t = 0; t < ms; t += kStep) read(0, 0, 0);
    }
    void tap(int x, int y, uint32_t downMs = 80) {
        stay(x, y, downMs);
        lift();
    }
    size_t count(Gesture g) const {
        size_t n = 0;
        for (Gesture s : seen) n += s == g;
        return n;
    }
};

}  // namespace

void test_swipes_left_and_right_change_the_page_once() {
    Finger f;
    f.move(300, 233, 150, 240);
    f.stay(150, 240, 1000);  // staying on gives no second page
    f.lift();
    f.move(150, 233, 320, 220);
    f.lift();
    TEST_ASSERT_EQUAL(2, f.seen.size());
    TEST_ASSERT_TRUE(f.seen[0] == Gesture::SwipeLeft);
    TEST_ASSERT_TRUE(f.seen[1] == Gesture::SwipeRight);

    NavAction a;
    TEST_ASSERT_TRUE(navActionFor(Gesture::SwipeLeft, a) && a == NavAction::Right);  // the next page
    TEST_ASSERT_TRUE(navActionFor(Gesture::SwipeRight, a) && a == NavAction::Left);
    TEST_ASSERT_FALSE(navActionFor(Gesture::None, a));
}

void test_swipes_up_and_down_change_the_brightness() {
    Finger f;
    f.move(233, 350, 233, 200);
    f.lift();
    f.move(233, 150, 240, 300);
    f.lift();
    TEST_ASSERT_EQUAL(2, f.seen.size());
    TEST_ASSERT_TRUE(f.seen[0] == Gesture::SwipeUp);
    TEST_ASSERT_TRUE(f.seen[1] == Gesture::SwipeDown);

    NavAction a;
    TEST_ASSERT_TRUE(navActionFor(Gesture::SwipeUp, a) && a == NavAction::Up);
    TEST_ASSERT_TRUE(navActionFor(Gesture::HoldUp, a) && a == NavAction::Up);
    TEST_ASSERT_TRUE(navActionFor(Gesture::SwipeDown, a) && a == NavAction::Down);
    TEST_ASSERT_TRUE(navActionFor(Gesture::HoldDown, a) && a == NavAction::Down);
}

void test_a_swipe_up_or_down_held_goes_on_until_the_finger_leaves() {
    Finger f;
    f.move(233, 350, 233, 250);
    TEST_ASSERT_EQUAL(1, f.seen.size());
    f.stay(233, 250, 460);  // not yet: the first step comes 500 ms after the swipe
    TEST_ASSERT_EQUAL(0, f.count(Gesture::HoldUp));
    f.stay(233, 250, 40);
    TEST_ASSERT_EQUAL(1, f.count(Gesture::HoldUp));
    f.stay(233, 250, 1000);  // then one every 250 ms
    TEST_ASSERT_EQUAL(5, f.count(Gesture::HoldUp));
    f.lift();
    f.stay(233, 250, 1000);  // a new contact that does not move does nothing
    TEST_ASSERT_EQUAL(5, f.count(Gesture::HoldUp));
    f.lift();

    Finger d;
    d.move(233, 150, 233, 300);
    d.stay(233, 300, 800);
    d.lift();
    TEST_ASSERT_TRUE(d.seen[0] == Gesture::SwipeDown);
    TEST_ASSERT_EQUAL(2, d.count(Gesture::HoldDown));
    TEST_ASSERT_EQUAL(0, d.count(Gesture::HoldUp));
}

void test_a_finger_that_moves_on_after_a_swipe_up_stays_on_brightness() {
    Finger f;
    f.move(233, 350, 233, 250);
    f.move(233, 250, 100, 250);  // sideways afterwards: no page
    f.stay(100, 250, 600);
    f.lift();
    TEST_ASSERT_EQUAL(0, f.count(Gesture::SwipeLeft));
    TEST_ASSERT_TRUE(f.seen[0] == Gesture::SwipeUp);
    TEST_ASSERT_TRUE(f.count(Gesture::HoldUp) >= 1);
}

void test_the_larger_direction_decides() {
    Finger f;
    f.move(300, 300, 200, 230);  // 100 left, 70 up
    f.lift();
    f.move(200, 300, 260, 200);  // 60 right, 100 up
    f.lift();
    TEST_ASSERT_EQUAL(2, f.seen.size());
    TEST_ASSERT_TRUE(f.seen[0] == Gesture::SwipeLeft);
    TEST_ASSERT_TRUE(f.seen[1] == Gesture::SwipeUp);
}

void test_a_short_move_is_nothing() {
    Finger f;
    f.move(233, 233, 283, 233);  // 50 px: more than a tap, less than a swipe
    f.lift();
    f.move(233, 233, 283, 233);
    f.lift();
    TEST_ASSERT_EQUAL(0, f.seen.size());
}

void test_a_double_tap_is_a_click() {
    Finger f;
    f.tap(233, 233);
    TEST_ASSERT_EQUAL(0, f.seen.size());  // one tap does nothing
    f.lift(100);
    f.tap(250, 220);  // a little beside the first, which a finger always is
    TEST_ASSERT_EQUAL(1, f.seen.size());
    TEST_ASSERT_TRUE(f.seen[0] == Gesture::DoubleTap);
    NavAction a;
    TEST_ASSERT_TRUE(navActionFor(Gesture::DoubleTap, a) && a == NavAction::Click);

    // A third tap right after it starts a new pair.
    f.lift(100);
    f.tap(233, 233);
    TEST_ASSERT_EQUAL(1, f.seen.size());
    f.lift(100);
    f.tap(233, 233);
    TEST_ASSERT_EQUAL(2, f.count(Gesture::DoubleTap));
}

void test_taps_too_far_apart_in_time_or_place_are_no_double_tap() {
    Finger f;
    f.tap(233, 233);
    f.lift(500);  // more than 400 ms between them
    f.tap(233, 233);
    f.lift(100);
    TEST_ASSERT_EQUAL(0, f.seen.size());

    Finger g;
    g.tap(150, 233);
    g.lift(100);
    g.tap(330, 233);  // the other side of the screen
    g.lift(100);
    TEST_ASSERT_EQUAL(0, g.seen.size());
}

void test_a_long_press_or_a_moving_finger_is_no_tap() {
    Finger f;
    f.tap(233, 233, 400);  // longer than 300 ms
    f.lift(100);
    f.tap(233, 233, 400);
    f.lift(100);
    TEST_ASSERT_EQUAL(0, f.seen.size());

    Finger g;
    g.tap(233, 233);
    g.lift(100);
    g.move(233, 233, 283, 233, 2);  // the second one moves 50 px
    g.lift();
    TEST_ASSERT_EQUAL(0, g.seen.size());

    Finger h;  // a swipe in between ends the wait for a second tap
    h.tap(233, 233);
    h.lift(60);
    h.move(300, 233, 150, 233, 3);
    h.lift(60);
    h.tap(233, 233);
    h.lift(60);
    TEST_ASSERT_EQUAL(1, h.seen.size());
    TEST_ASSERT_TRUE(h.seen[0] == Gesture::SwipeLeft);
}

void test_two_fingers_do_nothing() {
    Finger f;
    f.read(1, 300, 233);
    f.read(2, 300, 233);  // a palm or a cloth
    f.move(300, 233, 100, 233);
    f.lift();
    TEST_ASSERT_EQUAL(0, f.seen.size());

    Finger g;  // and the tap before them does not count either
    g.tap(233, 233);
    g.read(2, 233, 233);
    g.lift();
    g.tap(233, 233);
    g.lift(100);
    TEST_ASSERT_EQUAL(0, g.seen.size());

    Finger h;  // a brightness held stops with a second finger
    h.move(233, 350, 233, 250);
    h.read(2, 233, 250);
    h.stay(233, 250, 1000);
    h.lift();
    TEST_ASSERT_EQUAL(1, h.seen.size());
}

void test_reset_forgets_the_finger_and_the_tap() {
    Finger f;
    f.tap(233, 233);
    f.reader.reset();
    f.lift(60);
    f.tap(233, 233);
    f.lift(100);
    TEST_ASSERT_EQUAL(0, f.seen.size());

    Finger g;
    g.move(233, 350, 233, 250);
    g.reader.reset();
    g.stay(233, 250, 700);  // a new contact that stays still, shorter than a press
    g.lift();
    TEST_ASSERT_EQUAL(1, g.seen.size());
}

void test_millis_wrapping_around() {
    Finger f;
    f.now = 0xFFFFFFFFu - 50;
    f.tap(233, 233);
    f.lift(100);
    f.tap(233, 233);
    TEST_ASSERT_EQUAL(1, f.count(Gesture::DoubleTap));
    f.now = 0xFFFFFFFFu - 300;
    f.move(233, 350, 233, 250);
    f.stay(233, 250, 1000);
    f.lift();
    TEST_ASSERT_EQUAL(3, f.count(Gesture::HoldUp));
}

void test_a_finger_that_stays_gives_a_press_and_then_a_long_one() {
    Finger f;
    f.stay(233, 233, 700);
    f.lift();
    TEST_ASSERT_EQUAL(0, f.count(Gesture::Press));
    f.stay(233, 233, 1500);
    TEST_ASSERT_EQUAL(1, f.count(Gesture::Press));
    TEST_ASSERT_EQUAL(0, f.count(Gesture::LongPress));
    f.stay(236, 230, 5000);  // a finger is never quite still
    TEST_ASSERT_EQUAL(1, f.count(Gesture::Press));
    TEST_ASSERT_EQUAL(1, f.count(Gesture::LongPress));
    f.lift();
    TEST_ASSERT_EQUAL(0, f.count(Gesture::DoubleTap));
    NavAction a;
    TEST_ASSERT_TRUE(navActionFor(Gesture::Press, a) && a == NavAction::Mark);
    TEST_ASSERT_TRUE(navActionFor(Gesture::LongPress, a) && a == NavAction::Record);
}

void test_what_moves_or_has_two_fingers_is_no_press() {
    Finger f;
    f.move(233, 233, 290, 233);  // not far enough for a swipe
    f.stay(290, 233, 4000);
    f.lift();
    f.move(233, 350, 233, 250);  // a swipe up, held
    f.stay(233, 250, 4000);
    f.lift();
    TEST_ASSERT_EQUAL(0, f.count(Gesture::Press) + f.count(Gesture::LongPress));
    TEST_ASSERT_EQUAL(1, f.count(Gesture::SwipeUp));
    // The page still follows a finger that waited first.
    f.stay(300, 233, 1000);
    f.move(300, 233, 200, 233);
    f.lift();
    TEST_ASSERT_EQUAL(1, f.count(Gesture::Press));
    TEST_ASSERT_EQUAL(1, f.count(Gesture::SwipeLeft));
}

void test_names() {
    TEST_ASSERT_EQUAL_STRING("swipe left", gestureName(Gesture::SwipeLeft));
    TEST_ASSERT_EQUAL_STRING("double tap", gestureName(Gesture::DoubleTap));
    TEST_ASSERT_EQUAL_STRING("held down", gestureName(Gesture::HoldDown));
    TEST_ASSERT_EQUAL_STRING("none", gestureName(Gesture::None));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_swipes_left_and_right_change_the_page_once);
    RUN_TEST(test_swipes_up_and_down_change_the_brightness);
    RUN_TEST(test_a_swipe_up_or_down_held_goes_on_until_the_finger_leaves);
    RUN_TEST(test_a_finger_that_moves_on_after_a_swipe_up_stays_on_brightness);
    RUN_TEST(test_the_larger_direction_decides);
    RUN_TEST(test_a_short_move_is_nothing);
    RUN_TEST(test_a_double_tap_is_a_click);
    RUN_TEST(test_taps_too_far_apart_in_time_or_place_are_no_double_tap);
    RUN_TEST(test_a_long_press_or_a_moving_finger_is_no_tap);
    RUN_TEST(test_two_fingers_do_nothing);
    RUN_TEST(test_a_finger_that_stays_gives_a_press_and_then_a_long_one);
    RUN_TEST(test_what_moves_or_has_two_fingers_is_no_press);
    RUN_TEST(test_reset_forgets_the_finger_and_the_tap);
    RUN_TEST(test_millis_wrapping_around);
    RUN_TEST(test_names);
    return UNITY_END();
}
