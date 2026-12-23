#pragma once

#include <cstdint>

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

}  // namespace dash
