#include "font_text.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fonttext {
namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8 degree sign; the GFX fonts lack it

// How far a degree sign reaches, for a text of `size` pixels to the em.
int degreeRadius(float size) { return std::max(2, int(std::lround(size * 0.13f))); }
int degreeWidth(float size) { return 2 * degreeRadius(size) + std::max(1, int(size * 0.06f)); }

// Calls plain(part) for what lies between the degree signs, and degree() for each of those.
template <class Plain, class Degree>
void eachPart(const std::string& text, Plain plain, Degree degree) {
    size_t from = 0;
    for (size_t at; (at = text.find(kDegree, from)) != std::string::npos; from = at + std::strlen(kDegree)) {
        plain(text.substr(from, at - from));
        degree();
    }
    plain(text.substr(from));
}

}  // namespace

// The font whose own size is the closest: scaling costs sharpness.
void use(lgfx::LGFX_Sprite& s, float size) {
    static constexpr struct {
        const lgfx::IFont* font;
        int size;
    } kFonts[] = {{&fonts::DejaVu72, 75}, {&fonts::DejaVu56, 58}, {&fonts::DejaVu40, 42}, {&fonts::DejaVu24, 25},
                  {&fonts::DejaVu18, 18}, {&fonts::DejaVu12, 13}, {&fonts::DejaVu9, 10}};  // to the em, as they are
    const auto* best = &kFonts[0];
    for (const auto& f : kFonts) {
        if (std::fabs(std::log(size / float(f.size))) < std::fabs(std::log(size / float(best->size)))) best = &f;
    }
    const float scale = size / float(best->size);
    s.setFont(best->font);
    s.setTextSize(std::fabs(scale - 1) < 0.04f ? 1.0f : scale);
}

int width(lgfx::LGFX_Sprite& s, const std::string& text, float size) {
    int w = 0;
    eachPart(text, [&](const std::string& part) { w += s.textWidth(part.c_str()); }, [&] { w += degreeWidth(size); });
    return w;
}

int draw(lgfx::LGFX_Sprite& s, const std::string& text, int x, int baseline, float size, uint16_t color) {
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.setTextColor(color);
    eachPart(
        text,
        [&](const std::string& part) {
            if (part.empty()) return;
            s.drawString(part.c_str(), x, baseline);
            x += s.textWidth(part.c_str());
        },
        [&] {
            const int r = degreeRadius(size), line = std::max(1, int(std::lround(size * 0.07f)));
            s.fillArc(x + r, baseline - int(std::lround(size * 0.72f)) + r, r, std::max(0, r - line), 0, 360, color);
            x += degreeWidth(size);
        });
    return x;
}

}  // namespace fonttext
