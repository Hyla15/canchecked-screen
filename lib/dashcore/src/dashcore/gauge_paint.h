#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gauge_design.h"
#include "pixels.h"
#include "shared_work.h"
#include "viewport.h"

// Draws the designs on a plate (gauge_design.h) into the pixels of a widget, and draws again only
// what became different. Tested on the host: whatever changes, what is drawn piece by piece is what
// drawing all of it gives.
//
// Every pixel gets its colour from where it lies in a shape, not from what was drawn before it, so
// any part of the gauge can be drawn on its own. Nothing is kept but the pixels themselves: a part
// is painted from the plate up, which takes less time than reading a copy of it from PSRAM. That is
// done a row at a time in internal RAM, so PSRAM gets each pixel once.

namespace dash {

// The pixels of a widget, and where it is on the screen.
struct PlateCanvas {
    PixelBlock pixels;  // on the panel
    Rect area;          // on the screen, turned by `rotation`
    uint8_t rotation = 0;
    int16_t panelW = 0, panelH = 0;
};

// The colours (RGB565) of a plate's pixels that the compositor gives a meaning (LayerVeil).
struct PlateInks {
    uint16_t nothing = 0;        // where the gauge has nothing
    uint16_t face = 0;           // the plate; `nothing` for a gauge without one
    uint16_t track = 0;          // the empty part of a meter, when `trackVeil`
    bool faceVeil = false;       // the plate lets something through, or all: it has no soft edges
    bool trackVeil = false;      // and the track
};

// A text in its place, from `x` with its baseline at `baseline`; `unit` follows it.
struct PlacedText {
    std::string text, unit;
    float size = 0;              // pixels to the em
    int16_t x = 0, baseline = 0;
    int16_t w = 0;               // of all of it
    uint16_t color = 0, unitColor = 0;  // RGB565

    bool operator==(const PlacedText& o) const;
    // The pixels it can cover.
    Rect box() const;
};

// Draws texts in the widget (LovyanGFX's fonts). A text drawn twice in its place must give the same
// pixels: no soft edges.
class TextPainter {
public:
    virtual ~TextPainter() = default;
    // How wide a text is with its unit, in pixels.
    virtual int width(const std::string& text, const std::string& unit, float size) = 0;
    virtual void draw(const PlacedText& text, const Rect& clip) = 0;
};

// Centres a text at `at`, in its size or a smaller one with which `widest` fits in its room, with its
// unit or, if that is not always the same, with `widestUnit`.
PlacedText placeText(TextPainter& painter, const GaugeText& at, const std::string& text, const std::string& unit,
                     const std::string& widest, const std::string& widestUnit = "");

// Paints shapes, row by row.
class ShapePainter {
    struct Piece;
    struct Near {
        const Piece* piece;
        Rect box;  // within the part
    };

public:
    void prepare(const PlateCanvas& canvas, const PlateInks& inks, const std::vector<GaugeShape>& shapes);
    // What there is in a part (of the panel, inside the canvas), and then its rows; row[x] is the pixel at (x, y).
    using Part = std::vector<Near>;
    void begin(const Rect& part, Part& in) const;
    static void paintRow(const Part& in, int y, uint16_t* row);

private:
    // How far something is from a circle, in fixed point, from the difference of the squares.
    struct Edge {
        int most = 0, per = 0;
        Edge() = default;
        explicit Edge(float r);
        int operator()(int squares) const;
    };
    // A shape on the panel. Its edges are where a distance is 0, positive inside.
    struct Piece {
        bool wedge = false;       // else a ring or a disc
        bool hard = false;        // without soft edges
        bool seam[2] = {};        // a cut where the piece meets the rest of its own arc
        uint8_t cuts = 0;         // of a ring: straight ones
        uint16_t color = 0;
        Rect box;
        float x = 0, y = 0;       // the middle, or the start of the wedge
        float outer = 0, inner = 0, innerEnd = 0;  // the inner radius goes to innerEnd
        float cutX[2] = {}, cutY[2] = {}, cutAt[2] = {};  // inside: cutX * dx + cutY * dy >= cutAt
        float cutSlope[2] = {};   // slopeOf(cutX)
        float startX = 0, startY = 0, sweep = 0;   // of the arc it is of, for that
        float dirX = 0, dirY = 0, length = 0, half0 = 0, half1 = 0;  // of the wedge
        float slopeX = 0, slopeY = 0;
        float grow = 0;           // of the inner radius per radian, of the wedge's half per pixel
        int column = 0;           // the pixel with the middle in it, and how far its own middle is from that
        float offset = 0;
        bool round = false;       // both edges are circles, and large enough for these
        Edge toOuter, toInner;
        // Squared: from where there is nothing of a ring, up to where all, from where, and where its hole ends.
        float none2 = 0, all2 = 0, from2 = 0, hole2 = 0;
    };
    void addArc(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard);
    void addDisc(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard);
    void addWedge(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard);
    void add(Piece p, float left, float top, float right, float bottom);
    static void paintRing(const Piece& p, int y, int x0, int x1, uint16_t* row);
    static void paintWedge(const Piece& p, int y, int x0, int x1, uint16_t* row);
    static float innerAt(const Piece& p, float dx, float dy);

    Rect canvas_;
    std::vector<Piece> pieces_;
};

// A set of areas of a widget, kept as the cells of a grid. Adding one takes hardly any time, however
// many there are.
class AreaGrid {
public:
    void begin(int16_t w, int16_t h);
    void add(const Rect& area);
    void add(float left, float top, float right, float bottom);  // with room for soft edges
    // As few rectangles around all of them as are worth it. Empties it.
    void take(std::vector<Rect>& out);

private:
    static constexpr int kCellH = 8;
    Rect whole_;
    int cellW_ = 16;
    std::vector<uint32_t> rows_;
};

// From a place on the panel to the one in the widget, for something that is painted in rows of the panel.
struct PlateTurn {
    bool turned = false;  // a row of the panel is a column of the widget
    int fromX = 0, fromY = 0, stepX = 1, stepY = 1;

    PlateTurn() = default;
    explicit PlateTurn(const PlateCanvas& c);
    // How far along the widget x is in a row of the panel, and across it, where row y is: the widget's x and y,
    // or its y and x when it is turned.
    int along(int x) const { return (x - fromX) * stepX; }
    int across(int y) const { return (y - fromY) * stepY; }
};

// Something that is not made of shapes, over those that move and under the texts: the line of a graph, the
// cells of a map.
class PlateLayer {
public:
    virtual ~PlateLayer() = default;
    // Where it goes; everything is drawn after this.
    virtual void begin(const PlateCanvas& canvas, const PlateInks& inks) = 0;
    // Adds where it looks different from the last time that this was called.
    virtual void takeChanges(AreaGrid& grid) = 0;
    // Its pixels from x0 to x1 in row y of the panel, over what is in `row` (row[x] is the pixel at (x, y)).
    // Two tasks may ask for different rows at the same time.
    virtual void paintRow(int y, int x0, int x1, uint16_t* row) const = 0;
};

// A gauge on a plate as it is in its widget.
class PlateScene {
public:
    // A widget without anything in it, and the plate that comes in it. `help` paints along.
    void begin(const PlateCanvas& canvas, const PlateInks& inks, PlateLayer* layer = nullptr, SharedWork* help = nullptr);
    void setDial(const std::vector<GaugeShape>& dial);
    // Draws `moving` over the dial and `texts` over that; of the shapes, texts (the numbers of a
    // scale that moves) join those. Returns the parts of the widget that are different. `seen`: the
    // canvas as the compositor has it, which gets to know what is there now.
    const std::vector<Rect>& draw(std::vector<GaugeShape>& moving, std::vector<PlacedText>& texts, TextPainter& painter,
                                  SparseBlock* seen = nullptr);

    // The same in steps, for the compositor (LateDrawing): what will be different, then all bands of the panel
    // in any order, by two tasks (`by`), and then the texts by one.
    const std::vector<Rect>& prepare(std::vector<GaugeShape>& moving, std::vector<PlacedText>& texts, TextPainter& painter);
    size_t bands() const { return parts_.empty() ? 0 : bands_.size() - 1; }
    Rect bandArea(size_t i) const { return Rect{canvas_.pixels.area.x, bands_[i], canvas_.pixels.area.w, int16_t(bands_[i + 1] - bands_[i])}; }
    void paintBand(size_t i, int by, SparseBlock* seen);
    size_t newTexts() const { return newTexts_.size(); }
    Rect textArea(size_t i) const { return onPanel(newTexts_[i].clip); }
    void drawText(size_t i, TextPainter& painter, SparseBlock* seen);

private:
    void findChanges(const std::vector<GaugeShape>& moving, const std::vector<PlacedText>& texts, TextPainter& painter);
    // What a task that paints has for itself.
    struct Brush {
        ShapePainter::Part dial, front;
        std::vector<uint16_t> row;  // small enough for internal RAM
    };
    void paint(const Rect& part, Brush& brush, SparseBlock* seen) const;
    void cutInBands();
    Rect onPanel(const Rect& part) const;  // of the widget

    PlateCanvas canvas_;
    PlateInks inks_;
    ShapePainter dial_, front_;
    PlateLayer* layer_ = nullptr;  // over front_
    SharedWork* help_ = nullptr;
    bool drawn_ = false;
    bool begun_ = false;  // all of the canvas was painted since begin()
    bool fresh_ = false;  // that is what this time is for
    Brush brushes_[2];
    std::vector<Rect> parts_;    // changed_ on the panel
    std::vector<int16_t> bands_;  // where they start, and the end
    std::vector<GaugeShape> moving_;  // as drawn
    std::vector<PlacedText> texts_;
    struct NewText {
        size_t i;   // of texts_
        Rect clip;  // of the widget
    };
    std::vector<NewText> newTexts_;
    AreaGrid grid_;
    std::vector<Rect> changed_;
};

// Adds the areas of a widget in which `to` looks different from `from`.
void addShapeChange(AreaGrid& grid, const GaugeShape& from, const GaugeShape& to);
void addShape(AreaGrid& grid, const GaugeShape& s);

}  // namespace dash
