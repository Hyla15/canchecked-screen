#include "backdrop.h"

#include <Arduino.h>
#include <esp_random.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "app/app_state.h"
#include "dashcore/screen_config.h"
#include "generated/critters.h"

namespace {

constexpr float kDeg = 3.14159265f / 180.0f;
constexpr size_t kSpritePixels = size_t(dash::kCritterSprite) * dash::kCritterSprite;

// A file up to this size is read at once, and of a larger one what its first frame needs, when that
// is no more: a moment without new numbers (0.1 s) is better then than a page that changes its looks
// twice.
constexpr size_t kAtOnceBytes = 192 * 1024;  // the rest: storage::pieceUntil()

}  // namespace

namespace backdrop {

std::string filePath(uint8_t id) { return std::string(kDir) + "/" + std::to_string(unsigned(id)) + ".anim"; }

const uint8_t* critterData(dash::Animal a, size_t& size) {
    switch (a) {
        case dash::Animal::Raccoon:
            size = critters::k_raccoon_size;
            return critters::k_raccoon;
        case dash::Animal::Cat:
            size = critters::k_cat_size;
            return critters::k_cat;
        case dash::Animal::Monkey:
            size = critters::k_monkey_size;
            return critters::k_monkey;
        case dash::Animal::None: break;
    }
    size = 0;
    return nullptr;
}

}  // namespace backdrop

Backdrop::Backdrop() = default;
Backdrop::~Backdrop() = default;

size_t Backdrop::memoryBytes() const {
    size_t n = framePixelCount_;
    if (file_) n += fileBytes_;
    if (reader_.active()) n += reader_.size();
    if (sheet_) n += boxes_.size() * kSpritePixels * 2;
    if (vinePixels_) n += size_t(vine_.area.w) * vine_.area.h * 2;
    return n;
}

uint16_t Backdrop::darkened(uint16_t c) const {
    if (darkenMul_ >= 256) return c;
    const uint32_t r = ((c >> 11) & 0x1F) * darkenMul_ >> 8;
    const uint32_t g = ((c >> 5) & 0x3F) * darkenMul_ >> 8;
    const uint32_t b = (c & 0x1F) * darkenMul_ >> 8;
    return uint16_t((r << 11) | (g << 5) | b);
}

uint16_t Backdrop::paint565(uint16_t rgb565) const {
    const uint16_t c = darkened(rgb565);
    return dash::panelColor(c != 0 ? c : 0x0001);
}

uint16_t Backdrop::averageColor() const {
    if (picture_.px == nullptr) return color_;
    uint32_t r = 0, g = 0, b = 0, n = 0;
    for (size_t i = 0; i < framePixelCount_; i += 7, ++n) {  // a sample is enough
        const uint16_t c = dash::panelColor(picture_.palette[picture_.px[i]]);
        r += c >> 11;
        g += (c >> 5) & 0x3F;
        b += c & 0x1F;
    }
    return uint16_t(((r / n) << 11) | ((g / n) << 5) | (b / n));
}

// ---- the picture --------------------------------------------------------------------------

void Backdrop::dropPicture() {
    reader_.stop();
    file_.reset();
    fileBytes_ = 0;
    fileId_ = 0;
    anim_ = dash::BootAnim{};
    framesIn_ = 0;
    framePixels_.reset();
    framePixelCount_ = 0;
    picture_ = dash::EnlargedPicture{};
}

// Begins to read the file of `id`, unless it is there or being read already. True when it is
// (being) read; false when it is no good (logged).
bool Backdrop::loadFile(uint8_t id, uint32_t files) {
    if (fileId_ == id && fileVersion_ == files && (file_ || reader_.active())) return true;
    dropPicture();
    fileId_ = id;
    fileVersion_ = files;
    frame_ = 0;
    readFromMs_ = millis();
    std::string why;
    if (!reader_.begin(backdrop::filePath(id), dash::kMaxUploadedAnimBytes, why) || !readStart(why)) {
        app::logf("[display] background %u %s", unsigned(id), why.c_str());
        reader_.stop();
        anim_ = dash::BootAnim{};
        return false;
    }
    return true;
}

// Reads at once the head of the file that reader_ began with, and what its first frame needs (all
// of a small file), up to kAtOnceBytes; parses it into anim_. False with `why`.
bool Backdrop::readStart(std::string& why) {
    const size_t size = reader_.size();
    if (!reader_.next(size <= kAtOnceBytes ? size : dash::kBootAnimMaxHeadBytes, why)) return false;
    if (!dash::parseBootAnim(reader_.data(), size, anim_, why)) {
        why = "is unusable: " + why;
        return false;
    }
    const size_t first = dash::bootAnimFrameEnd(anim_, 0);
    if (first > reader_.got() && first <= kAtOnceBytes && !reader_.next(first - reader_.got(), why)) return false;
    readOn();
    return true;
}

// After a read: the frames that are in now, and the file into file_ once all of it is (its data
// stay where they are, so anim_ goes on with them).
void Backdrop::readOn() {
    const size_t got = reader_.got();
    while (framesIn_ < anim_.frameCount && dash::bootAnimFrameEnd(anim_, framesIn_) <= got) ++framesIn_;
    if (!reader_.done()) return;
    fileBytes_ = reader_.size();
    file_ = reader_.take();
    if (fileBytes_ > kAtOnceBytes) {
        app::logf("[display] background %u read: %u KB in %lu ms", unsigned(fileId_), unsigned(fileBytes_ / 1024),
                  (unsigned long)(millis() - readFromMs_));
    }
}

bool Backdrop::loadMore(uint32_t untilUs) {
    if (!reader_.active()) return false;
    std::string why;
    if (!reader_.next(storage::pieceUntil(untilUs), why)) {
        app::logf("[display] background %u %s", unsigned(fileId_), why.c_str());
        anim_.data = nullptr;  // its data are gone: what is shown stays, still
        return false;
    }
    const bool none = framesIn_ == 0;
    readOn();
    return none && framesIn_ > 0;
}

// The picture on the middle of the screen, as large as whole pixels allow, moved by (dx, dy), with
// the frame that was shown (or the first). Its first frame has to be in. False (logged) when it
// cannot be shown.
bool Backdrop::placePicture(int16_t dx, int16_t dy) {
    if (anim_.width > screen_.width() || anim_.height > screen_.height()) {
        app::logf("[display] background %u is larger than the screen", unsigned(fileId_));
        return false;
    }
    const size_t count = size_t(anim_.width) * anim_.height;
    if (!framePixels_ || framePixelCount_ != count) {
        framePixels_.reset();  // before the new one, as there may be no room for both
        framePixels_ = psram::alloc<uint8_t>(count);
        framePixelCount_ = count;
    }
    if (!framePixels_) {
        app::logf("[display] no memory for background %u", unsigned(fileId_));
        return false;
    }
    for (size_t i = 0; i < dash::kBootAnimMaxPalette; ++i) {  // once, not for every pixel
        // Where a picture for a place on a page is see-through, the page has its colour.
        const uint32_t seen = anim_.seen && i < anim_.paletteCount ? (anim_.seen[i] * dash::kWholeShare + 127) / 255 : dash::kWholeShare;
        palette_[i] = dash::panelColor(dash::blendColor(color_, darkened(anim_.palette[i]), seen));
    }

    const int16_t scale = int16_t(std::min(screen_.width() / anim_.width, screen_.height() / anim_.height));
    const int16_t w = int16_t(anim_.width * scale), h = int16_t(anim_.height * scale);
    left_ = int16_t((screen_.width() - w) / 2 + dx);
    top_ = int16_t((screen_.height() - h) / 2 + dy);
    const Rect area = toPanel(Rect{left_, top_, w, h});
    picture_.px = framePixels_.get();
    picture_.palette = palette_;
    picture_.w = int16_t(area.w / scale);
    picture_.h = int16_t(area.h / scale);
    picture_.x = area.x;
    picture_.y = area.y;
    picture_.scale = scale;

    if (frame_ >= framesIn_) frame_ = 0;
    if (!drawFrame(nullptr)) app::logf("[display] background %u: frame %u is broken", unsigned(fileId_), unsigned(frame_));
    gifClock_.start(millis(), anim_.frameMs);
    return true;
}

// Unpacks frame_ into framePixels_, and adds where the screen changes to `changed` (nullptr:
// not asked for). False when the frame is broken.
bool Backdrop::drawFrame(std::vector<Rect>* changed) {
    const size_t first = changed != nullptr ? changed->size() : 0;
    const bool ok = dash::unpackBootAnimFrame(anim_, frame_, rotation_, framePixels_.get(), changed);
    if (changed == nullptr) return ok;
    const int16_t k = picture_.scale;
    for (size_t i = first; i < changed->size(); ++i) {
        Rect& r = (*changed)[i];
        r = Rect{int16_t(left_ + r.x * k), int16_t(top_ + r.y * k), int16_t(r.w * k), int16_t(r.h * k)};
    }
    return ok;
}

// ---- the animal ---------------------------------------------------------------------------

void Backdrop::dropAnimal() {
    sheet_.reset();
    boxes_.clear();
    shown_.clear();
    figures_.clear();
    vinePixels_.reset();
    vine_ = dash::PixelBlock{};
    animal_ = dash::Animal::None;
    critter_.begin(dash::Animal::None, dash::CritterScreen{}, {}, 1);
}

// The sprites of `a` into sheet_, with the box each of them fills.
bool Backdrop::loadSheet(dash::Animal a) {
    size_t bytes = 0;
    const uint8_t* data = backdrop::critterData(a, bytes);
    if (data == nullptr) return false;
    dash::BootAnim anim;
    std::string err;
    if (!dash::parseBootAnim(data, bytes, anim, err) || anim.width != dash::kCritterSprite ||
        anim.height != dash::kCritterSprite || anim.frameCount != dash::critterFrameCount(a)) {
        app::logf("[display] the %s's sprites are unusable", dash::animalName(a));
        return false;
    }
    if (!sheet_ || animal_ != a) sheet_ = psram::alloc<uint16_t>(kSpritePixels * anim.frameCount);
    if (!sheet_) {
        app::logf("[display] no memory for the %s", dash::animalName(a));
        return false;
    }
    for (uint16_t& c : anim.palette) c = c == 0 ? 0 : paint565(c);  // 0 (black): see-through
    struct Ctx {
        uint16_t* px;
        Rect box;
    };
    boxes_.resize(anim.frameCount);
    for (uint16_t i = 0; i < anim.frameCount; ++i) {
        Ctx ctx{sheet_.get() + i * kSpritePixels, Rect{}};
        dash::decodeBootAnimFrame(
            anim, i,
            [](uint16_t x, uint16_t y, uint16_t len, uint16_t color, void* p) {
                Ctx& c = *static_cast<Ctx*>(p);
                std::fill_n(c.px + y * dash::kCritterSprite + x, len, color);
                if (color != 0) c.box = dash::unite(c.box, Rect{int16_t(x), int16_t(y), int16_t(len), 1});
            },
            &ctx);
        const Rect& b = ctx.box;
        boxes_[i] = dash::CritterBox{uint8_t(b.x), uint8_t(b.y), uint8_t(b.right()), uint8_t(b.bottom())};
    }
    sheetDarkenMul_ = darkenMul_;
    return true;
}

// The animal `a`: it goes on where it was when it is there already. False (logged) when it
// cannot be shown.
bool Backdrop::placeAnimal(dash::Animal a, uint8_t size, const std::vector<Rect>& occupied) {
    const bool same = a == animal_;
    if ((!same || sheetDarkenMul_ != darkenMul_) && !loadSheet(a)) return false;
    if (same && size == animalSize_) {
        critter_.setOccupied(occupied);  // the pixel shift or another layout
    } else {
        critter_.begin(a, critterScreen(), occupied, esp_random() | 1u, boxes_.data(), size);
        critter_.sprites(shown_);
    }
    animal_ = a;
    animalSize_ = size;
    animalClock_.start(millis(), dash::kCritterTickMs);
    drawVine();
    placeFigures();
    return true;
}

// The monkey's vine into a block of its own.
void Backdrop::drawVine() {
    vinePixels_.reset();
    vine_ = dash::PixelBlock{};
    std::vector<dash::CritterDot> dots;
    critter_.decor(dots);
    if (dots.empty()) return;
    Rect box;
    for (const dash::CritterDot& d : dots) {
        const int x0 = int(std::floor(d.x - d.r)), y0 = int(std::floor(d.y - d.r));
        box = dash::unite(box, Rect{int16_t(x0), int16_t(y0), int16_t(std::ceil(d.x + d.r) - x0),
                                    int16_t(std::ceil(d.y + d.r) - y0)});
    }
    vinePixels_ = psram::alloc<uint16_t>(size_t(box.w) * box.h);
    if (!vinePixels_) {
        app::logf("[display] no memory for the vine");
        return;
    }
    vine_ = dash::PixelBlock{vinePixels_.get(), toPanel(dash::offsetRect(box, dx_, dy_))};
    dash::fillPixels(vine_, 0);
    for (const dash::CritterDot& d : dots) {
        float x, y;
        dash::rotatePlaceToPanel(d.x + dx_, d.y + dy_, rotation_, panelW_, panelH_, x, y);
        dash::discPixels(vine_, x, y, d.r, paint565(d.color));
    }
}

// Where the sprites of shown_ are on the panel, and which pixel of a sprite goes where.
void Backdrop::placeFigures() {
    figures_.clear();
    for (const dash::CritterSprite& s : shown_) {
        if (s.frame < 0 || size_t(s.frame) >= boxes_.size()) continue;
        const float co = std::cos(s.angle * kDeg), si = std::sin(s.angle * kDeg);
        const float sx = s.flip ? -s.scale : s.scale, sy = s.scale;
        // The middle of a pixel of the panel back into the sprite: turned back, unscaled,
        // unmirrored.
        const auto inSprite = [&](int16_t px, int16_t py, float& u, float& v) {
            int16_t x, y;
            dash::rotatePointFromPanel(px, py, rotation_, panelW_, panelH_, x, y);
            const float ex = x + 0.5f - float(s.x + dx_), ey = y + 0.5f - float(s.y + dy_);
            u = (ex * co + ey * si) / sx + s.ax;
            v = (-ex * si + ey * co) / sy + s.ay;
        };
        Figure f;
        f.area = toPanel(dash::offsetRect(dash::critterSpriteBox(s, boxes_.data()), dx_, dy_));
        f.px = sheet_.get() + size_t(s.frame) * kSpritePixels;
        inSprite(0, 0, f.map.u, f.map.v);
        float u, v;
        inSprite(1, 0, u, v);
        f.map.uRight = u - f.map.u;
        f.map.vRight = v - f.map.v;
        inSprite(0, 1, u, v);
        f.map.uDown = u - f.map.u;
        f.map.vDown = v - f.map.v;
        figures_.push_back(f);
    }
}

// ---- all of it ----------------------------------------------------------------------------

void Backdrop::build(DisplayDriver& display, const dash::PageBackground& b, uint16_t theme, int16_t dx, int16_t dy,
                     const std::vector<Rect>& occupied, uint32_t files) {
    const Viewport& vp = display.viewport();
    if (display.rotation() != rotation_ || vp.width() != screen_.width() || vp.height() != screen_.height()) dropAnimal();
    rotation_ = display.rotation();
    screen_ = vp;
    panelW_ = display.panelShape().width();
    panelH_ = display.panelShape().height();
    dx_ = dx;
    dy_ = dy;
    darkenMul_ = b.usesFile() ? uint16_t(256 - (std::min<int>(b.darken, dash::kMaxDarken) * 256 + 50) / 100) : 256;
    color_ = darkened(theme);

    // Until the first frame of a file is in, the page has its colour.
    const bool file = b.usesFile() && loadFile(b.file, files);
    if (!file || (framesIn_ > 0 && !placePicture(dx, dy))) dropPicture();
    if (b.animal == dash::Animal::None || !placeAnimal(b.animal, b.animalSize, occupied)) dropAnimal();
    const bool animal = animal_ != dash::Animal::None;
    const char* reading = !reader_.active() ? "" : picture_.px != nullptr ? ", plays while it is read" : ", being read";
    app::logf("[display] background: %s%s%s, %u KB PSRAM%s", dash::backgroundTypeName(b.type), animal ? " with the " : "",
              dash::animalName(animal_), unsigned(memoryBytes() / 1024), reading);
}

void Backdrop::paint(const dash::PixelBlock& dst) const {
    const Rect& r = dst.area;
    const Rect covered = dash::intersection(picture_.area(), r);
    if (covered.w != r.w || covered.h != r.h) dash::fillPixels(dst, dash::panelColor(color_));
    if (picture_.px != nullptr) dash::enlargePixels(dst, picture_);
    if (vine_.px != nullptr) dash::layPixels(dst, vine_, 0);
    for (const Figure& f : figures_) {
        dash::layMappedPixels(dst, f.area, f.px, dash::kCritterSprite, dash::kCritterSprite, f.map, 0);
    }
}

void Backdrop::step(uint32_t nowMs, uint32_t periodMs, const dash::CarMood* mood, bool still, dash::SharedWork& help) {
    changed_.clear();
    if (still) {
        gifClock_.hold(nowMs);
        animalClock_.hold(nowMs);
        return;
    }
    const uint16_t early = uint16_t(periodMs / 2);
    if (gifFrames()) {
        if (const uint32_t steps = gifClock_.advance(nowMs, early)) {
            // While the file is read it waits at the last frame that is in; those it waits for
            // are not left out.
            const uint16_t next = dash::nextBootAnimFrame(frame_, steps, anim_.frameCount, framesIn_);
            const uint32_t moved = framesIn_ >= anim_.frameCount ? steps : next > frame_ ? uint32_t(next - frame_) : 0;
            if (moved < steps) app::status.gifWaits.fetch_add(1, std::memory_order_relaxed);
            if (moved > 0) {
                frame_ = next;
                unpacks_ = &help;
                app::status.gifFrames.fetch_add(1, std::memory_order_relaxed);
                app::status.gifSkipped.fetch_add(moved - 1, std::memory_order_relaxed);
            }
        }
    }
    if (critter_.active() && animalClock_.advance(nowMs, early) > 0) {
        critter_.step(mood);
        critter_.sprites(next_);
        dash::critterChangedAreas(shown_, next_, critterScreen(), boxes_.data(), areas_);
        shown_.swap(next_);
        placeFigures();
        for (const Rect& r : areas_) changed_.push_back(dash::offsetRect(r, dx_, dy_));
        app::status.animalSteps.fetch_add(1, std::memory_order_relaxed);
    }
    // Last: it adds to changed_ too.
    if (unpacks_ != nullptr) help.start([](void* self) { static_cast<Backdrop*>(self)->drawFrame(&static_cast<Backdrop*>(self)->changed_); }, this);
}

void Backdrop::takeChanges(std::vector<Rect>& changed) {
    if (unpacks_ != nullptr) std::exchange(unpacks_, nullptr)->finish();
    changed.insert(changed.end(), changed_.begin(), changed_.end());
    changed_.clear();
}
