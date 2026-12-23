#include "art_widget.h"

#include <algorithm>
#include <cmath>

#include "app/app_state.h"
#include "dashcore/boot_anim.h"
#include "dashcore/item_art.h"
#include "dashcore/pixels.h"
#include "dashcore/screen_config.h"
#include "font_text.h"
#include "generated/icons.h"

namespace {

// `share` (0..`whole`) of something that is `percent` seen, as a share of an ink.
uint8_t inkShare(uint32_t share, uint32_t whole, uint32_t percent) {
    return uint8_t((share * percent * dash::kWholeShare + whole * 50) / (whole * 100));
}

}  // namespace

void ArtWidget::setup(DisplayDriver* display, const Rect& area, const dash::CustomItem& item, const ItemPicture* picture) {
    place(display, area);
    item_ = item;
    file_ = picture;
}

bool ArtWidget::addTo(dash::Compositor& screen) {
    if (display_ == nullptr || area_.empty()) return false;
    picture_ = dash::InkPicture{};
    const bool ok = item_.type == dash::CustomItemType::Text ? drawText() : (item_.type == dash::CustomItemType::Icon ? drawIcon() : true);
    screen_ = &screen;
    layer_ = screen.addPicture(picture_);
    allocated_ = true;
    if (file_ != nullptr) show();
    return ok;
}

void ArtWidget::show() {
    if (file_ == nullptr || !file_->px || picture_.px != nullptr) return;
    inks_.resize(file_->colors.size());
    const uint16_t own = dash::panelColor(dash::toRgb565(item_.color));
    for (size_t i = 0; i < inks_.size(); ++i) {
        inks_[i].color = item_.color == dash::kNoColor ? file_->colors[i] : own;
        inks_[i].share = inkShare(file_->seen[i], 255, item_.opacity);
    }
    picture_.px = file_->px.get();
    picture_.inks = inks_.data();
    picture_.w = file_->w;
    picture_.h = file_->h;
    const Rect place = display_->toPanel(area_);
    picture_.area = dash::fitInside(place, file_->w, file_->h);
    screen_->setPicture(layer_, picture_);
}

bool ArtWidget::setMask(const Rect& box, psram::Ptr<uint8_t> px) {
    if (!px) {
        app::logf("[display] no memory for a text or an icon");
        return false;
    }
    mask_ = std::move(px);
    inks_.resize(dash::kWholeShare + 1);
    for (uint32_t i = 0; i < inks_.size(); ++i) {
        inks_[i].color = dash::panelColor(dash::toRgb565(item_.color));
        inks_[i].share = inkShare(i, dash::kWholeShare, item_.opacity);
    }
    const Rect on = display_->toPanel(box);
    picture_.px = mask_.get();
    picture_.inks = inks_.data();
    picture_.w = on.w;
    picture_.h = on.h;
    picture_.area = on;
    return true;
}

// As large as fits in its height and its width. It is drawn twice as large first, for soft edges: the fonts
// have hard ones.
bool ArtWidget::drawText() {
    const std::string text = dash::shownText(item_.text);
    if (text.find_first_not_of(' ') == std::string::npos) return true;
    lgfx::LGFX_Sprite s;
    float size = 2 * dash::kTextSize * float(area_.h);
    int width = 0;
    for (int i = 0; i < 6; ++i) {  // the width of a font does not go quite with its size
        fonttext::use(s, size);
        width = fonttext::width(s, text, size);
        if (width <= 2 * area_.w) break;
        size *= std::min(0.98f, float(2 * area_.w) / float(width));
    }
    const int16_t w = int16_t(std::min<int>(area_.w, (width + 1) / 2 + 1));
    const int16_t h = int16_t(std::min<int>(area_.h, int(std::ceil(size / (2 * dash::kTextSize))) + 1));
    const int room = area_.w - w;
    const int left = item_.labelAlign == dash::LabelAlign::Left ? 0 : (item_.labelAlign == dash::LabelAlign::Right ? room : room / 2);
    if (!display_->createSprite(s, int16_t(2 * w), int16_t(2 * h), true)) return setMask(Rect{}, nullptr);
    s.fillScreen(0);
    fonttext::use(s, size);
    fonttext::draw(s, text, 0, h + int(std::lround(size * dash::kTextBaseline)), size, 0xFFFF);

    const Rect box{int16_t(area_.x + left), int16_t(area_.y + (area_.h - h) / 2), w, h};
    const Rect on = display_->toPanel(box);
    const uint16_t* const drawn = static_cast<const uint16_t*>(s.getBuffer());
    uint8_t* const bits = static_cast<uint8_t*>(s.getBuffer());  // a byte per pixel, in the same place
    const size_t count = size_t(4) * on.w * on.h;
    for (size_t i = 0; i < count; ++i) bits[i] = drawn[i] != 0;
    psram::Ptr<uint8_t> px = psram::alloc<uint8_t>(size_t(on.w) * on.h);
    if (px) dash::coverMask(bits, 2 * on.w, 2 * on.h, px.get(), on.w, on.h, 2);
    return setMask(box, std::move(px));
}

bool ArtWidget::drawIcon() {
    auto anim = std::make_unique<dash::BootAnim>();  // too large for the stack
    std::string why;
    const psram::Ptr<uint8_t> file = app::unpack(icons::k_icons);
    if (!file || !dash::parseBootAnim(file.get(), icons::k_icons.size, *anim, why)) return false;
    const Rect box = dash::fitInside(area_, anim->width, anim->height), on = display_->toPanel(box);
    psram::Ptr<uint8_t> whole = psram::alloc<uint8_t>(size_t(anim->width) * anim->height);
    psram::Ptr<uint8_t> px = psram::alloc<uint8_t>(size_t(on.w) * on.h);
    if (!whole || !px || !dash::unpackBootAnimFrame(*anim, uint16_t(item_.icon), display_->rotation(), whole.get(), nullptr)) {
        return setMask(box, nullptr);
    }
    // It is a square, so it has the same size when it is turned.
    dash::coverMask(whole.get(), anim->width, anim->height, px.get(), on.w, on.h, 4);
    return setMask(box, std::move(px));
}
