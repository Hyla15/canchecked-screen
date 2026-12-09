#pragma once

// Helpers shared by the layouts in this folder.

#include <algorithm>
#include <vector>

#include "../viewport.h"

namespace dash {
namespace layout_util {

constexpr int16_t kMargin = 8;  // from the visible edge; leaves room for the pixel shift

inline int16_t even(int v) { return int16_t(v & ~1); }

inline int16_t gapFor(const Viewport& vp) { return even(std::max(6, vp.height() / 60)); }

inline bool landscape(const Viewport& vp) {
    return !vp.round() && vp.width() * 4 >= vp.height() * 5;  // 5:4 or wider
}

// The CAN status line at the bottom.
inline Rect statusRect(const Viewport& vp) {
    if (vp.round()) {
        return vp.bandPx(int16_t(vp.height() * 0.845f), int16_t(vp.height() * 0.065f), kMargin);
    }
    const int16_t h = even(std::max(18, int(vp.height() * 0.075f)));
    return vp.bandPx(int16_t(vp.height() - kMargin - h), h, kMargin);
}

// Vertical range for content, above the status line.
inline int16_t contentTop(const Viewport& vp) {
    return vp.round() ? even(int(vp.height() * 0.11f)) : kMargin;
}

// Rows of cells between y0 and y1 (rowCounts[i] cells in row i), each row as wide as the
// screen allows, optionally limited to the columns x0..x1.
inline std::vector<Rect> rowsOfCells(const Viewport& vp, int16_t y0, int16_t y1,
                                     const std::vector<int>& rowCounts, int16_t gap,
                                     int16_t x0 = -1, int16_t x1 = -1) {
    std::vector<Rect> cells;
    if (rowCounts.empty()) return cells;
    const std::vector<Rect> rows =
        splitRows(Rect{0, y0, vp.width(), int16_t(y1 - y0)}, int(rowCounts.size()), gap);
    for (size_t r = 0; r < rows.size(); ++r) {
        Rect band = vp.bandPx(rows[r].y, rows[r].h, kMargin);
        if (x0 >= 0 && x1 > x0) {
            const int16_t left = std::max(band.x, x0);
            const int16_t right = std::min(band.right(), x1);
            band = alignEvenInward(Rect{left, band.y, int16_t(right - left), band.h});
        }
        for (const Rect& c : splitColumns(band, rowCounts[r], gap)) cells.push_back(c);
    }
    return cells;
}

// Rows for `n` cells: at most `perRow` per row, the last row may be shorter.
inline std::vector<int> rowCountsFor(int n, int perRow) {
    std::vector<int> rows;
    while (n > 0) {
        const int k = std::min(n, perRow);
        rows.push_back(k);
        n -= k;
    }
    return rows;
}

}  // namespace layout_util
}  // namespace dash
