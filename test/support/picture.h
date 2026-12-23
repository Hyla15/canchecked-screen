#pragma once

// For the native tests: the pixels of a widget on a panel in memory, and letters to draw in it.

#include <algorithm>
#include <string>
#include <vector>

#include <dashcore/gauge_paint.h>
#include <dashcore/plate_gauge.h>

namespace testsupport {

using namespace dash;

constexpr int16_t kPanel = 466;

// The pixels of a widget on a panel in memory.
struct Picture {
    Picture(const Rect& area, uint8_t rotation) : px(size_t(area.w) * area.h, 0x5A5A) {
        canvas.area = area;
        canvas.rotation = rotation;
        canvas.panelW = canvas.panelH = kPanel;
        canvas.pixels = PixelBlock{px.data(), rotateToPanel(area, rotation, kPanel, kPanel)};
    }
    // The colour at a place in the widget.
    uint16_t at(int x, int y) const {
        int16_t px, py;
        rotatePointToPanel(int16_t(canvas.area.x + x), int16_t(canvas.area.y + y), canvas.rotation, kPanel, kPanel, px, py);
        return panelColor(*canvas.pixels.at(px, py));
    }

    std::vector<uint16_t> px;
    PlateCanvas canvas;
};

// Letters are blocks with a pattern of their own, half as wide as they are high.
class Blocks : public TextPainter {
public:
    Picture* to = nullptr;

    static int letter(float size) { return std::max(1, int(size * 0.55f)); }
    int width(const std::string& text, const std::string& unit, float size) override {
        return int(text.size() + unit.size()) * letter(size);
    }
    void draw(const PlacedText& t, const Rect& clip) override {
        const std::string all = t.text + t.unit;
        const int w = letter(t.size), h = int(t.size * 0.73f);
        const Rect in = intersection(clip, Rect{0, 0, to->canvas.area.w, to->canvas.area.h});
        for (int y = std::max<int>(in.y, t.baseline - h); y < std::min<int>(in.bottom(), t.baseline); ++y) {
            for (int x = std::max<int>(in.x, t.x); x < std::min<int>(in.right(), t.x + int(all.size()) * w); ++x) {
                const int i = (x - t.x) / w;
                if (((x - t.x) * 7 + (t.baseline - y) * all[size_t(i)]) % 3 == 0) continue;
                int16_t px, py;
                rotatePointToPanel(int16_t(to->canvas.area.x + x), int16_t(to->canvas.area.y + y), to->canvas.rotation, kPanel, kPanel, px, py);
                *to->canvas.pixels.at(px, py) = panelColor(size_t(i) < t.text.size() ? t.color : t.unitColor);
            }
        }
    }
};

}  // namespace testsupport
