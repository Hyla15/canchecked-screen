#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "correction_map.h"
#include "custom_layout.h"
#include "gauge_design.h"
#include "gauge_paint.h"
#include "graph.h"
#include "plate_gauge.h"

// The correction map on a page: the cells around where the engine runs now, with a dot there, the number of
// that cell and what the cells are along. On a round plate or a rectangular one. The web page draws the
// same with web/js/model/map_panel.js (test/fixtures/correction_map.json).

namespace dash {

// Where everything goes, in pixels of the widget.
struct MapPlace {
    GraphPlace plate;        // only the plate of it (graphDial())
    Rect grid;               // of the cells together
    int16_t cellW = 0, cellH = 0;
    int16_t gap = 1;         // at the right and the bottom of each cell
    size_t columns = 0, rows = 0;  // that are shown
    float cellSize = 0;      // of the numbers in the cells; 0: without
    float axisSize = 0;      // of the numbers along the sides
    size_t everyColumn = 1, everyRow = 1;  // that has one
    float dot = 0;           // its radius
    GaugeText number, label;  // without the big number, `number` has no room

    bool valid() const { return columns > 0; }
};
// For a map of `columns` x `rows` cells.
MapPlace mapPanelPlace(int16_t w, int16_t h, const MapView& v, size_t columns, size_t rows);

// How far a cell is from good, and how sure that is. Few steps of each, so there are few colours: none of
// them may be an ink (usedColors()).
struct MapTone {
    static constexpr int kSteps = 8;  // on each side: rich below 0, lean above
    static constexpr int kSure = 4;
    int8_t off = 0;
    uint8_t sure = 0;  // 0..kSure - 1
};
// `off`: the correction minus 1; `span`: from so many percent on it is all rich or all lean.
MapTone mapTone(double off, float span, uint32_t count);
uint32_t mapColor(const LookColors& c, uint32_t background, MapTone t);

// The number of a cell; "--" without one. In the cells a percentage has no sign behind it.
std::string mapCellText(const CorrectionMap::Cell& c, MapShows shows, uint8_t decimals);
// A point of an axis: no more decimals than it needs.
std::string mapPointText(float v);

// The cells with the dot over them.
class MapGrid : public PlateLayer {
public:
    static constexpr uint32_t kEmpty = 0xFFFFFFFF;

    void configure(const MapPlace& p);
    // RGB565, or kEmpty; `i` counts from the left, and from the bottom row up.
    void setCell(size_t i, uint32_t color) { cells_[i] = color; }
    uint32_t cell(size_t i) const { return cells_[i]; }
    // The colour of the empty ones (kNoColor: nothing) and of the dot.
    void setColors(uint32_t empty, uint32_t dot);
    // In pixels of the widget, and the cell that it is in.
    void setDot(float x, float y, int cell, bool ring);
    void noDot() { dot_ = Dot{}; }

    void begin(const PlateCanvas& canvas, const PlateInks& inks) override;
    void takeChanges(AreaGrid& grid) override;
    void paintRow(int y, int x0, int x1, uint16_t* row) const override;

private:
    struct Dot {
        int x = 0, y = 0;  // in quarters of a pixel
        int cell = -1;     // below 0: there is none
        bool ring = false;
        bool operator==(const Dot& o) const { return x == o.x && y == o.y && cell == o.cell && ring == o.ring; }
    };
    Rect cellRect(size_t i) const;
    void paintDot(int along, int cross, uint16_t& px) const;

    MapPlace p_;
    uint32_t cells_[kMaxMapPoints * kMaxMapPoints] = {}, drawn_[kMaxMapPoints * kMaxMapPoints] = {};
    Dot dot_, drawnDot_;
    uint32_t emptyColor_ = 0, dotColor_ = 0;
    uint16_t empty_ = 0, dotIn_ = 0, dotRim_ = 0;
    bool noEmpty_ = false, all_ = true;
    PlateInks inks_;
    PlateTurn turn_;
};

class MapPanel : public PlateContent {
public:
    // In w x h pixels, for a map of these measures. `across`, `up`, `measured`: how those are shown. False
    // without room for it.
    bool configure(int16_t w, int16_t h, const GaugeLook& look, const Theme& theme, const MapOptions& options, const ValueDisplay& across,
                   const ValueDisplay& up, const ValueDisplay& measured);
    // Takes what the map has, and where the engine is in it (mapPlace(); NAN: not known), over `behind`.
    // True when the plate looks different.
    bool update(const CorrectionMap& map, double x, double y, const Behind& behind);

    void dial(std::vector<GaugeShape>& out) const override { graphDial(place_.plate, shownColors_, out); }
    void moving(std::vector<GaugeShape>& out) const override { out.clear(); }
    void texts(TextPainter& painter, std::vector<PlacedText>& out) const override;
    PlateVeil face() const override { return face_; }
    PlateVeil track() const override { return track_; }
    void usedColors(std::vector<uint32_t>& out) const override;

    PlateLayer& grid() { return grid_; }

private:
    float goodAt(MixtureUnit unit) const;
    void showCells(const CorrectionMap& map);

    GaugeLook look_;
    LookColors colors_, shownColors_;
    MapOptions options_;
    MapPlace place_;
    ValueDisplay across_, up_;
    uint8_t decimals_ = 1;
    std::string label_;
    Behind behind_;
    PlateVeil face_, track_;
    MapWindow columns_, rows_;
    MapGrid grid_;

    bool shown_ = false;
    uint32_t changes_ = 0;  // of the map, as shown
    int at_ = -1;           // the cell with the dot, of those that are shown
    std::string big_;
    std::vector<std::string> numbers_;  // of the cells that are shown
    mutable std::vector<PlacedText> still_;  // the texts, but for the big number and that of the cell with the dot
    mutable std::vector<int> stillCell_;     // which cell each is of; -1: of none
    mutable bool stillNew_ = true;
};

}  // namespace dash
