#include "canvas_widget.h"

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
