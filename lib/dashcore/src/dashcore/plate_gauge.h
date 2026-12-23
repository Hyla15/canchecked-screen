#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "alerts.h"
#include "gauge.h"
#include "gauge_design.h"
#include "gauge_paint.h"
#include "gradient.h"
#include "layout.h"
#include "pixels.h"
#include "value_table.h"

// A gauge on a plate with its values: from what they are now to the shapes, texts and colours that
// show it. The drawing itself is in gauge_paint.h; the widget (src/display/widgets/plate_widget.h)
// only brings the two together with the screen.
//
// Everything is per value: its unit, its alerts, its peak, and "--" while there is no value. An alert
// that colours what is behind a value colours the plate, or its own part of a plate with more values.
// One that takes the whole screen shows through the plate, or it would be hidden behind a large
// gauge.

namespace dash {

// One of the values, as it is set.
struct PlateValue {
    ValueDisplay display;
    GaugeValue gauge;           // its scale, zones, limits, middle and colour; the rest comes from a reading
    const char* peakWord = "";  // "max", "min", or nothing: no peak
    ValueGradient gradient;     // in the unit it is shown in
};

// What the design Limit shows of an engine that is cold now (cold_engine.h).
struct ColdNow {
    int rpm = 0;       // to stay under
    std::string line;  // how warm it is: "Oil T 48 °C"
};

// And as it is now, in the unit it is shown in.
struct PlateReading {
    ValueReading meter;   // the raw one, which the meter follows
    ValueReading number;  // the averaged one
    ValueReading peak;
    AlertState alert;
    const ColdNow* cold = nullptr;  // only for the RPM, and only while the engine is cold; valid during update()
};

// A part of the gauge that can let through what lies behind it.
struct PlateVeil {
    uint32_t color = kNoColor;  // 0xRRGGBB; kNoColor: the gauge does not have it
    uint8_t share = 0;          // of kWholeShare

    bool operator==(const PlateVeil& o) const { return color == o.color && share == o.share; }
    bool operator!=(const PlateVeil& o) const { return !(*this == o); }
};

// A percentage as a share of kWholeShare.
uint8_t shareOf(uint8_t percent);
// The dial and the empty part of the meters of a look (its colours resolved: `c`), over what is behind
// the gauge. The track counts with the dial that it lies on; on one that hides all, it is no veil but
// only another colour, which `c` gets.
void lookVeils(const GaugeLook& look, LookColors& c, uint8_t faceShare, PlateVeil& face, PlateVeil& track);

// The same while an alert has the whole screen (`behind`) or the plate (`alertFace`, or kNoColor): the
// colours of the look as `set`, but for what cannot be seen on the alert's.
void lookOver(const GaugeLook& look, const LookColors& set, const Behind& behind, uint32_t alertFace, LookColors& shown, PlateVeil& face,
              PlateVeil& track);

constexpr uint32_t kStaleColor = 0x424242;  // "--"

// The label with a unit behind it that has no place beside the number.
std::string labelWithUnit(const ValueDisplay& d);
// A value in one line: "Oil T 48 °C".
std::string valueLine(const ValueDisplay& d, const ValueReading& now);

// Colours for them to be drawn in, over `behind` on average: close to what they look like, as the
// soft edges of what lies on them fade into it, but none of `used`. `nothing`: the see-through one.
PlateInks chooseInks(uint16_t nothing, const PlateVeil& face, const PlateVeil& track, uint32_t behind, std::vector<uint32_t> used);
// The veil as the compositor takes it; an unused one has the ink `nothing`.
Veil layerVeil(uint16_t nothing, uint16_t ink, const PlateVeil& v);

// The value of `v` with its places on the scale filled in: `low`, `high` and `middle` as chosen, in
// the value's own unit (NAN: not). Without a choice the zones begin and end at the limits of its
// alerts, and the arc starts at what the value should be (defaultGaugeMiddle()) or halfway.
GaugeValue placeOnScale(const ValueDisplay& d, const std::vector<GaugeZone>& zones, float low, float high, float middle);

// Whether a unit goes behind the number ("92 °C"); a longer one goes behind the label.
bool unitBesideNumber(const std::string& unit);

// Something on a plate, as the widget draws it (src/display/widgets/scene_widget.h).
class PlateContent {
public:
    virtual ~PlateContent() = default;
    // What is under it, and what moves over that, as gauge_paint.h draws them.
    virtual void dial(std::vector<GaugeShape>& out) const = 0;
    virtual void moving(std::vector<GaugeShape>& out) const = 0;
    virtual void texts(TextPainter& painter, std::vector<PlacedText>& out) const = 0;
    // The plate and the empty part of the meters, over what is behind it. The track is only one while
    // the plate lets something through, or there is none.
    virtual PlateVeil face() const = 0;
    virtual PlateVeil track() const = 0;
    // Every colour it can be drawn in, without its alerts: no ink may be one of them.
    virtual void usedColors(std::vector<uint32_t>& out) const = 0;
};

class PlateGauge : public PlateContent {
public:
    // Places the gauge in w x h pixels. False without room for it. `values`: one for every place of
    // the design (designValues()), or fewer: the others stay empty.
    bool configure(int16_t w, int16_t h, WidgetStyle style, const GaugeLook& look, const Theme& theme, std::vector<PlateValue> values);
    size_t values() const { return values_.size(); }

    // Takes what the values are now, over `behind`. True when the dial looks different (dial()).
    bool update(const std::vector<PlateReading>& now, const Behind& behind);

    void dial(std::vector<GaugeShape>& out) const override;
    void moving(std::vector<GaugeShape>& out) const override;
    void texts(TextPainter& painter, std::vector<PlacedText>& out) const override;
    PlateVeil face() const override { return face_; }
    PlateVeil track() const override { return track_; }
    void usedColors(std::vector<uint32_t>& out) const override;

private:
    struct Shown {
        std::string number, peak;
        std::string alertText;
        std::string coldMax, coldValue;  // of an engine that is cold
        AlertState alert;
        uint32_t tint = kNoColor;    // the number's colour in its gradient
        bool onFace = false;         // its texts lie on the plate itself
        uint32_t behind = kNoColor;  // an alert's colour behind its texts
        bool fresh = false;
    };
    uint32_t digitsColor() const { return colors_[LookRole::Digits] != kNoColor ? colors_[LookRole::Digits] : 0xFFFFFF; }
    std::vector<GaugeValue> gauges() const;

    GaugeLook look_;
    LookColors colors_;       // as set
    LookColors shownColors_;  // as they can be read now
    GaugeGeometry geo_;
    std::vector<GaugeText> places_;
    std::vector<PlateValue> values_;
    std::vector<uint32_t> fills_;  // their own colours, as set
    Behind behind_;
    std::vector<Shown> shown_;
    PlateVeil face_, track_;
};

}  // namespace dash
