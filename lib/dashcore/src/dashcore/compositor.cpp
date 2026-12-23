#include "compositor.h"

#include <algorithm>
#include <utility>
#include <cmath>

namespace dash {
namespace {

// What a strip costs on top of its pixels, as a number of pixels: its commands take as long as
// painting and sending these.
constexpr size_t kStripCost = 2500;

// The direction on the panel of an angle on the screen (LightShape). The same angle gives the
// same direction, so that pieces of a ring that meet in it do so to the pixel.
void directionOnPanel(float angle, uint8_t rotation, float& x, float& y) {
    const float a = (angle + 90.0f * float(rotation & 3)) * 3.14159265f / 180.0f;
    x = std::sin(a);
    y = -std::cos(a);
}

Veil onPanel(const Veil& v) { return Veil{panelColor(v.ink), panelColor(v.color), v.share}; }

}  // namespace

void Compositor::begin(StripPanel& out, const Viewport& panel, uint8_t rotation, const PixelSource& background,
                       uint16_t seeThrough) {
    out_ = &out;
    panel_ = panel;
    rotation_ = rotation;
    background_ = &background;
    seeThrough_ = panelColor(seeThrough);
    plain_ = false;
    layers_.clear();
    lights_.clear();
    late_.clear();
    changedAll();
}

size_t Compositor::addLayer(const PixelBlock& layer) {
    layers_.push_back(Layer{SparseBlock(layer, seeThrough_), InkBlock(), false});
    return layers_.size() - 1;
}

size_t Compositor::addLayer(const PixelBlock& layer, const Veil (&veils)[kVeils]) {
    const size_t added = addLayer(layer);
    for (size_t i = 0; i < kVeils; ++i) layers_[added].pixels.setVeil(i, onPanel(veils[i]));
    return added;
}

size_t Compositor::addPicture(const InkPicture& picture) {
    layers_.push_back(Layer{SparseBlock(PixelBlock{}, seeThrough_), InkBlock(picture), true});
    return layers_.size() - 1;
}

void Compositor::setPicture(size_t layer, const InkPicture& picture) {
    InkBlock& p = layers_[layer].picture;
    if (!p.area().empty()) changedOnPanel(p.area());
    p = InkBlock(picture);
    if (!p.area().empty()) changedOnPanel(p.area());
}

void Compositor::setVeil(size_t layer, size_t i, const Veil& veil) {
    SparseBlock& l = layers_[layer].pixels;
    const Veil now = onPanel(veil);
    if (now == l.veil(i)) return;
    l.setVeil(i, now);
    changedOnPanel(l.area());
}

void Compositor::addLight(const LightShape& shape, uint16_t color) {
    Light l;
    l.kind = shape.kind;
    l.color = panelColor(color);
    if (shape.kind == LightShape::Kind::Arc) {
        rotatePlaceToPanel(shape.cx, shape.cy, rotation_, panel_.width(), panel_.height(), l.ring.cx, l.ring.cy);
        l.ring.inner = shape.inner;
        l.ring.outer = shape.outer;
        directionOnPanel(shape.from, rotation_, l.ring.fromX, l.ring.fromY);
        directionOnPanel(shape.to, rotation_, l.ring.toX, l.ring.toY);
        l.area = l.ring.area();
    } else {
        l.area = toPanel(shape.box);
    }
    lights_.push_back(l);
}

void Compositor::Light::paint(const PixelBlock& strip) const {
    switch (kind) {
        case LightShape::Kind::Disc: {
            const float r = float(area.w) / 2;
            discPixels(strip, float(area.x) + r, float(area.y) + r, r, color);
            break;
        }
        case LightShape::Kind::Box: {
            const Rect part = intersection(strip.area, area);
            for (int y = part.y; y < part.bottom(); ++y) std::fill_n(strip.at(part.x, y), part.w, color);
            break;
        }
        case LightShape::Kind::Arc: ringPixels(strip, ring, color); break;
    }
}

void Compositor::setLight(size_t index, bool on) {
    Light& l = lights_[index];
    if (l.on == on) return;
    l.on = on;
    changedOnPanel(l.area);
}

void Compositor::setLightColor(size_t index, uint16_t color) {
    Light& l = lights_[index];
    color = panelColor(color);
    if (l.color == color) return;
    l.color = color;
    if (l.on) changedOnPanel(l.area);
}

void Compositor::showColor(uint16_t color) {
    color = panelColor(color);
    if (plain_ && color_ == color) return;
    plain_ = true;
    color_ = color;
    changedAll();
}

void Compositor::showBackground() {
    if (!plain_) return;
    plain_ = false;
    changedAll();
}

void Compositor::changed(const Rect& area) {
    if (!area.empty()) changedOnPanel(toPanel(area));
}

void Compositor::changedLayer(size_t layer, const Rect& area) {
    if (area.empty()) return;
    SparseBlock& pixels = layers_[layer].pixels;
    eachBand(help_, toPanel(area), [&](const Rect& band) { pixels.look(band); });  // it notes them by row
    while (adding_.test_and_set(std::memory_order_acquire)) {}
    changed(area);
    adding_.clear(std::memory_order_release);
}

bool Compositor::clearLayer(size_t layer, const Rect& area, uint16_t color) {
    SparseBlock& pixels = layers_[layer].pixels;
    if (panelColor(color) != pixels.seeThrough()) return false;
    pixels.clear(toPanel(area));
    return true;
}

void Compositor::changedAll() { changed_.assign(1, whole()); }

void Compositor::changedOnPanel(const Rect& area) {
    const Rect r = alignEvenOutward(area, whole());
    if (r.empty()) return;
    // Mostly next to the one before it (the bands of a GIF's frame).
    if (!changed_.empty() && betterTogether(changed_.back(), r, kStripCost)) {
        changed_.back() = unite(changed_.back(), r);
    } else {
        changed_.push_back(r);
    }
}

void Compositor::paint(const PixelBlock& strip) const {
    if (plain_) {
        fillPixels(strip, color_);
    } else {
        background_->paint(strip);
    }
    for (const Layer& l : layers_) {
        if (l.inked) l.picture.layOver(strip);
        else l.pixels.layOver(strip);
    }
    for (const Light& l : lights_) {
        if (l.on && intersects(l.area, strip.area)) l.paint(strip);
    }
}

void Compositor::send(const Rect& strip) {
    if (strip.empty()) return;
    const PixelBlock pixels{out_->strip(), strip};
    eachBand(help_, strip, [&](const Rect& band) { paint(PixelBlock{pixels.at(band.x, band.y), band}); });
    out_->sendStrip(strip);
}

// From the top down, as many rows to a strip as fit: a round screen has narrow ones.
void Compositor::cutInStrips() {
    constexpr int kBandRows = 8;
    strips_.clear();
    mergeRectsIf(changed_, [](const Rect& a, const Rect& b) { return betterTogether(a, b, kStripCost); });
    const auto add = [this](const Rect& strip) {
        if (!strip.empty()) strips_.push_back({strip, rowsOf(strip)});
    };
    for (const Rect& area : changed_) {
        Rect strip;
        for (int y = area.y; y < area.bottom(); y += kBandRows) {
            const Rect band = panel_.visiblePart(Rect{area.x, int16_t(y), area.w, int16_t(std::min(kBandRows, area.bottom() - y))});
            const Rect longer = unite(strip, band);
            if (size_t(longer.w) * longer.h <= out_->stripPixels()) {
                strip = longer;
            } else {
                add(strip);
                strip = band;
            }
        }
        add(strip);
    }
    changed_.clear();
}

uint64_t Compositor::rowsOf(const Rect& area) const {
    const Rect r = intersection(area, whole());
    if (r.empty()) return 0;
    const int each = (panel_.height() + 63) / 64;
    const int first = r.y / each, last = (r.bottom() - 1) / each;
    return (~uint64_t(0) >> (63 - last)) & (~uint64_t(0) << first);
}

// Takes the first strip in which nothing is still to be drawn as the next one to make.
bool Compositor::pickReady() {
    uint64_t open = 0;
    for (size_t i = 0; i < pieces_.size(); ++i) {
        if (!drawn_[i].load(std::memory_order_acquire)) open |= pieces_[i].rows;
    }
    for (Strip& s : strips_) {
        if (s.area.empty() || (s.rows & open) != 0) continue;
        std::swap(made_, s.area);
        return true;
    }
    return false;
}

void Compositor::sendMade() {
    if (!made_.empty()) out_->sendStrip(std::exchange(made_, Rect{}));
}

void Compositor::drawLate() {
    pieces_.clear();
    for (LateDrawing* l : late_) {
        for (size_t i = 0; i < l->pieces(); ++i) pieces_.push_back({l, i, rowsOf(l->pieceArea(i)), false});
    }
    const size_t first = pieces_.size();
    for (LateDrawing* l : late_) {
        for (size_t i = 0; i < l->overPieces(); ++i) pieces_.push_back({l, i, rowsOf(l->overArea(i)), true});
    }
    late_.clear();
    if (pieces_.size() > drawnRoom_) {
        drawnRoom_ = pieces_.size() + 16;
        drawn_ = std::make_unique<std::atomic<bool>[]>(drawnRoom_);
    }
    for (size_t i = 0; i < pieces_.size(); ++i) drawn_[i].store(false, std::memory_order_relaxed);
    // Between its pieces this task keeps the panel at work: a strip is sent as soon as the one before it has
    // gone. Not at the end, when the helper has nothing left to draw and can help with the strips.
    const auto makeStrip = [](void* self) {
        const Compositor& c = *static_cast<Compositor*>(self);
        c.paint(PixelBlock{c.out_->strip(), c.made_});
    };
    eachPiece(help_, first, [&](size_t i, int by) {
        pieces_[i].of->drawPiece(pieces_[i].i, by);
        drawn_[i].store(true, std::memory_order_release);
        if (by != 0) return;
        if (!out_->busy()) sendMade();
        if (made_.empty() && i + 2 < first && pickReady()) makeStrip(this);
    });
    // What goes over them is drawn by this task alone, so the helper makes the strips.
    bool making = false;
    for (size_t i = first; i < pieces_.size(); ++i) {
        if (making && help_->finished()) {
            help_->finish();
            making = false;
        }
        if (!making && !out_->busy()) sendMade();
        if (help_ != nullptr && made_.empty() && pickReady()) {
            help_->start(makeStrip, this);
            making = true;
        }
        pieces_[i].of->drawOver(pieces_[i].i);
        drawn_[i].store(true, std::memory_order_relaxed);
    }
    if (making) help_->finish();
    sendMade();
}

void Compositor::flush() {
    cutInStrips();
    if (!late_.empty()) drawLate();
    for (const Strip& s : strips_) send(s.area);
}

}  // namespace dash
