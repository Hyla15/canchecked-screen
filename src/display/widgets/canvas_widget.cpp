#include "canvas_widget.h"

namespace {

// Internal RAM is kept for Wi-Fi and the web server: only tiny sprites go there. PSRAM is
// fast enough for drawing, and the driver copies sprites out in bands anyway.
constexpr size_t kMaxInternalSpriteBytes = 4 * 1024;

}  // namespace

void CanvasWidget::place(DisplayDriver* display, const Rect& area) {
    display_ = display;
    area_ = alignEvenInward(area);
    drawnOnce_ = false;
    allocated_ = false;
    shared_ = false;
    target_ = nullptr;
    if (area_.empty()) sprite_.deleteSprite();
}

bool CanvasWidget::allocate() {
    if (display_ == nullptr || area_.empty()) return false;
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, size_t(area_.w) * area_.h * 2 > kMaxInternalSpriteBytes);
    shared_ = false;
    target_ = &sprite_;
    canvasArea_ = area_;
    ox_ = 0;
    oy_ = 0;
    if (allocated_) targetChanged();
    return allocated_;
}

bool CanvasWidget::attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy, const Rect& canvasArea) {
    if (canvas == nullptr || area_.empty()) return false;
    sprite_.deleteSprite();
    canvasArea_ = canvasArea;
    shared_ = true;
    target_ = canvas;
    ox_ = ox;
    oy_ = oy;
    allocated_ = true;
    targetChanged();
    return true;
}
