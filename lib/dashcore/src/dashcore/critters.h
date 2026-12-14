#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "background.h"
#include "viewport.h"

// The animals that live on a page's background (display.json page "background": "animal"):
// where they go, what they do and when, and which parts of the screen change from one step
// to the next. Nothing is drawn here: sprites() says which frame goes where, the screen
// (src/display/backdrop) draws them. The web page has the same rules in
// web/js/model/critters.js and critter_frames.js; test/test_critters replays a run the web
// recorded (test/fixtures/critter_trace.json), so both do exactly the same.
//
// The raccoon and the cat walk along the bottom edge of the screen (on a round screen they
// follow the circle, turned with it); the monkey hangs from a vine across the top. Each
// takes the spots where the page has the most free room (`occupied`): it may walk behind an
// item, the screen then draws the item over it. Most of the time the animal is calm; every
// 20 to 60 seconds it does something funny. It reacts to the car (CarMood): engine off or
// idling, it dozes off; high revs, it holds on tight or runs; when the shift light flashes it
// is startled.
//
// One step is kCritterTickMs. Everything is decided with a small random generator from the
// seed, so a run can be repeated.

namespace dash {

// The sprites: square frames of kCritterSprite pixels in one DBA1 file per animal
// (assets/critters/<animal>.anim, made by tools/make_critters.mjs), shown kCritterScale times
// enlarged, with colour 0 (black) see-through.
constexpr int kCritterSprite = 48;
constexpr int kCritterScale = 2;
constexpr uint32_t kCritterTickMs = 100;

// The size of an animal (PageBackground::animalSize, kCritterSizes steps): its sprites are 1,
// 1.5, 2, 2.5 or 3 times enlarged; kCritterDefaultSize is twice (kCritterScale). The whole
// animal world grows with it (its jumps, the rubbish bin, its speed), as if the screen were
// smaller: the rules stay the same.
float critterScale(uint8_t size);  // 1 .. 3; an unknown size: the default

// Frames of an animal, in the order of its file.
size_t critterFrameCount(Animal a);
const char* critterFrameName(Animal a, size_t index);
int critterFrameIndex(Animal a, const char* name);  // -1: none

// The tight box of a frame's pixels, [x0, x1) x [y0, y1) in sprite pixels.
struct CritterBox {
    uint8_t x0 = 0, y0 = 0, x1 = kCritterSprite, y1 = kCritterSprite;
};

struct CritterScreen {
    int16_t w = 466;
    int16_t h = 466;
    bool round = true;
};

// What the animals react to.
struct CarMood {
    enum class Engine : uint8_t { Off, Idle, Run };
    Engine engine = Engine::Off;
    bool high = false;   // high revs
    bool flash = false;  // the shift light flashes
};
// rpm/speed: the readings, when there are any (speed in km/h).
CarMood carMood(bool haveRpm, float rpm, bool haveSpeed, float speed, bool flash, float idleRpm = 1200,
                float highRpm = 6000);

// Frame `frame`, `scale` times enlarged, mirrored when `flip`, turned `angle` degrees
// clockwise about its pixel (ax, ay), with that pixel on screen point (x, y).
struct CritterSprite {
    int16_t frame = 0;
    int16_t x = 0, y = 0;
    uint8_t ax = 0, ay = 0;
    bool flip = false;
    int16_t angle = 0;
    float scale = kCritterScale;  // the same for all sprites of an animal

    bool operator==(const CritterSprite& o) const {
        return frame == o.frame && x == o.x && y == o.y && flip == o.flip && angle == o.angle;
    }
};

// The vine (monkey), drawn once with the background: filled circles in RGB565.
struct CritterDot {
    float x = 0, y = 0, r = 0;
    uint16_t color = 0;
};

// The part of the screen a sprite covers (whole pixels), from the tight box of its frame
// (`boxes`: one per frame, or nullptr: the whole frame).
Rect critterSpriteBox(const CritterSprite& s, const CritterBox* boxes);

// The parts of the screen to draw again between two lists of sprites (sprites() before and
// after a step): where a sprite went away or came, merged into a few rectangles and kept on
// the screen.
void critterChangedAreas(const std::vector<CritterSprite>& before, const std::vector<CritterSprite>& after,
                         const CritterScreen& screen, const CritterBox* boxes, std::vector<Rect>& out);

// Rectangles that overlap or nearly touch (`gap` pixels) become one.
void mergeRects(std::vector<Rect>& rects, int gap = 4);

class Critter {
public:
    Critter();
    ~Critter();
    Critter(const Critter&) = delete;
    Critter& operator=(const Critter&) = delete;

    // A new animal on `screen`, with the page's items as `occupied` rectangles, of `size`
    // (1 to 5, see critterScale).
    void begin(Animal animal, const CritterScreen& screen, const std::vector<Rect>& occupied, uint32_t seed,
               const CritterBox* boxes = nullptr, uint8_t size = kCritterDefaultSize);
    bool active() const;
    Animal animal() const;
    // The page's items moved: the animal looks for spots among the new ones from now on.
    void setOccupied(const std::vector<Rect>& occupied);

    // One step (kCritterTickMs) further. `car`: what the car does, or nullptr (just the calm
    // life).
    void step(const CarMood* car);

    // What to draw now, bottom first.
    void sprites(std::vector<CritterSprite>& out) const;
    void decor(std::vector<CritterDot>& out) const;

    // For tests and the preview: start joke `name` now (raccoon: bin, steal; cat: butterfly,
    // laser, roll, sleep; monkey: banana, flip, scratch). False for another animal's joke.
    bool startJoke(const char* name);

    // For tests.
    uint32_t ticks() const;
    bool busy() const;  // a joke or reaction is still going
    size_t props() const;

    struct State;

private:
    State* st_;
};

}  // namespace dash
