#pragma once

#include <LovyanGFX.hpp>

#include <cstring>
#include <string>
#include <vector>

#include "canvas_widget.h"
#include "dashcore/alerts.h"
#include "dashcore/gauge.h"
#include "dashcore/gauge_design.h"
#include "dashcore/gradient.h"
#include "dashcore/layout.h"
#include "dashcore/plate_gauge.h"
#include "dashcore/value_table.h"
#include "dashcore/widget_style.h"

// Shared building block: a value with label and unit, drawn again only when the visible text
// changes. Missing or stale values show "--" in a dimmed colour; layouts do not have to handle
// that themselves.
//
// As a gauge (setGauge(), display.json style "gauge" or "both") it draws an analog dial in
// one of the designs of dashcore/gauge_design.h (Classic, Sport, Ring, Segments, Vintage)
// with its look's colours: the scale, coloured zones from the value's alert rules, a needle
// (or the filled band, or the lit blocks), the label, and for "both" the digits in the dial.
// The static part of the dial is kept in a second sprite, so a needle that moves redraws only
// the few pixels around it. A widget too small for its design's dial draws the number instead.
//
// With setPeak() it also shows the highest or the lowest the value has been: a small number
// behind the label ("CLT max 104"), or a mark on the scale of a gauge.
class ValueWidget : public CanvasWidget {
public:
    struct Style {
        const lgfx::IFont* valueFont = nullptr;
        const lgfx::IFont* labelFont = nullptr;
        uint16_t valueColor = 0xFFFF;
        uint16_t labelColor = 0x8410;
        uint16_t unitColor = 0xBDF7;
        uint16_t staleColor = 0x4208;
        uint16_t barColor = 0x9CF3;  // bar below 75 %; amber and red above
        float labelHeightFrac = 0.18f;  // share of the widget height for the label row
        dash::LabelAlign labelAlign = dash::LabelAlign::Center;  // in that row
    };

    // `label` and `unit` must outlive the widget (string literals or channel metadata).
    // Sample text sizes the value font: the widest string the widget must fit, e.g. "8888".
    void setup(DisplayDriver* display, Rect area, const char* label, const char* unit,
               uint8_t decimals, const char* sampleText, const Style& style);

    // Optional bar along the bottom (e.g. an RPM bar), from `min` to `max`. Numbers only.
    void setBar(bool enabled, float min, float max);

    // Draws the value as a dial (style Gauge or Both) on `scale` with `look` (its colours
    // resolved against the theme: `colors`); Number draws digits again. Zones are fractions
    // of the scale with a colour. Call before addTo().
    void setGauge(dash::WidgetStyle style, const dash::GaugeScale& scale, const std::vector<dash::GaugeZone>& zones,
                  const dash::GaugeLook& look, const dash::LookColors& colors);
    // For a gauge whose dial or band lets through what lies behind it: what that is on average, and
    // the colours that nothing else may be drawn in. Before addTo().
    void setBehind(uint32_t color, const std::vector<uint32_t>& used);
    // Shows a peak as well: `word` is what it is called ("max", "min"; must outlive the widget).
    // Call before addTo().
    void setPeak(const char* word) { peakWord_ = word; }
    // True when it draws a dial: it then wants a reading every frame for the needle.
    bool gauge() const { return gauge_; }
    // Whether the digits and the label lie on the dial's own face, and not on the background.
    bool onFace() const { return gauge_ && colors_[dash::LookRole::Face] != dash::kNoColor; }

    // The colours of the number and what lies behind it, with or without an alert; not filled:
    // `seeThrough`. The label and the unit keep theirs, unless they would be lost. And the text
    // of an active alert, shown instead of the label (nullptr: the label again). When that
    // changes something, update() draws all of it.
    void setColors(const dash::ValueColors& c, uint16_t seeThrough);
    void setAlertText(const char* text);
    // The colours that its gradient gives the number and the meter (needle, band or bar) now;
    // kNoColor: none. An alert's colour for the number comes before them. Only what has such a
    // colour is drawn again when it changes.
    void setTints(uint32_t number, uint32_t meter);

    // Redraws when the formatted text, its freshness, the bar length or the needle's position
    // changed. A gauge's needle follows `needle` when given (the raw reading, while the digits
    // show the averaged one). `peak`: for setPeak().
    void update(const dash::ValueReading& reading, const dash::ValueReading* needle, const dash::ValueReading& peak);

private:
    size_t addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) override;
    void spriteReady() override;
    // Internal RAM is kept for Wi-Fi and the web server: only tiny value sprites go there. PSRAM
    // is fast enough for drawing digits.
    bool spriteInPsram() const override { return size_t(area_.w) * area_.h * 2 > 4 * 1024; }
    void computeFontScale();
    void computeGaugeScale();
    bool take(const dash::ValueReading& reading, const dash::ValueReading* needle, const dash::ValueReading& peak);
    // What drawGauge() draws again (places in the widget).
    struct GaugeChange {
        std::vector<Rect> parts;  // where the dial has to come back, under the needle and the digits
        Rect needle;              // the needle (or band) is drawn in here; empty: it stays
        bool digits = false;
        bool mark = false;        // of the peak
    };
    void drawNumber();
    void drawLabelRow(int16_t height);
    void drawPeak();
    void drawGauge();
    void drawDial(lgfx::LGFX_Sprite& s);
    void drawDesignDial(lgfx::LGFX_Sprite& s);
    void drawLabel(lgfx::LGFX_Sprite& s);
    void drawGaugeDigits();
    void drawNeedle();
    void drawMark();
    std::vector<dash::GaugeShape> markShapes(int16_t position) const;
    Rect markBox(int16_t position) const;
    float scaleFor(const char* text, int16_t room);
    void useValueFont();
    int16_t unitGap();
    Rect placeDigits(const Rect& box);
    Rect changedDigits(const Rect& place);
    void drawDigits(const Rect& place, uint16_t valueColor, uint16_t unitColor);
    void drawShape(lgfx::LGFX_Sprite& s, const dash::GaugeShape& shape);
    void designValueShapes(int16_t position, std::vector<dash::GaugeShape>& out) const;
    uint16_t lookColor(dash::LookRole r) const;
    uint16_t shapeColor(const dash::GaugeShape& s) const;
    uint16_t readable(uint16_t color) const;
    uint16_t numberColor(uint16_t own) const;
    uint16_t meterColor(uint16_t own) const;
    bool setAlertBehind(uint32_t color);
    void needleParts(int16_t position, std::vector<Rect>& parts) const;
    int16_t scalePosition(const dash::ValueReading& reading) const;
    Rect withBandStart(const Rect& r) const;
    Rect bandBox(int16_t from, int16_t to) const;
    GaugeChange gaugeChange(bool everything) const;
    float needleFraction(int16_t position) const;
    bool textChanged() const {
        return drawnFresh_ != shownFresh_ || tints_.number != drawnTints_.number || std::strcmp(drawnText_, shown_) != 0;
    }
    int16_t barHeight() const;
    int16_t barWidth() const;
    int16_t barPixels(const dash::ValueReading& reading) const;
    int16_t drawOwnUnit(lgfx::LGFX_Sprite& s, int16_t x, int16_t baseline, uint16_t color);
    int16_t unitWidth();

    const char* label_ = "";
    const char* unit_ = "";
    const char* sample_ = "8888";
    uint8_t decimals_ = 0;
    Style style_;
    float valueScale_ = 1.0f;     // of the value's font, for a number as wide as the sample
    float digitsScale_ = 1.0f;    // and for the number shown: smaller when it is wider (placeDigits())
    float drawnScale_ = 1.0f;     // of the number in the sprite (Number only)
    float labelScale_ = 1.0f;
    char shown_[dash::kMaxValueText + 1] = {};  // what take() took last, and what is in the sprite
    char drawnText_[dash::kMaxValueText + 1] = {};
    bool shownFresh_ = false;
    bool drawnFresh_ = false;
    std::string alertText_;
    uint32_t alertBehind_ = dash::kNoColor;  // dash::ValueColors
    struct Tints {
        uint32_t number = dash::kNoColor, meter = dash::kNoColor;
    };
    Tints tints_, drawnTints_;    // setTints(), and in the sprite
    Rect digits_;                 // where the number is in the sprite (Number only)
    const char* peakWord_ = "";   // setPeak()
    Rect peakBox_;                // behind the label (Number only); empty: an alert's text is there
    float peakScale_ = 1.0f;      // of its font
    char shownPeak_[dash::kMaxValueText + 1] = {};
    char drawnPeak_[dash::kMaxValueText + 1] = {};
    bool bar_ = false;
    float barMin_ = 0;
    float barMax_ = 1;
    int16_t shownBarPx_ = -1;
    int16_t drawnBarPx_ = -1;

    // Gauge
    dash::WidgetStyle gaugeStyle_ = dash::WidgetStyle::Number;
    bool gauge_ = false;          // drawn as a dial: a style with one, and room for it
    dash::GaugeGeometry geo_;
    dash::GaugeScale scale_;
    dash::GaugeTicks ticks_;
    std::vector<dash::GaugeZone> zones_;
    dash::GaugeLook look_;
    dash::LookColors colors_;          // 0xRRGGBB per role, kNoColor: none
    dash::LookColors shownColors_;     // as they can be read now, with an alert's colour behind them
    dash::PlateVeil face_, track_;     // when they let something through; otherwise they are plain colours
    dash::PlateInks inks_;
    uint16_t baseValueColor_ = 0xFFFF;  // the number's colour without an alert
    const lgfx::IFont* tickFont_ = nullptr;
    float tickScale_ = 1.0f;
    bool tickLabels_ = false;
    int16_t needleSteps_ = 1;     // needle positions along the scale, about one per pixel at the tip
    int16_t shownNeedle_ = -1;    // position take() took; -1: parked at the start (no fresh value)
    int16_t drawnNeedle_ = -1;    // position in the sprite
    int16_t shownMark_ = -1;      // the peak's, in the same steps; -1: none yet
    int16_t drawnMark_ = -1;
    lgfx::LGFX_Sprite dial_;      // the static part, to restore under the needle
    bool dialOk_ = false;         // dial_ holds the static part as it is now
};
