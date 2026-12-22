#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "viewport.h"

// Texts, icons and pictures that are placed on a page of your own (custom_layout.h): what they are, and
// how they fit in their place. Each is a picture in inks (pixels.h InkPicture), so that any of them can
// let the page through. The web page has the same rules in web/js/model/item_art.js (examples in
// test/fixtures/panels.json).

namespace dash {

constexpr size_t kMaxTextBytes = 48;

// What the screen's fonts have of a text: the printable ASCII characters. A degree sign is drawn as a
// ring. The rest is left out; the web page says so when it is typed.
bool canShow(uint32_t character);
std::string shownText(const std::string& utf8);

// The font size (to the em) of a text in a place `h` high, before it is made smaller to fit across,
// and where its baseline goes then: capitals are in the middle.
constexpr float kTextSize = 0.82f, kTextBaseline = 0.365f;

// The icons, in the order of their frames in assets/icons/icons.anim (tools/make_icons.mjs).
enum class ItemIcon : uint8_t { Oil, Water, Battery, Fuel, Turbo, Temperature, Warning };
constexpr size_t kItemIcons = 7;
const char* itemIconName(ItemIcon i);
bool itemIconFromName(const char* name, ItemIcon& out);

// The largest place for a picture of w x h in the middle of `area`, with its own shape.
Rect fitInside(const Rect& area, int w, int h);

// A mask (0: nothing) of sw x sh in another size: how much of each pixel it covers, 0..kWholeShare.
// `samples`: looks at so many places of a pixel in each direction, 1..8. `dst` may not be `src`.
void coverMask(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, int samples);

}  // namespace dash
