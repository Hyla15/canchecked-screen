#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "custom_layout.h"
#include "gauge_design.h"
#include "motion.h"
#include "plate_gauge.h"

// The G-meter (docs/gauge-designs.svg, number 1): a ball on a plate that goes to where the car pushes you,
// with the way it came, the G-forces together as a number and the most there was in each direction. The
// web page draws the same with web/js/model/g_meter.js (test/fixtures/panels.json).

namespace dash {

// A place on the plate, in its units (plate_pen.h) from the middle.
struct PlatePoint {
    float x = 0, y = 0;
};
// Where the ball is. Past the outer circle it stops just outside of it.
PlatePoint ballPlace(const GMeterOptions& o, float lateral, float longitudinal);

// Which way the car went when the ball was the furthest up, right, down and left.
struct BallSides {
    MotionPeaks::Side up, right, down, left;
};
BallSides ballSides(const GMeterOptions& o);

// The texts have their place in this order; without `peaks` only the first.
struct GMeterTexts {
    GaugeText total, up, right, down, left;
};
GMeterTexts gMeterTexts(const GaugeGeometry& g, const GMeterOptions& o);

void gMeterDial(const GaugeGeometry& g, const LookColors& c, const GMeterOptions& o, std::vector<GaugeShape>& out);
// The way of the ball from the first of `way` to the last, where it is now. There may be less than that.
void gMeterBall(const GaugeGeometry& g, const LookColors& c, const std::vector<PlatePoint>& way, std::vector<GaugeShape>& out);

class GMeter : public PlateContent {
public:
    struct Reading {
        ValueReading lateral, longitudinal;
        PlateReading total;
        const MotionPeaks* peaks = nullptr;
    };

    // In w x h pixels. `total`: how the G-forces together are shown. False without room for it.
    bool configure(int16_t w, int16_t h, const GaugeLook& look, const Theme& theme, const GMeterOptions& options, const ValueDisplay& total);
    // Takes what they are now, over `behind`. True when the dial looks different.
    bool update(const Reading& now, const Behind& behind, uint32_t nowMs);

    void dial(std::vector<GaugeShape>& out) const override;
    void moving(std::vector<GaugeShape>& out) const override;
    void texts(TextPainter& painter, std::vector<PlacedText>& out) const override;
    PlateVeil face() const override { return face_; }
    PlateVeil track() const override { return {}; }
    void usedColors(std::vector<uint32_t>& out) const override;

private:
    // In this many pieces, of the same time each: with each step only the first and the last are drawn.
    static constexpr size_t kPieces = 24;

    GaugeLook look_;
    LookColors colors_, shownColors_;
    GMeterOptions options_;
    GaugeGeometry geo_;
    ValueDisplay total_;
    Behind behind_;
    PlateVeil face_;
    AlertState alert_;
    bool onFace_ = false;
    uint32_t alertBehind_ = kNoColor;

    bool fresh_ = false;
    PlatePoint ball_;
    PlatePoint way_[kPieces];  // a ring: `last_` is the newest, and `count_` of them are there
    size_t last_ = 0, count_ = 0;
    uint32_t steppedMs_ = 0;
    std::string number_, peaks_[MotionPeaks::Sides];
};

}  // namespace dash
