// "One big + four small": a large main value (RPM by default) with an optional bar, and
// up to four smaller values underneath (beside it on a landscape screen).

#include "../layout.h"
#include "layout_util.h"

namespace dash {
namespace {

using namespace layout_util;

class Big1Small4 : public Layout {
public:
    const LayoutMeta& meta() const override {
        static const LayoutMeta m = {
            "big1small4",
            "One big + four small",
            "A large main value with an optional bar, and up to four smaller values.",
            /*supportsRound=*/true,
            /*supportsRect=*/true,
            /*minWidth=*/200,
            /*minHeight=*/160,
            {
                {"big", WidgetKind::BigValue, {Channel::Rpm}},
                {"small1", WidgetKind::Value, {Channel::Clt}},
                {"small2", WidgetKind::Value, {Channel::Afr, Channel::Lambda}},
                {"small3", WidgetKind::Value, {Channel::Batt}},
                {"small4", WidgetKind::Value, {Channel::OilTemp, Channel::Iat}},
            },
            {
                {"bigBar", "Bar under the main value", SettingType::Bool, 1, 0, 1},
                {"barMin", "Bar start", SettingType::Int, 0, -100000, 100000},
                {"barMax", "Bar end", SettingType::Int, 7500, -100000, 100000},
            },
            /*order=*/10,
        };
        return m;
    }

    LayoutPlacement arrange(const Viewport& vp, const LayoutSettings&,
                            const std::vector<bool>& used) const override {
        LayoutPlacement p;
        p.slots.resize(5);
        p.status = statusRect(vp);
        const int16_t gap = gapFor(vp);
        const int16_t top = contentTop(vp);
        const int16_t bottom = int16_t(p.status.y - gap);

        const bool bigUsed = !used.empty() && used[0];
        std::vector<size_t> smalls;
        for (size_t i = 1; i < 5 && i < used.size(); ++i) {
            if (used[i]) smalls.push_back(i);
        }
        // 1 -> [1], 2 -> [2], 3 -> [2, 1], 4 -> [2, 2]
        const std::vector<int> rows = rowCountsFor(int(smalls.size()), 2);
        std::vector<Rect> cells;

        if (landscape(vp)) {
            const int16_t split = even(bigUsed && !smalls.empty() ? int(vp.width() * 0.55f)
                                                                  : (bigUsed ? vp.width() : 0));
            if (bigUsed) {
                p.slots[0] = alignEvenInward(
                    Rect{kMargin, top, int16_t(split - kMargin - (smalls.empty() ? kMargin : gap / 2)),
                         int16_t(bottom - top)});
            }
            cells = rowsOfCells(vp, top, bottom, rows, gap,
                                int16_t(bigUsed ? split + gap / 2 : kMargin),
                                int16_t(vp.width() - kMargin));
        } else {
            int16_t smallTop = top;
            if (bigUsed) {
                const int16_t bigH =
                    smalls.empty() ? int16_t(bottom - top) : even(int((bottom - top) * 0.5f));
                p.slots[0] = vp.bandPx(top, bigH, kMargin);
                smallTop = int16_t(top + bigH + gap);
            }
            cells = rowsOfCells(vp, smallTop, bottom, rows, gap);
        }
        for (size_t k = 0; k < smalls.size() && k < cells.size(); ++k) p.slots[smalls[k]] = cells[k];
        return p;
    }
};

}  // namespace

DASH_REGISTER_LAYOUT(Big1Small4)

}  // namespace dash
