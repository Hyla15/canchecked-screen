#include "plate_widget.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8 degree sign; the GFX fonts lack it

// How far a degree sign reaches, for a text of `size` pixels to the em.
int degreeRadius(float size) { return std::max(2, int(std::lround(size * 0.13f))); }
int degreeWidth(float size) { return 2 * degreeRadius(size) + std::max(1, int(size * 0.06f)); }

}  // namespace

bool PlateWidget::setup(DisplayDriver* display, const Rect& area, dash::WidgetStyle style, const dash::GaugeLook& look,
                        const dash::Theme& theme, std::vector<dash::PlateValue> values) {
    place(display, area);
    return !area_.empty() && gauge_.configure(area_.w, area_.h, style, look, theme, std::move(values));
}

void PlateWidget::setBehind(uint32_t color, const std::vector<uint32_t>& used) {
    behind_ = color;
    used_ = used;
    gauge_.usedColors(used_);
}

size_t PlateWidget::addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) {
    chooseInks();
    const dash::Veil veils[dash::kVeils] = {dash::layerVeil(background_, inks_.face, gauge_.face()),
                                             dash::layerVeil(background_, inks_.track, gauge_.track())};
    return screen.addLayer(pixels, veils);
}

void PlateWidget::update(const std::vector<dash::PlateReading>& now, const dash::Behind& behind) {
    if (!allocated_) return;
    const uint32_t faceColor = gauge_.face().color;
    const bool dialChanged = gauge_.update(now, behind);
    if (!drawnOnce_ || dialChanged) {
        if (!drawnOnce_ || gauge_.face().color != faceColor) {
            chooseInks();
            dash::PlateCanvas canvas;
            canvas.pixels = display_->pixelsOf(sprite_, area_);
            canvas.area = area_;
            canvas.rotation = display_->rotation();
            canvas.panelW = display_->panelShape().width();
            canvas.panelH = display_->panelShape().height();
            scene_.begin(canvas, inks_);
        }
        gauge_.dial(shapes_);
        scene_.setDial(shapes_);
    }
    screen_->setVeil(layer_, 0, dash::layerVeil(background_, inks_.face, gauge_.face()));
    screen_->setVeil(layer_, 1, dash::layerVeil(background_, inks_.track, gauge_.track()));
    gauge_.moving(shapes_);
    gauge_.texts(*this, texts_);
    for (const Rect& r : scene_.draw(shapes_, texts_, *this)) drawn(r);
    drawnOnce_ = true;
}

// ---- texts -------------------------------------------------------------------------------

// The font whose own size is the closest: scaling costs sharpness.
void PlateWidget::useFont(float size) {
    static constexpr struct {
        const lgfx::IFont* font;
        int size;
    } kFonts[] = {{&fonts::DejaVu72, 75}, {&fonts::DejaVu56, 58}, {&fonts::DejaVu40, 42}, {&fonts::DejaVu24, 25},
                  {&fonts::DejaVu18, 18}, {&fonts::DejaVu12, 13}, {&fonts::DejaVu9, 10}};  // to the em, as they are
    const auto* best = &kFonts[0];
    for (const auto& f : kFonts) {
        if (std::fabs(std::log(size / float(f.size))) < std::fabs(std::log(size / float(best->size)))) best = &f;
    }
    const float scale = size / float(best->size);
    sprite_.setFont(best->font);
    sprite_.setTextSize(std::fabs(scale - 1) < 0.04f ? 1.0f : scale);
}

int PlateWidget::unitGap(const std::string& unit, float size) {
    return unit.empty() || unit == kDegree ? 0 : int(std::lround(size * 0.2f));
}

// A degree sign is a small ring, wherever it is in the text.
int PlateWidget::width(const std::string& text, const std::string& unit, float size) {
    useFont(size);
    int w = unitGap(unit, size);
    for (const std::string* part : {&text, &unit}) {
        const size_t at = part->find(kDegree);
        if (at == std::string::npos) {
            w += sprite_.textWidth(part->c_str());
        } else {
            w += sprite_.textWidth(part->substr(0, at).c_str()) + degreeWidth(size) + sprite_.textWidth(part->c_str() + at + 2);
        }
    }
    return w;
}

void PlateWidget::draw(const dash::PlacedText& text, const Rect& clip) {
    lgfx::LGFX_Sprite& s = sprite_;
    useFont(text.size);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.setClipRect(clip.x, clip.y, clip.w, clip.h);
    int x = text.x;
    const auto put = [&](const std::string& part, uint16_t color) {
        s.setTextColor(color);
        const size_t at = part.find(kDegree);
        const std::string before = part.substr(0, at);
        s.drawString(before.c_str(), x, text.baseline);
        x += s.textWidth(before.c_str());
        if (at == std::string::npos) return;
        const int r = degreeRadius(text.size), line = std::max(1, int(std::lround(text.size * 0.07f)));
        s.fillArc(x + r, text.baseline - int(std::lround(text.size * 0.72f)) + r, r, std::max(0, r - line), 0, 360, color);
        x += degreeWidth(text.size);
        const char* const after = part.c_str() + at + std::strlen(kDegree);
        s.drawString(after, x, text.baseline);
        x += s.textWidth(after);
    };
    put(text.text, text.color);
    x += unitGap(text.unit, text.size);
    put(text.unit, text.unitColor);
    s.clearClipRect();
}
