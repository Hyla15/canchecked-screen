#include "item_art.h"

#include <algorithm>
#include <vector>

#include "pixels.h"
#include "text_util.h"
#include "fast_code.h"

namespace dash {

namespace {

constexpr uint32_t kDegreeSign = 0xB0;

}  // namespace

bool canShow(uint32_t character) { return (character >= 0x20 && character <= 0x7E) || character == kDegreeSign; }

std::string shownText(const std::string& utf8) {
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        const uint8_t first = uint8_t(utf8[i]);
        size_t length = first < 0x80 ? 1 : (first >= 0xF0 ? 4 : (first >= 0xE0 ? 3 : 2));
        uint32_t character = first < 0x80 ? first : first & (0x7Fu >> length);
        for (size_t k = 1; k < length; ++k) {
            const uint8_t next = i + k < utf8.size() ? uint8_t(utf8[i + k]) : 0;
            if ((next & 0xC0) != 0x80) {  // broken: only its first byte
                length = 1;
                character = 0;
                break;
            }
            character = character << 6 | (next & 0x3F);
        }
        if (canShow(character)) out.append(utf8, i, length);
        i += length;
    }
    return out;
}

const char* itemIconName(ItemIcon i) {
    switch (i) {
        case ItemIcon::Oil: return "oil";
        case ItemIcon::Water: return "water";
        case ItemIcon::Battery: return "battery";
        case ItemIcon::Fuel: return "fuel";
        case ItemIcon::Turbo: return "turbo";
        case ItemIcon::Temperature: return "temperature";
        case ItemIcon::Warning: break;
    }
    return "warning";
}

bool itemIconFromName(const char* name, ItemIcon& out) { return enumFromName(name, itemIconName, 0, kItemIcons, out); }

Rect fitInside(const Rect& area, int w, int h) {
    if (area.empty() || w <= 0 || h <= 0) return Rect{};
    const bool wide = int64_t(w) * area.h > int64_t(h) * area.w;  // as wide as the place, or as high
    const int fw = wide ? area.w : std::max(1, int((int64_t(w) * area.h + h / 2) / h));
    const int fh = wide ? std::max(1, int((int64_t(h) * area.w + w / 2) / w)) : area.h;
    return Rect{int16_t(area.x + (area.w - fw) / 2), int16_t(area.y + (area.h - fh) / 2), int16_t(fw), int16_t(fh)};
}

void coverMask(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, int samples) {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    const int n = std::max(1, std::min(8, samples));
    std::vector<uint16_t> columns(size_t(dw) * n);
    for (int i = 0; i < dw * n; ++i) columns[size_t(i)] = uint16_t((2 * int64_t(i) + 1) * sw / (2 * dw * n));
    std::vector<uint8_t> count(static_cast<size_t>(dw));
    for (int y = 0; y < dh; ++y, dst += dw) {
        std::fill(count.begin(), count.end(), uint8_t(0));
        for (int k = 0; k < n; ++k) {
            const uint8_t* row = src + (2 * int64_t(y * n + k) + 1) * sh / (2 * dh * n) * sw;
            const uint16_t* at = columns.data();
            for (int x = 0; x < dw; ++x) {
                for (int i = 0; i < n; ++i) count[size_t(x)] = uint8_t(count[size_t(x)] + (row[*at++] != 0));
            }
        }
        for (int x = 0; x < dw; ++x) dst[x] = uint8_t((count[size_t(x)] * kWholeShare + n * n / 2) / uint32_t(n * n));
    }
}

}  // namespace dash
