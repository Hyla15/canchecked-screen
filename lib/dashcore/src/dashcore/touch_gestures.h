#pragma once

#include <cstdint>

#include "nav.h"

// The touch screen's gestures, from readings of the touch controller (src/tasks/touch_task.cpp
// reads it about 50 times a second). Each gesture does what the knob does (dash::NavAction):
//
//   swipe left / right   next / previous page: the page follows the finger, as on a phone
//   swipe up / down      brighter / darker; a finger that stays on the screen after it goes on,
//                        a step every holdRepeatMs after the first holdDelayMs
//   double tap           a click: takes an alert off the whole screen, or else starts the
//                        highest and lowest values again
//   press and hold       a mark in the log; held on for longer: starts or stops recording
//
// A single tap, a short press and anything with two fingers or more (a palm, a cloth)
// do nothing, so a touch by accident does as little as possible.
namespace dash {

enum class Gesture : uint8_t { None, SwipeLeft, SwipeRight, SwipeUp, SwipeDown, HoldUp, HoldDown, DoubleTap, Press, LongPress };

const char* gestureName(Gesture g);

// The knob's action for `g`; false for Gesture::None.
bool navActionFor(Gesture g, NavAction& out);

class GestureReader {
public:
    // In screen pixels (466 across the round screen: about 13 to a millimetre) and ms.
    struct Settings {
        int16_t swipePx = 70;         // a swipe: the finger this far from where it came down
        int16_t tapSlopPx = 40;       // a tap moves less than this
        uint16_t tapMaxMs = 300;      // and leaves sooner
        uint16_t doubleGapMs = 400;   // the second tap comes down this soon after the first left
        int16_t doubleSlopPx = 80;    // and this near to it
        uint16_t holdDelayMs = 500;   // a swipe up or down held: the first step after it
        uint16_t holdRepeatMs = 250;  // and then one every so often
        uint16_t pressMs = 800;       // a finger that stays where it is
        uint16_t longPressMs = 2500;  // and is still there
    };

    GestureReader() = default;
    explicit GestureReader(const Settings& s) : s_(s) {}

    // One reading at `nowMs`: how many fingers are on the screen, and where the first one is
    // (screen pixels as the picture is turned: x to the right, y down). Returns the gesture it
    // completes, or Gesture::None.
    Gesture update(uint8_t fingers, int16_t x, int16_t y, uint32_t nowMs);

    // Forgets the finger on the screen and a tap before it.
    void reset();

private:
    enum class Phase : uint8_t { Up, Down, Swiped, Holding, Ignored };

    Gesture released(uint32_t nowMs);

    Settings s_;
    Phase phase_ = Phase::Up;
    int16_t x0_ = 0, y0_ = 0;  // where the finger came down
    uint32_t downMs_ = 0;
    bool moved_ = false;       // further than a tap may
    bool second_ = false;      // this contact can be the second tap
    uint8_t presses_ = 0;      // Press and LongPress that this contact has given
    Gesture holding_ = Gesture::None;
    uint32_t nextStepMs_ = 0;
    bool tapWaiting_ = false;  // a first tap, waiting for the second
    uint32_t tapUpMs_ = 0;
    int16_t tapX_ = 0, tapY_ = 0;
};

}  // namespace dash
