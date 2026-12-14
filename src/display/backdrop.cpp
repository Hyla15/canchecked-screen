#include "backdrop.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_random.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "app/app_state.h"
#include "dashcore/screen_config.h"
#include "generated/critters.h"

namespace {

constexpr float kDeg = 3.14159265f / 180.0f;

inline uint16_t swap16(uint16_t v) { return uint16_t((v >> 8) | (v << 8)); }

Rect intersect(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.right(), b.right()), y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return Rect{};
    return Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

// Outwards to even edges (the panel wants even windows), inside the screen.
Rect evenOut(const Rect& r, int16_t w, int16_t h) {
    const int x0 = std::max(0, r.x & ~1), y0 = std::max(0, r.y & ~1);
    const int x1 = std::min<int>(w, (r.right() + 1) & ~1), y1 = std::min<int>(h, (r.bottom() + 1) & ~1);
    if (x1 <= x0 || y1 <= y0) return Rect{};
    return Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

// A sprite's buffer: panel orientation, the sprite covering `area` of the screen.
struct Buffer {
    uint16_t* px;
    int bw, bh;
};

Buffer bufferOf(lgfx::LGFX_Sprite& s, const Rect& area, uint8_t rotation) {
    const bool swap = rotation & 1;
    return Buffer{static_cast<uint16_t*>(s.getBuffer()), swap ? area.h : area.w, swap ? area.w : area.h};
}

}  // namespace

// ---- Fill ---------------------------------------------------------------------------------

void Fill::paint(lgfx::LGFX_Sprite& s, const Rect& spriteArea, const Rect& area) const {
    if (backdrop != nullptr) {
        backdrop->paint(s, spriteArea, area);
        return;
    }
    s.fillRect(area.x - spriteArea.x, area.y - spriteArea.y, area.w, area.h, color);
}

// ---- helpers ------------------------------------------------------------------------------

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

void copy(lgfx::LGFX_Sprite& dst, const Rect& dstArea, lgfx::LGFX_Sprite& src, const Rect& srcArea, const Rect& r,
          uint8_t rotation) {
    const Rect c = intersect(intersect(r, dstArea), srcArea);
    if (c.empty()) return;
    const Buffer d = bufferOf(dst, dstArea, rotation);
    const Buffer s = bufferOf(src, srcArea, rotation);
    if (d.px == nullptr || s.px == nullptr) return;
    // The same rotation on both sides: the piece is the same block of rows in each buffer.
    const Rect dp = dash::rotateToPanel(Rect{int16_t(c.x - dstArea.x), int16_t(c.y - dstArea.y), c.w, c.h}, rotation,
                                        int16_t(d.bw), int16_t(d.bh));
    const Rect sp = dash::rotateToPanel(Rect{int16_t(c.x - srcArea.x), int16_t(c.y - srcArea.y), c.w, c.h}, rotation,
                                        int16_t(s.bw), int16_t(s.bh));
    for (int y = 0; y < dp.h; ++y) {
        std::memcpy(d.px + size_t(dp.y + y) * d.bw + dp.x, s.px + size_t(sp.y + y) * s.bw + sp.x, size_t(dp.w) * 2);
    }
}

}  // namespace backdrop

// ---- Backdrop -----------------------------------------------------------------------------

void Backdrop::PsramFree::operator()(void* p) const { heap_caps_free(p); }

Backdrop::Backdrop() = default;
Backdrop::~Backdrop() = default;

void Backdrop::clear() {
    pixels_.reset();
    file_.reset();
    fileBytes_ = 0;
    fileId_ = 0;
    anim_.reset();
    sheet_.reset();
    boxes_.clear();
    shown_.clear();
    animal_ = dash::Animal::None;
    critter_.begin(dash::Animal::None, dash::CritterScreen{}, {}, 1);
}

size_t Backdrop::memoryBytes() const {
    size_t n = 0;
    if (pixels_) n += size_t(panelW_) * panelH_ * 2;
    if (file_) n += fileBytes_;
    if (sheet_) n += boxes_.size() * dash::kCritterSprite * dash::kCritterSprite * 2;
    return n;
}

uint16_t Backdrop::darkened(uint16_t c) const {
    if (darkenMul_ >= 256) return c;
    const uint32_t r = ((c >> 11) & 0x1F) * darkenMul_ >> 8;
    const uint32_t g = ((c >> 5) & 0x3F) * darkenMul_ >> 8;
    const uint32_t b = (c & 0x1F) * darkenMul_ >> 8;
    return uint16_t((r << 11) | (g << 5) | b);
}

uint16_t* Backdrop::at(int x, int y) const {
    int16_t px, py;
    dash::rotatePointToPanel(int16_t(x), int16_t(y), rotation_, panelW_, panelH_, px, py);
    return pixels_.get() + size_t(py) * panelW_ + px;
}

void Backdrop::put(int x, int y, uint16_t rgb565) {
    if (x < 0 || y < 0 || x >= screenW_ || y >= screenH_) return;
    *at(x, y) = swap16(rgb565);
}

void Backdrop::fillBase(uint16_t rgb565) {
    const uint16_t v = swap16(rgb565);
    std::fill(pixels_.get(), pixels_.get() + size_t(panelW_) * panelH_, v);
}

bool Backdrop::loadFile(uint8_t id, uint32_t files) {
    if (file_ && fileId_ == id && fileVersion_ == files) return true;
    file_.reset();
    anim_.reset();
    fileBytes_ = 0;
    fileId_ = 0;
    const std::string path = backdrop::filePath(id);
    File f = LittleFS.open(path.c_str(), "r");
    if (!f || f.isDirectory()) {
        app::logf("[display] background %u has not been uploaded", unsigned(id));
        return false;
    }
    const size_t len = f.size();
    if (len == 0 || len > dash::kMaxBackgroundBytes) {
        app::logf("[display] background %u has a bad size (%u bytes)", unsigned(id), unsigned(len));
        return false;
    }
    std::unique_ptr<uint8_t, PsramFree> data(static_cast<uint8_t*>(heap_caps_malloc(len, MALLOC_CAP_SPIRAM)));
    if (!data || f.read(data.get(), len) != len) {
        app::logf("[display] background %u could not be read", unsigned(id));
        return false;
    }
    auto anim = std::make_unique<dash::BootAnim>();
    std::string err;
    if (!dash::parseBootAnim(data.get(), len, *anim, err)) {
        app::logf("[display] background %u is unusable: %s", unsigned(id), err.c_str());
        return false;
    }
    if (anim->width > screenW_ || anim->height > screenH_) {
        app::logf("[display] background %u is larger than the screen", unsigned(id));
        return false;
    }
    file_ = std::move(data);
    fileBytes_ = len;
    anim_ = std::move(anim);
    fileId_ = id;
    fileVersion_ = files;
    return true;
}

namespace {

// Puts the runs of a frame into the backdrop, enlarged, and notes which bands changed.
struct FramePainter {
    Backdrop* self;
    int x0, y0, scale;
    // Per band of 32 screen rows: the changed columns (x1 <= x0: none).
    std::vector<int16_t>* bandX0;
    std::vector<int16_t>* bandX1;
};

}  // namespace

bool Backdrop::drawFrame(uint16_t frame, std::vector<Rect>* changed) {
    struct Ctx {
        Backdrop* self;
        std::vector<int16_t> bx0, bx1;
    } ctx{this, {}, {}};
    constexpr int kBand = 32;
    const int bands = (screenH_ + kBand - 1) / kBand;
    if (changed != nullptr) {
        ctx.bx0.assign(size_t(bands), screenW_);
        ctx.bx1.assign(size_t(bands), 0);
    }
    const bool track = changed != nullptr;
    // A run of one colour: its k rows on the screen, written only where they change.
    auto run = [](uint16_t x, uint16_t y, uint16_t len, uint16_t rgb565, void* p) {
        Ctx& c = *static_cast<Ctx*>(p);
        Backdrop& b = *c.self;
        const int k = b.scale_;
        const int sy = b.picY_ + y * k;
        const int y0 = std::max(0, sy), y1 = std::min<int>(sy + k, b.screenH_);
        const int x0 = std::max(0, b.picX_ + x * k), x1 = std::min<int>(b.picX_ + (x + len) * k, b.screenW_);
        if (y0 >= y1 || x0 >= x1) return;
        const uint16_t v = swap16(b.darkened(rgb565));
        // Along a screen row in the buffer (which has the panel's orientation): one pixel or
        // one panel row, either way.
        const ptrdiff_t step = x1 - x0 > 1 ? b.at(x0 + 1, y0) - b.at(x0, y0) : 1;
        // What changes: the first row tells (the rows of a block are alike).
        const uint16_t* row = b.at(x0, y0);
        int first = -1, last = -1;
        for (int i = 0; i < x1 - x0; ++i) {
            if (row[i * step] != v) {
                if (first < 0) first = i;
                last = i;
            }
        }
        if (first < 0) return;  // as it is
        for (int yy = y0; yy < y1; ++yy) {
            uint16_t* q = b.at(x0 + first, yy);
            for (int i = 0; i <= last - first; ++i) q[i * step] = v;
        }
        if (!c.bx0.empty()) {
            for (int band = y0 / kBand; band <= (y1 - 1) / kBand; ++band) {
                c.bx0[size_t(band)] = int16_t(std::min<int>(c.bx0[size_t(band)], x0 + first));
                c.bx1[size_t(band)] = int16_t(std::max<int>(c.bx1[size_t(band)], x0 + last + 1));
            }
        }
    };
    if (!dash::decodeBootAnimFrame(*anim_, frame, run, &ctx)) return false;
    if (track) {
        for (int i = 0; i < bands; ++i) {
            if (ctx.bx1[size_t(i)] <= ctx.bx0[size_t(i)]) continue;
            const int y = i * kBand;
            changed->push_back(evenOut(Rect{ctx.bx0[size_t(i)], int16_t(y), int16_t(ctx.bx1[size_t(i)] - ctx.bx0[size_t(i)]),
                                            int16_t(std::min(kBand, screenH_ - y))},
                                       screenW_, screenH_));
        }
    }
    return true;
}

void Backdrop::drawDecor() {
    std::vector<dash::CritterDot> dots;
    critter_.decor(dots);
    for (const dash::CritterDot& d : dots) {
        const float cx = d.x + dx_, cy = d.y + dy_;
        const int x0 = int(std::floor(cx - d.r)), x1 = int(std::ceil(cx + d.r));
        const int y0 = int(std::floor(cy - d.r)), y1 = int(std::ceil(cy + d.r));
        const float rr = d.r * d.r;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float ex = x + 0.5f - cx, ey = y + 0.5f - cy;
                if (ex * ex + ey * ey <= rr) put(x, y, darkened(d.color));
            }
        }
    }
}

bool Backdrop::loadCritter(dash::Animal a, uint8_t size, const dash::CritterScreen& screen,
                           const std::vector<Rect>& occupied) {
    if (a == animal_ && critter_.active() && sheet_) {
        if (size == animalSize_) {
            critter_.setOccupied(occupied);  // the pixel shift or another layout: the animal goes on
        } else {
            animalSize_ = size;  // the same sprites, another size: it starts again
            critter_.begin(a, screen, occupied, esp_random() | 1u, boxes_.data(), size);
            critter_.sprites(shown_);
        }
        return true;
    }
    sheet_.reset();
    boxes_.clear();
    shown_.clear();
    animal_ = dash::Animal::None;
    critter_.begin(dash::Animal::None, screen, {}, 1);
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
    const size_t frameBytes = size_t(dash::kCritterSprite) * dash::kCritterSprite * 2;
    std::unique_ptr<uint16_t, PsramFree> sheet(
        static_cast<uint16_t*>(heap_caps_malloc(frameBytes * anim.frameCount, MALLOC_CAP_SPIRAM)));
    if (!sheet) {
        app::logf("[display] no memory for the %s", dash::animalName(a));
        return false;
    }
    boxes_.resize(anim.frameCount);
    struct Ctx {
        uint16_t* px;
        int x0, y0, x1, y1;
    };
    for (uint16_t i = 0; i < anim.frameCount; ++i) {
        Ctx c{sheet.get() + size_t(i) * dash::kCritterSprite * dash::kCritterSprite, dash::kCritterSprite,
              dash::kCritterSprite, 0, 0};
        dash::decodeBootAnimFrame(
            anim, i,
            [](uint16_t x, uint16_t y, uint16_t len, uint16_t rgb, void* p) {
                Ctx& c = *static_cast<Ctx*>(p);
                std::fill(c.px + y * dash::kCritterSprite + x, c.px + y * dash::kCritterSprite + x + len, rgb);
                if (rgb == 0) return;  // see-through
                c.x0 = std::min<int>(c.x0, x);
                c.x1 = std::max<int>(c.x1, x + len);
                c.y0 = std::min<int>(c.y0, y);
                c.y1 = std::max<int>(c.y1, y + 1);
            },
            &c);
        boxes_[i] = c.x1 > c.x0 ? dash::CritterBox{uint8_t(c.x0), uint8_t(c.y0), uint8_t(c.x1), uint8_t(c.y1)}
                                : dash::CritterBox{0, 0, 0, 0};
    }
    sheet_ = std::move(sheet);
    animal_ = a;
    animalSize_ = size;
    critter_.begin(a, screen, occupied, esp_random() | 1u, boxes_.data(), size);
    critter_.sprites(shown_);
    return true;
}

void Backdrop::build(DisplayDriver& display, const dash::PageBackground& b, uint16_t theme, int16_t dx, int16_t dy,
                     const std::vector<Rect>& occupied, uint32_t files) {
    display_ = &display;
    const Viewport& vp = display.viewport();
    const uint8_t rotation = display.rotation();
    const bool resized = rotation != rotation_ || vp.width() != screenW_ || vp.height() != screenH_;
    rotation_ = rotation;
    screenW_ = vp.width();
    screenH_ = vp.height();
    panelW_ = (rotation & 1) ? screenH_ : screenW_;
    panelH_ = (rotation & 1) ? screenW_ : screenH_;
    dx_ = dx;
    dy_ = dy;
    bg_ = b;
    const bool picture = b.usesFile();
    darkenMul_ = picture ? uint16_t(256 - (std::min<int>(b.darken, dash::kMaxDarken) * 256 + 50) / 100) : 256;
    color_ = darkened(theme);

    if (resized) clear();
    if (!picture && b.animal == dash::Animal::None) {
        clear();
        return;
    }
    if (!pixels_) {
        pixels_.reset(static_cast<uint16_t*>(heap_caps_malloc(size_t(panelW_) * panelH_ * 2, MALLOC_CAP_SPIRAM)));
        if (!pixels_) {
            app::logf("[display] no memory for the page's background; showing its colour");
            clear();
            return;
        }
    }
    fillBase(color_);

    if (picture && loadFile(b.file, files)) {
        scale_ = std::max(1, std::min(screenW_ / anim_->width, screenH_ / anim_->height));
        picX_ = int16_t((screenW_ - anim_->width * scale_) / 2 + dx);
        picY_ = int16_t((screenH_ - anim_->height * scale_) / 2 + dy);
        if (frame_ >= anim_->frameCount) frame_ = 0;
        if (!drawFrame(frame_, nullptr)) app::logf("[display] background %u: frame %u is broken", unsigned(b.file), unsigned(frame_));
        frameDueMs_ = millis() + anim_->frameMs;
    } else if (!picture) {
        file_.reset();
        anim_.reset();
        fileBytes_ = 0;
        fileId_ = 0;
    }

    dash::CritterScreen screen;
    screen.w = screenW_;
    screen.h = screenH_;
    screen.round = vp.round();
    if (b.animal != dash::Animal::None && loadCritter(b.animal, b.animalSize, screen, occupied)) {
        drawDecor();
        tickDueMs_ = millis() + dash::kCritterTickMs;
    } else if (b.animal == dash::Animal::None) {
        sheet_.reset();
        boxes_.clear();
        shown_.clear();
        animal_ = dash::Animal::None;
        critter_.begin(dash::Animal::None, screen, {}, 1);
    }
    app::logf("[display] background: %s%s%s, %u KB PSRAM", dash::backgroundTypeName(b.type),
              animal_ != dash::Animal::None ? " with the " : "", dash::animalName(animal_),
              unsigned(memoryBytes() / 1024));
}

void Backdrop::paintCritter(uint16_t* buf, int bw, int bh, const Rect& spriteArea, const Rect& area,
                            const dash::CritterSprite& s) const {
    if (s.frame < 0 || size_t(s.frame) >= boxes_.size()) return;
    Rect box = dash::critterSpriteBox(s, boxes_.data());
    box.x = int16_t(box.x + dx_);
    box.y = int16_t(box.y + dy_);
    const Rect c = intersect(box, area);
    if (c.empty()) return;
    const uint16_t* frame = sheet_.get() + size_t(s.frame) * dash::kCritterSprite * dash::kCritterSprite;
    const float sx = s.flip ? -s.scale : s.scale;
    const float sy = s.scale;
    const float co = std::cos(s.angle * kDeg), si = std::sin(s.angle * kDeg);
    const float ox = float(s.x + dx_), oy = float(s.y + dy_);
    for (int y = c.y; y < c.bottom(); ++y) {
        for (int x = c.x; x < c.right(); ++x) {
            // The pixel's centre back into the sprite (turned back, unscaled, unmirrored).
            const float ex = x + 0.5f - ox, ey = y + 0.5f - oy;
            const float u = (ex * co + ey * si) / sx + s.ax;
            const float v = (-ex * si + ey * co) / sy + s.ay;
            if (u < 0 || v < 0 || u >= dash::kCritterSprite || v >= dash::kCritterSprite) continue;
            const uint16_t px = frame[int(v) * dash::kCritterSprite + int(u)];
            if (px == 0) continue;
            int16_t tx, ty;
            dash::rotatePointToPanel(int16_t(x - spriteArea.x), int16_t(y - spriteArea.y), rotation_, int16_t(bw),
                                     int16_t(bh), tx, ty);
            buf[size_t(ty) * bw + tx] = swap16(darkened(px));
        }
    }
}

void Backdrop::paint(lgfx::LGFX_Sprite& s, const Rect& spriteArea, const Rect& area) const {
    if (!pixels_) {
        s.fillRect(area.x - spriteArea.x, area.y - spriteArea.y, area.w, area.h, color_);
        return;
    }
    // Copied into the buffer directly, so within the sprite's clip rectangle by hand.
    int32_t cx, cy, cw, ch;
    s.getClipRect(&cx, &cy, &cw, &ch);
    const Rect clip{int16_t(spriteArea.x + cx), int16_t(spriteArea.y + cy), int16_t(cw), int16_t(ch)};
    const Rect c = intersect(intersect(intersect(area, spriteArea), Rect{0, 0, screenW_, screenH_}), clip);
    if (c.empty()) return;
    const Buffer d = bufferOf(s, spriteArea, rotation_);
    if (d.px == nullptr) return;
    const Rect dp = dash::rotateToPanel(Rect{int16_t(c.x - spriteArea.x), int16_t(c.y - spriteArea.y), c.w, c.h},
                                        rotation_, int16_t(d.bw), int16_t(d.bh));
    const Rect sp = dash::rotateToPanel(c, rotation_, panelW_, panelH_);
    for (int y = 0; y < dp.h; ++y) {
        std::memcpy(d.px + size_t(dp.y + y) * d.bw + dp.x, pixels_.get() + size_t(sp.y + y) * panelW_ + sp.x,
                    size_t(dp.w) * 2);
    }
    if (sheet_) {
        for (const dash::CritterSprite& sprite : shown_) paintCritter(d.px, d.bw, d.bh, spriteArea, c, sprite);
    }
}

bool Backdrop::step(uint32_t nowMs, const dash::CarMood* mood, bool still, std::vector<Rect>& changed) {
    if (!pixels_) return false;
    const size_t before = changed.size();
    if (still) {
        // Held: nothing is due while it is (no catching up afterwards).
        frameDueMs_ = nowMs + (anim_ ? anim_->frameMs : 0);
        tickDueMs_ = nowMs + dash::kCritterTickMs;
        return false;
    }
    if (gifFrames() && int32_t(nowMs - frameDueMs_) >= 0) {
        frame_ = uint16_t((frame_ + 1) % anim_->frameCount);
        std::vector<Rect> frameAreas;
        drawFrame(frame_, &frameAreas);
        // The vine lies on the picture: drawn again where the frame changed.
        if (!frameAreas.empty() && animal_ == dash::Animal::Monkey) drawDecor();
        dash::mergeRects(frameAreas, 8);
        changed.insert(changed.end(), frameAreas.begin(), frameAreas.end());
        frameDueMs_ += anim_->frameMs;
        if (int32_t(nowMs - frameDueMs_) > 0) frameDueMs_ = nowMs + anim_->frameMs;  // late: no catching up
    }
    if (critter_.active() && int32_t(nowMs - tickDueMs_) >= 0) {
        critter_.step(mood);
        critter_.sprites(next_);
        dash::CritterScreen screen;
        screen.w = screenW_;
        screen.h = screenH_;
        areas_.clear();
        dash::critterChangedAreas(shown_, next_, screen, boxes_.data(), areas_);
        shown_.swap(next_);
        for (const Rect& r : areas_) {
            const Rect e = evenOut(Rect{int16_t(r.x + dx_), int16_t(r.y + dy_), r.w, r.h}, screenW_, screenH_);
            if (!e.empty()) changed.push_back(e);
        }
        tickDueMs_ += dash::kCritterTickMs;
        if (int32_t(nowMs - tickDueMs_) > 0) tickDueMs_ = nowMs + dash::kCritterTickMs;
    }
    return changed.size() > before;
}
