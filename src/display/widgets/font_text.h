#pragma once

#include <LovyanGFX.hpp>

#include <string>

// Text in the board's fonts in any size. They have the printable ASCII characters; a degree sign is drawn as
// a small ring, wherever it is in a text.
namespace fonttext {

// Chooses the font for `size` pixels to the em in `s`.
void use(lgfx::LGFX_Sprite& s, float size);
// How wide `text` is in that font (after use()).
int width(lgfx::LGFX_Sprite& s, const std::string& text, float size);
// Draws it from `x`, on `baseline`; returns where it ends.
int draw(lgfx::LGFX_Sprite& s, const std::string& text, int x, int baseline, float size, uint16_t color);

}  // namespace fonttext
