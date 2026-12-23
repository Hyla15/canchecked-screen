#include "scene_widget.h"

#include <cmath>

#include "font_text.h"

namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8 degree sign

}  // namespace

void SceneWidget::setBehind(uint32_t color, const std::vector<uint32_t>& used) {
    behind_ = color;
    used_ = used;
    content_.usedColors(used_);
}

size_t SceneWidget::addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) {
    chooseInks();
    const dash::Veil veils[dash::kVeils] = {dash::layerVeil(background_, inks_.face, content_.face()),
                                             dash::layerVeil(background_, inks_.track, content_.track())};
    return screen.addLayer(pixels, veils);
}

void SceneWidget::chooseInks() {
    faceColor_ = content_.face().color;
    inks_ = dash::chooseInks(background_, content_.face(), content_.track(), behind_, used_);
}

void SceneWidget::drawContent(bool dialChanged) {
    if (!drawnOnce_ || dialChanged) {
        if (!drawnOnce_ || content_.face().color != faceColor_) {
            chooseInks();
            dash::PlateCanvas canvas;
            canvas.pixels = display_->pixelsOf(sprite_, area_);
            canvas.area = area_;
            canvas.rotation = display_->rotation();
            canvas.panelW = display_->panelShape().width();
            canvas.panelH = display_->panelShape().height();
            scene_.begin(canvas, inks_, over_, screen_->help());
        }
        content_.dial(shapes_);
        scene_.setDial(shapes_);
    }
    screen_->setVeil(layer_, 0, dash::layerVeil(background_, inks_.face, content_.face()));
    screen_->setVeil(layer_, 1, dash::layerVeil(background_, inks_.track, content_.track()));
    content_.moving(shapes_);
    content_.texts(*this, texts_);
    for (const Rect& r : scene_.prepare(shapes_, texts_, *this)) screen_->changed(dash::offsetRect(r, area_.x, area_.y));
    screen_->drawLater(*this);
    drawnOnce_ = true;
}

// ---- texts -------------------------------------------------------------------------------

int SceneWidget::unitGap(const std::string& unit, float size) {
    return unit.empty() || unit == kDegree ? 0 : int(std::lround(size * 0.2f));
}

int SceneWidget::width(const std::string& text, const std::string& unit, float size) {
    fonttext::use(sprite_, size);
    return fonttext::width(sprite_, text, size) + unitGap(unit, size) + fonttext::width(sprite_, unit, size);
}

void SceneWidget::draw(const dash::PlacedText& text, const Rect& clip) {
    fonttext::use(sprite_, text.size);
    sprite_.setClipRect(clip.x, clip.y, clip.w, clip.h);
    const int end = fonttext::draw(sprite_, text.text, text.x, text.baseline, text.size, text.color);
    fonttext::draw(sprite_, text.unit, end + unitGap(text.unit, text.size), text.baseline, text.size, text.unitColor);
    sprite_.clearClipRect();
}
