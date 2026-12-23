#include "touch_gestures.h"

#include <cstdlib>

#include "ms_time.h"

namespace dash {
namespace {

bool near(int dx, int dy, int limit) { return std::abs(dx) < limit && std::abs(dy) < limit; }

}  // namespace

const char* gestureName(Gesture g) {
    switch (g) {
        case Gesture::SwipeLeft: return "swipe left";
        case Gesture::SwipeRight: return "swipe right";
        case Gesture::SwipeUp: return "swipe up";
        case Gesture::SwipeDown: return "swipe down";
        case Gesture::HoldUp: return "held up";
        case Gesture::HoldDown: return "held down";
        case Gesture::DoubleTap: return "double tap";
        case Gesture::Press: return "press";
        case Gesture::LongPress: return "long press";
        case Gesture::None: break;
    }
    return "none";
}

bool navActionFor(Gesture g, NavAction& out) {
    switch (g) {
        case Gesture::SwipeLeft: out = NavAction::Right; return true;  // the next page comes in from the right
        case Gesture::SwipeRight: out = NavAction::Left; return true;
        case Gesture::SwipeUp:
        case Gesture::HoldUp: out = NavAction::Up; return true;
        case Gesture::SwipeDown:
        case Gesture::HoldDown: out = NavAction::Down; return true;
        case Gesture::DoubleTap: out = NavAction::Click; return true;
        case Gesture::Press: out = NavAction::Mark; return true;
        case Gesture::LongPress: out = NavAction::Record; return true;
        case Gesture::None: break;
    }
    return false;
}

void GestureReader::reset() {
    phase_ = Phase::Up;
    second_ = false;
    tapWaiting_ = false;
    holding_ = Gesture::None;
}

Gesture GestureReader::update(uint8_t fingers, int16_t x, int16_t y, uint32_t nowMs) {
    if (fingers == 0) {
        const Gesture g = phase_ == Phase::Down ? released(nowMs) : Gesture::None;
        phase_ = Phase::Up;
        return g;
    }
    if (fingers > 1) {  // nothing until every finger has left, and no tap before it counts
        phase_ = Phase::Ignored;
        tapWaiting_ = false;
        return Gesture::None;
    }
    switch (phase_) {
        case Phase::Up:
            second_ = tapWaiting_ && !msElapsed(nowMs, tapUpMs_, s_.doubleGapMs) &&
                      near(x - tapX_, y - tapY_, s_.doubleSlopPx);
            tapWaiting_ = false;
            phase_ = Phase::Down;
            x0_ = x;
            y0_ = y;
            downMs_ = nowMs;
            moved_ = false;
            presses_ = 0;
            return Gesture::None;
        case Phase::Down: {
            const int dx = x - x0_, dy = y - y0_;
            if (!near(dx, dy, s_.tapSlopPx)) moved_ = true;
            if (near(dx, dy, s_.swipePx)) {
                if (moved_ || presses_ == 2 || !msElapsed(nowMs, downMs_, presses_ == 0 ? s_.pressMs : s_.longPressMs)) return Gesture::None;
                return ++presses_ == 1 ? Gesture::Press : Gesture::LongPress;
            }
            if (std::abs(dx) >= std::abs(dy)) {
                phase_ = Phase::Swiped;  // one page a swipe
                return dx < 0 ? Gesture::SwipeLeft : Gesture::SwipeRight;
            }
            phase_ = Phase::Holding;
            holding_ = dy < 0 ? Gesture::HoldUp : Gesture::HoldDown;
            nextStepMs_ = nowMs + s_.holdDelayMs;
            return dy < 0 ? Gesture::SwipeUp : Gesture::SwipeDown;
        }
        case Phase::Holding:
            if (!msReached(nowMs, nextStepMs_)) return Gesture::None;
            nextStepMs_ += s_.holdRepeatMs;  // an even pace, also when a reading came late
            if (msReached(nowMs, nextStepMs_)) nextStepMs_ = nowMs + s_.holdRepeatMs;
            return holding_;
        case Phase::Swiped:
        case Phase::Ignored:
            break;
    }
    return Gesture::None;
}

Gesture GestureReader::released(uint32_t nowMs) {
    const bool tap = !moved_ && !msElapsed(nowMs, downMs_, s_.tapMaxMs + 1u);
    if (!tap) {
        second_ = false;
        return Gesture::None;
    }
    if (second_) {
        second_ = false;
        return Gesture::DoubleTap;
    }
    tapWaiting_ = true;
    tapUpMs_ = nowMs;
    tapX_ = x0_;
    tapY_ = y0_;
    return Gesture::None;
}

}  // namespace dash
