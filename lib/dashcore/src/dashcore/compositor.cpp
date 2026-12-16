#include "compositor.h"

#include <algorithm>

namespace dash {
namespace {

// What a strip costs on top of its pixels, as a number of pixels: its commands take as long as
// painting and sending these.
constexpr size_t kStripCost = 2500;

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
    layers_.emplace_back(layer, seeThrough_);
    return layers_.size() - 1;
}

void Compositor::addLight(int16_t x, int16_t y, int16_t r, uint16_t color) {
    const int16_t size = int16_t(2 * r + 1);
    lights_.push_back(Light{toPanel(Rect{int16_t(x - r), int16_t(y - r), size, size}), panelColor(color), false});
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
    layers_[layer].look(toPanel(area));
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
    for (const SparseBlock& l : layers_) l.layOver(strip);
    for (const Light& l : lights_) {
        if (!l.on || !intersects(l.area, strip.area)) continue;
        const float r = float(l.area.w) / 2;
        discPixels(strip, float(l.area.x) + r, float(l.area.y) + r, r, l.color);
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
