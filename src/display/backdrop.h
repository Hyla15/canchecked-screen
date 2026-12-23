#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "app/psram.h"
#include "dashcore/anim_clock.h"
#include "dashcore/background.h"
#include "dashcore/boot_anim.h"
#include "dashcore/compositor.h"
#include "dashcore/critters.h"
#include "display_driver.h"
#include "storage/fs_util.h"

namespace backdrop {

// The uploaded pictures and GIFs (display.json page "background" "file": "1" .. "32",
// dash::kBackgroundFiles).
constexpr const char* kDir = "/bg";
std::string filePath(uint8_t id);

// The built-in sprites of an animal ("DBA1", 48 x 48), for the web page's previews too.
psram::Ptr<uint8_t> critterData(dash::Animal a, size_t& size);

}  // namespace backdrop

// The background of a page (display.json page "background"): the theme's colour, a picture or
// a GIF (darkened), and an animal that walks over it. It lies under everything else: the
// compositor (dashcore/compositor.h) asks for the piece it is putting together.
//
// Everything is kept the way the panel takes it (dashcore/pixels.h), so painting a piece is
// copying rows: the picture or the GIF's current frame in its own size (it is enlarged while
// it is painted), the monkey's vine, and the sprites of the animal. The picture moves with the
// pixel shift (build()'s dx, dy).
//
// The animation (GIF frames, the animal's steps) advances in step(); takeChanges() tells which areas
// changed.
//
// A large picture or GIF is shown with the page all the same: build() reads its first frame at
// once, and loadMore() the rest, after each update. Its frames play as they come in.
class Backdrop : public dash::PixelSource {
public:
    Backdrop();
    ~Backdrop() override;
    Backdrop(const Backdrop&) = delete;
    Backdrop& operator=(const Backdrop&) = delete;

    // Sets up the background `b` of a page with the theme colour `theme` (RGB565), moved by
    // (dx, dy). `occupied`: where the page's items are (without the shift); the animal keeps
    // to the room between them. `files`: app::requests.backgrounds, to load a file again
    // after it was replaced. Falls back to the colour when the file is missing or broken, or
    // memory is short (logged).
    void build(DisplayDriver& display, const dash::PageBackground& b, uint16_t theme, int16_t dx, int16_t dy,
               const std::vector<Rect>& occupied, uint32_t files);

    // Whether it ever changes (a GIF with frames, an animal).
    bool animated() const { return gifFrames() || critter_.active(); }
    // The colour it has on average; without a picture that of the whole page.
    uint16_t averageColor() const;
    // Bytes of PSRAM it holds now.
    size_t memoryBytes() const;

    // Reads on in a large file that build() began with, until about `untilUs` (micros()), and a
    // little at least. Called after every update, in the time that is left of it, so that the
    // numbers go on. True when the page has to be built again: its first frame is in now (one
    // that was too large to read at once; until then the page shows its colour).
    bool loadMore(uint32_t untilUs);

    void paint(const dash::PixelBlock& dst) const override;

    // Advances the animation when it is due: `mood` the car's (nullptr: none), `still`: hold
    // it (flash, driving). Called every `periodMs`. `help` may still be busy with it when this returns:
    // nothing else here may be used before takeChanges().
    void step(uint32_t nowMs, uint32_t periodMs, const dash::CarMood* mood, bool still, dash::SharedWork& help);
    // Waits for that, and adds the areas of the screen that changed to `changed`.
    void takeChanges(std::vector<Rect>& changed);

private:
    // A sprite of the animal as it is on the panel now.
    struct Figure {
        Rect area;
        const uint16_t* px = nullptr;  // in sheet_
        dash::PixelMap map;
    };

    // anim_.data is nullptr when its file could not be read on: what is shown then stays.
    bool gifFrames() const { return picture_.px != nullptr && anim_.data != nullptr && anim_.frameCount > 1; }
    bool loadFile(uint8_t id, uint32_t files);
    bool readStart(std::string& why);
    void readOn();
    bool placePicture(int16_t dx, int16_t dy);
    void dropPicture();
    bool drawFrame(std::vector<Rect>* changed);
    bool placeAnimal(dash::Animal a, uint8_t size, const std::vector<Rect>& occupied);
    bool loadSheet(dash::Animal a);
    void dropAnimal();
    void drawVine();
    void placeFigures();
    dash::CritterScreen critterScreen() const { return dash::CritterScreen{screen_.width(), screen_.height(), screen_.round()}; }
    Rect toPanel(const Rect& r) const { return dash::rotateToPanel(r, rotation_, panelW_, panelH_); }
    uint16_t darkened(uint16_t rgb565) const;
    // A darkened colour as the buffers hold it; never 0, which is see-through in some.
    uint16_t paint565(uint16_t rgb565) const;

    uint8_t rotation_ = 0;
    Viewport screen_;                  // logical
    int16_t panelW_ = 0, panelH_ = 0;
    int16_t dx_ = 0, dy_ = 0;
    uint16_t color_ = 0;
    uint16_t darkenMul_ = 256;         // 256: as it is

    // The picture or GIF: the file as it is stored, parsed (with the data of reader_ while it is
    // being read), its palette in the colours that the panel gets, and the frame that is shown.
    psram::Ptr<uint8_t> file_;
    storage::PieceReader reader_;      // the file, while it is being read
    size_t fileBytes_ = 0;
    uint8_t fileId_ = 0;
    uint32_t fileVersion_ = 0;
    uint32_t readFromMs_ = 0;          // when reading began
    dash::BootAnim anim_;
    uint16_t framesIn_ = 0;            // of anim_, read completely: they can be shown
    uint16_t palette_[dash::kBootAnimMaxPalette] = {};
    psram::Ptr<uint8_t> framePixels_;  // indices in the palette
    size_t framePixelCount_ = 0;
    dash::EnlargedPicture picture_;    // framePixels_ on the panel; px nullptr: no picture
    int16_t left_ = 0, top_ = 0;       // where it starts on the screen
    uint16_t frame_ = 0;
    dash::AnimClock gifClock_;
    dash::SharedWork* unpacks_ = nullptr;  // busy with frame_, since step()
    std::vector<Rect> changed_;        // since then

    // The animal: its sprites (48 x 48 each, paint565 colours, 0 see-through), the vine and
    // what is shown.
    dash::Critter critter_;
    dash::Animal animal_ = dash::Animal::None;
    uint8_t animalSize_ = dash::kCritterDefaultSize;
    psram::Ptr<uint16_t> sheet_;
    uint16_t sheetDarkenMul_ = 256;
    std::vector<dash::CritterBox> boxes_;
    psram::Ptr<uint16_t> vinePixels_;
    dash::PixelBlock vine_;            // vinePixels_ on the panel; px nullptr: no vine
    std::vector<dash::CritterSprite> shown_;
    std::vector<dash::CritterSprite> next_;
    std::vector<Figure> figures_;      // shown_ on the panel
    std::vector<Rect> areas_;
    dash::AnimClock animalClock_;
};
