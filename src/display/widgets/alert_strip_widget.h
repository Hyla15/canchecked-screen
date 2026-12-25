#pragma once

#include <string>

#include "canvas_widget.h"

// A strip across the lower part of the screen that says which value has an alert while the page
// does not have that value: "OIL PRESSURE 0.8 bar", on a bar from edge to edge, or that something is
// wrong with the dashboard itself. Nothing shows of it otherwise. Last in the drawing order, so it
// lies over the values. Something that is no alert can be a note instead: a small label in the same place, with the page
// around it still there.
class AlertStripWidget : public CanvasWidget {
public:
    struct Content {
        std::string text;    // the alert's text, or the value's label
        std::string value;   // as written on the screen
        std::string unit;
        std::string sample;  // the widest the value gets: the letters keep their size while it changes
        uint16_t fill = 0;
        uint16_t color = 0xFFFF;
        bool note = false;  // only `text`, small; `color` is its edge too

        bool operator==(const Content& o) const {
            return text == o.text && value == o.value && unit == o.unit && sample == o.sample && fill == o.fill &&
                   color == o.color && note == o.note;
        }
    };

    void setup(DisplayDriver* display);

    // The same content again draws nothing.
    void show(const Content& c);
    void hide();

private:
    // As wide as the screen: 58 KB, more than internal RAM can spare.
    bool spriteInPsram() const override { return true; }

    struct Widths {
        int16_t text = 0, gap = 0, value = 0, unitGap = 0, unit = 0;
        int16_t all() const { return int16_t(text + gap + value + unitGap + unit); }
    };
    void drawNote(const Content& c);
    Widths measure(const Content& c, const std::string& value);

    bool shown_ = false;
    Content content_;
};
