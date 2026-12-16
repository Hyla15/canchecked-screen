#include "canvas_widget.h"

#include <cstring>

namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8 degree sign; the GFX fonts lack it

}  // namespace

void CanvasWidget::place(DisplayDriver* display, const Rect& area) {
    display_ = display;
    area_ = alignEvenInward(area);
    drawnOnce_ = false;
    allocated_ = false;
    if (area_.empty()) sprite_.deleteSprite();
}

bool CanvasWidget::addTo(dash::Compositor& screen) {
    if (display_ == nullptr || area_.empty()) return false;
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, spriteInPsram());
    drawnOnce_ = false;
    if (!allocated_) return false;
    screen_ = &screen;
    layer_ = screen.addLayer(display_->pixelsOf(sprite_, area_));
    spriteReady();
    return true;
}

int16_t CanvasWidget::drawUnit(const char* unit, int16_t x, int16_t baseline, uint16_t color, bool measureOnly) {
    if (unit[0] == '\0') return 0;
    lgfx::LGFX_Sprite& s = sprite_;
    const char* rest = unit;
    int16_t width = 0;
    const int16_t fh = int16_t(s.fontHeight());
    if (std::strncmp(unit, kDegree, 2) == 0) {
        const int16_t r = int16_t(fh * 0.14f) < 2 ? 2 : int16_t(fh * 0.14f);
        if (!measureOnly) {
            const int16_t cy = int16_t(baseline - fh * 0.62f);
            s.drawCircle(x + r, cy, r, color);
            s.drawCircle(x + r, cy, r - 1, color);
        }
        width = int16_t(2 * r + r / 2 + 1);
        rest += 2;
    }
    if (*rest) {
        if (!measureOnly) {
            s.setTextColor(color);
            s.setTextDatum(lgfx::textdatum_t::baseline_left);
            s.drawString(rest, x + width, baseline);
        }
        width = int16_t(width + s.textWidth(rest));
    }
    return width;
}
