#pragma once

#include <LovyanGFX.hpp>

#include <string>
#include <vector>

#include "canvas_widget.h"
#include "dashcore/gauge_paint.h"
#include "dashcore/plate_gauge.h"

// Something on a plate (dash::PlateContent): dash::PlateScene draws it, only what is different from the
// last time, and without a second sprite, while the compositor sends the screen. This class brings the fonts,
// and gives the compositor the colours of the plate and of the empty part of a meter, which can let through
// what lies behind them.
class SceneWidget : public CanvasWidget, private dash::TextPainter, private dash::LateDrawing {
public:
    // What lies behind it on average, and the colours that no ink may be; before addTo().
    void setBehind(uint32_t color, const std::vector<uint32_t>& used);

protected:
    // `over`: what it has over its shapes, or nullptr.
    explicit SceneWidget(const dash::PlateContent& content, dash::PlateLayer* over = nullptr) : content_(content), over_(over) {}
    // Has what is different now drawn when the screen is sent; `dialChanged`: also in what does not move.
    void drawContent(bool dialChanged);

private:
    size_t addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) override;
    bool spriteInPsram() const override { return true; }
    void chooseInks();

    int width(const std::string& text, const std::string& unit, float size) override;
    void draw(const dash::PlacedText& text, const Rect& clip) override;
    size_t pieces() const override { return scene_.bands(); }
    size_t overPieces() const override { return scene_.newTexts(); }
    Rect pieceArea(size_t i) const override { return scene_.bandArea(i); }
    Rect overArea(size_t i) const override { return scene_.textArea(i); }
    void drawPiece(size_t i, int by) override { scene_.paintBand(i, by, &screen_->pixels(layer_)); }
    void drawOver(size_t i) override { scene_.drawText(i, *this, &screen_->pixels(layer_)); }
    static int unitGap(const std::string& unit, float size);

    const dash::PlateContent& content_;
    dash::PlateLayer* const over_;
    dash::PlateScene scene_;
    dash::PlateInks inks_;
    uint32_t faceColor_ = 0;  // that the inks were chosen for
    uint32_t behind_ = 0;
    std::vector<uint32_t> used_;
    std::vector<dash::GaugeShape> shapes_;  // kept for their memory
    std::vector<dash::PlacedText> texts_;
};
