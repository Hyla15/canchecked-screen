#pragma once

#include <LovyanGFX.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dashcore/background.h"
#include "dashcore/boot_anim.h"
#include "dashcore/critters.h"
#include "display_driver.h"

class Backdrop;

// What lies behind a widget: the page's backdrop (its picture or GIF, the vine and the
// animal) or one colour (the theme's, the page's, an alert's, the flash).
struct Fill {
    const Backdrop* backdrop = nullptr;  // set: the backdrop's pixels
    uint16_t color = 0;                  // otherwise this colour

    bool operator==(const Fill& o) const { return backdrop == o.backdrop && (backdrop != nullptr || color == o.color); }
    bool operator!=(const Fill& o) const { return !(*this == o); }

    // Fills `area` (screen coordinates) of a sprite that covers `spriteArea` of the screen.
    void paint(lgfx::LGFX_Sprite& s, const Rect& spriteArea, const Rect& area) const;
};

namespace backdrop {

// The uploaded pictures and GIFs (display.json page "background" "file": "1" .. "4").
constexpr const char* kDir = "/bg";
std::string filePath(uint8_t id);

// The built-in sprites of an animal ("DBA1", 48 x 48), for the web page's previews too.
const uint8_t* critterData(dash::Animal a, size_t& size);

// Copies `r` (screen coordinates) from `src`, which covers `srcArea`, to `dst`, which covers
// `dstArea`. Both are sprites of DisplayDriver::createSprite with the screen's `rotation`.
void copy(lgfx::LGFX_Sprite& dst, const Rect& dstArea, lgfx::LGFX_Sprite& src, const Rect& srcArea, const Rect& r,
          uint8_t rotation);

}  // namespace backdrop

// The background of a page (display.json page "background"): the theme's colour or one of
// its own, a picture or a GIF (darkened), and an animal that walks over it.
//
// A plain colour needs nothing: the widgets fill with it as before. Anything else is kept in
// one full-screen buffer in PSRAM (the panel's orientation and byte order, so a widget's
// piece is copied row by row) with the picture, the current GIF frame and the vine; the
// animal is painted over it wherever a piece is asked for (paint()), so what lies under it
// never has to be kept twice. The picture moves with the pixel shift (build()'s dx, dy).
//
// The animation (GIF frames, the animal's steps) advances in step(), which reports the areas
// that changed; the layout engine redraws those, with the widgets on top, as its time allows.
class Backdrop {
public:
    Backdrop();
    ~Backdrop();
    Backdrop(const Backdrop&) = delete;
    Backdrop& operator=(const Backdrop&) = delete;

    // Sets up the background `b` of a page with the theme colour `theme` (RGB565), moved by
    // (dx, dy). `occupied`: where the page's items are (without the shift); the animal keeps
    // to the room between them. `files`: app::requests.backgrounds, to load a file again
    // after it was replaced. Falls back to the colour when the file is missing or broken, or
    // memory is short (logged).
    void build(DisplayDriver& display, const dash::PageBackground& b, uint16_t theme, int16_t dx, int16_t dy,
               const std::vector<Rect>& occupied, uint32_t files);
    // Frees everything (the colour stays).
    void clear();

    // Whether widgets paint their background from here (a picture or an animal), and whether
    // it ever changes (a GIF with frames, an animal).
    bool active() const { return pixels_ != nullptr; }
    bool animated() const { return active() && (gifFrames() || critter_.active()); }
    // The colour around the picture (darkened like it), or of the whole page without one.
    uint16_t color() const { return color_; }
    // Bytes of PSRAM it holds now.
    size_t memoryBytes() const;

    // Fills `area` (screen coordinates) of a sprite that covers `spriteArea`: the picture, the
    // vine and the animal. Without pixels: the colour.
    void paint(lgfx::LGFX_Sprite& s, const Rect& spriteArea, const Rect& area) const;

    // Advances the animation when it is due: `mood` the car's (nullptr: none), `still`: hold
    // it (flash, driving). Adds the areas that changed (screen coordinates, even-aligned) to
    // `changed`; true if it did.
    bool step(uint32_t nowMs, const dash::CarMood* mood, bool still, std::vector<Rect>& changed);

private:
    struct PsramFree {
        void operator()(void* p) const;
    };

    bool gifFrames() const { return anim_ != nullptr && anim_->frameCount > 1 && file_ != nullptr; }
    bool loadFile(uint8_t id, uint32_t files);
    bool loadCritter(dash::Animal a, uint8_t size, const dash::CritterScreen& screen,
                     const std::vector<Rect>& occupied);
    void fillBase(uint16_t rgb565);
    bool drawFrame(uint16_t frame, std::vector<Rect>* changed);
    void drawDecor();
    void put(int x, int y, uint16_t rgb565);  // base pixel, screen coordinates, CPU order
    uint16_t* at(int x, int y) const;
    uint16_t darkened(uint16_t rgb565) const;
    void paintCritter(uint16_t* buf, int bw, int bh, const Rect& spriteArea, const Rect& area,
                      const dash::CritterSprite& s) const;

    DisplayDriver* display_ = nullptr;
    uint8_t rotation_ = 0;
    int16_t screenW_ = 0, screenH_ = 0;  // logical
    int16_t panelW_ = 0, panelH_ = 0;    // the buffer's
    int16_t dx_ = 0, dy_ = 0;
    uint16_t color_ = 0;
    uint16_t darkenMul_ = 256;           // 256: as it is
    dash::PageBackground bg_;

    std::unique_ptr<uint16_t, PsramFree> pixels_;  // panel orientation, panel byte order

    // The picture or GIF: the file as it is stored, parsed.
    std::unique_ptr<uint8_t, PsramFree> file_;
    size_t fileBytes_ = 0;
    uint8_t fileId_ = 0;
    uint32_t fileVersion_ = 0;
    std::unique_ptr<dash::BootAnim> anim_;
    int16_t picX_ = 0, picY_ = 0;  // where it starts on screen (shifted)
    int scale_ = 1;                // whole pixels per pixel of the picture
    uint16_t frame_ = 0;
    uint32_t frameDueMs_ = 0;

    // The animal: its sprites decoded (48 x 48 each, RGB565, 0 see-through), and what is shown.
    dash::Critter critter_;
    dash::Animal animal_ = dash::Animal::None;
    uint8_t animalSize_ = dash::kCritterDefaultSize;
    std::unique_ptr<uint16_t, PsramFree> sheet_;
    std::vector<dash::CritterBox> boxes_;
    std::vector<dash::CritterSprite> shown_;
    std::vector<dash::CritterSprite> next_;
    std::vector<Rect> areas_;
    uint32_t tickDueMs_ = 0;
};
