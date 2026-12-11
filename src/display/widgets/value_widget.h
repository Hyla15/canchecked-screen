#pragma once

#include <LovyanGFX.hpp>

#include <vector>

#include "dashcore/gauge.h"
#include "dashcore/value_table.h"
#include "dashcore/widget_style.h"
#include "display/display_driver.h"

// Shared building block: a value with label and unit, drawn into its own sprite and
// pushed only when the visible text changes (dirty check per widget). Missing or stale
// values show "--" in a dimmed colour; layouts do not have to handle that themselves.
//
// Widgets that overlap (custom pages) share one canvas instead (attach()): the layout
// engine asks each one whether it changed (refresh()), then draws all of them into the
// canvas in order (draw()) and pushes that. Their background is then see-through.
//
// As a gauge (setGauge(), display.json style "gauge" or "both") it draws an analog dial: the
// scale with round ticks, coloured zones from the value's alert rules, a needle, the label,
// and for "both" the digits in the dial's opening. The static part of the dial is kept in a
// second sprite, so a needle that moves redraws and pushes only the few pixels around it.
// A widget too small for a dial draws the number instead.
class ValueWidget {
public:
    struct Style {
        const lgfx::IFont* valueFont = nullptr;
        const lgfx::IFont* labelFont = nullptr;
        uint16_t valueColor = 0xFFFF;
        uint16_t labelColor = 0x8410;
        uint16_t unitColor = 0xBDF7;
        uint16_t staleColor = 0x4208;
        uint16_t background = 0x0000;
        uint16_t barColor = 0x9CF3;  // bar below 75 %; amber and red above
        float labelHeightFrac = 0.18f;  // share of the widget height for the label row
    };

    // `label` and `unit` must outlive the widget (string literals or channel metadata).
    // Sample text sizes the value font: the widest string the widget must fit, e.g. "8888".
    void setup(DisplayDriver* display, Rect area, const char* label, const char* unit,
               uint8_t decimals, const char* sampleText, const Style& style);

    // Optional bar along the bottom (e.g. an RPM bar), from `min` to `max`. Numbers only.
    void setBar(bool enabled, float min, float max);

    // Draws the value as a dial (style Gauge or Both) on `scale`; Number draws digits again.
    // Zones are fractions of the scale with an RGB565 colour. Call before allocate()/attach().
    struct Zone {
        float from;
        float to;
        uint16_t color;
    };
    void setGauge(dash::WidgetStyle style, const dash::GaugeScale& scale, const std::vector<Zone>& zones,
                  uint16_t needleColor);
    // True when it draws a dial: it then wants a reading every frame for the needle.
    bool gauge() const { return gauge_; }

    // Own sprite (alone on its area).
    bool allocate();
    // Shared canvas: the widget's area starts at (ox, oy) in `canvas`. No own sprite.
    bool attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy);
    // Alert colours for the number and the background (the label and unit keep theirs).
    // Returns true if they changed; then call update() with force.
    bool setColors(uint16_t valueColor, uint16_t background);
    // Text of an active alert, shown instead of the label (nullptr: the label again).
    // Returns true if it changed; then call update() with force.
    bool setAlertText(const char* text);

    // Redraws when the formatted text, its freshness, the bar length or the needle's
    // position changed, or when `force` is set. A gauge's needle follows `needle` when given
    // (the raw reading, while the digits show the averaged one).
    // Returns true if the sprite was pushed to the panel.
    bool update(const dash::ValueReading& reading, bool force = false, const dash::ValueReading* needle = nullptr);

    // For a shared canvas: takes the reading and returns true when the widget must be
    // drawn again (same rule as update()); draws nothing.
    bool refresh(const dash::ValueReading& reading, bool force = false, const dash::ValueReading* needle = nullptr);
    // Draws what refresh() took into the canvas (own sprite: also pushes it). The
    // background is filled only where it differs from `canvasBackground`.
    void draw(uint16_t canvasBackground);

    const Rect& area() const { return area_; }

private:
    void computeFontScale();
    void computeGaugeScale();
    void drawGauge(uint16_t canvasBackground);
    void drawDial(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy);
    void drawNeedleAndDigits(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy);
    void drawDigits(lgfx::LGFX_Sprite& s, int16_t x, int16_t y, int16_t w, int16_t h, bool fresh);
    Rect needleBox(int16_t position) const;
    void restoreFromDial(const Rect& r);
    float needleFraction(int16_t position) const;
    int16_t barHeight() const;
    int16_t barPixels(const dash::ValueReading& reading) const;
    int16_t drawUnit(int16_t x, int16_t baseline, uint16_t color, bool measureOnly);

    DisplayDriver* display_ = nullptr;
    lgfx::LGFX_Sprite sprite_;
    lgfx::LGFX_Sprite* target_ = nullptr;  // &sprite_, or a shared canvas
    int16_t ox_ = 0;                        // area_ in target_
    int16_t oy_ = 0;
    bool shared_ = false;
    Rect area_;
    const char* label_ = "";
    const char* unit_ = "";
    const char* sample_ = "8888";
    uint8_t decimals_ = 0;
    Style style_;
    float valueScale_ = 1.0f;
    float labelScale_ = 1.0f;
    char shown_[16] = {};
    char alertText_[24] = {};
    bool shownFresh_ = false;
    bool bar_ = false;
    float barMin_ = 0;
    float barMax_ = 1;
    int16_t shownBarPx_ = -1;
    bool allocated_ = false;
    bool drawnOnce_ = false;

    // Gauge
    dash::WidgetStyle gaugeStyle_ = dash::WidgetStyle::Number;
    bool gauge_ = false;          // drawn as a dial: a style with one, and room for it
    dash::GaugeGeometry geo_;
    dash::GaugeScale scale_;
    dash::GaugeTicks ticks_;
    std::vector<Zone> zones_;
    uint16_t needleColor_ = 0xFA43;
    uint16_t baseValueColor_ = 0xFFFF;  // the number's colour without an alert
    const lgfx::IFont* tickFont_ = nullptr;
    float tickScale_ = 1.0f;
    bool tickLabels_ = false;
    int16_t needleSteps_ = 1;     // needle positions along the scale, about one per pixel at the tip
    int16_t shownNeedle_ = -1;    // position refresh() took; -1: parked at the start (no fresh value)
    int16_t drawnNeedle_ = -1;    // position in the sprite
    char drawnText_[16] = {};     // digits in the sprite
    bool drawnFresh_ = false;
    bool fullRedraw_ = true;      // the next draw() draws everything, not only what moved
    lgfx::LGFX_Sprite dial_;      // the static part (own sprite only), to restore under the needle
    bool dialOk_ = false;         // dial_ holds the static part as it is now
};
