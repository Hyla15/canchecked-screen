#pragma once

#include <cstdint>

#include "ms_time.h"

// Navigation actions. One input layer for every way to steer the dashboard: the web
// interface now, a rotary/push knob later. Each source posts these actions; the
// display decides what they do on the current screen.
//
// Current meaning:
//   Left / Right  previous / next page (wraps around)
//   Up / Down     brighter / darker
//   Click         stop the flashing of active alerts (a menu may use it later)

namespace dash {

// Mark: a mark in the log; Record: starts or stops recording one.
enum class NavAction : uint8_t { Left, Right, Up, Down, Click, Mark, Record };

constexpr uint8_t kNavActionCount = 7;

const char* navActionName(NavAction a);

// Case-insensitive: "left", "right", "up", "down", "click", "mark", "record".
bool navActionFromName(const char* name, NavAction& out);

// Page after `action` on a screen with `count` pages (wraps around). The others
// leave the page as it is.
uint8_t pageAfter(NavAction action, uint8_t current, uint8_t count);

// A page that was asked for with a finger or the knob, and that cannot be shown at once: the settings are being written.
class PageWish {
public:
    static constexpr uint32_t kWaitMs = 3000;  // after that it would come as a surprise

    void ask(uint8_t page, uint32_t nowMs) {
        page_ = page;
        askedMs_ = nowMs;
        waits_ = true;
    }
    bool waits() const { return waits_; }
    uint8_t page() const { return page_; }
    void shown() { waits_ = false; }
    // True once, when it has waited for too long.
    bool tooLate(uint32_t nowMs) {
        if (!waits_ || !msElapsed(nowMs, askedMs_, kWaitMs)) return false;
        waits_ = false;
        return true;
    }

private:
    uint32_t askedMs_ = 0;
    uint8_t page_ = 0;
    bool waits_ = false;
};

}  // namespace dash
