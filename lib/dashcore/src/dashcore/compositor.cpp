#include "compositor.h"

#include <algorithm>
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
    layers_[layer].pixels.look(toPanel(area));
    changed(area);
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
    paint(PixelBlock{out_->strip(), strip});
    out_->sendStrip(strip);
}

void Compositor::flush() {
    constexpr int kBandRows = 8;
    mergeRectsIf(changed_, [](const Rect& a, const Rect& b) { return betterTogether(a, b, kStripCost); });
    for (const Rect& area : changed_) {
        // From the top down, as many rows to a strip as fit: a round screen has narrow ones.
        Rect strip;
        for (int y = area.y; y < area.bottom(); y += kBandRows) {
            const Rect band = panel_.visiblePart(Rect{area.x, int16_t(y), area.w, int16_t(std::min(kBandRows, area.bottom() - y))});
            const Rect longer = unite(strip, band);
            if (size_t(longer.w) * longer.h <= out_->stripPixels()) {
                strip = longer;
            } else {
                send(strip);
                strip = band;
            }
        }
        send(strip);
    }
    changed_.clear();
}

}  // namespace dash
