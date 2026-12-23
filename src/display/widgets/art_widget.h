#pragma once

#include <string>
#include <vector>

#include "app/psram.h"
#include "canvas_widget.h"
#include "dashcore/custom_layout.h"
#include "display/item_pictures.h"

// A text, an icon or a picture on a page of your own (dashcore/item_art.h). It is no sprite but a picture in
// inks: a byte per pixel, and any of them can let the page through. It is drawn once.
class ArtWidget : public CanvasWidget {
public:
    // `picture`: that of an item of type Picture; it may still have to be read (then show() again).
    void setup(DisplayDriver* display, const Rect& area, const dash::CustomItem& item, const ItemPicture* picture);
    bool addTo(dash::Compositor& screen) override;
    // Shows its picture once that has been read.
    void show();

private:
    bool drawText();
    bool drawIcon();
    // Its mask: `box` of the screen, covered by `px` (0..dash::kWholeShare).
    bool setMask(const Rect& box, psram::Ptr<uint8_t> px);

    dash::CustomItem item_;
    const ItemPicture* file_ = nullptr;
    psram::Ptr<uint8_t> mask_;
    std::vector<dash::Ink> inks_;
    dash::InkPicture picture_;
};
