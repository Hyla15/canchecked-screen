#pragma once

#include <LovyanGFX.hpp>

#include "dashcore/value_table.h"
#include "display/display_driver.h"

// Shared building block: a value with label and unit, drawn into its own sprite and
// pushed only when the visible text changes (dirty check per widget). Missing or stale
// values show "--" in a dimmed colour; layouts do not have to handle that themselves.
//
// Widgets that overlap (custom pages) share one canvas instead (attach()): the layout
// engine asks each one whether it changed (refresh()), then draws all of them into the
// canvas in order (draw()) and pushes that. Their background is then see-through.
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

    // Optional bar along the bottom (e.g. an RPM bar), from `min` to `max`.
    void setBar(bool enabled, float min, float max);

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

    // Redraws when the formatted text, its freshness or the bar length changed, or when
    // `force` is set.
    // Returns true if the sprite was pushed to the panel.
    bool update(const dash::ValueReading& reading, bool force = false);

    // For a shared canvas: takes the reading and returns true when the widget must be
    // drawn again (same rule as update()); draws nothing.
    bool refresh(const dash::ValueReading& reading, bool force = false);
    // Draws what refresh() took into the canvas (own sprite: also pushes it). The
    // background is filled only where it differs from `canvasBackground`.
    void draw(uint16_t canvasBackground);

    const Rect& area() const { return area_; }

private:
    void computeFontScale();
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
};
