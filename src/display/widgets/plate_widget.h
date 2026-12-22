#pragma once

#include <LovyanGFX.hpp>

#include <string>
#include <vector>

#include "canvas_widget.h"
#include "dashcore/gauge_paint.h"
#include "dashcore/plate_gauge.h"

// A gauge on a round plate, with one value or more (the designs from GaugeDesign::Zones on). What
// it shows is worked out by dash::PlateGauge, and drawn by dash::PlateScene: only what is different
// from the last time, and without a second sprite. This class brings the fonts, and gives the
// compositor the colours of the plate and of the empty part of the meter, which can let through what
// lies behind them.
class PlateWidget : public CanvasWidget, private dash::TextPainter {
public:
    // Before addTo(). False when there is no room for the gauge at `area`.
    bool setup(DisplayDriver* display, const Rect& area, dash::WidgetStyle style, const dash::GaugeLook& look, const dash::Theme& theme,
               std::vector<dash::PlateValue> values);
    // What lies behind it on average, and the colours that no ink may be; before addTo() too.
    void setBehind(uint32_t color, const std::vector<uint32_t>& used);

    // `now`: one per value.
    void update(const std::vector<dash::PlateReading>& now, const dash::Behind& behind);

private:
    size_t addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) override;
    bool spriteInPsram() const override { return true; }
    void chooseInks() { inks_ = dash::chooseInks(background_, gauge_.face(), gauge_.track(), behind_, used_); }

    int width(const std::string& text, const std::string& unit, float size) override;
    void draw(const dash::PlacedText& text, const Rect& clip) override;
    void useFont(float size);
    static int unitGap(const std::string& unit, float size);

    dash::PlateGauge gauge_;
    dash::PlateScene scene_;
    dash::PlateInks inks_;
    uint32_t behind_ = 0;
    std::vector<uint32_t> used_;
    std::vector<dash::GaugeShape> shapes_;  // kept for their memory
    std::vector<dash::PlacedText> texts_;
};
