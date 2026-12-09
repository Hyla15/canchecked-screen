// "Grid": six equal cells (2 x 3 on round and portrait screens, 3 x 2 on landscape).
// With fewer values the cells grow to use the space.

#include "../layout.h"
#include "layout_util.h"

namespace dash {
namespace {

using namespace layout_util;

class Grid6 : public Layout {
public:
    const LayoutMeta& meta() const override {
        static const LayoutMeta m = {
            "grid6",
            "Grid",
            "Six equal cells; fewer values get bigger cells.",
            /*supportsRound=*/true,
            /*supportsRect=*/true,
            /*minWidth=*/200,
            /*minHeight=*/160,
            {
                {"cell1", WidgetKind::Value, {Channel::Rpm}},
                {"cell2", WidgetKind::Value, {Channel::Clt}},
                {"cell3", WidgetKind::Value, {Channel::Afr, Channel::Lambda}},
                {"cell4", WidgetKind::Value, {Channel::Batt}},
                {"cell5", WidgetKind::Value, {Channel::OilTemp}},
                {"cell6", WidgetKind::Value, {Channel::OilPress, Channel::Iat}},
            },
            {},
            /*order=*/20,
        };
        return m;
    }

    LayoutPlacement arrange(const Viewport& vp, const LayoutSettings&,
                            const std::vector<bool>& used) const override {
        LayoutPlacement p;
        p.slots.resize(6);
        p.status = statusRect(vp);
        const int16_t gap = gapFor(vp);
        const int16_t top = contentTop(vp);
        const int16_t bottom = int16_t(p.status.y - gap);

        std::vector<size_t> shown;
        for (size_t i = 0; i < 6 && i < used.size(); ++i) {
            if (used[i]) shown.push_back(i);
        }
        const int n = int(shown.size());
        // Portrait/round: one column up to 3 values, then 2 per row.
        // Landscape: one row up to 3 values, then 2 rows.
        std::vector<int> rows;
        if (landscape(vp)) {
            rows = n <= 3 ? rowCountsFor(n, 3) : (n == 4 ? std::vector<int>{2, 2} : rowCountsFor(n, 3));
        } else {
            rows = n <= 3 ? rowCountsFor(n, 1) : rowCountsFor(n, 2);
        }
        const std::vector<Rect> cells = rowsOfCells(vp, top, bottom, rows, gap);
        for (size_t k = 0; k < shown.size() && k < cells.size(); ++k) p.slots[shown[k]] = cells[k];
        return p;
    }
};

}  // namespace

DASH_REGISTER_LAYOUT(Grid6)

}  // namespace dash
